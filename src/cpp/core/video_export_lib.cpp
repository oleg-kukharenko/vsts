#include "telemetry_protocol.hpp"
#include "video_export_lib.hpp"

#include <filesystem>
#include <iostream>
#include <memory>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>
#include <cstdlib>
#include <cstdio>
#include <fstream>
#include <map>
#include <algorithm>
#include <cmath>
#include <iomanip>
#include <sys/stat.h>
#include <cerrno>
#include <cstring>
#include <unistd.h>
#include <thread>
#include <mutex>
#include <future>
#include <atomic>
#include <functional>
#include <condition_variable>

namespace fs = std::filesystem;

static bool posix_exists(const fs::path& p);
static uint64_t posix_file_size(const fs::path& p);
static double probe_ts_stream_duration(const fs::path& ts_path);

static uint64_t posix_file_size(const fs::path& p) {
    struct stat st;
    if (::stat(p.c_str(), &st) != 0) {
        throw std::runtime_error(std::string("stat(size) failed: ") + ::strerror(errno) +
                                 " path='" + std::string(p.c_str()) + "'");
    }
    return (uint64_t)st.st_size;
}

static std::string fmt_wallclock_ms(uint64_t ms)
{
    std::time_t sec = (std::time_t)(ms / 1000ULL);
    int msec = (int)(ms % 1000ULL);

    std::tm tmv{};
    localtime_r(&sec, &tmv);

    char buf[64];
    std::snprintf(buf, sizeof(buf),
                  "%02d-%02d-%04d %02d:%02d:%02d.%03d",
                  tmv.tm_mday, tmv.tm_mon + 1, tmv.tm_year + 1900,
                  tmv.tm_hour, tmv.tm_min, tmv.tm_sec, msec);
    return std::string(buf);
}

static std::string shell_escape(const std::string& s) {
    // simple safe shell quoting for paths
    std::string out = "'";
    for (char c : s) {
        if (c == '\'') out += "'\\''";
        else out += c;
    }
    out += "'";
    return out;
}

// ========== VAAPI Hardware Acceleration ==========
static bool g_vaapi_checked = false;
static bool g_vaapi_available = false;
static std::string g_vaapi_device;

static bool check_vaapi_available() {
    if (g_vaapi_checked) return g_vaapi_available;
    g_vaapi_checked = true;

    // Check configured VAAPI device first, then fallback
    const char* devices[] = {g_cfg->vaapi_device, "/dev/dri/renderD128", "/dev/dri/renderD129", nullptr};
    for (int i = 0; devices[i]; ++i) {
        struct stat st{};
        if (::stat(devices[i], &st) == 0) {
            g_vaapi_device = devices[i];
            // Test VAAPI with an ffmpeg command (min 128x128 for h264_vaapi)
            std::string test_cmd = "ffmpeg -hide_banner -loglevel error -vaapi_device " +
                                   std::string(devices[i]) +
                                   " -f lavfi -i 'color=c=black:s=256x256:d=0.1' "
                                   "-vf 'format=nv12,hwupload' -c:v h264_vaapi -f null - 2>/dev/null";
            int rc = system(test_cmd.c_str());
            if (rc == 0) {
                g_vaapi_available = true;
                std::cerr << "[VAAPI] Hardware acceleration available: " << devices[i] << "\n";
                return true;
            }
        }
    }
    std::cerr << "[VAAPI] Hardware acceleration not available, using software encoding\n";
    return false;
}

// Returns ffmpeg encoding options: either VAAPI or libx264
// vf_chain - filters to apply BEFORE encoding (e.g. drawtext)
static std::string get_encoder_options(const std::string& vf_chain = "", bool include_vaapi_init = true) {
    std::ostringstream opts;

    if (check_vaapi_available()) {
        if (include_vaapi_init) {
            opts << "-vaapi_device " << g_vaapi_device << " ";
        }

        if (vf_chain.empty()) {
            // No filters - just hwupload
            opts << "-vf 'format=nv12,hwupload' ";
        } else {
            // With filters: filters -> format -> hwupload
            opts << "-vf '" << vf_chain << ",format=nv12,hwupload' ";
        }
        opts << "-c:v h264_vaapi -qp 20 ";  // qp=16 for better quality (closer to original)
    } else {
        // Fallback to libx264
        if (!vf_chain.empty()) {
            opts << "-vf '" << vf_chain << "' ";
        }
        opts << "-c:v libx264 -preset veryfast -crf 18 -pix_fmt yuvj420p ";  // best quality
    }

    return opts.str();
}

// Simple version for black frames (no input video)
static std::string get_encoder_for_black_frames() {
    if (check_vaapi_available()) {
        return "-vaapi_device " + g_vaapi_device + " "
               "-vf 'format=nv12,hwupload' "
               "-c:v h264_vaapi -qp 20 ";
    }
    return "-c:v libx264 -preset veryfast -crf 18 -pix_fmt yuvj420p ";
}
// ========== END VAAPI ==========

struct TcRow
{
    uint64_t ts_ms = 0;
    uint64_t file_off = 0;  // offset within exported camera_*.h26x (NOT storage offset)
    uint32_t size = 0;
};

static bool posix_exists(const fs::path& p)
{
    if (p.empty()) return false;
    struct stat st{};
    return (::stat(p.c_str(), &st) == 0);
}

static std::vector<TcRow> parse_timecodes_csv_with_file_offsets(const fs::path& csv_path)
{
    auto trim_local = [](char* s)
    {
        // trim in-place
        size_t n = strlen(s);
        size_t a = 0;
        while (a < n && (unsigned char)s[a] <= 0x20) a++;
        size_t b = n;
        while (b > a && (unsigned char)s[b - 1] <= 0x20) b--;
        if (a > 0 || b < n)
        {
            memmove(s, s + a, b - a);
            s[b - a] = 0;
        }
    };

    auto parse_u64_local = [](const char* s, uint64_t& out) -> bool
    {
        if (!s || !*s) return false;
        char* endp = nullptr;
        errno = 0;
        unsigned long long v = strtoull(s, &endp, 10);
        if (errno != 0) return false;
        if (endp == s) return false;
        while (*endp && (unsigned char)*endp <= 0x20) endp++;
        if (*endp != 0) return false;
        out = (uint64_t)v;
        return true;
    };

    struct FileCloser { void operator()(FILE* fp) const { if (fp) fclose(fp); } };
    std::unique_ptr<FILE, FileCloser> f(fopen(csv_path.c_str(), "rb"));
    if (!f)
        throw std::runtime_error("cannot open timecodes csv: " + std::string(csv_path.c_str()));

    std::vector<TcRow> out;
    out.reserve(1024);

    // bounded line buffer (important against garbage/huge lines)
    constexpr size_t MAX_LINE = 1 << 20; // 1MB
    std::vector<char> buf(MAX_LINE);

    while (fgets(buf.data(), (int)buf.size(), f.get()) != nullptr)
    {
        // normalize the line
        size_t len = strnlen(buf.data(), buf.size());
        while (len > 0 && (buf[len - 1] == '\n' || buf[len - 1] == '\r'))
        {
            buf[len - 1] = 0;
            len--;
        }

        if (len == 0) continue;

        // remove embedded '\0' (fgets may read them from binary garbage)
        // replace with spaces to avoid breaking the parser
        for (size_t i = 0; i < len; ++i)
        {
            if (buf[i] == 0) buf[i] = ' ';
        }

        // skip comments/header
        if (buf[0] == '#') continue;
        if (strstr(buf.data(), "ts_ms") != nullptr) continue;

        // split by commas in-place
        // CSV format: ts_ms,start_ms,end_ms,offset,size,codec,flags
        // col0=ts_ms, col3=offset, col4=size
        char* p = buf.data();
        char* col0 = p;

        char* col1 = strchr(col0, ','); if (!col1) continue; *col1++ = 0;
        char* col2 = strchr(col1, ','); if (!col2) continue; *col2++ = 0;
        char* col3 = strchr(col2, ','); if (!col3) continue; *col3++ = 0;
        char* col4 = strchr(col3, ','); if (!col4) continue; *col4++ = 0;
        // col4 now points to "size,codec,flags..." -- truncate at the next comma
        char* col5 = strchr(col4, ',');
        if (col5) *col5 = 0;

        trim_local(col0);
        trim_local(col3);
        trim_local(col4);

        uint64_t ts_ms = 0;
        uint64_t off_u64 = 0;
        uint64_t sz_u64 = 0;
        if (!parse_u64_local(col0, ts_ms)) continue;
        if (!parse_u64_local(col3, off_u64)) continue;
        if (!parse_u64_local(col4, sz_u64)) continue;
        if (ts_ms == 0 || sz_u64 == 0) continue;

        TcRow r;
        r.ts_ms = ts_ms;
        r.file_off = off_u64;  // USE offset from CSV (includes paramsets prefix)
        r.size = (uint32_t)sz_u64;

        out.push_back(r);
    }

    return out;
}


static size_t lower_bound_ts(const std::vector<TcRow>& v, uint64_t ts_ms)
{
    size_t lo = 0, hi = v.size();
    while (lo < hi)
    {
        size_t mid = lo + (hi - lo) / 2;
        if (v[mid].ts_ms < ts_ms) lo = mid + 1;
        else hi = mid;
    }
    return lo;
}

static void extract_raw_slice(const fs::path& src, uint64_t off, uint64_t len, const fs::path& dst)
{
    FILE* in = fopen(src.c_str(), "rb");
    if (!in) throw std::runtime_error("cannot open raw src: " + std::string(src.c_str()));

    FILE* out = fopen(dst.c_str(), "wb");
    if (!out)
    {
        fclose(in);
        throw std::runtime_error("cannot open raw dst: " + std::string(dst.c_str()));
    }

    if (fseeko(in, (off_t)off, SEEK_SET) != 0)
    {
        fclose(out);
        fclose(in);
        throw std::runtime_error("fseek failed for raw src");
    }

    const size_t BUF = 1 << 20; // 1MB
    std::vector<uint8_t> buf(BUF);

    uint64_t left = len;
    while (left > 0)
    {
        size_t want = (left > BUF) ? BUF : (size_t)left;
        size_t got = fread(buf.data(), 1, want, in);
        if (got == 0)
            break;

        size_t wr = fwrite(buf.data(), 1, got, out);
        if (wr != got)
        {
            fclose(out);
            fclose(in);
            throw std::runtime_error("write failed for raw dst");
        }
        left -= (uint64_t)got;
    }

    fclose(out);
    fclose(in);

    if (!posix_exists(dst) || posix_file_size(dst) == 0)
        throw std::runtime_error("extracted raw slice is empty: " + std::string(dst.c_str()));
}

static void write_text_file_atomic(const fs::path& p, const std::string& s)
{
    // simple and robust write without iostream (ASAN/UBSAN-friendly)
    FILE* f = fopen(p.c_str(), "wb");
    if (!f) throw std::runtime_error("cannot open for write: " + std::string(p.c_str()));
    size_t n = fwrite(s.data(), 1, s.size(), f);
    fclose(f);
    if (n != s.size()) throw std::runtime_error("short write: " + std::string(p.c_str()));
}

static int run_cmd(const std::string& cmd) {
    {   // gate verbose command echo behind TL_EXPORT_DEBUG
        static int dbg = -1;
        if (dbg < 0) { const char* v = std::getenv("TL_EXPORT_DEBUG"); dbg = (v && std::string(v) == "1") ? 1 : 0; }
        if (dbg) std::cerr << "[CMD] " << cmd << "\n";
    }
    int rc = std::system(cmd.c_str());
    return rc;
}

static fs::path choose_video_file(const fs::path& export_dir, int camera_id, std::string& codec_out)
{
    fs::path h264 = export_dir / ("camera_" + std::to_string(camera_id) + ".h264");
    fs::path h265 = export_dir / ("camera_" + std::to_string(camera_id) + ".h265");

    // IMPORTANT: do not use std::filesystem::exists/status (ASAN caught "Bad address" inside status()).
    bool has264 = posix_exists(h264);
    bool has265 = posix_exists(h265);

    std::cerr << "[TS] stage=choose_video_file export_dir='" << export_dir.c_str()
              << "' h264='" << h264.c_str()
              << "' h265='" << h265.c_str() << "'\n";

    if (has265)
    {
        codec_out = "hevc";
        return h265;
    }
    if (has264)
    {
        codec_out = "h264";
        return h264;
    }

    throw std::runtime_error("No camera_" + std::to_string(camera_id) +
                             ".h264/.h265 in " + std::string(export_dir.c_str()));
}

// output_base can be either the base folder (e.g. .../output) or already export_dir
// (e.g. .../output/export_<start>_<end>). Normalize to export_dir here.
static fs::path normalize_export_dir(const fs::path& output_base, uint64_t start_ms, uint64_t end_ms)
{
    const std::string expected = "export_" + std::to_string(start_ms) + "_" + std::to_string(end_ms);

    // Note: filename() is safe as long as output_base is valid.
    // If output_base already equals export_dir, return it as-is.
    if (!output_base.empty() && output_base.filename() == expected)
        return output_base;

    return output_base / expected;
}


static void ensure_dir(const fs::path& p)
{
    
    if (p.empty())
        throw std::runtime_error("--out is empty");

    std::string s = p.string();
    if (s.empty())
        throw std::runtime_error("--out is empty (string)");
    ssize_t _w = ::write(2, "[ENSURE_DIR] v2 stat_dir enabled\n", 31);
    (void)_w;
    auto stat_dir = [&](const char* tag) -> bool {
        struct stat st{};
        if (::stat(s.c_str(), &st) == 0) {
            if (!S_ISDIR(st.st_mode)) {
                throw std::runtime_error(std::string("ensure_dir: exists but not dir: ") + s);
            }
            return true;
        }

        // IMPORTANT: if not ENOENT, this is a real error that must be reported
        int e = errno;
        if (e != ENOENT) {
            throw std::runtime_error(
                std::string("ensure_dir: stat failed (") + tag + "): " + s +
                " errno=" + std::to_string(e) +
                " (" + std::string(::strerror(e)) + ")"
            );
        }
        return false;
    };

    // If already exists -- ok. If stat() failed with non-ENOENT -- errno is reported above.
    if (stat_dir("pre"))
        return;

    // mkdir -p (POSIX)
    std::string cur;
    cur.reserve(s.size());

    size_t i = 0;

    if (!s.empty() && s[0] == '/') {
        cur = "/";
        i = 1;
    }

    auto do_mkdir = [&](const std::string& dir)
    {
        if (dir.empty())
            return;

        struct stat st{};
        if (::stat(dir.c_str(), &st) == 0) {
            if (S_ISDIR(st.st_mode)) return;
            throw std::runtime_error("ensure_dir: exists but not dir: " + dir);
        }

        if (::mkdir(dir.c_str(), 0755) != 0) {
            if (errno == EEXIST) return;
            int e = errno;
            throw std::runtime_error(
                std::string("ensure_dir: mkdir failed: ") + dir +
                " errno=" + std::to_string(e) +
                " (" + std::string(::strerror(e)) + ")"
            );
        }
    };

    while (i < s.size()) {
        while (i < s.size() && s[i] == '/') i++;
        if (i >= s.size()) break;

        size_t j = i;
        while (j < s.size() && s[j] != '/') j++;

        std::string part = s.substr(i, j - i);
        if (!part.empty()) {
            if (cur.empty() || cur == "/") cur += part;
            else cur += "/" + part;

            do_mkdir(cur);
        }

        i = j;
    }

    // Final check: if stat() still fails -- show errno/strerror
    if (!stat_dir("post")) {
        throw std::runtime_error("ensure_dir: failed to create: " + s + " (unexpected ENOENT)");
    }
}

static void require_file_nonempty(const fs::path& p, const char* tag) {
    if (!posix_exists(p)) {
        throw std::runtime_error(std::string(tag) + " output missing: " + std::string(p.c_str()));
    }
    uint64_t sz = posix_file_size(p);
    if (sz == 0) {
        throw std::runtime_error(std::string(tag) + " output is empty: " + std::string(p.c_str()));
    }
}

// ===== Telemetry structs =====
enum class TelemetryMode { NONE, GPS, SENSORS, CAN };

struct GpsRow {
    long long ts_ms;
    double lat, lon, alt, speed, course;
    int sats, fixq;
};
struct SensorsRow {
    long long ts_ms;
    double ax, ay, az, temp, hum;
    int count;
};
struct CanRow {
    long long ts_ms;
    double speed_mph, rpm, coolant_temp, fuel_pct, brake_pressure;
    int turn_signals;
    int doors_open;
};

// ---- types used by TS/MJPEG ----
struct StreamInfo
{
    int w = 1280;
    int h = 720;
    double fps = 25.0;
};

struct Gap
{
    double pos_ts = 0.0; // seconds (timeline position inside [ss..to])
    double dur = 0.0;    // seconds (gap duration)
};

// ---- function declarations ----
static StreamInfo probe_ts(const fs::path& ts_path);


static void cmd_raw(tp::TelemetryClient& client,
                    uint64_t start_ms, uint64_t end_ms,
                    const fs::path& output_base,
                    bool gps, bool sensors, bool can,
                    int camera_id = -1) {  // -1 = check TL_EXPORT_CAM or all cameras

    ensure_dir(output_base);

    // deterministic directory (no races/duplicate folders)
    fs::path export_dir = output_base / ("export_" + std::to_string(start_ms) + "_" + std::to_string(end_ms));
    ensure_dir(export_dir);

    // Backward compat: if camera_id not specified, check TL_EXPORT_CAM env
    // TL_EXPORT_CAM=1..20 means camera 0..19 (1-based for historical reasons)
    if (camera_id < 0) {
        if (const char* s = std::getenv("TL_EXPORT_CAM"); s && *s) {
            int cam1 = std::atoi(s);
            if (cam1 >= 1 && cam1 <= 20) {
                camera_id = cam1 - 1;  // convert to 0-based
            }
        }
    }

    tp::ResponseHeader hdr{};

    if (camera_id < 0) {
        // All cameras (combined) -- can be slow with linear fallback
        std::cerr << "[RAW] exporting ALL cameras (combined)...\n";
        hdr = client.export_combined(start_ms, end_ms, gps, sensors, can, export_dir.string(), "json");
    } else {
        if (camera_id > 19) {
            throw std::runtime_error("raw: --cam must be 0..19");
        }

        // Single camera: much faster in the daemon
        std::cerr << "[RAW] exporting camera " << camera_id << " only...\n";
        hdr = client.export_video(start_ms, end_ms, camera_id, export_dir.string());

        // Export telemetry separately for single camera mode (CSV format for MJPEG)
        if (gps || sensors || can) {
            std::cerr << "[RAW] exporting telemetry (gps=" << gps << " sensors=" << sensors << " can=" << can << ")...\n";
            // IMPORTANT: use format="csv" for MJPEG overlay compatibility
            auto telem_hdr = client.export_telemetry(start_ms, end_ms, gps, sensors, can, export_dir.string(), "csv");
            if (telem_hdr.result_code != 0) {
                std::cerr << "[RAW] WARNING: telemetry export failed: result_code=" << telem_hdr.result_code << "\n";
            } else {
                std::cerr << "[RAW] telemetry exported to CSV successfully\n";
            }
        }
    }

    if (hdr.result_code != 0) {
        throw std::runtime_error("daemon raw export failed: result_code=" + std::to_string(hdr.result_code));
    }

    std::cerr << "[OK] RAW export_dir: " << export_dir << "\n";
}

static double probe_ts_duration(const fs::path& ts_path);

// Helper placed above cmd_ts():
static std::string make_drawtext_realtime_text(int camera_id, uint64_t base_real_ms)
{
    // IMPORTANT:
    // This ffmpeg build does NOT support some drawtext expansions:
    //  - %{pts:hms} -> "is not known"
    //  - %{localtime:...:(base+t)} -> also "is not known" in past logs
    //
    // To guarantee a VISIBLE overlay and prove that -vf drawtext is applied,
    // write the fully prepared string into a textfile (no %{...}).
    //
    // Format: camX DD-MM-YYYY HH:MM:SS.mmm (chunk start time).
    std::string s = "cam" + std::to_string(camera_id) + " " + fmt_wallclock_ms(base_real_ms);
    return s;
}


static std::string make_drawtext_vf_from_textfile(const fs::path& textfile_path, bool no_video)
{
    // IMPORTANT:
    //  - use textfile=..., not text=...
    //  - reload=0 (file does not change)
    //  - path is single-quoted INSIDE the filter string,
    //    and the whole filter string is then shell_escape()'d for the command line.
    std::string vf =
        "drawtext="
        "fontcolor=white:fontsize=28:box=1:boxcolor=0x00000099:x=20:y=20:"
        "textfile='" + std::string(textfile_path.c_str()) + "':reload=0";

    if (no_video)
    {
        vf += ",drawtext=fontcolor=white:fontsize=48:box=1:boxcolor=0x00000099:"
              "x=(w-tw)/2:y=(h-th)/2:text='NO VIDEO SIGNAL'";
    }

    return vf;
}

// ============================================================================
// FIXED drawtext builder: only text=..., quoted, with correct escaping
// ============================================================================
static std::string make_drawtext_realtime_vf(int camera_id, uint64_t base_real_ms, bool no_video)
{
    // Display: "camX SSSS.mmm" where SSSS.mmm is elapsed time from clip start
    // Using %{pts} which gives presentation timestamp in seconds
    // Format: integer seconds (4 digits) + dot + milliseconds (3 digits)
    //
    // Note: %{localtime} doesn't support custom epoch, so we use pts-based display
    // which shows elapsed time from the start of the exported clip

    (void)base_real_ms;  // Not used anymore - we show elapsed time

    // FFmpeg eif only supports d/u/x/X formats, no width/precision specifiers
    // Manual digit-by-digit padding for SSSS.mmm format

    // 4-digit seconds: thousands, hundreds, tens, ones
    std::string sec_4dig =
        "%{eif\\:floor(floor(t)/1000)\\:d}"           // thousands
        "%{eif\\:mod(floor(floor(t)/100)\\,10)\\:d}"  // hundreds
        "%{eif\\:mod(floor(floor(t)/10)\\,10)\\:d}"   // tens
        "%{eif\\:mod(floor(t)\\,10)\\:d}";            // ones

    // 3-digit milliseconds: hundreds, tens, ones
    std::string ms_expr = "mod(t*1000\\,1000)";
    std::string ms_3dig =
        "%{eif\\:floor(" + ms_expr + "/100)\\:d}"           // hundreds
        "%{eif\\:mod(floor(" + ms_expr + "/10)\\,10)\\:d}"  // tens
        "%{eif\\:mod(" + ms_expr + "\\,10)\\:d}";           // ones

    std::string text =
        "cam" + std::to_string(camera_id) + " " + sec_4dig + "." + ms_3dig;

    // Fontfile for drawtext - use system mono font
    const char* fontfile = "/usr/share/fonts/truetype/dejavu/DejaVuSansMono.ttf";

    std::string vf =
        "drawtext="
        "fontfile=" + std::string(fontfile) + ":"
        "fontcolor=white:fontsize=28:box=1:boxcolor=0x00000099:x=20:y=20:"
        "text='" + text + "'";

    if (no_video)
    {
        vf += ",drawtext=fontfile=" + std::string(fontfile) + ":"
              "fontcolor=white:fontsize=48:box=1:boxcolor=0x00000099:"
              "x=(w-tw)/2:y=(h-th)/2:text='NO VIDEO SIGNAL'";
    }

    return vf;
}

// ============================================================================
// EXPORT DEBUG LOGGING CONTROL
// ============================================================================
static bool export_debug_enabled()
{
    static int cached = -1;
    if (cached == -1) {
        const char* v = std::getenv("TL_EXPORT_DEBUG");
        cached = (v && std::string(v) == "1") ? 1 : 0;
    }
    return cached == 1;
}

// ============================================================================
// LOGGING WRAPPER FOR FFMPEG COMMANDS
// ============================================================================
static int run_cmd_logged(const std::string& cmd, const char* tag, size_t chunk_idx = 0)
{
    bool should_log = export_debug_enabled();

    if (should_log) {
        std::cerr << "[FFMPEG_CMD][" << tag << "][chunk=" << chunk_idx << "] "
                  << cmd << "\n";
    }

    int rc = run_cmd(cmd);

    if (should_log || rc != 0) {
        std::cerr << "[FFMPEG_RESULT][" << tag << "][chunk=" << chunk_idx << "] "
                  << "rc=" << rc << "\n";
    }

    return rc;
}

// ============================================================================
// FULL cmd_ts() (chunked timeline, stable overlay, CFR, tail-padding inside chunk)
// ============================================================================
static void cmd_ts(uint64_t start_ms, uint64_t end_ms, int camera_id, const fs::path& output_base,
                   bool no_overlay = false, bool use_ass_subtitles = true)
{
    std::cerr << "[TS] start start_ms=" << start_ms
              << " end_ms=" << end_ms
              << " cam=" << camera_id
              << " output_base='" << output_base.c_str() << "'"
              << " no_overlay=" << no_overlay
              << " use_ass=" << use_ass_subtitles << "\n";

    fs::path export_dir = normalize_export_dir(output_base, start_ms, end_ms);
    std::cerr << "[TS] export_dir='" << export_dir.c_str() << "'\n";

    if (!posix_exists(export_dir))
        throw std::runtime_error("ts: export_dir not found: '" + std::string(export_dir.c_str()) + "' (run raw first)");

    // ---- ffmpeg loglevel control ----
    std::string ff_loglevel = "warning";
    if (const char* e = std::getenv("TL_FFMPEG_LOGLEVEL"); e && *e)
        ff_loglevel = e;

    auto fflog = [&]() -> std::string {
        // allow only expected values, everything else -> warning
        if (ff_loglevel == "quiet")   return "quiet";
        if (ff_loglevel == "panic")   return "panic";
        if (ff_loglevel == "fatal")   return "fatal";
        if (ff_loglevel == "error")   return "error";
        if (ff_loglevel == "warning") return "warning";
        if (ff_loglevel == "info")    return "info";
        if (ff_loglevel == "verbose") return "verbose";
        if (ff_loglevel == "debug")   return "debug";
        return "warning";
    };

    // ========== FAST PATH: no_overlay = true ==========
    // Simply copy H.265 into TS container without re-encoding
    if (no_overlay) {
        std::string codec;
        fs::path video = choose_video_file(export_dir, camera_id, codec);

        fs::path out_ts = export_dir / ("cam" + std::to_string(camera_id) + "_" +
                                        std::to_string(start_ms) + "_" + std::to_string(end_ms) + ".ts");

        // Attempt 1: -c copy with error handling
        std::ostringstream cmd;
        cmd << "ffmpeg -y -hide_banner -nostdin "
            << "-loglevel " << fflog() << " "
            << "-err_detect ignore_err "
            << "-fflags +genpts+igndts+discardcorrupt ";

        if (codec == "hevc") cmd << "-f hevc ";
        else                 cmd << "-f h264 ";

        cmd << "-i " << shell_escape(std::string(video.c_str())) << " "
            << "-c copy -mpegts_copyts 1 -avoid_negative_ts make_zero "
            << "-max_muxing_queue_size 9999 -f mpegts "
            << shell_escape(std::string(out_ts.c_str()));

        std::cerr << "[TS] FAST PATH (no_overlay): " << cmd.str() << "\n";

        int rc = run_cmd(cmd.str());
        uint64_t sz = (posix_exists(out_ts) ? posix_file_size(out_ts) : 0);

        if (rc == 0 && sz > 0) {
            std::cerr << "[OK] TS (no_overlay, copy): " << out_ts.c_str() << " size=" << sz << "\n";
            return;
        }

        // Attempt 2: ultrafast re-encoding if copy failed
        std::cerr << "[TS] FAST PATH copy failed, trying ultrafast transcode...\n";
        bool use_vaapi_fast = check_vaapi_available();
        std::ostringstream cmd2;
        cmd2 << "ffmpeg -y -hide_banner -nostdin "
             << "-loglevel " << fflog() << " ";
        if (use_vaapi_fast) {
            cmd2 << "-vaapi_device " << g_vaapi_device << " ";
        }
        cmd2 << "-err_detect ignore_err "
             << "-fflags +genpts ";

        if (codec == "hevc") cmd2 << "-f hevc ";
        else                 cmd2 << "-f h264 ";

        cmd2 << "-i " << shell_escape(std::string(video.c_str())) << " ";
        if (use_vaapi_fast) {
            cmd2 << "-vf 'format=nv12,hwupload' -c:v h264_vaapi -qp 20 ";
        } else {
            cmd2 << "-c:v libx264 -preset fast -crf 15 -pix_fmt yuv420p ";
        }
        cmd2 << "-an -f mpegts "
             << shell_escape(std::string(out_ts.c_str()));

        rc = run_cmd(cmd2.str());
        sz = (posix_exists(out_ts) ? posix_file_size(out_ts) : 0);

        if (rc != 0 || sz == 0)
            throw std::runtime_error("ffmpeg TS fast path failed (both copy and ultrafast)");

        std::cerr << "[OK] TS (no_overlay, ultrafast): " << out_ts.c_str() << " size=" << sz << "\n";
        return;
    }
    // ========== END FAST PATH ==========

    auto read_first_line_preview = [&](const fs::path& p, size_t maxn) -> std::string
    {
        FILE* f = fopen(p.c_str(), "rb");
        if (!f) return "<cannot_open>";
        std::string s;
        s.reserve(maxn);

        int c = 0;
        while ((c = fgetc(f)) != EOF)
        {
            if (c == '\n' || c == '\r') break;
            if (s.size() < maxn) s.push_back((char)c);
            else break;
        }
        fclose(f);
        if (s.empty()) return "<empty>";
        return s;
    };

    auto posix_read_bytes = [&](const fs::path& p, uint8_t* buf, size_t n) -> size_t
    {
        FILE* f = fopen(p.c_str(), "rb");
        if (!f) return 0;
        size_t r = fread(buf, 1, n, f);
        fclose(f);
        return r;
    };

    auto has_nal_start_code = [&](const fs::path& p) -> bool
    {
        uint8_t b[64];
        size_t r = posix_read_bytes(p, b, sizeof(b));
        if (r < 4) return false;
        for (size_t i = 0; i + 3 < r; ++i)
        {
            // 00 00 01  (3 bytes) or 00 00 00 01 (4 bytes)
            if (b[i] == 0x00 && b[i+1] == 0x00 && b[i+2] == 0x01) return true;
            if (i + 4 <= r && b[i] == 0x00 && b[i+1] == 0x00 && b[i+2] == 0x00 && b[i+3] == 0x01) return true;
        }
        return false;
    };

    std::string codec;
    fs::path video = choose_video_file(export_dir, camera_id, codec);

    fs::path out_ts = export_dir / ("cam" + std::to_string(camera_id) + "_" +
                                    std::to_string(start_ms) + "_" + std::to_string(end_ms) + ".ts");

    const double dur_sec = (double)(end_ms - start_ms) / 1000.0;

    // ---- chunk settings ----
    const char* env_chunk = std::getenv("TL_TS_CHUNK_MS");
    uint64_t chunk_ms = env_chunk ? (uint64_t)std::strtoull(env_chunk, nullptr, 10) : 1000ULL;
    if (chunk_ms < 200)  chunk_ms = 200;
    if (chunk_ms > 5000) chunk_ms = 5000;

    const double out_fps = 25.0;

    const bool debug_slice = (std::getenv("TL_TS_DEBUG_SLICE") && std::string(std::getenv("TL_TS_DEBUG_SLICE")) == "1");
    const bool overlay_log_every = (std::getenv("TL_TS_OVERLAY_EVERY") && std::string(std::getenv("TL_TS_OVERLAY_EVERY")) == "1");

    // ---- drawtext helper (single source of truth) ----
    // 1) make_drawtext_realtime_text(camera_id, base_real_ms) -> content for textfile
    // 2) make_drawtext_vf_from_textfile(path, no_video) -> vf for -vf
    auto make_overlay = [&](uint64_t base_real_ms, bool no_video, size_t idx, const char* tag,
                            fs::path& out_textfile_abs, std::string& out_text_preview, std::string& out_vf) -> void
    {
        fs::path tf = export_dir / ("_tmp_drawtext_cam" + std::to_string(camera_id) + "_" +
                                    std::to_string(idx) + "_" + std::string(tag) + ".txt");

        // make absolute path and use it EVERYWHERE (both in logs and vf)
        fs::path tf_abs = fs::absolute(tf);

        std::string text = make_drawtext_realtime_text(camera_id, base_real_ms);
        write_text_file_atomic(tf_abs, text + "\n");

        std::string preview = read_first_line_preview(tf_abs, 120);

        // vf strictly via textfile= only (inside quotes), shell_escape applied only to the whole vf
        std::string vf = make_drawtext_vf_from_textfile(tf_abs, no_video);

        out_textfile_abs = tf_abs;
        out_text_preview = preview;
        out_vf = vf;
    };

    // ---- TL_DRAWTEST_SELFTEST=1: overlay test without TL/video ----
    if (const char* st = std::getenv("TL_DRAWTEST_SELFTEST"); st && std::string(st) == "1")
    {
        fs::path tf_abs;
        std::string preview, vf;

        make_overlay(/*base_real_ms=*/start_ms, /*no_video=*/false, /*idx=*/0, "selftest", tf_abs, preview, vf);

        fs::path drawtest_ts = export_dir / "_tmp_drawtest.ts";

        std::ostringstream cmd;
        cmd << "ffmpeg -y -hide_banner -nostdin "
            << "-loglevel " << fflog() << " "
            << "-f lavfi -i " << shell_escape("color=c=black:s=1280x720:r=25:d=2") << " "
            << "-vf " << shell_escape(vf) << " "
            << "-fps_mode cfr -r " << std::fixed << std::setprecision(3) << out_fps << " "
            << "-c:v libx264 -preset veryfast -crf 18 -pix_fmt yuvj420p "
            << "-an -f mpegts "
            << shell_escape(std::string(drawtest_ts.c_str()));

        std::cerr << "[TS] overlay(selftest): textfile=" << tf_abs.c_str()
                  << " text_preview='" << preview << "'\n";
        std::cerr << "[TS] overlay(selftest): vf=" << vf << "\n";

        int rc = run_cmd(cmd.str());
        uint64_t sz = (posix_exists(drawtest_ts) ? posix_file_size(drawtest_ts) : 0);

        std::cerr << "[TS] selftest rc=" << rc
                  << " out='" << drawtest_ts.c_str() << "' size=" << sz << "\n";

        // selftest must not break the main pipeline -- continue
    }

    // ---- timecodes csv ----
    fs::path tc_csv = export_dir / ("camera_" + std::to_string(camera_id) + ".timecodes.csv");
    bool have_tc = posix_exists(tc_csv);

    // By default use chunked mode for proper gap filling and tail padding.
    // Set TL_TS_SIMPLE=1 to force simple full-file approach (no gap filling).
    const bool force_simple = (std::getenv("TL_TS_SIMPLE") && std::string(std::getenv("TL_TS_SIMPLE")) == "1");
    if (force_simple) {
        std::cerr << "[TS] using simple full-file approach (TL_TS_SIMPLE=1 - no gap filling)\n";
        have_tc = false;  // force simple path
    } else {
        std::cerr << "[TS] using chunked mode (set TL_TS_SIMPLE=1 for simple mode)\n";
    }

    // ---- stats ----
    uint64_t chunks_total = 0;
    uint64_t chunks_gap = 0;
    uint64_t chunks_data_ok = 0;
    uint64_t chunks_data_corrupt_fallback = 0;
    uint64_t chunks_tail_padded = 0;
    double   final_tail_padded_sec = 0.0;

    // ---- fallback when no timecodes ----
    if (!have_tc)
    {
        // Use dynamic overlay with updating timestamp
        std::string vf = make_drawtext_realtime_vf(camera_id, start_ms, false);

        std::cerr << "[TS] overlay(full-dynamic): vf=" << vf << "\n";

        bool use_vaapi_notc = check_vaapi_available();
        std::ostringstream cmd;
        cmd << "ffmpeg -y -hide_banner -nostdin "
            << "-loglevel " << fflog() << " ";
        if (use_vaapi_notc) {
            cmd << "-vaapi_device " << g_vaapi_device << " ";
        }
        cmd << "-err_detect ignore_err "
            << "-fflags +genpts "
            << "-flags2 +showall "
            << "-ec +guess_mvs "
            << "-analyzeduration 200M -probesize 200M ";

        if (codec == "hevc") cmd << "-f hevc ";
        else                 cmd << "-f h264 ";

        cmd << "-i "  << shell_escape(std::string(video.c_str())) << " ";
        if (use_vaapi_notc) {
            cmd << "-vf " << shell_escape(vf + ",format=nv12,hwupload") << " ";
        } else {
            cmd << "-vf " << shell_escape(vf) << " ";
        }
        cmd << "-fps_mode cfr -r " << std::fixed << std::setprecision(3) << out_fps << " "
            << "-t " << std::fixed << std::setprecision(3) << dur_sec << " ";
        if (use_vaapi_notc) {
            cmd << "-c:v h264_vaapi -qp 18 ";  // best quality
        } else {
            // Better quality: CRF 15 instead of 18, preset medium
            cmd << "-c:v libx264 -preset medium -crf 15 -pix_fmt yuvj420p ";
        }
        cmd << "-an -f mpegts "
            << shell_escape(std::string(out_ts.c_str()));

        int rc = run_cmd(cmd.str());
        uint64_t sz = (posix_exists(out_ts) ? posix_file_size(out_ts) : 0);
        std::cerr << "[TS] rc=" << rc << " out_size=" << sz << "\n";

        if (rc != 0 || !posix_exists(out_ts) || posix_file_size(out_ts) == 0)
            throw std::runtime_error("ffmpeg TS failed (no timecodes csv)");

        std::cerr << "[TS] stats: total=1 gap=0 data_ok=1 corrupt=0 tail_chunks=0 final_tail=0.000s\n";
        std::cerr << "[OK] TS: " << out_ts.c_str() << " (simple mode with dynamic timestamp)\n";
        return;
    }

    // ---- timecodes exist: chunked build ----
    std::vector<TcRow> tc = parse_timecodes_csv_with_file_offsets(tc_csv);

    if (export_debug_enabled()) {
        std::cerr << "[TS] DIAG: tc.size()=" << tc.size()
                  << " export_range=[" << start_ms << ".." << end_ms << "]\n";
        if (!tc.empty()) {
            std::cerr << "[TS] DIAG: tc[0].ts_ms=" << tc[0].ts_ms
                      << " tc[last].ts_ms=" << tc[tc.size()-1].ts_ms
                      << " tc_span=" << (tc[tc.size()-1].ts_ms - tc[0].ts_ms) << "ms\n";
            if (tc[0].ts_ms > end_ms || tc[tc.size()-1].ts_ms < start_ms) {
                std::cerr << "[TS] WARNING: timecodes DO NOT OVERLAP with export range!\n";
            }
        }
    }

    if (tc.empty())
    {
        // all GAP
        fs::path tf_abs;
        std::string preview, vf;
        make_overlay(/*base_real_ms=*/start_ms, /*no_video=*/true, /*idx=*/0, "gap_full", tf_abs, preview, vf);

        std::cerr << "[TS] overlay(all_gap): textfile=" << tf_abs.c_str()
                  << " text_preview='" << preview << "'\n";
        std::cerr << "[TS] overlay(all_gap): vf=" << vf << "\n";

        std::ostringstream cmd_gap;
        bool use_vaapi_gap = check_vaapi_available();
        cmd_gap << "ffmpeg -y -hide_banner -nostdin "
                << "-loglevel " << fflog() << " ";
        if (use_vaapi_gap) {
            cmd_gap << "-vaapi_device " << g_vaapi_device << " ";
        }
        cmd_gap << "-f lavfi -i " << shell_escape("color=c=black:s=1280x720:r=25:d=" + std::to_string(dur_sec)) << " ";
        if (use_vaapi_gap) {
            cmd_gap << "-vf " << shell_escape(vf + ",format=nv12,hwupload") << " ";
        } else {
            cmd_gap << "-vf " << shell_escape(vf) << " ";
        }
        cmd_gap << "-fps_mode cfr -r " << std::fixed << std::setprecision(3) << out_fps << " ";
        if (use_vaapi_gap) {
            cmd_gap << "-c:v h264_vaapi -qp 20 ";
        } else {
            cmd_gap << "-c:v libx264 -preset veryfast -crf 18 -pix_fmt yuvj420p ";
        }
        cmd_gap << "-an -f mpegts "
                << shell_escape(std::string(out_ts.c_str()));

        int rcg = run_cmd_logged(cmd_gap.str(), "GAP_ALL", 0);
        uint64_t sz = (posix_exists(out_ts) ? posix_file_size(out_ts) : 0);
        std::cerr << "[TS] rc=" << rcg << " out_size=" << sz << "\n";

        if (rcg != 0 || !posix_exists(out_ts) || posix_file_size(out_ts) == 0)
            throw std::runtime_error("ffmpeg gap TS failed (empty timecodes)");

        std::cerr << "[TS] stats: total=1 gap=1 data_ok=0 corrupt=0 tail_chunks=0 final_tail=0.000s\n";
        std::cerr << "[OK] TS: " << out_ts.c_str() << " (all GAP)\n";
        return;
    }

    const uint64_t video_size = posix_file_size(video);

    // ---- PARALLEL chunk processing ----
    const size_t num_chunks = (size_t)((end_ms - start_ms + chunk_ms - 1) / chunk_ms);
    std::vector<fs::path> chunk_ts_list(num_chunks);

    // Pre-compute chunk definitions
    struct ChunkDef {
        size_t idx;
        uint64_t t;
        uint64_t t2;
        double chunk_sec;
        size_t a;  // timecode start index
        size_t b;  // timecode end index
    };
    std::vector<ChunkDef> chunk_defs;
    chunk_defs.reserve(num_chunks);

    {
        size_t idx = 0;
        for (uint64_t t = start_ms; t < end_ms; t += chunk_ms, ++idx) {
            uint64_t t2 = t + chunk_ms;
            if (t2 > end_ms) t2 = end_ms;

            ChunkDef cd;
            cd.idx = idx;
            cd.t = t;
            cd.t2 = t2;
            cd.chunk_sec = (double)(t2 - t) / 1000.0;
            cd.a = lower_bound_ts(tc, t);
            cd.b = lower_bound_ts(tc, t2);
            chunk_defs.push_back(cd);
        }
    }

    chunks_total = chunk_defs.size();

    if (export_debug_enabled()) {
        size_t gaps_in_first10 = 0;
        for (size_t i = 0; i < std::min((size_t)10, chunk_defs.size()); ++i) {
            const auto& cd = chunk_defs[i];
            bool is_gap = (cd.a >= cd.b);
            if (is_gap) gaps_in_first10++;
            if (i < 3) {
                std::cerr << "[TS] DIAG chunk[" << i << "]: t=" << cd.t << " t2=" << cd.t2
                          << " a=" << cd.a << " b=" << cd.b
                          << (is_gap ? " -> GAP" : " -> DATA") << "\n";
            }
        }
        std::cerr << "[TS] DIAG: gaps in first 10 chunks: " << gaps_in_first10 << "/10\n";
    }

    // Atomic counters for stats
    std::atomic<uint64_t> a_chunks_gap{0};
    std::atomic<uint64_t> a_chunks_data_ok{0};
    std::atomic<uint64_t> a_chunks_data_corrupt{0};
    std::atomic<uint64_t> a_chunks_tail_padded{0};

    // Mutex for stderr logging
    std::mutex log_mutex;

    // Semaphore for limiting concurrent ffmpeg processes
    const unsigned max_workers = std::max(1u, std::thread::hardware_concurrency());
    std::atomic<unsigned> active_workers{0};
    std::mutex worker_mutex;
    std::condition_variable worker_cv;

    std::cerr << "[TS] parallel mode: " << num_chunks << " chunks, " << max_workers << " workers\n";

    // Process chunks in parallel
    std::vector<std::future<bool>> futures;
    futures.reserve(num_chunks);

    for (const auto& cd : chunk_defs) {
        // Wait for available worker slot
        {
            std::unique_lock<std::mutex> lock(worker_mutex);
            worker_cv.wait(lock, [&]{ return active_workers < max_workers; });
            ++active_workers;
        }

        futures.push_back(std::async(std::launch::async, [&, cd]() -> bool {
            // Cleanup: decrement worker count on exit
            struct WorkerGuard {
                std::atomic<unsigned>& active;
                std::mutex& mtx;
                std::condition_variable& cv;
                ~WorkerGuard() {
                    --active;
                    cv.notify_one();
                }
            } guard{active_workers, worker_mutex, worker_cv};

            const size_t idx = cd.idx;
            const uint64_t t = cd.t;
            const uint64_t t2 = cd.t2;
            const double chunk_sec = cd.chunk_sec;
            const size_t a = cd.a;
            const size_t b = cd.b;

            fs::path chunk_ts = export_dir / ("_tmp_chunk_cam" + std::to_string(camera_id) + "_" + std::to_string(idx) + ".ts");

            // Local overlay creation (thread-safe: each chunk uses unique files)
            auto local_make_overlay = [&](uint64_t base_real_ms, bool no_video, const char* tag,
                                          fs::path& out_tf, std::string& out_preview, std::string& out_vf) {
                fs::path tf = export_dir / ("_tmp_drawtext_cam" + std::to_string(camera_id) + "_" +
                                            std::to_string(idx) + "_" + std::string(tag) + ".txt");
                fs::path tf_abs = fs::absolute(tf);
                std::string text = make_drawtext_realtime_text(camera_id, base_real_ms);
                write_text_file_atomic(tf_abs, text + "\n");
                out_preview = text.substr(0, std::min(text.size(), (size_t)120));
                out_vf = make_drawtext_vf_from_textfile(tf_abs, no_video);
                out_tf = tf_abs;
            };

            fs::path tf_abs;
            std::string preview, vf;

            // ---- GAP chunk ----
            if (a >= b) {
                a_chunks_gap++;
                local_make_overlay(t, true, "gap", tf_abs, preview, vf);

                std::ostringstream cmd_gap;
                cmd_gap << "ffmpeg -y -hide_banner -nostdin "
                        << "-loglevel " << fflog() << " ";
                if (check_vaapi_available()) {
                    cmd_gap << "-vaapi_device " << g_vaapi_device << " ";
                }
                cmd_gap << "-f lavfi -i " << shell_escape("color=c=black:s=1280x720:r=25:d=" + std::to_string(chunk_sec)) << " ";
                if (check_vaapi_available()) {
                    cmd_gap << "-vf " << shell_escape(vf + ",format=nv12,hwupload") << " ";
                    cmd_gap << "-fps_mode cfr -r " << std::fixed << std::setprecision(3) << out_fps << " "
                            << "-c:v h264_vaapi -qp 20 ";
                } else {
                    cmd_gap << "-vf " << shell_escape(vf) << " "
                            << "-fps_mode cfr -r " << std::fixed << std::setprecision(3) << out_fps << " "
                            << "-c:v libx264 -preset veryfast -crf 18 -pix_fmt yuvj420p ";
                }
                cmd_gap << "-an -f mpegts "
                        << shell_escape(std::string(chunk_ts.c_str()));

                int rcg = run_cmd(cmd_gap.str());
                bool ok = (rcg == 0 && posix_exists(chunk_ts) && posix_file_size(chunk_ts) > 0);

                if (export_debug_enabled()) {
                    std::lock_guard<std::mutex> lk(log_mutex);
                    std::cerr << "[TS] chunk=" << idx << " type=GAP rc=" << rcg
                              << " size=" << (ok ? posix_file_size(chunk_ts) : 0) << "\n";
                }

                if (!ok) return false;
                chunk_ts_list[idx] = chunk_ts;
                return true;
            }

            // ---- DATA chunk ----
            uint64_t off0 = tc[a].file_off;
            uint64_t off1 = tc[b - 1].file_off + (uint64_t)tc[b - 1].size;
            if (off1 <= off0) off1 = off0 + (uint64_t)tc[a].size;
            if (off0 > video_size) off0 = video_size;
            if (off1 > video_size) off1 = video_size;
            if (off1 <= off0 && off0 < video_size) off1 = off0 + 1;

            // Bad slice -> treat as GAP
            if (off0 >= video_size || off1 <= off0) {
                a_chunks_gap++;
                local_make_overlay(t, true, "bad_slice", tf_abs, preview, vf);

                std::ostringstream cmd_bad;
                cmd_bad << "ffmpeg -y -hide_banner -nostdin "
                        << "-loglevel " << fflog() << " ";
                if (check_vaapi_available()) {
                    cmd_bad << "-vaapi_device " << g_vaapi_device << " ";
                }
                cmd_bad << "-f lavfi -i " << shell_escape("color=c=black:s=1280x720:r=25:d=" + std::to_string(chunk_sec)) << " ";
                if (check_vaapi_available()) {
                    cmd_bad << "-vf " << shell_escape(vf + ",format=nv12,hwupload") << " "
                            << "-fps_mode cfr -r " << std::fixed << std::setprecision(3) << out_fps << " "
                            << "-c:v h264_vaapi -qp 20 ";
                } else {
                    cmd_bad << "-vf " << shell_escape(vf) << " "
                            << "-fps_mode cfr -r " << std::fixed << std::setprecision(3) << out_fps << " "
                            << "-c:v libx264 -preset veryfast -crf 18 -pix_fmt yuvj420p ";
                }
                cmd_bad << "-an -f mpegts "
                        << shell_escape(std::string(chunk_ts.c_str()));

                int rcg = run_cmd(cmd_bad.str());
                bool ok = (rcg == 0 && posix_exists(chunk_ts) && posix_file_size(chunk_ts) > 0);

                if (export_debug_enabled()) {
                    std::lock_guard<std::mutex> lk(log_mutex);
                    std::cerr << "[TS] chunk=" << idx << " type=BAD_SLICE rc=" << rcg
                              << " size=" << (ok ? posix_file_size(chunk_ts) : 0) << "\n";
                }

                if (!ok) return false;
                chunk_ts_list[idx] = chunk_ts;
                return true;
            }

            // Extract raw slice
            fs::path chunk_raw = export_dir / ("_tmp_chunk_cam" + std::to_string(camera_id) + "_" + std::to_string(idx) +
                                               ((codec == "hevc") ? ".hevc" : ".h264"));
            extract_raw_slice(video, off0, off1 - off0, chunk_raw);

            local_make_overlay(t, false, "data", tf_abs, preview, vf);

            // Calculate input FPS from timecodes
            size_t frame_count = 0;
            uint64_t first_frame_ts = 0, last_frame_ts = 0;
            for (size_t i = a; i < b; ++i) {
                if (tc[i].size > 100) {
                    if (frame_count == 0) first_frame_ts = tc[i].ts_ms;
                    last_frame_ts = tc[i].ts_ms;
                    ++frame_count;
                }
            }
            double input_fps = out_fps;
            if (frame_count > 1) {
                double actual_dur = (double)(last_frame_ts - first_frame_ts) / 1000.0;
                if (actual_dur > 0.001) input_fps = (double)(frame_count - 1) / actual_dur;
            }
            if (input_fps < 1.0) input_fps = 1.0;
            if (input_fps > 120.0) input_fps = 120.0;

            std::ostringstream cmd_data;
            cmd_data << "ffmpeg -y -hide_banner -nostdin "
                     << "-loglevel " << fflog() << " ";

            // VAAPI hardware encoding if available
            bool use_vaapi = check_vaapi_available();
            if (use_vaapi) {
                cmd_data << "-vaapi_device " << g_vaapi_device << " ";
            }

            cmd_data << "-err_detect ignore_err "
                     << "-fflags +genpts "
                     << "-flags2 +showall "
                     << "-ec +guess_mvs "
                     << "-analyzeduration 50M -probesize 50M "
                     << "-r " << std::fixed << std::setprecision(3) << input_fps << " ";

            if (codec == "hevc") cmd_data << "-f hevc ";
            else                 cmd_data << "-f h264 ";

            cmd_data << "-i "  << shell_escape(std::string(chunk_raw.c_str())) << " ";

            // Filter chain: drawtext + hwupload for VAAPI
            if (use_vaapi) {
                cmd_data << "-vf " << shell_escape(vf + ",format=nv12,hwupload") << " ";
            } else {
                cmd_data << "-vf " << shell_escape(vf) << " ";
            }

            cmd_data << "-fps_mode cfr -r " << std::fixed << std::setprecision(3) << out_fps << " "
                     << "-t " << std::fixed << std::setprecision(3) << chunk_sec << " ";

            if (use_vaapi) {
                cmd_data << "-c:v h264_vaapi -qp 20 ";
            } else {
                cmd_data << "-c:v libx264 -preset veryfast -crf 18 -pix_fmt yuvj420p ";
            }

            cmd_data << "-an -f mpegts "
                     << shell_escape(std::string(chunk_ts.c_str()));

            int rc1 = run_cmd(cmd_data.str());
            bool data_ok = (rc1 == 0 && posix_exists(chunk_ts) && posix_file_size(chunk_ts) > 0);

            if (data_ok) {
                a_chunks_data_ok++;
                if (export_debug_enabled()) {
                    std::lock_guard<std::mutex> lk(log_mutex);
                    std::cerr << "[TS] chunk=" << idx << " type=DATA_OK rc=" << rc1
                              << " size=" << posix_file_size(chunk_ts) << "\n";
                }
            } else {
                // Fallback to black chunk
                a_chunks_data_corrupt++;

                fs::path tf_abs2;
                std::string preview2, vfb;
                local_make_overlay(t, true, "corrupt", tf_abs2, preview2, vfb);

                std::ostringstream cmd_corrupt;
                cmd_corrupt << "ffmpeg -y -hide_banner -nostdin "
                            << "-loglevel " << fflog() << " ";
                if (check_vaapi_available()) {
                    cmd_corrupt << "-vaapi_device " << g_vaapi_device << " ";
                }
                cmd_corrupt << "-f lavfi -i " << shell_escape("color=c=black:s=1280x720:r=25:d=" + std::to_string(chunk_sec)) << " ";
                if (check_vaapi_available()) {
                    cmd_corrupt << "-vf " << shell_escape(vfb + ",format=nv12,hwupload") << " ";
                } else {
                    cmd_corrupt << "-vf " << shell_escape(vfb) << " ";
                }
                cmd_corrupt << "-fps_mode cfr -r " << std::fixed << std::setprecision(3) << out_fps << " ";
                if (check_vaapi_available()) {
                    cmd_corrupt << "-c:v h264_vaapi -qp 20 ";
                } else {
                    cmd_corrupt << "-c:v libx264 -preset veryfast -crf 18 -pix_fmt yuvj420p ";
                }
                cmd_corrupt << "-an -f mpegts "
                            << shell_escape(std::string(chunk_ts.c_str()));

                int rc2 = run_cmd(cmd_corrupt.str());
                bool ok2 = (rc2 == 0 && posix_exists(chunk_ts) && posix_file_size(chunk_ts) > 0);

                if (export_debug_enabled()) {
                    std::lock_guard<std::mutex> lk(log_mutex);
                    std::cerr << "[TS] chunk=" << idx << " type=CORRUPT_FALLBACK rc=" << rc2
                              << " size=" << (ok2 ? posix_file_size(chunk_ts) : 0) << "\n";
                }

                if (!ok2) return false;
            }

            // Tail padding if needed
            double have = probe_ts_duration(chunk_ts);
            const double eps = 0.08;
            if (t2 < end_ms && std::isfinite(have) && have > 0.01 && have < chunk_sec - eps) {
                a_chunks_tail_padded++;
                double tail = chunk_sec - have;
                uint64_t tail_base_ms = t + (uint64_t)std::llround(have * 1000.0);

                fs::path tail_ts = export_dir / ("_tmp_tail_cam" + std::to_string(camera_id) + "_" + std::to_string(idx) + ".ts");
                fs::path tf_abs3;
                std::string preview3, vft;
                local_make_overlay(tail_base_ms, true, "tail", tf_abs3, preview3, vft);

                bool use_vaapi_tail = check_vaapi_available();
                std::ostringstream tcmd;
                tcmd << "ffmpeg -y -hide_banner -nostdin "
                     << "-loglevel " << fflog() << " ";
                if (use_vaapi_tail) {
                    tcmd << "-vaapi_device " << g_vaapi_device << " ";
                }
                tcmd << "-f lavfi -i " << shell_escape("color=c=black:s=1280x720:r=25:d=" + std::to_string(tail)) << " ";
                if (use_vaapi_tail) {
                    tcmd << "-vf " << shell_escape(vft + ",format=nv12,hwupload") << " ";
                } else {
                    tcmd << "-vf " << shell_escape(vft) << " ";
                }
                tcmd << "-fps_mode cfr -r " << std::fixed << std::setprecision(3) << out_fps << " ";
                if (use_vaapi_tail) {
                    tcmd << "-c:v h264_vaapi -qp 20 ";
                } else {
                    tcmd << "-c:v libx264 -preset veryfast -crf 18 -pix_fmt yuvj420p ";
                }
                tcmd << "-an -f mpegts "
                     << shell_escape(std::string(tail_ts.c_str()));

                int trc = run_cmd(tcmd.str());
                if (trc == 0 && posix_exists(tail_ts) && posix_file_size(tail_ts) > 0) {
                    fs::path list = export_dir / ("_tmp_cat_list_cam" + std::to_string(camera_id) + "_" + std::to_string(idx) + ".txt");
                    std::ostringstream ltxt;
                    ltxt << "file '" << std::string(chunk_ts.c_str()) << "'\n";
                    ltxt << "file '" << std::string(tail_ts.c_str()) << "'\n";
                    write_text_file_atomic(list, ltxt.str());

                    fs::path cat_ts = export_dir / ("_tmp_cat_cam" + std::to_string(camera_id) + "_" + std::to_string(idx) + ".ts");
                    std::ostringstream kcmd;
                    kcmd << "ffmpeg -y -hide_banner -nostdin "
                         << "-loglevel " << fflog() << " "
                         << "-f concat -safe 0 -i " << shell_escape(std::string(list.c_str())) << " "
                         << "-c copy -f mpegts "
                         << shell_escape(std::string(cat_ts.c_str()));

                    int krc = run_cmd(kcmd.str());
                    if (krc == 0 && posix_exists(cat_ts) && posix_file_size(cat_ts) > 0) {
                        fs::remove(chunk_ts);
                        fs::rename(cat_ts, chunk_ts);
                    }
                }
            }

            chunk_ts_list[idx] = chunk_ts;
            return true;
        }));
    }

    // Wait for all chunks to complete
    bool all_ok = true;
    for (size_t i = 0; i < futures.size(); ++i) {
        if (!futures[i].get()) {
            std::cerr << "[TS] chunk " << i << " FAILED\n";
            all_ok = false;
        }
    }

    if (!all_ok) {
        throw std::runtime_error("one or more chunks failed during parallel TS build");
    }

    // Update stats from atomics
    chunks_gap = a_chunks_gap.load();
    chunks_data_ok = a_chunks_data_ok.load();
    chunks_data_corrupt_fallback = a_chunks_data_corrupt.load();
    chunks_tail_padded = a_chunks_tail_padded.load();

    // Verify all chunks exist
    for (size_t i = 0; i < num_chunks; ++i) {
        if (chunk_ts_list[i].empty() || !posix_exists(chunk_ts_list[i])) {
            throw std::runtime_error("chunk " + std::to_string(i) + " missing after parallel build");
        }
    }

    std::cerr << "[TS] parallel complete: total=" << chunks_total
              << " gap=" << chunks_gap
              << " data_ok=" << chunks_data_ok
              << " corrupt=" << chunks_data_corrupt_fallback
              << " tail_padded=" << chunks_tail_padded << "\n";

    // ---- concat all chunks ----
    {
        fs::path list = export_dir / ("_tmp_concat_cam" + std::to_string(camera_id) + ".txt");
        std::ostringstream ltxt;
        for (const auto& p : chunk_ts_list)
            ltxt << "file '" << std::string(p.c_str()) << "'\n";
        write_text_file_atomic(list, ltxt.str());

        fs::path cat_ts = export_dir / ("_tmp_final_cam" + std::to_string(camera_id) + ".ts");
        std::ostringstream ccmd;
        ccmd << "ffmpeg -y -hide_banner -nostdin "
             << "-loglevel " << fflog() << " "
             << "-f concat -safe 0 -i " << shell_escape(std::string(list.c_str())) << " "
             << "-c copy -f mpegts "
             << shell_escape(std::string(cat_ts.c_str()));

        int crc = run_cmd_logged(ccmd.str(), "FINAL_CONCAT", 0);
        if (crc != 0 || !posix_exists(cat_ts) || posix_file_size(cat_ts) == 0)
            throw std::runtime_error("final concat failed for TS");

        if (posix_exists(out_ts)) fs::remove(out_ts);
        fs::rename(cat_ts, out_ts);

        // remux copy to stabilize container timing
        fs::path fixed_ts = export_dir / ("_tmp_fixed_cam" + std::to_string(camera_id) + ".ts");
        std::ostringstream fcmd;
        fcmd << "ffmpeg -y -hide_banner -nostdin "
             << "-loglevel " << fflog() << " "
             << "-fflags +genpts -i " << shell_escape(std::string(out_ts.c_str())) << " "
             << "-c copy -muxpreload 0 -muxdelay 0 -f mpegts "
             << shell_escape(std::string(fixed_ts.c_str()));

        int frc = run_cmd_logged(fcmd.str(), "REMUX", 0);
        if (frc == 0 && posix_exists(fixed_ts) && posix_file_size(fixed_ts) > 0)
        {
            fs::remove(out_ts);
            fs::rename(fixed_ts, out_ts);
        }

        // final tail pad - only if genuinely needed
        double have_total = probe_ts_stream_duration(out_ts);  // Use stream duration
        const double eps = 0.5;  // Increased tolerance (was 0.08)

        if (export_debug_enabled())
            std::cerr << "[TAIL_CHECK] expected=" << std::fixed << std::setprecision(3) << dur_sec
                      << "s have=" << have_total << "s diff=" << (dur_sec - have_total)
                      << "s eps=" << eps << "\n";

        if (std::isfinite(have_total) && have_total > 0.01 && have_total < dur_sec - eps)
        {
            double tail = dur_sec - have_total;

            // Maximum tail padding (default 120s, can be overridden via TL_TS_MAX_TAIL_PAD env)
            double max_tail_pad = 120.0;
            if (const char* e = std::getenv("TL_TS_MAX_TAIL_PAD"); e && *e) {
                max_tail_pad = std::strtod(e, nullptr);
                if (max_tail_pad < 1.0) max_tail_pad = 1.0;
            }

            if (tail > max_tail_pad) {
                if (export_debug_enabled())
                    std::cerr << "[TAIL_CHECK] SKIP: tail=" << std::fixed << std::setprecision(3)
                              << tail << "s exceeds max_tail_pad=" << max_tail_pad << "s\n";
            } else {
                // Add padding to match requested duration
                final_tail_padded_sec = tail;

                uint64_t tail_base_ms = start_ms + (uint64_t)std::llround(have_total * 1000.0);

                fs::path tail_ts = export_dir / ("_tmp_final_tail_cam" + std::to_string(camera_id) + ".ts");

                fs::path tf_abs;
                std::string preview, vft;
                make_overlay(/*base_real_ms=*/tail_base_ms, /*no_video=*/true, /*idx=*/9999999, "final_tail", tf_abs, preview, vft);

                std::cerr << "[TAIL_PAD] Adding " << std::fixed << std::setprecision(3)
                          << tail << "s black tail at " << tail_base_ms << "ms\n";

                bool use_vaapi_final = check_vaapi_available();
                std::ostringstream tcmd;
                tcmd << "ffmpeg -y -hide_banner -nostdin "
                     << "-loglevel " << fflog() << " ";
                if (use_vaapi_final) {
                    tcmd << "-vaapi_device " << g_vaapi_device << " ";
                }
                tcmd << "-f lavfi -i " << shell_escape("color=c=black:s=1280x720:r=25:d=" + std::to_string(tail)) << " ";
                if (use_vaapi_final) {
                    tcmd << "-vf " << shell_escape(vft + ",format=nv12,hwupload") << " ";
                } else {
                    tcmd << "-vf " << shell_escape(vft) << " ";
                }
                tcmd << "-fps_mode cfr -r " << std::fixed << std::setprecision(3) << out_fps << " ";
                if (use_vaapi_final) {
                    tcmd << "-c:v h264_vaapi -qp 20 ";
                } else {
                    tcmd << "-c:v libx264 -preset veryfast -crf 18 -pix_fmt yuvj420p ";
                }
                tcmd << "-an -f mpegts "
                     << shell_escape(std::string(tail_ts.c_str()));

                int trc = run_cmd_logged(tcmd.str(), "FINAL_TAIL", 9999999);
                if (trc == 0 && posix_exists(tail_ts) && posix_file_size(tail_ts) > 0)
                {
                    fs::path list2 = export_dir / ("_tmp_final_cat2_cam" + std::to_string(camera_id) + ".txt");
                    std::ostringstream ltxt2;
                    ltxt2 << "file '" << std::string(out_ts.c_str()) << "'\n";
                    ltxt2 << "file '" << std::string(tail_ts.c_str()) << "'\n";
                    write_text_file_atomic(list2, ltxt2.str());

                    fs::path out2 = export_dir / ("_tmp_final2_cam" + std::to_string(camera_id) + ".ts");
                    std::ostringstream c2;
                    c2 << "ffmpeg -y -hide_banner -nostdin "
                       << "-loglevel " << fflog() << " "
                       << "-f concat -safe 0 -i " << shell_escape(std::string(list2.c_str())) << " "
                       << "-c copy -f mpegts "
                       << shell_escape(std::string(out2.c_str()));

                    int c2rc = run_cmd_logged(c2.str(), "FINAL_CONCAT2", 9999999);
                    if (c2rc == 0 && posix_exists(out2) && posix_file_size(out2) > 0)
                    {
                        fs::remove(out_ts);
                        fs::rename(out2, out_ts);
                    }
                }
            }
        } else {
            if (export_debug_enabled())
                std::cerr << "[TAIL_CHECK] No padding needed (within tolerance)\n";
        }
    }

    std::cerr << "[TS] stats: total=" << chunks_total
              << " gap=" << chunks_gap
              << " data_ok=" << chunks_data_ok
              << " corrupt=" << chunks_data_corrupt_fallback
              << " tail_chunks=" << chunks_tail_padded
              << " final_tail=" << std::fixed << std::setprecision(3) << final_tail_padded_sec << "s\n";

    std::cerr << "[OK] TS: " << out_ts.c_str() << " (chunked timeline)\n";
    std::cerr << "[TS] out=" << out_ts.c_str() << "\n";
}

// ----- Forward declarations -----
// cmd_mjpeg is placed above the implementations (probe_ts, compute_gaps_from_timecodes, CSV/ASS),
// so declare used types/functions here.

static std::vector<Gap> compute_gaps_from_timecodes(const fs::path& timecodes_csv,
                                                    double fps,
                                                    uint64_t start_ms,
                                                    double ss_sec,
                                                    double to_sec);
static void parse_telemetry_csv_multi(const fs::path& csv_path,
                                      std::vector<GpsRow>& gps,
                                      std::vector<SensorsRow>& sensors,
                                      std::vector<CanRow>& can);
static void write_ass_overlay(const fs::path& ass_path,
                              int w, int h,
                              uint64_t base_real_ms,
                              double duration_sec,
                              const std::vector<GpsRow>& gps,
                              const std::vector<SensorsRow>& sensors,
                              const std::vector<CanRow>& can,
                              bool have_audio);

static void cmd_mjpeg(uint64_t start_ms, uint64_t end_ms, int camera_id,
                      const fs::path& output_base,
                      double ss_sec, double to_sec)
{
    if (export_debug_enabled()) std::cerr << "[MJPEG] dbg: output_base='" << output_base.c_str()
              << "' start_ms=" << start_ms
              << " end_ms=" << end_ms
              << " cam=" << camera_id
              << " ss=" << ss_sec
              << " to=" << to_sec << "\n";

    // output_base can be either the base folder (/output)
    // or already export_dir (/output/export_start_end)
    const std::string expected = "export_" + std::to_string(start_ms) + "_" + std::to_string(end_ms);

    fs::path export_dir;
    if (output_base.filename() == expected) export_dir = output_base;
    else export_dir = output_base / expected;

    if (export_debug_enabled()) std::cerr << "[MJPEG] dbg: export_dir='" << export_dir.c_str() << "'\n";

    std::cerr << "[MJPEG] stage=check_export_dir\n";
    if (!posix_exists(export_dir)) {
        throw std::runtime_error("mjpeg: export_dir not found: '" + std::string(export_dir.c_str()) + "' (run raw first)");
    }

    if (ss_sec < 0) ss_sec = 0;
    if (to_sec < 0) to_sec = 0;
    if (to_sec <= ss_sec) throw std::runtime_error("mjpeg: --to must be > --ss");

    // Validate ss/to against export duration
    const double export_dur_sec = (double)(end_ms - start_ms) / 1000.0;
    if (ss_sec >= export_dur_sec) {
        throw std::runtime_error("mjpeg: --ss (" + std::to_string(ss_sec) +
            ") >= export duration (" + std::to_string(export_dur_sec) + " sec)");
    }
    if (to_sec > export_dur_sec) {
        std::cerr << "[MJPEG] WARNING: --to " << to_sec << " > export duration "
                  << export_dur_sec << ", clamping to " << export_dur_sec << "\n";
        to_sec = export_dur_sec;
    }

    const double base_len = (to_sec - ss_sec);
    if (base_len <= 0.001) throw std::runtime_error("mjpeg: window too small");

    // TS resides IN export_dir (as cmd_ts produces it)
    fs::path ts_path = export_dir / ("cam" + std::to_string(camera_id) + "_" +
                                     std::to_string(start_ms) + "_" + std::to_string(end_ms) + ".ts");
    std::cerr << "[MJPEG] stage=check_ts ts='" << ts_path.c_str() << "'\n";

    if (!posix_exists(ts_path)) {
        throw std::runtime_error("TS not found: " + std::string(ts_path.c_str()) + " (run: video_export ts ...)");
    }

    std::cerr << "[MJPEG] stage=probe_ts\n";
    StreamInfo si = probe_ts(ts_path);

    // Check TS duration but DON'T clamp to_sec - we'll pad with black if TS is shorter
    double ts_dur = probe_ts_stream_duration(ts_path);
    if (std::isfinite(ts_dur) && ts_dur > 0.1) {
        if (ss_sec >= ts_dur) {
            throw std::runtime_error("mjpeg: --ss (" + std::to_string(ss_sec) +
                ") >= TS duration (" + std::to_string(ts_dur) + " sec)");
        }
        if (to_sec > ts_dur + 0.5) {
            std::cerr << "[MJPEG] NOTE: --to " << to_sec << " > TS duration "
                      << ts_dur << ", will pad with NO SIGNAL frames\n";
            // DON'T clamp - let the gap-padding logic add black/NO SIGNAL frames
        }
    }

    // gaps from timecodes (from RAW stage) -- they indicate holes/frame losses.
    // Time is not shifted: if actual frames are fewer than base_len, pad with black (NO SIGNAL),
    // but the timeline/overlay keeps running.
    std::cerr << "[MJPEG] stage=gaps\n";
    fs::path timecodes = export_dir / ("camera_" + std::to_string(camera_id) + ".timecodes.csv");
    if (export_debug_enabled()) std::cerr << "[MJPEG] dbg: timecodes_path='" << timecodes.c_str() << "' fps=" << si.fps << "\n" << std::flush;
    auto gaps = compute_gaps_from_timecodes(timecodes, si.fps, start_ms, ss_sec, to_sec);
    if (export_debug_enabled()) std::cerr << "[MJPEG] dbg: gaps.size()=" << gaps.size() << "\n" << std::flush;

    // CRITICAL: If TS is shorter than requested duration, add a synthetic gap for tail padding
    // This ensures MJPEG output matches the requested length even if TS export was truncated
    const double effective_ts_dur = (std::isfinite(ts_dur) && ts_dur > 0.1) ? ts_dur : to_sec;
    if (effective_ts_dur < to_sec - 0.1) {
        double gap_at = effective_ts_dur;
        double gap_len = to_sec - effective_ts_dur;
        std::cerr << "[MJPEG] Adding tail gap: pos=" << gap_at << "s dur=" << gap_len << "s (TS shorter than requested)\n";
        // Insert a synthetic gap at the end of actual video
        Gap tail_gap;
        tail_gap.pos_ts = gap_at;
        tail_gap.dur = gap_len;
        gaps.push_back(tail_gap);
    }

    std::cerr << "[MJPEG] stage=telemetry\n" << std::flush;
    std::vector<GpsRow> gps;
    std::vector<SensorsRow> sensors;
    std::vector<CanRow> can;
    fs::path telemetry_csv = export_dir / "telemetry.csv";
    if (export_debug_enabled()) std::cerr << "[MJPEG] dbg: telemetry_csv='" << telemetry_csv.c_str() << "'\n" << std::flush;
    parse_telemetry_csv_multi(telemetry_csv, gps, sensors, can);
    if (export_debug_enabled()) std::cerr << "[MJPEG] dbg: gps.size()=" << gps.size() << " sensors.size()=" << sensors.size() << " can.size()=" << can.size() << "\n" << std::flush;

    // actual base timestamp at the start of the sub-fragment
    const uint64_t base_real_ms = start_ms + (uint64_t)std::llround(ss_sec * 1000.0);

    fs::path audio_pcm = export_dir / "audio.pcm";
    bool have_audio = posix_exists(audio_pcm) && (posix_file_size(audio_pcm) > 0);

    std::cerr << "[MJPEG] stage=ass\n";
    fs::path ass_path = export_dir / ("telemetry_cam" + std::to_string(camera_id) + "_" +
                                      std::to_string((long long)std::llround(ss_sec * 1000)) + "_" +
                                      std::to_string((long long)std::llround(to_sec * 1000)) + ".ass");
    // Overlay spans exactly base_len seconds (i.e. ss..to)
    write_ass_overlay(ass_path, si.w, si.h, base_real_ms, base_len, gps, sensors, can, have_audio);

    // Output goes into export_dir (uniform convention)
    fs::path out_mkv = export_dir / ("cam" + std::to_string(camera_id) + "_" +
                                     std::to_string(start_ms) + "_" + std::to_string(end_ms) +
                                     "_ss" + std::to_string((int)std::floor(ss_sec)) +
                                     "_to" + std::to_string((int)std::floor(to_sec)) +
                                     ".mjpeg.mkv");

    std::ostringstream fc;

    struct Seg
    {
        double a;
        double b;
        bool gap;
        double gap_dur;
        Seg(double aa, double bb, bool gg, double dd) : a(aa), b(bb), gap(gg), gap_dur(dd) {}
    };

    auto seg_duration = [&](const Seg& s) -> double {
        return s.gap ? s.gap_dur : (s.b - s.a);
    };

    // Build segments: video chunks + gap insertions.
    // IMPORTANT: total duration MUST be exactly base_len.
    std::vector<Seg> segs;

    double cur = ss_sec;
    for (const auto& g : gaps) {
        if (g.pos_ts <= cur) continue;

        double v_end = std::min(g.pos_ts, to_sec);
        if (v_end > cur + 0.001) segs.emplace_back(cur, v_end, false, 0.0);

        if (g.pos_ts < to_sec && g.dur > 0.001) {
            segs.emplace_back(0.0, 0.0, true, g.dur);
            // IMPORTANT: after a gap, position advances by the gap duration
            cur = v_end + g.dur;
        } else {
            cur = v_end;
        }
        if (cur >= to_sec) break;
    }
    if (cur < to_sec - 0.001) segs.emplace_back(cur, to_sec, false, 0.0);

    if (segs.empty()) {
        segs.push_back(Seg{ss_sec, to_sec, false, 0.0});
    }

    // Adjust total duration to match base_len:
    // if actual frames are fewer (corrupt TS/packet loss) -> pad tail with black
    double sum = 0.0;
    for (const auto& s : segs) sum += seg_duration(s);

    if (sum < base_len - 0.010) {
        double tail = base_len - sum;
        segs.push_back(Seg{0.0, 0.0, true, tail});
        sum += tail;
    } else if (sum > base_len + 0.010) {
        // trim the last segment (usually the last gap or the last video-trim)
        double over = sum - base_len;
        for (int i = (int)segs.size() - 1; i >= 0 && over > 0.0; --i) {
            Seg& s = segs[(size_t)i];
            double d = seg_duration(s);
            if (d <= 0.0) continue;

            double cut = std::min(over, d - 0.001);
            if (cut <= 0.0) continue;

            if (s.gap) s.gap_dur -= cut;
            else s.b -= cut;

            over -= cut;
        }
    }


    int n = (int)segs.size();
    int idxV = 0;
    int idxA = 0;
    double tcur = ss_sec; // current position in real time within [ss..to] window

    for (int i = 0; i < n; ++i) {
        const auto& s = segs[(size_t)i];

        if (!s.gap) {
            fc << "[0:v]trim=start=" << s.a << ":end=" << s.b
               << ",setpts=PTS-STARTPTS[v" << idxV << "];";

            if (have_audio) {
                fc << "[1:a]asetpts=N/SR/TB"
                   << ",apad=pad_dur=" << (to_sec + 5)
                   << ",atrim=start=" << s.a << ":end=" << s.b
                   << ",asetpts=PTS-STARTPTS[a" << idxA << "];";
            } else {
                fc << "anullsrc=r=48000:cl=stereo:d=" << (s.b - s.a)
                   << "[a" << idxA << "];";
            }

            idxV++;
            idxA++;
            tcur += seg_duration(s);
        } else {
            // gap: black + silence (realtime overlay, NOT PTS)
            uint64_t gap_base_ms = start_ms + (uint64_t)std::llround(tcur * 1000.0);

            fc << "color=c=black:s=" << si.w << "x" << si.h
            << ":r=" << si.fps << ":d=" << s.gap_dur
            << "," << make_drawtext_realtime_vf(camera_id, gap_base_ms, true)
            << "[v" << idxV << "];";

            fc << "anullsrc=r=48000:cl=stereo:d=" << s.gap_dur
            << "[a" << idxA << "];";

            idxV++;
            idxA++;
            tcur += seg_duration(s);
        }

    }

    for (int i = 0; i < n; ++i) {
        fc << "[v" << i << "][a" << i << "]";
    }
    fc << "concat=n=" << n << ":v=1:a=1[vcat][acat];";
    // TS already has timestamp overlay burned in during creation.
    // Only add ASS subtitles with telemetry.
    fc << "[vcat]subtitles='" << std::string(ass_path.c_str()) << "'[vout]";

    std::ostringstream cmd;
    cmd << "ffmpeg -y -hide_banner -loglevel warning -nostdin "
        << "-threads 6 "
        << "-fflags +genpts "
        << "-thread_queue_size 8192 "
        << "-i " << shell_escape(std::string(ts_path.c_str())) << " ";

    if (have_audio) {
        cmd << "-f s16le -ar 48000 -ac 2 -i " << shell_escape(std::string(audio_pcm.c_str())) << " ";
    }

    cmd << "-filter_complex " << shell_escape(fc.str()) << " "
        << "-map [vout] -map [acat] "
        << "-t " << std::fixed << std::setprecision(3) << base_len << " "
        << "-c:v mjpeg -q:v 2 -pix_fmt yuvj420p "
        << "-c:a pcm_s16le "
        << "-max_muxing_queue_size 16384 "
        << "-f matroska "
        << shell_escape(std::string(out_mkv.c_str()));

    std::cerr << "[MJPEG] stage=run_ffmpeg\n";
    int rc = run_cmd(cmd.str());
    if (rc != 0) throw std::runtime_error("ffmpeg MJPEG failed rc=" + std::to_string(rc));

    require_file_nonempty(out_mkv, "MJPEG");

    std::cerr << "[OK] MJPEG: " << out_mkv.c_str() << "\n";
}

static std::string run_capture(const std::string& cmd) {
    std::array<char, 4096> buf{};
    std::string out;
    FILE* p = popen(cmd.c_str(), "r");
    if (!p) throw std::runtime_error("popen failed for: " + cmd);
    while (true) {
        size_t n = fread(buf.data(), 1, buf.size(), p);
        if (n == 0) break;
        out.append(buf.data(), n);
    }
    int rc = pclose(p);
    (void)rc;
    return out;
}

static double parse_fps(const std::string& s) {
    // "30000/1001" or "25/1" or "30"
    auto slash = s.find('/');
    if (slash == std::string::npos) return std::stod(s);
    double a = std::stod(s.substr(0, slash));
    double b = std::stod(s.substr(slash + 1));
    return (b != 0.0) ? (a / b) : 0.0;
}

static StreamInfo probe_ts(const fs::path& ts_path) {
    // width,height,r_frame_rate
    std::string cmd = "ffprobe -v error -select_streams v:0 "
                      "-show_entries stream=width,height,r_frame_rate "
                      "-of csv=p=0:s=x " + shell_escape(std::string(ts_path.c_str()));

    std::string out = run_capture(cmd);

    StreamInfo si{};
    // Take only the first line (ffprobe may output duplicates)
    {
        auto nl = out.find('\n');
        if (nl != std::string::npos) out = out.substr(0, nl);
    }
    out.erase(std::remove(out.begin(), out.end(), '\r'), out.end());

    if (export_debug_enabled()) std::cerr << "[probe_ts] raw='" << out << "'\n" << std::flush;

    if (out.empty()) {
        throw std::runtime_error(std::string("ffprobe returned empty for: ") + std::string(ts_path.c_str()));
    }

    std::vector<std::string> parts;
    std::stringstream ss(out);
    std::string token;
    while (std::getline(ss, token, 'x')) parts.push_back(token);

    if (export_debug_enabled()) {
        std::cerr << "[probe_ts] parts.size()=" << parts.size();
        for (size_t i = 0; i < parts.size(); i++) std::cerr << " [" << i << "]='" << parts[i] << "'";
        std::cerr << "\n" << std::flush;
    }

    if (parts.size() < 3) throw std::runtime_error("ffprobe unexpected: " + out);

    si.w = std::stoi(parts[0]);
    si.h = std::stoi(parts[1]);
    si.fps = parse_fps(parts[2]);
    if (export_debug_enabled()) std::cerr << "[probe_ts] w=" << si.w << " h=" << si.h << " fps=" << si.fps << "\n" << std::flush;
    return si;
}

static double probe_ts_stream_duration(const fs::path& ts_path)
{
    // Probe VIDEO STREAM duration (more accurate than container duration)
    std::string cmd = "ffprobe -v error "
                      "-select_streams v:0 "
                      "-show_entries stream=duration "
                      "-of default=nw=1:nk=1 " + shell_escape(std::string(ts_path.c_str()));

    std::string out = run_capture(cmd);

    // Take only the first line
    {
        auto nl = out.find('\n');
        if (nl != std::string::npos) out = out.substr(0, nl);
    }
    out.erase(std::remove(out.begin(), out.end(), '\r'), out.end());

    if (export_debug_enabled()) {
        std::cerr << "[PROBE_STREAM] file=" << ts_path.c_str()
                  << " raw_output='" << out << "'\n";
    }

    if (out.empty() || out == "N/A") {
        // Fallback to container duration
        if (export_debug_enabled()) {
            std::cerr << "[PROBE_STREAM] No stream duration, fallback to container\n";
        }
        return probe_ts_duration(ts_path);
    }

    try {
        double dur = std::stod(out);
        if (export_debug_enabled()) {
            std::cerr << "[PROBE_STREAM] parsed=" << std::fixed
                      << std::setprecision(3) << dur << "s\n";
        }
        return dur;
    } catch (...) {
        if (export_debug_enabled()) {
            std::cerr << "[PROBE_STREAM] PARSE FAILED, fallback to container\n";
        }
        return probe_ts_duration(ts_path);  // Fallback
    }
}

static double probe_ts_duration(const fs::path& ts_path)
{
    // format duration (seconds)
    std::string cmd = "ffprobe -v error "
                      "-show_entries format=duration "
                      "-of default=nw=1:nk=1 " + shell_escape(std::string(ts_path.c_str()));

    std::string out = run_capture(cmd);

    // Take only the first line
    {
        auto nl = out.find('\n');
        if (nl != std::string::npos) out = out.substr(0, nl);
    }
    out.erase(std::remove(out.begin(), out.end(), '\r'), out.end());

    if (export_debug_enabled()) {
        std::cerr << "[PROBE_DURATION] file=" << ts_path.c_str()
                  << " raw_output='" << out << "'\n";
    }

    if (out.empty()) {
        if (export_debug_enabled()) {
            std::cerr << "[PROBE_DURATION] EMPTY output\n";
        }
        return 0.0;
    }

    try {
        double dur = std::stod(out);
        if (export_debug_enabled()) {
            std::cerr << "[PROBE_DURATION] parsed=" << std::fixed
                      << std::setprecision(3) << dur << "s\n";
        }
        return dur;
    } catch (...) {
        if (export_debug_enabled()) {
            std::cerr << "[PROBE_DURATION] PARSE FAILED\n";
        }
        return 0.0;
    }
}

static std::vector<std::string> split_csv_line(const std::string& line)
{
    std::vector<std::string> cols;
    cols.reserve(8);

    std::string cur;
    cur.reserve(line.size());

    bool inq = false;
    for (size_t i = 0; i < line.size(); ++i)
    {
        char c = line[i];
        if (c == '"')
        {
            inq = !inq;
            // do NOT add quotes to the token (simpler number parsing downstream)
            continue;
        }
        if (c == ',' && !inq)
        {
            cols.push_back(cur);
            cur.clear();
            continue;
        }
        cur.push_back(c);
    }
    cols.push_back(cur);
    return cols;
}

static bool looks_like_epoch_ms(const std::string& s) {
    if (s.size() < 12) return false;
    for (char c : s) if (c < '0' || c > '9') return false;
    return true;
}

static std::string trim_copy(std::string s) {
	auto is_ws = [](unsigned char c){ return c==' '||c=='\t'||c=='\r'||c=='\n'; };
	while (!s.empty() && is_ws((unsigned char)s.front())) s.erase(s.begin());
	while (!s.empty() && is_ws((unsigned char)s.back()))  s.pop_back();
	if (s.size() >= 2 && s.front()=='"' && s.back()=='"') {
		s = s.substr(1, s.size()-2);
	}
	return s;
}

static bool try_parse_ll(const std::string& s_in, long long& out) {
	std::string s = trim_copy(s_in);
	if (s.empty()) return false;

	size_t i = 0;
	if (s[0] == '-') i = 1;
	if (i >= s.size()) return false;

	for (; i < s.size(); ++i) {
		char c = s[i];
		if (c < '0' || c > '9') return false;
	}
	try {
		out = std::stoll(s);
		return true;
	} catch (...) {
		return false;
	}
}

static bool looks_like_epoch_ms_clean(const std::string& s_in) {
	std::string s = trim_copy(s_in);
	if (s.size() < 12) return false;
	for (char c : s) {
		if (c < '0' || c > '9') return false;
	}
	return true;
}

// ----- Bounded line reader (hardening against huge/dirty CSV lines) -----
static bool read_line_bounded(std::istream& in, std::string& out, const size_t max_len)
{
    out.clear();
    out.reserve(std::min<size_t>(max_len, 4096));

    bool got_any = false;
    bool truncated = false;

    for (;;)
    {
        int ch_i = in.get();
        if (ch_i == EOF)
        {
            // EOF: return last partial line if we collected something
            return got_any;
        }

        got_any = true;
        char ch = (char)ch_i;

        // normalize line endings
        if (ch == '\r')
        {
            // swallow optional '\n'
            if (in.peek() == '\n') (void)in.get();
            break;
        }
        if (ch == '\n')
        {
            break;
        }

        // keep data (including possible '\0') but cap length strictly
        if (!truncated)
        {
            if (out.size() < max_len)
            {
                out.push_back(ch);
            }
            else
            {
                // exceeded max_len: keep discarding until EOL
                truncated = true;
            }
        }
    }

    if (truncated)
    {
        out.clear(); // mark as "skip line"
        return true; // continue reading next lines
    }

    return true;
}

static std::vector<Gap> compute_gaps_from_timecodes(const fs::path& timecodes_csv,
                                                    double fps,
                                                    uint64_t start_ms,
                                                    double ss_sec,
                                                    double to_sec)
{
    if (export_debug_enabled()) std::cerr << "[compute_gaps] enter, path='" << timecodes_csv.c_str() << "' fps=" << fps << "\n" << std::flush;
    std::vector<Gap> gaps;

    if (fps <= 0.0) {
        if (export_debug_enabled()) std::cerr << "[compute_gaps] fps<=0, returning empty\n" << std::flush;
        return gaps;
    }

    if (export_debug_enabled()) std::cerr << "[compute_gaps] before fopen\n" << std::flush;
    FILE* fp = fopen(timecodes_csv.c_str(), "rb");
    if (export_debug_enabled()) std::cerr << "[compute_gaps] after fopen fp=" << (void*)fp << "\n" << std::flush;
    if (!fp)
        return gaps;
    // wrap in unique_ptr for RAII
    auto file_closer = [](FILE* f) { if(f) fclose(f); };
    std::unique_ptr<FILE, decltype(file_closer)> f_guard(fp, file_closer);

    // Limit -- to avoid blowing up filter_complex on "noisy" files
    const size_t MAX_GAPS = 5000;

    // Maximum line length accepted for parsing.
    // If a line is longer -- truncate it and skip the remainder up to '\n'.
    const size_t MAX_LINE = 1024 * 1024; // 1MB

    auto safe_read_line = [&](std::string& out) -> bool
    {
        out.clear();
        out.reserve(4096);

        int c = 0;
        size_t n = 0;
        bool got_any = false;

        while ((c = fgetc(fp)) != EOF)
        {
            got_any = true;
            char ch = (char)c;

            if (ch == '\n')
                break;

            // discard NUL and other garbage
            if (ch == '\0')
                continue;

            // length limiter
            if (n < MAX_LINE)
            {
                out.push_back(ch);
                ++n;
            }
            else
            {
                // line too long -- read until '\n' and skip
                while ((c = fgetc(fp)) != EOF)
                {
                    if ((char)c == '\n')
                        break;
                }
                out.clear();
                return true; // treated as "line read" but empty -> will be skipped
            }
        }

        if (!got_any && out.empty())
            return false;

        // strip CR
        if (!out.empty() && out.back() == '\r')
            out.pop_back();

        return true;
    };

    // Expected format: ts_ms, state, ... (or similar)
    // Only ts_ms and state (DATA/GAP) are needed.
    std::string line;

    bool have_prev = false;
    uint64_t prev_ts_ms = 0;
    bool prev_is_gap = false;

    while (safe_read_line(line))
    {
        if (line.empty())
            continue;

        // skip headers/comments
        if (!line.empty() && (line[0] == '#' || line.find("ts_ms") != std::string::npos))
            continue;

        // Fast parsing without splitting into a vector (more robust on dirty lines)
        // Find the first comma (ts_ms)
        size_t c1 = line.find(',');
        if (c1 == std::string::npos || c1 == 0)
            continue;

        // ts_ms (left trim)
        uint64_t ts_ms = 0;
        try
        {
            size_t p = 0;
            while (p < c1 && (line[p] == ' ' || line[p] == '\t')) ++p;

            // collect digits only
            size_t q = p;
            while (q < c1 && (line[q] >= '0' && line[q] <= '9')) ++q;
            if (q == p)
                continue;

            ts_ms = (uint64_t)std::stoull(line.substr(p, q - p));
        }
        catch (...)
        {
            continue;
        }

        // state: from c1+1 to the next comma
        size_t c2 = line.find(',', c1 + 1);
        size_t s_beg = c1 + 1;
        size_t s_end = (c2 == std::string::npos) ? line.size() : c2;

        // trim
        while (s_beg < s_end && (line[s_beg] == ' ' || line[s_beg] == '\t')) ++s_beg;
        while (s_end > s_beg && (line[s_end - 1] == ' ' || line[s_end - 1] == '\t')) --s_end;

        if (s_end <= s_beg)
            continue;

        std::string st = line.substr(s_beg, s_end - s_beg);

        bool is_gap = false;
        if (st == "GAP" || st == "gap" || st == "1")
            is_gap = true;

        if (!have_prev)
        {
            have_prev = true;
            prev_ts_ms = ts_ms;
            prev_is_gap = is_gap;
            continue;
        }

        // Delta in real time
        if (ts_ms <= prev_ts_ms)
        {
            prev_ts_ms = ts_ms;
            prev_is_gap = is_gap;
            continue;
        }

        uint64_t dt_ms = ts_ms - prev_ts_ms;

        // GAP means no data, so gap duration = dt between adjacent GAP marks
        if (prev_is_gap)
        {
            double gap_sec = (double)dt_ms / 1000.0;

            // sanity: ignore too-large/corrupt gaps (otherwise segmentation blows up)
            if (!std::isfinite(gap_sec) || gap_sec <= 0.0 || gap_sec > 10.0)
            {
                prev_ts_ms = ts_ms;
                prev_is_gap = is_gap;
                continue;
            }

            // IMPORTANT: ts_ms in the file are absolute ms.
            // GAP position in video timeline: (prev_ts_ms - start_ms) - ss_sec
            double pos = ((double)((int64_t)prev_ts_ms - (int64_t)start_ms) / 1000.0) - ss_sec;

            // clip to window [0 .. (to-ss)]
            const double win_len = (to_sec - ss_sec);
            if (win_len > 0.0)
            {
                if (pos < 0.0)
                {
                    double cut = -pos;
                    if (cut >= gap_sec)
                    {
                        gap_sec = 0.0;
                    }
                    else
                    {
                        gap_sec -= cut;
                        pos = 0.0;
                    }
                }

                if (gap_sec > 0.0 && pos < win_len)
                {
                    double max_dur = win_len - pos;
                    if (gap_sec > max_dur) gap_sec = max_dur;

                    if (gap_sec > 0.0)
                    {
                        gaps.push_back({pos, gap_sec});
                        if (gaps.size() >= MAX_GAPS)
                            break;
                    }
                }
            }
        }

        prev_ts_ms = ts_ms;
        prev_is_gap = is_gap;
    }

    // merge nearby gaps (to avoid bloating filter_complex)
    if (!gaps.empty())
    {
        std::sort(gaps.begin(), gaps.end(),
                  [](const Gap& a, const Gap& b) { return a.pos_ts < b.pos_ts; });

        std::vector<Gap> merged;
        merged.reserve(gaps.size());

        const double MERGE_EPS = 0.050; // 50ms
        for (const auto& g : gaps)
        {
            if (merged.empty())
            {
                merged.push_back(g);
                continue;
            }

            auto& last = merged.back();
            double last_end = last.pos_ts + last.dur;

            if (g.pos_ts <= last_end + MERGE_EPS)
            {
                double new_end = std::max(last_end, g.pos_ts + g.dur);
                last.dur = std::max(0.0, new_end - last.pos_ts);
            }
            else
            {
                merged.push_back(g);
            }
        }

        return merged;
    }

    return gaps;
}

// ===== Telemetry parsing (telemetry.csv with multiple sections) =====

static void parse_telemetry_csv_multi(const fs::path& telemetry_csv,
                                      std::vector<GpsRow>& gps,
                                      std::vector<SensorsRow>& sensors,
                                      std::vector<CanRow>& can) {
    FILE* fp = fopen(telemetry_csv.c_str(), "r");
    if (!fp) return;
    auto file_closer = [](FILE* f) { if(f) fclose(f); };
    std::unique_ptr<FILE, decltype(file_closer)> f_guard(fp, file_closer);

    TelemetryMode mode = TelemetryMode::NONE;
    std::string line;
    char buf[16384];

    while (fgets(buf, sizeof(buf), fp) != nullptr)
    {
        line = buf;

        // guard against NUL and binary garbage
        if (line.find('\0') != std::string::npos)
            continue;

        // guard against excessively long lines
        if (line.size() > 8192)
            continue;
        
        // remove binary NUL bytes
        if (memchr(line.data(), '\0', line.size()) != nullptr)
            continue;

        // strip trailing CR/LF
        while (!line.empty() && (line.back() == '\r' || line.back() == '\n'))
            line.pop_back();

        if (line.empty())
            continue;

        // headers
        if (line.rfind("timestamp,latitude,longitude", 0) == 0) { mode = TelemetryMode::GPS; continue; }
        if (line.rfind("timestamp,acceleration_x", 0) == 0) { mode = TelemetryMode::SENSORS; continue; }
        if (line.rfind("timestamp_ms,valid_mask,speed_mph", 0) == 0) { mode = TelemetryMode::CAN; continue; }

        auto cols = split_csv_line(line);

        if (cols.size() < 2 || cols.size() > 32)
            continue;

        try {
            if (mode == TelemetryMode::GPS && cols.size() >= 8) {
                GpsRow r{};
                r.ts_ms = std::stoll(cols[0]);
                r.lat   = std::stod(cols[1]);
                r.lon   = std::stod(cols[2]);
                r.alt   = std::stod(cols[3]);
                r.speed = std::stod(cols[4]);
                r.course= std::stod(cols[5]);
                r.sats  = std::stoi(cols[6]);
                r.fixq  = std::stoi(cols[7]);
                gps.push_back(r);
            } else if (mode == TelemetryMode::SENSORS && cols.size() >= 7) {
                SensorsRow r{};
                r.ts_ms = std::stoll(cols[0]);
                r.ax    = std::stod(cols[1]);
                r.ay    = std::stod(cols[2]);
                r.az    = std::stod(cols[3]);
                r.temp  = std::stod(cols[4]);
                r.hum   = std::stod(cols[5]);
                r.count = std::stoi(cols[6]);
                sensors.push_back(r);
            } else if (mode == TelemetryMode::CAN && cols.size() >= 9) {
                // CSV format: timestamp_ms,valid_mask,speed_mph,rpm,coolant_temp_c,fuel_pct,brake_pressure,turn_signals,doors_open
                CanRow r{};
                r.ts_ms          = std::stoll(cols[0]);
                r.speed_mph      = std::stod(cols[2]);
                r.rpm            = std::stod(cols[3]);
                r.coolant_temp   = std::stod(cols[4]);
                r.fuel_pct       = std::stod(cols[5]);
                r.brake_pressure = std::stod(cols[6]);
                r.turn_signals   = std::stoi(cols[7]);
                r.doors_open     = std::stoi(cols[8]);
                can.push_back(r);
            }
        } catch (...) {
            // skip bad line
        }
    }

    auto by_ts = [](auto& a, auto& b){ return a.ts_ms < b.ts_ms; };
    std::sort(gps.begin(), gps.end(), by_ts);
    std::sort(sensors.begin(), sensors.end(), by_ts);
    std::sort(can.begin(), can.end(), by_ts);
}

static std::string ass_time(double sec) {
    if (sec < 0) sec = 0;
    int h = (int)(sec / 3600.0);
    sec -= h * 3600.0;
    int m = (int)(sec / 60.0);
    sec -= m * 60.0;
    int s = (int)(sec);
    int cs = (int)std::round((sec - s) * 100.0); // centiseconds
    if (cs == 100) { cs = 0; s += 1; }
    char buf[32];
    std::snprintf(buf, sizeof(buf), "%d:%02d:%02d.%02d", h, m, s, cs);
    return buf;
}

static void write_ass_overlay(const fs::path& ass_path,
                              int W, int H,
                              uint64_t base_real_ms,
                              double out_total_sec,
                              const std::vector<GpsRow>& gps,
                              const std::vector<SensorsRow>& sensors,
                              const std::vector<CanRow>& can,
                              bool have_audio) {
    if (export_debug_enabled()) std::cerr << "[write_ass_overlay] before fopen path='" << ass_path.c_str() << "'\n" << std::flush;
    FILE* fp = fopen(ass_path.c_str(), "w");
    if (!fp) throw std::runtime_error("cannot write ass: " + ass_path.string());
    auto file_closer = [](FILE* f) { if(f) fclose(f); };
    std::unique_ptr<FILE, decltype(file_closer)> f_guard(fp, file_closer);
    if (export_debug_enabled()) std::cerr << "[write_ass_overlay] after fopen\n" << std::flush;

    // use ostringstream to build content, then write to file
    std::ostringstream o;

    o << "[Script Info]\n";
    o << "ScriptType: v4.00+\n";
    o << "PlayResX: " << W << "\n";
    o << "PlayResY: " << H << "\n";
    o << "WrapStyle: 0\n";
    o << "ScaledBorderAndShadow: yes\n\n";

    // Font 14px, telemetry in the right part of the frame (15% width)
    // Alignment=9 (top-right), semi-transparent background
    o << "[V4+ Styles]\n";
    o << "Format: Name, Fontname, Fontsize, PrimaryColour, SecondaryColour, OutlineColour, BackColour, Bold, Italic, Underline, StrikeOut, ScaleX, ScaleY, Spacing, Angle, BorderStyle, Outline, Shadow, Alignment, MarginL, MarginR, MarginV, Encoding\n";
    o << "Style: TELEM,DejaVu Sans Mono,14,&H00FFFFFF,&H000000FF,&H80000000,&H80000000,0,0,0,0,100,100,0,0,3,1,0,9,10,10,10,1\n\n";

    o << "[Events]\n";
    o << "Format: Layer, Start, End, Style, Name, MarginL, MarginR, MarginV, Effect, Text\n";

    // Right side of the frame: 85% of width (leaving 15% for telemetry)
    const int x_right = (int)(W * 0.85);
    const int margin_right = 10;

    auto emit_block = [&](int y, const std::vector<std::string>& lines, double t0, double t1) {
        if (t1 <= t0 || lines.empty()) return;
        o << "Dialogue: 0," << ass_time(t0) << "," << ass_time(t1) << ",TELEM,,0,0,0,,";
        o << "{\\an9\\pos(" << (W - margin_right) << "," << y << ")}";
        for (size_t i = 0; i < lines.size(); ++i) {
            std::string s = lines[i];
            for (char& c : s) { if (c == '\n') c = ' '; }
            o << s;
            if (i + 1 < lines.size()) o << "\\N";
        }
        o << "\n";
    };

    auto next_time_sec = [&](long long ts_ms, long long next_ts_ms) {
        double t0 = (double)(ts_ms - (long long)base_real_ms) / 1000.0;
        double t1 = (double)(next_ts_ms - (long long)base_real_ms) / 1000.0;
        if (t0 < 0) t0 = 0;
        if (t1 > out_total_sec) t1 = out_total_sec;
        return std::pair<double,double>{t0,t1};
    };

    // Single line height ~18px at fontsize=16
    // GPS block: y=60 (below timestamp at y=30)
    for (size_t i = 0; i < gps.size(); ++i) {
        long long ts0 = gps[i].ts_ms;
        long long ts1 = (i + 1 < gps.size()) ? gps[i+1].ts_ms : (long long)(base_real_ms + (uint64_t)(out_total_sec*1000));
        auto [t0,t1] = next_time_sec(ts0, ts1);
        if (t1 <= 0 || t0 >= out_total_sec) continue;

        const auto& r = gps[i];
        std::vector<std::string> lines;
        lines.push_back("--- GPS ---");
        { std::ostringstream s; s.setf(std::ios::fixed); s.precision(6);
          s << "Lat: " << r.lat; lines.push_back(s.str()); }
        { std::ostringstream s; s.setf(std::ios::fixed); s.precision(6);
          s << "Lon: " << r.lon; lines.push_back(s.str()); }
        { std::ostringstream s; s.setf(std::ios::fixed); s.precision(1);
          s << "Alt: " << r.alt << "m"; lines.push_back(s.str()); }
        { std::ostringstream s; s.setf(std::ios::fixed); s.precision(1);
          s << "Spd: " << r.speed << " km/h"; lines.push_back(s.str()); }
        { std::ostringstream s; s.setf(std::ios::fixed); s.precision(1);
          s << "Crs: " << r.course << " deg"; lines.push_back(s.str()); }
        { std::ostringstream s;
          s << "Sat: " << r.sats << " Fix: " << r.fixq; lines.push_back(s.str()); }
        emit_block(60, lines, t0, t1);
    }

    // CAN block: y=200
    for (size_t i = 0; i < can.size(); ++i) {
        long long ts0 = can[i].ts_ms;
        long long ts1 = (i + 1 < can.size()) ? can[i+1].ts_ms : (long long)(base_real_ms + (uint64_t)(out_total_sec*1000));
        auto [t0,t1] = next_time_sec(ts0, ts1);
        if (t1 <= 0 || t0 >= out_total_sec) continue;

        const auto& r = can[i];
        std::vector<std::string> lines;
        lines.push_back("--- CAN ---");
        { std::ostringstream s; s.setf(std::ios::fixed); s.precision(0);
          s << "Spd: " << (r.speed_mph * 1.60934) << " km/h"; lines.push_back(s.str()); }
        { std::ostringstream s; s.setf(std::ios::fixed); s.precision(0);
          s << "RPM: " << r.rpm; lines.push_back(s.str()); }
        { std::ostringstream s; s.setf(std::ios::fixed); s.precision(0);
          s << "Cool: " << r.coolant_temp << " C"; lines.push_back(s.str()); }
        { std::ostringstream s; s.setf(std::ios::fixed); s.precision(0);
          s << "Fuel: " << r.fuel_pct << "%  Brk: " << r.brake_pressure; lines.push_back(s.str()); }
        { const char* turn = (r.turn_signals == 1) ? "LEFT" :
                             (r.turn_signals == 2) ? "RIGHT" :
                             (r.turn_signals == 3) ? "HAZARD" : "-";
          std::ostringstream s;
          s << "Turn: " << turn << "  Door: " << (r.doors_open ? "OPEN" : "CLOSED"); lines.push_back(s.str()); }
        emit_block(200, lines, t0, t1);
    }

    // SENS block: y=360
    for (size_t i = 0; i < sensors.size(); ++i) {
        long long ts0 = sensors[i].ts_ms;
        long long ts1 = (i + 1 < sensors.size()) ? sensors[i+1].ts_ms : (long long)(base_real_ms + (uint64_t)(out_total_sec*1000));
        auto [t0,t1] = next_time_sec(ts0, ts1);
        if (t1 <= 0 || t0 >= out_total_sec) continue;

        const auto& r = sensors[i];
        std::vector<std::string> lines;
        lines.push_back("--- SENS ---");
        { std::ostringstream s; s.setf(std::ios::fixed); s.precision(3);
          s << "Ax: " << r.ax; lines.push_back(s.str()); }
        { std::ostringstream s; s.setf(std::ios::fixed); s.precision(3);
          s << "Ay: " << r.ay; lines.push_back(s.str()); }
        { std::ostringstream s; s.setf(std::ios::fixed); s.precision(3);
          s << "Az: " << r.az; lines.push_back(s.str()); }
        { std::ostringstream s; s.setf(std::ios::fixed); s.precision(1);
          s << "T: " << r.temp << "C H: " << r.hum << "%"; lines.push_back(s.str()); }
        { std::ostringstream s;
          s << "Cnt: " << r.count; lines.push_back(s.str()); }
        emit_block(360, lines, t0, t1);
    }

    // AUDIO block: y=500 (static for the full duration)
    {
        std::vector<std::string> lines;
        lines.push_back("--- AUDIO ---");
        lines.push_back(have_audio ? "Status: OK" : "Status: NO DATA");
        emit_block(500, lines, 0.0, out_total_sec);
    }

    // Write accumulated content to file
    std::string content = o.str();
    if (export_debug_enabled()) std::cerr << "[write_ass_overlay] writing " << content.size() << " bytes\n" << std::flush;
    fwrite(content.data(), 1, content.size(), fp);
    if (export_debug_enabled()) std::cerr << "[write_ass_overlay] done\n" << std::flush;
}


namespace vexp {

void export_raw(uint64_t start_ms, uint64_t end_ms, int cam, const Options& opt) {
    tp::TelemetryClient client(opt.socket_path);
    cmd_raw(client, start_ms, end_ms, opt.out_dir, opt.gps, opt.sensors, opt.can, cam);
}


fs::path export_ts(uint64_t start_ms, uint64_t end_ms, int cam, const Options& opt, const TsOptions& tso) {
    cmd_ts(start_ms, end_ms, cam, opt.out_dir, tso.no_overlay, tso.use_ass_subtitles);

    const std::string expected = "export_" + std::to_string(start_ms) + "_" + std::to_string(end_ms);
    fs::path export_dir = (opt.out_dir.filename() == expected) ? opt.out_dir : (opt.out_dir / expected);

    return export_dir / ("cam" + std::to_string(cam) + "_" + std::to_string(start_ms) + "_" + std::to_string(end_ms) + ".ts");
}

fs::path export_mjpeg(uint64_t start_ms, uint64_t end_ms, int cam, const Options& opt, const MjpegOptions& mo) {
    // IMPORTANT: cmd_mjpeg is already defined (inside core/video_export_lib.cpp).
    // Match the signature to the current cmd_mjpeg.
    cmd_mjpeg(start_ms, end_ms, cam, opt.out_dir, mo.ss_sec, mo.to_sec);
    const int ss_i = (int)std::floor(mo.ss_sec);
    const int to_i = (int)std::floor(mo.to_sec);
    return opt.out_dir / ("cam" + std::to_string(cam) + "_" + std::to_string(start_ms) + "_" + std::to_string(end_ms) +
                          "_ss" + std::to_string(ss_i) + "_to" + std::to_string(to_i) + ".mjpeg.mkv");
}

} // namespace vexp


