#include "tl_export_tlmjpeg.hpp"
#include "tl_ffmpeg_decoder.hpp"
#include "emitter_camera_config.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <filesystem>
#include <future>
#include <iostream>
#include <memory>
#include <mutex>
#include <thread>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iomanip>
#include <sstream>
#include <vector>
#include <map>
#include <numeric>
#include <system_error>
#include <cerrno>     // errno
#include <locale>     // std::locale for thread-safe initialization
#include <sys/stat.h> // stat
#include <unistd.h>   // access

#if !defined(HAVE_TURBOJPEG)
#error "HAVE_TURBOJPEG is not defined (TurboJPEG not linked). Fix CMakeLists.txt / install libturbojpeg0-dev"
#endif
#include <turbojpeg.h>

// -------------------- RAII helper for popen/pclose --------------------
struct PipeCloser {
    void operator()(std::FILE* p) const { if (p) pclose(p); }
};
using UniquePipe = std::unique_ptr<std::FILE, PipeCloser>;

// -------------------- TL env flags helpers --------------------
static inline bool tl_env_flag_true(const char *name)
{
    const char *v = std::getenv(name);
    if (!v || !*v)
        return false;

    // treat: "1", "true", "yes", "on" as true; "0"/"false"/"no"/"off" as false
    if (v[0] == '0' && v[1] == '\0')
        return false;

    std::string s(v);
    for (auto &c : s)
        c = (char)std::tolower((unsigned char)c);

    if (s == "0" || s == "false" || s == "no" || s == "off")
        return false;
    return true;
}

static inline bool tl_keep_tmp_chunks()
{
    // if you ever need to keep per-chunk tmp annexb files (usually NO)
    return tl_env_flag_true("TL_KEEP_TMP_CHUNKS");
}

static inline bool tl_use_ffmpeg_api()
{
    // Use FFmpegDecoder (libavcodec) instead of spawning ffmpeg subprocess
    // Default is OFF - subprocess ffmpeg is faster for per-chunk decode because
    // it can actually seek with -ss, while API has to decode from start each time.
    // Set TL_FFMPEG_API=1 to enable API (only useful for testing).
    const char* e = std::getenv("TL_FFMPEG_API");
    if (e && (std::string(e) == "1" || std::string(e) == "true"))
        return true;
    return false;  // disabled by default - subprocess is faster
}

static inline bool export_debug_enabled()
{
    static int cached = -1;
    if (cached == -1) {
        const char* v = std::getenv("TL_EXPORT_DEBUG");
        cached = (v && std::string(v) == "1") ? 1 : 0;
    }
    return cached == 1;
}

static inline bool tl_try_hwaccel()
{
    // VAAPI hardware acceleration for H.265/H.264 decoding
    // Default ON. Set TL_NO_HWACCEL=1 to force software decoding.
    return !tl_env_flag_true("TL_NO_HWACCEL");
}

static inline const std::string& tl_ffmpeg_hwaccel_opts()
{
    // Cached: result doesn't change during pipeline run (env + device check once)
    static const std::string cached = []() -> std::string {
        if (!tl_try_hwaccel())
            return "";
        const char* vaapi_device = g_cfg->vaapi_device;
        if (::access(vaapi_device, R_OK) != 0)
            return "";
        return std::string("-hwaccel vaapi -hwaccel_device ") + vaapi_device + " -hwaccel_output_format vaapi ";
    }();
    return cached;
}

static inline std::string tl_ffmpeg_scale_filter(uint32_t w, uint32_t h, uint32_t fps)
{
    // Returns the scale/format filter chain
    // VAAPI: scale on GPU (fast!), then download to CPU
    // fps filter AFTER hwdownload to avoid discarding GPU-scaled frames
    std::ostringstream vf;
    if (!tl_ffmpeg_hwaccel_opts().empty()) {
        // VAAPI: GPU scale -> download -> format convert -> fps filter
        vf << "scale_vaapi=" << w << ":" << h << ",hwdownload,format=nv12,fps=" << fps;
    } else {
        // Software: fps first (discard frames early), then scale (fast_bilinear)
        vf << "fps=" << fps << ",scale=" << w << ":" << h << ":flags=fast_bilinear";
    }
    return vf.str();
}

static inline int tl_mjpeg_quality(uint32_t opt_quality = 0)
{
    // JPEG quality for MJPEG export. Default 85 (good balance quality/size).
    // CLI: --quality 75   (faster encoding, smaller files)
    // ENV: TL_MJPEG_QUALITY=75
    // Recommended: 75-85 for surveillance, 90-95 for archival
    // Note: Quality >95 doesn't improve visual quality (source is already decoded H.265)
    //       but dramatically increases file size with no benefit.
    if (opt_quality >= 1 && opt_quality <= 100) return (int)opt_quality;
    const char* e = std::getenv("TL_MJPEG_QUALITY");
    if (e && *e) {
        int q = std::atoi(e);
        if (q >= 1 && q <= 100) return q;
    }
    return 85;  // Good balance: visually close to source, reasonable file size
}

static inline int tl_decode_workers()
{
    // Number of parallel decode workers. Default 0 = auto (75% of threads).
    // With VAAPI hardware acceleration, 2-3 workers is often optimal because
    // multiple decode streams compete for 1 GPU.
    // Set TL_DECODE_WORKERS=2 for better VAAPI performance.
    const char* e = std::getenv("TL_DECODE_WORKERS");
    if (e && *e) {
        int w = std::atoi(e);
        if (w >= 1 && w <= 16) return w;
    }
    return 0;  // 0 = auto (75% of threads)
}

static inline int tl_decoder_threads()
{
    // FFmpeg internal threads per decoder instance. Default 2.
    // Set TL_DECODER_THREADS=4 for faster decoding (uses more CPU).
    // Value 0 = auto (not recommended - causes thread oversubscription)
    const char* e = std::getenv("TL_DECODER_THREADS");
    if (e && *e) {
        int t = std::atoi(e);
        if (t >= 0 && t <= 16) return t;
    }
    return 2;  // Default: 2 threads per decoder for balanced performance
}

static inline bool tl_skip_loop_filter()
{
    // Skip deblocking filter for ~20-30% faster decode (slight quality loss)
    // Default ON. Set TL_NO_SKIP_FILTER=1 to disable.
    return !tl_env_flag_true("TL_NO_SKIP_FILTER");
}

static inline const std::string& tl_ffmpeg_decode_opts()
{
    // Cached: env vars don't change during pipeline run
    static const std::string cached = []() -> std::string {
    std::ostringstream opts;

    if (tl_skip_loop_filter()) {
        opts << "-skip_loop_filter all ";
    }

    int dt = tl_decoder_threads();
    if (dt > 0) {
        opts << "-threads " << dt << " ";
    }

    return opts.str();
    }();
    return cached;
}

static inline int tl_encode_workers()
{
    // Parallel JPEG encode workers. Default 2.
    // Set TL_ENCODE_WORKERS=4 for higher throughput (JPEG is fast, more workers help).
    const char* e = std::getenv("TL_ENCODE_WORKERS");
    if (e && *e) {
        int w = std::atoi(e);
        if (w >= 1 && w <= 8) return w;
    }
    return 0;  // 0 = auto (default 2)
}

static inline bool tl_no_mkv_wrap()
{
    // Skip MKV container wrapping at end of export.
    // Raw MJPEG is written; saves 1-2s. Set TL_NO_MKV_WRAP=1 to skip.
    return tl_env_flag_true("TL_NO_MKV_WRAP");
}
// ----------------------------------------------------------------

namespace tlx
{

    // ---------------- tiny helpers (forward declarations) ----------------
    static inline void fill_rect(uint8_t *rgb, uint32_t w, uint32_t h,
                                 int x0, int y0, int rw, int rh,
                                 uint8_t r, uint8_t g, uint8_t b);

    static inline void draw_timestamp_ms(uint8_t *rgb, uint32_t w, uint32_t h,
                                         uint64_t ts_ms, uint64_t t0_ms, int camera_id);

    static void draw_no_signal_marker(uint8_t *rgb, uint32_t w, uint32_t h);

    static inline void draw_text5x7(uint8_t *rgb, uint32_t w, uint32_t h,
                                    int x, int y, const char *s, int scale,
                                    uint8_t r, uint8_t g, uint8_t b);

    // ============= Telemetry Cache for OSD overlay =============

    struct TelemSnapshot {
        uint64_t ts = 0;
        // GPS
        double lat = 0, lon = 0, alt = 0, speed = 0, course = 0;
        uint8_t sats = 0, fix = 0;
        bool gps_valid = false;
        // Sensors
        float ax = 0, ay = 0, az = 0, temp = 0, humidity = 0, pressure = 0;
        bool sensors_valid = false;
        // CAN (decoded from raw frames)
        float speed_kmh = 0, rpm = 0, throttle_pct = 0, brake_pct = 0;
        float fuel_pct = 0, coolant_temp = 0, oil_temp = 0, steering_angle = 0;
        uint8_t turn_sig = 0, door_status = 0;
        bool can_valid = false;
    };

    /* Copy decoded CAN fields from CanData into TelemSnapshot */
    static void copyCanSnapshot(const tp::CanData& c, TelemSnapshot& snap) {
        snap.speed_kmh       = c.speed_kmh;
        snap.rpm             = c.rpm;
        snap.throttle_pct    = c.throttle_pct;
        snap.brake_pct       = c.brake_pct;
        snap.fuel_pct        = c.fuel_pct;
        snap.coolant_temp    = c.coolant_temp_c;
        snap.oil_temp        = c.oil_temp_c;
        snap.steering_angle  = c.steering_angle_deg;
        snap.turn_sig        = c.turn_signals;
        snap.door_status     = c.door_status;
    }

    /* Reconstruct full 64-bit epoch ms from truncated 32-bit CAN timestamp.
       CAN reader stores (uint32_t)(epoch_ms), losing upper bits.
       Use reference 64-bit timestamp to recover the high bits. */
    static uint64_t expand_can_ts(uint32_t ts32, uint64_t ref64) {
        uint64_t hi = ref64 & ~(uint64_t)0xFFFFFFFF;
        uint64_t full = hi | ts32;
        // Handle wrap: if full is way ahead of ref, subtract one epoch
        if (full > ref64 + 0x80000000ULL) full -= 0x100000000ULL;
        // If full is way behind ref, add one epoch
        else if (ref64 > full + 0x80000000ULL) full += 0x100000000ULL;
        return full;
    }

    class TelemetryCache {
    public:
        void load(const tp::TelemetryRangeData& data) {
            // Build sorted arrays for binary search lookup
            gps_ = data.gps;
            sensors_ = data.sensors;

            // CAN timestamp_ms is uint32_t (truncated epoch ms) — reconstruct
            // full 64-bit timestamps for correct lookup against 64-bit query ts.
            can_ts_.clear();
            can_ts_.reserve(data.can.size());
            can_ = data.can;
            for (auto& c : can_) {
                can_ts_.push_back(expand_can_ts(c.timestamp_ms, data.t0_ms));
            }

            std::sort(gps_.begin(), gps_.end(), [](auto& a, auto& b) { return a.timestamp < b.timestamp; });
            std::sort(sensors_.begin(), sensors_.end(), [](auto& a, auto& b) { return a.timestamp < b.timestamp; });
            // Sort CAN by reconstructed 64-bit timestamp
            {
                std::vector<size_t> idx(can_.size());
                std::iota(idx.begin(), idx.end(), 0);
                std::sort(idx.begin(), idx.end(), [&](size_t a, size_t b) { return can_ts_[a] < can_ts_[b]; });
                std::vector<tp::CanData> sorted_can(can_.size());
                std::vector<uint64_t> sorted_ts(can_.size());
                for (size_t i = 0; i < idx.size(); ++i) {
                    sorted_can[i] = can_[idx[i]];
                    sorted_ts[i] = can_ts_[idx[i]];
                }
                can_ = std::move(sorted_can);
                can_ts_ = std::move(sorted_ts);
            }

            std::cerr << "[TL-MJPEG] TelemetryCache loaded: gps=" << gps_.size()
                      << " sensors=" << sensors_.size()
                      << " can=" << can_.size() << "\n";
        }

        bool empty() const { return gps_.empty() && sensors_.empty() && can_.empty(); }

        TelemSnapshot lookup(uint64_t ts_ms) const {
            TelemSnapshot snap;
            snap.ts = ts_ms;

            // Find nearest GPS (within 2 minutes — show best available in clip)
            if (!gps_.empty()) {
                auto it = std::lower_bound(gps_.begin(), gps_.end(), ts_ms,
                    [](const tp::GpsData& g, uint64_t t) { return g.timestamp < t; });

                const tp::GpsData* best = nullptr;
                uint64_t best_diff = 3600000; // 1h max — clips can be 20-40 min

                if (it != gps_.end() && (it->timestamp - ts_ms) < best_diff) {
                    best = &(*it);
                    best_diff = it->timestamp - ts_ms;
                }
                if (it != gps_.begin()) {
                    --it;
                    if ((ts_ms - it->timestamp) < best_diff) {
                        best = &(*it);
                    }
                }

                if (best) {
                    snap.lat = best->latitude;
                    snap.lon = best->longitude;
                    snap.alt = best->altitude;
                    snap.speed = best->speed;
                    snap.course = best->course;
                    snap.sats = best->satellites;
                    snap.fix = best->fix_type;
                    snap.gps_valid = true;
                }
            }

            // Find nearest sensors (within 2 minutes)
            if (!sensors_.empty()) {
                auto it = std::lower_bound(sensors_.begin(), sensors_.end(), ts_ms,
                    [](const tp::SensorsData& s, uint64_t t) { return s.timestamp < t; });

                const tp::SensorsData* best = nullptr;
                uint64_t best_diff = 3600000; // 1h max — clips can be 20-40 min

                if (it != sensors_.end() && (it->timestamp - ts_ms) < best_diff) {
                    best = &(*it);
                    best_diff = it->timestamp - ts_ms;
                }
                if (it != sensors_.begin()) {
                    --it;
                    if ((ts_ms - it->timestamp) < best_diff) {
                        best = &(*it);
                    }
                }

                if (best) {
                    snap.ax = best->acceleration_x;
                    snap.ay = best->acceleration_y;
                    snap.az = best->acceleration_z;
                    snap.temp = best->temperature;
                    snap.humidity = best->humidity;
                    snap.pressure = best->pressure;
                    snap.sensors_valid = true;
                }
            }

            // Find nearest CAN (within 1h — clips can be 20-40 min)
            // Uses reconstructed 64-bit timestamps (can_ts_) for correct lookup.
            if (!can_ts_.empty()) {
                auto it = std::lower_bound(can_ts_.begin(), can_ts_.end(), ts_ms);

                const tp::CanData* best = nullptr;
                uint64_t best_diff = 3600000;
                size_t idx;

                if (it != can_ts_.end()) {
                    idx = (size_t)(it - can_ts_.begin());
                    if ((*it - ts_ms) < best_diff) {
                        best = &can_[idx];
                        best_diff = *it - ts_ms;
                    }
                }
                if (it != can_ts_.begin()) {
                    --it;
                    idx = (size_t)(it - can_ts_.begin());
                    if ((ts_ms - *it) < best_diff) {
                        best = &can_[idx];
                    }
                }

                if (best) {
                    copyCanSnapshot(*best, snap);
                    snap.can_valid = true;
                }
            }

            return snap;
        }

        // Batch lookup for monotonically increasing timestamps (linear scan).
        // 3× fewer binary searches per chunk vs per-frame lookup().
        std::vector<TelemSnapshot> lookup_batch(const std::vector<uint64_t>& timestamps) const {
            std::vector<TelemSnapshot> result(timestamps.size());
            if (timestamps.empty()) return result;

            size_t gi = 0, si = 0, ci = 0;

            for (size_t f = 0; f < timestamps.size(); ++f) {
                const uint64_t ts = timestamps[f];
                auto& snap = result[f];
                snap.ts = ts;

                // GPS: advance cursor, find nearest within 2 min
                if (!gps_.empty()) {
                    while (gi + 1 < gps_.size() && gps_[gi + 1].timestamp <= ts)
                        ++gi;
                    const tp::GpsData* best = nullptr;
                    uint64_t best_diff = 3600000;
                    if (ts >= gps_[gi].timestamp) {
                        uint64_t d = ts - gps_[gi].timestamp;
                        if (d < best_diff) { best = &gps_[gi]; best_diff = d; }
                    } else {
                        uint64_t d = gps_[gi].timestamp - ts;
                        if (d < best_diff) { best = &gps_[gi]; best_diff = d; }
                    }
                    if (gi + 1 < gps_.size()) {
                        uint64_t d = gps_[gi + 1].timestamp - ts;
                        if (d < best_diff) { best = &gps_[gi + 1]; }
                    }
                    if (best) {
                        snap.lat = best->latitude; snap.lon = best->longitude;
                        snap.alt = best->altitude; snap.speed = best->speed;
                        snap.course = best->course; snap.sats = best->satellites;
                        snap.fix = best->fix_type; snap.gps_valid = true;
                    }
                }

                // Sensors: advance cursor, find nearest within 2 min
                if (!sensors_.empty()) {
                    while (si + 1 < sensors_.size() && sensors_[si + 1].timestamp <= ts)
                        ++si;
                    const tp::SensorsData* best = nullptr;
                    uint64_t best_diff = 3600000;
                    if (ts >= sensors_[si].timestamp) {
                        uint64_t d = ts - sensors_[si].timestamp;
                        if (d < best_diff) { best = &sensors_[si]; best_diff = d; }
                    } else {
                        uint64_t d = sensors_[si].timestamp - ts;
                        if (d < best_diff) { best = &sensors_[si]; best_diff = d; }
                    }
                    if (si + 1 < sensors_.size()) {
                        uint64_t d = sensors_[si + 1].timestamp - ts;
                        if (d < best_diff) { best = &sensors_[si + 1]; }
                    }
                    if (best) {
                        snap.ax = best->acceleration_x; snap.ay = best->acceleration_y;
                        snap.az = best->acceleration_z; snap.temp = best->temperature;
                        snap.humidity = best->humidity; snap.pressure = best->pressure;
                        snap.sensors_valid = true;
                    }
                }

                // CAN: advance cursor, find nearest within 1h
                // Uses reconstructed 64-bit timestamps (can_ts_).
                if (!can_ts_.empty()) {
                    while (ci + 1 < can_ts_.size() && can_ts_[ci + 1] <= ts)
                        ++ci;
                    const tp::CanData* best = nullptr;
                    uint64_t best_diff = 3600000;
                    if (ts >= can_ts_[ci]) {
                        uint64_t d = ts - can_ts_[ci];
                        if (d < best_diff) { best = &can_[ci]; best_diff = d; }
                    } else {
                        uint64_t d = can_ts_[ci] - ts;
                        if (d < best_diff) { best = &can_[ci]; best_diff = d; }
                    }
                    if (ci + 1 < can_ts_.size()) {
                        uint64_t d = can_ts_[ci + 1] - ts;
                        if (d < best_diff) { best = &can_[ci + 1]; }
                    }
                    if (best) {
                        copyCanSnapshot(*best, snap);
                        snap.can_valid = true;
                    }
                }
            }

            return result;
        }

    private:
        std::vector<tp::GpsData> gps_;
        std::vector<tp::SensorsData> sensors_;
        std::vector<tp::CanData> can_;
        std::vector<uint64_t> can_ts_;  // reconstructed 64-bit timestamps for CAN
    };

    // Thread-safe shared pointer to telemetry cache
    static std::shared_ptr<TelemetryCache> g_telem_cache;

    static inline uint32_t hw_threads_guess()
    {
        uint32_t n = std::thread::hardware_concurrency();
        if (n == 0)
            n = 4;
        // Use 75% of cores, capped at 12 (was 6)
        uint32_t cap = std::max<uint32_t>(4, n * 3 / 4);
        return std::min<uint32_t>(cap, 12);
    }

    static inline void safe_unlink(const std::string &path)
    {
        std::error_code ec;
        std::filesystem::remove(path, ec);
    }
    static bool tl_keep_probe()
    {
        const char* v = ::getenv("TL_KEEP_PROBE");
        if (!v) return false;
        if (v[0] == '\0') return true;
        if (v[0] == '0' && v[1] == '\0') return false;
        return true;
    }

    static void dbg_keep_or_unlink(const std::string& path)
    {
        if (tl_keep_probe())
        {
            std::cerr << "[TL-MJPEG][TMP] KEEP tmp file: " << path << "\n";
            return;
        }
        safe_unlink(path);
    }

    static inline uint64_t clamp_u64(uint64_t v, uint64_t lo, uint64_t hi)
    {
        return (v < lo) ? lo : (v > hi) ? hi
                                        : v;
    }

    // Decode 2-bit-per-slot state blob into 1-bit present-mask.
    // Rule: present = (state != 0). Each slot uses 2 bits, packed little-endian in the returned slice buffer.
    static inline uint8_t get2bits(const uint8_t *buf, uint32_t slot)
    {
        const uint32_t bit = slot * 2u;
        const uint32_t byte = bit >> 3;
        const uint32_t shift = bit & 7u;
        if (shift <= 6u)
        {
            return (uint8_t)((buf[byte] >> shift) & 0x3u);
        }
        else
        {
            // spans two bytes
            const uint16_t w = (uint16_t)buf[byte] | ((uint16_t)buf[byte + 1] << 8);
            return (uint8_t)((w >> shift) & 0x3u);
        }
    }

    static inline void mask_set(uint8_t *m, uint32_t slot)
    {
        m[slot >> 3] |= (uint8_t)(1u << (slot & 7u));
    }

    static inline bool mask_get(const uint8_t *m, uint32_t slot)
    {
        return (m[slot >> 3] & (uint8_t)(1u << (slot & 7u))) != 0;
    }

    // popcount bits in [bit0, bit0+count)
    static uint32_t popcount_bits_range(const uint8_t *bm, uint32_t bit0, uint32_t count)
    {
        if (count == 0)
            return 0;
        const uint32_t bit1 = bit0 + count;

        const uint32_t b0 = bit0 >> 3;
        const uint32_t b1 = (bit1 + 7) >> 3; // end byte (exclusive)

        uint32_t total = 0;
        for (uint32_t bi = b0; bi < b1; ++bi)
        {
            uint8_t v = bm[bi];
            if (bi == b0)
            {
                const uint8_t shift = (uint8_t)(bit0 & 7u);
                v &= (uint8_t)(0xFFu << shift);
            }
            if (bi == (b1 - 1))
            {
                const uint8_t endbit = (uint8_t)(bit1 & 7u);
                if (endbit != 0)
                    v &= (uint8_t)((1u << endbit) - 1u);
            }
            total += (uint32_t)__builtin_popcount((unsigned)v);
        }
        return total;
    }

    struct ChunkPlan
    {
        uint32_t chunk_id = 0;
        uint64_t t0_ms = 0;
        uint64_t t1_ms = 0;
        uint32_t slot0 = 0;
        uint32_t slots = 0;
    };

    struct DecodedChunk
    {
        ChunkPlan plan;
        ChunkMetrics m;

        std::vector<uint64_t> frame_ts;     // per output frame
        std::vector<uint8_t> no_signal;     // 1 if no video in TL mask for that frame
        std::vector<uint8_t> telem_present; // 1 if telem present in TL mask for that frame
        std::vector<uint8_t> audio_present; // 1 if audio present in TL mask for that frame

        // RGB24 frames, packed: frames_out * (w*h*3)
        std::vector<uint8_t> rgb;
    };

    // Overlay stage removed: was a no-op pass-through.
    // Encode workers now read directly from q_decoded.
    using OverlayedChunk = DecodedChunk;

    struct EncodedPart
    {
        ChunkPlan plan;
        tlx::ChunkMetrics m;
        std::vector<uint8_t> bytes; // MJPEG: concatenated jpeg blobs; H.264/H.265: RGB frames
        uint32_t frame_count = 0;   // For H.264/H.265: number of RGB frames in bytes
    };

    static std::vector<ChunkPlan> build_chunks(uint64_t t0, uint64_t t1, uint32_t chunk_ms, uint32_t slot_ms)
    {
        std::vector<ChunkPlan> out;
        uint32_t id = 0;
        for (uint64_t cur = t0; cur < t1; cur += chunk_ms)
        {
            const uint64_t end = std::min<uint64_t>(t1, cur + chunk_ms);
            ChunkPlan c;
            c.chunk_id = id++;
            c.t0_ms = cur;
            c.t1_ms = end;
            c.slot0 = (uint32_t)((cur - t0) / slot_ms);
            c.slots = (uint32_t)((end - cur) / slot_ms);
            out.push_back(c);
        }
        return out;
    }

    // ---------------- TurboJPEG helper ----------------
    class JpegEncoderTJ
    {
    public:
        JpegEncoderTJ(int quality, int subsamp)
            : quality_(quality), subsamp_(subsamp)
        {
            h_ = tjInitCompress();
            if (!h_)
                throw std::runtime_error("tjInitCompress failed");
        }

        ~JpegEncoderTJ()
        {
            if (tj_buf_)
                tjFree(tj_buf_);
            if (h_)
                tjDestroy(h_);
            h_ = nullptr;
        }

        void encode_rgb(const uint8_t *rgb, int w, int h, int stride, std::vector<uint8_t> &out)
        {
            // Pre-allocate TJ output buffer once (avoids malloc/free per frame)
            unsigned long max_sz = tjBufSize(w, h, subsamp_);
            if (!tj_buf_ || tj_buf_cap_ < max_sz) {
                if (tj_buf_) tjFree(tj_buf_);
                tj_buf_ = (unsigned char *)tjAlloc((int)max_sz);
                tj_buf_cap_ = max_sz;
                if (!tj_buf_)
                    throw std::runtime_error("tjAlloc failed");
            }

            unsigned char *jpegBuf = tj_buf_;
            unsigned long jpegSize = tj_buf_cap_;

            // FASTDCT: ~20% faster encode, negligible quality diff for surveillance
            const int flags = TJFLAG_FASTDCT | TJFLAG_NOREALLOC;
            const int rc = tjCompress2(
                h_,
                (unsigned char *)rgb,
                w,
                stride,
                h,
                TJPF_RGB,
                &jpegBuf,
                &jpegSize,
                subsamp_,
                quality_,
                flags);
            if (rc != 0)
            {
                throw std::runtime_error(std::string("tjCompress2 failed: ") + tjGetErrorStr());
            }

            out.insert(out.end(), jpegBuf, jpegBuf + jpegSize);
        }

    private:
        tjhandle h_ = nullptr;
        int quality_ = 92;
        int subsamp_ = TJSAMP_420;
        unsigned char *tj_buf_ = nullptr;
        unsigned long tj_buf_cap_ = 0;
    };

    // H.265/H.264 streaming encoder via FFmpeg pipe
    // Feeds raw RGB frames to ffmpeg stdin, outputs to file
    class FFmpegStreamEncoder
    {
    public:
        FFmpegStreamEncoder(const std::string& out_path, uint32_t w, uint32_t h, uint32_t fps,
                           OutputCodec codec, uint32_t crf)
            : w_(w), h_(h), frame_size_(w * h * 3)
        {
            const char* codec_name = (codec == OutputCodec::H265) ? "libx265" : "libx264";
            const char* preset = "fast";  // balance speed/quality

            // Build ffmpeg command
            std::ostringstream cmd;
            cmd << "ffmpeg -nostdin -y -hide_banner -loglevel warning "
                << "-f rawvideo -pix_fmt rgb24 -s " << w << "x" << h << " -r " << fps << " "
                << "-i pipe:0 "
                << "-c:v " << codec_name << " -preset " << preset << " -crf " << crf << " "
                << "-pix_fmt yuv420p ";

            // Container based on extension or default to mkv
            if (out_path.find(".mp4") != std::string::npos) {
                cmd << "-movflags +faststart ";
            }
            cmd << "-f matroska " << std::quoted(out_path);

            cmd_str_ = cmd.str();
            pipe_ = popen(cmd_str_.c_str(), "w");
            if (!pipe_) {
                throw std::runtime_error("Failed to start ffmpeg encoder: " + cmd_str_);
            }
        }

        ~FFmpegStreamEncoder() {
            close();
        }

        // Write a single RGB frame
        bool write_frame(const uint8_t* rgb) {
            if (!pipe_) return false;
            size_t written = fwrite(rgb, 1, frame_size_, pipe_);
            return written == frame_size_;
        }

        // Close pipe and wait for ffmpeg to finish
        int close() {
            if (pipe_) {
                int rc = pclose(pipe_);
                pipe_ = nullptr;
                return rc;
            }
            return 0;
        }

        const std::string& command() const { return cmd_str_; }

    private:
        FILE* pipe_ = nullptr;
        uint32_t w_, h_;
        size_t frame_size_;
        std::string cmd_str_;
    };

    // Simple visual marker for NO SIGNAL
    // ----------------- Tiny built-in 5x7 font (subset) + OSD helpers -----------------
    // No external fonts or files: a built-in 5x7 font for printable ASCII.
    static inline void put_px(uint8_t *rgb, uint32_t w, uint32_t h, int x, int y, uint8_t r, uint8_t g, uint8_t b)
    {
        if (x < 0 || y < 0)
            return;
        if ((uint32_t)x >= w || (uint32_t)y >= h)
            return;
        const size_t idx = ((size_t)y * (size_t)w + (size_t)x) * 3u;
        rgb[idx + 0] = r;
        rgb[idx + 1] = g;
        rgb[idx + 2] = b;
    }

    static inline void fill_rect(uint8_t *rgb, uint32_t w, uint32_t h, int x0, int y0, int rw, int rh, uint8_t r, uint8_t g, uint8_t b)
    {
        for (int y = 0; y < rh; ++y)
        {
            const int yy = y0 + y;
            if (yy < 0 || (uint32_t)yy >= h)
                continue;
            for (int x = 0; x < rw; ++x)
            {
                const int xx = x0 + x;
                if (xx < 0 || (uint32_t)xx >= w)
                    continue;
                put_px(rgb, w, h, xx, yy, r, g, b);
            }
        }
    }

    // 5x7 glyphs for printable ASCII 0x20..0x5F (each row: 5 bits, bit 4 = leftmost).
    // Lower-case letters are drawn as upper case; other bytes as a space.
    static inline const uint8_t *glyph5x7(char ch)
    {
        static const uint8_t FONT[64][7] = {
            {0x00,0x00,0x00,0x00,0x00,0x00,0x00}, /* ' ' */ {0x04,0x04,0x04,0x04,0x00,0x00,0x04}, /* ! */
            {0x0A,0x0A,0x0A,0x00,0x00,0x00,0x00}, /* " */ {0x0A,0x0A,0x1F,0x0A,0x1F,0x0A,0x0A}, /* # */
            {0x04,0x0F,0x14,0x0E,0x05,0x1E,0x04}, /* $ */ {0x18,0x19,0x02,0x04,0x08,0x13,0x03}, /* % */
            {0x0C,0x12,0x14,0x08,0x15,0x12,0x0D}, /* & */ {0x0C,0x04,0x08,0x00,0x00,0x00,0x00}, /* ' */
            {0x02,0x04,0x08,0x08,0x08,0x04,0x02}, /* ( */ {0x08,0x04,0x02,0x02,0x02,0x04,0x08}, /* ) */
            {0x00,0x04,0x15,0x0E,0x15,0x04,0x00}, /* * */ {0x00,0x04,0x04,0x1F,0x04,0x04,0x00}, /* + */
            {0x00,0x00,0x00,0x00,0x0C,0x04,0x08}, /* , */ {0x00,0x00,0x00,0x1F,0x00,0x00,0x00}, /* - */
            {0x00,0x00,0x00,0x00,0x00,0x0C,0x0C}, /* . */ {0x00,0x01,0x02,0x04,0x08,0x10,0x00}, /* / */
            {0x0E,0x11,0x13,0x15,0x19,0x11,0x0E}, /* 0 */ {0x04,0x0C,0x04,0x04,0x04,0x04,0x0E}, /* 1 */
            {0x0E,0x11,0x01,0x02,0x04,0x08,0x1F}, /* 2 */ {0x1F,0x02,0x04,0x02,0x01,0x11,0x0E}, /* 3 */
            {0x02,0x06,0x0A,0x12,0x1F,0x02,0x02}, /* 4 */ {0x1F,0x10,0x1E,0x01,0x01,0x11,0x0E}, /* 5 */
            {0x06,0x08,0x10,0x1E,0x11,0x11,0x0E}, /* 6 */ {0x1F,0x01,0x02,0x04,0x08,0x08,0x08}, /* 7 */
            {0x0E,0x11,0x11,0x0E,0x11,0x11,0x0E}, /* 8 */ {0x0E,0x11,0x11,0x0F,0x01,0x02,0x0C}, /* 9 */
            {0x00,0x0C,0x0C,0x00,0x0C,0x0C,0x00}, /* : */ {0x00,0x0C,0x0C,0x00,0x0C,0x04,0x08}, /* ; */
            {0x02,0x04,0x08,0x10,0x08,0x04,0x02}, /* < */ {0x00,0x00,0x1F,0x00,0x1F,0x00,0x00}, /* = */
            {0x08,0x04,0x02,0x01,0x02,0x04,0x08}, /* > */ {0x0E,0x11,0x01,0x02,0x04,0x00,0x04}, /* ? */
            {0x0E,0x11,0x01,0x0D,0x15,0x15,0x0E}, /* @ */ {0x0E,0x11,0x11,0x1F,0x11,0x11,0x11}, /* A */
            {0x1E,0x11,0x11,0x1E,0x11,0x11,0x1E}, /* B */ {0x0E,0x11,0x10,0x10,0x10,0x11,0x0E}, /* C */
            {0x1C,0x12,0x11,0x11,0x11,0x12,0x1C}, /* D */ {0x1F,0x10,0x10,0x1E,0x10,0x10,0x1F}, /* E */
            {0x1F,0x10,0x10,0x1E,0x10,0x10,0x10}, /* F */ {0x0E,0x11,0x10,0x17,0x11,0x11,0x0E}, /* G */
            {0x11,0x11,0x11,0x1F,0x11,0x11,0x11}, /* H */ {0x0E,0x04,0x04,0x04,0x04,0x04,0x0E}, /* I */
            {0x07,0x02,0x02,0x02,0x02,0x12,0x0C}, /* J */ {0x11,0x12,0x14,0x18,0x14,0x12,0x11}, /* K */
            {0x10,0x10,0x10,0x10,0x10,0x10,0x1F}, /* L */ {0x11,0x1B,0x15,0x11,0x11,0x11,0x11}, /* M */
            {0x11,0x19,0x15,0x13,0x11,0x11,0x11}, /* N */ {0x0E,0x11,0x11,0x11,0x11,0x11,0x0E}, /* O */
            {0x1E,0x11,0x11,0x1E,0x10,0x10,0x10}, /* P */ {0x0E,0x11,0x11,0x11,0x15,0x12,0x0D}, /* Q */
            {0x1E,0x11,0x11,0x1E,0x14,0x12,0x11}, /* R */ {0x0F,0x10,0x10,0x0E,0x01,0x01,0x1E}, /* S */
            {0x1F,0x04,0x04,0x04,0x04,0x04,0x04}, /* T */ {0x11,0x11,0x11,0x11,0x11,0x11,0x0E}, /* U */
            {0x11,0x11,0x11,0x11,0x11,0x0A,0x04}, /* V */ {0x11,0x11,0x11,0x15,0x15,0x15,0x0A}, /* W */
            {0x11,0x11,0x0A,0x04,0x0A,0x11,0x11}, /* X */ {0x11,0x11,0x11,0x0A,0x04,0x04,0x04}, /* Y */
            {0x1F,0x01,0x02,0x04,0x08,0x10,0x1F}, /* Z */ {0x0E,0x08,0x08,0x08,0x08,0x08,0x0E}, /* [ */
            {0x00,0x10,0x08,0x04,0x02,0x01,0x00}, /* \ */ {0x0E,0x02,0x02,0x02,0x02,0x02,0x0E}, /* ] */
            {0x04,0x0A,0x11,0x00,0x00,0x00,0x00}, /* ^ */ {0x00,0x00,0x00,0x00,0x00,0x00,0x1F}, /* _ */
        };
        unsigned c = (unsigned char)ch;
        if (c >= 'a' && c <= 'z')
            c -= 'a' - 'A';
        if (c < 0x20 || c > 0x5F)
            c = 0x20;
        return FONT[c - 0x20];
    }

    // ---- Tiny 5x7 bitmap font (subset) --------------------------------------
    // scale=2
    static inline void draw_char5x7(uint8_t *rgb, uint32_t w, uint32_t h,
                                    int x0, int y0, char c, int scale,
                                    uint8_t r, uint8_t g, uint8_t b)
    {
        const uint8_t *glyph = glyph5x7(c);
        if (!glyph)
            return;

        for (int yy = 0; yy < 7; ++yy)
        {
            uint8_t row = glyph[yy];
            for (int xx = 0; xx < 5; ++xx)
            {
                // Read bits left-to-right: bit 4 = leftmost pixel, bit 0 = rightmost
                if (row & (1u << (4 - xx)))
                {
                    int x = x0 + xx * scale;
                    int y = y0 + yy * scale;
                    fill_rect(rgb, w, h, x, y, scale, scale, r, g, b);
                }
            }
        }
    }

    static inline void draw_text5x7(uint8_t *rgb, uint32_t w, uint32_t h,
                                    int x0, int y0, const char *s, int scale, uint8_t r, uint8_t g, uint8_t b)
    {
        int x = x0;
        for (const char *p = s; *p; ++p)
        {
            draw_char5x7(rgb, w, h, x, y0, *p, scale, r, g, b);
            x += (5 * scale) + (1 * scale); // 1px gap
        }
    }

    // "NO SIGNAL" as centered text, no rectangles/diagonals.
    static void draw_no_signal_marker(uint8_t *rgb, uint32_t w, uint32_t h)
    {
        const int scale = 3; // reduced from larger size (~1.3-1.5x smaller)
        const char *txt = "NO VIDEO SIGNAL";

        // simple 5x7 font for required letters only
        auto glyph5x7 = [&](char c) -> std::array<uint8_t, 7>
        {
            switch (c)
            {
            case 'N':
                return {0x11, 0x19, 0x15, 0x13, 0x11, 0x11, 0x11};
            case 'O':
                return {0x0E, 0x11, 0x11, 0x11, 0x11, 0x11, 0x0E};
            case 'S':
                return {0x0F, 0x10, 0x10, 0x0E, 0x01, 0x01, 0x1E};
            case 'I':
                return {0x1F, 0x04, 0x04, 0x04, 0x04, 0x04, 0x1F};
            case 'G':
                return {0x0E, 0x11, 0x10, 0x17, 0x11, 0x11, 0x0E};
            case 'A':
                return {0x0E, 0x11, 0x11, 0x1F, 0x11, 0x11, 0x11};
            case 'L':
                return {0x10, 0x10, 0x10, 0x10, 0x10, 0x10, 0x1F};
            case 'V':
                return {0x11, 0x11, 0x11, 0x11, 0x0A, 0x0A, 0x04};
            case 'D':
                return {0x1E, 0x11, 0x11, 0x11, 0x11, 0x11, 0x1E};
            case 'E':
                return {0x1F, 0x10, 0x10, 0x1E, 0x10, 0x10, 0x1F};
            case ' ':
                return {0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00};
            default:
                return {0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00};
            }
        };

        auto draw_text_center = [&](int x, int y, const char *s, uint8_t r, uint8_t g, uint8_t b)
        {
            int cx = x;
            for (const char *p = s; *p; ++p)
            {
                auto g7 = glyph5x7(*p);
                for (int yy = 0; yy < 7; ++yy)
                {
                    uint8_t bits = g7[(size_t)yy];
                    for (int xx = 0; xx < 5; ++xx)
                    {
                        const bool on = (bits & (1u << (4 - xx))) != 0;
                        if (!on)
                            continue;

                        for (int sy = 0; sy < scale; ++sy)
                        {
                            int py = y + yy * scale + sy;
                            if (py < 0 || py >= (int)h)
                                continue;

                            uint8_t *row = rgb + (size_t)py * (size_t)w * 3u;
                            for (int sx = 0; sx < scale; ++sx)
                            {
                                int px = cx + xx * scale + sx;
                                if (px < 0 || px >= (int)w)
                                    continue;

                                uint8_t *q = row + (size_t)px * 3u;
                                q[0] = r;
                                q[1] = g;
                                q[2] = b;
                            }
                        }
                    }
                }
                cx += 6 * scale;
            }
        };

        // center the text
        const int text_w = (int)strlen(txt) * 6 * scale;
        const int text_h = 7 * scale;
        const int x0 = (int)(w / 2) - text_w / 2;
        const int y0 = (int)(h / 2) - text_h / 2;

        // light shadow (no borders/rectangles)
        draw_text_center(x0 + 2, y0 + 2, txt, 0, 0, 0);
        draw_text_center(x0, y0, txt, 240, 240, 240);
    }

    // Draw telemetry OSD - same layout as ASS overlay in regular MJPEG:
    // GPS at y=60, CAN at y=200, SENS at y=360 - LEFT-aligned within right column
    // When data is missing, keep showing previous values (no "NO DATA" messages)
    static void draw_telemetry_osd(uint8_t *rgb, uint32_t w, uint32_t h,
                                   const TelemSnapshot& snap)
    {
        // Thread-local storage for last valid values (persist across calls per worker)
        // IMPORTANT: thread_local, not static -- multiple encode workers call this concurrently
        thread_local TelemSnapshot last_gps;
        thread_local TelemSnapshot last_can;
        thread_local TelemSnapshot last_sensors;
        thread_local bool has_any_gps = false;
        thread_local bool has_any_can = false;
        thread_local bool has_any_sensors = false;

        // Update last known values when valid
        if (snap.gps_valid) {
            last_gps = snap;
            has_any_gps = true;
        }
        if (snap.can_valid) {
            last_can = snap;
            has_any_can = true;
        }
        if (snap.sensors_valid) {
            last_sensors = snap;
            has_any_sensors = true;
        }

        const int scale = 3;        // Bold readable scale (was 2)
        const int line_h = 26;      // Line height (7*scale + padding)
        const int margin_r = 10;    // Right margin
        // Column wide enough for the longest line (22 characters, e.g.
        // "Cool: 102 C  Oil: 98 C"); each glyph is 6 * scale pixels wide.
        const int col_width = 22 * 6 * scale + 8;
        // Blocks are stacked: 6 lines each plus a gap.
        const int block_step = 6 * line_h + 18;
        const int y_gps = 40, y_can = y_gps + block_step, y_sens = y_can + block_step;
        char buf[128];

        // Fixed-size OSD line buffer (no heap allocation)
        struct OsdLines {
            char text[8][64];
            uint32_t n = 0;
            void add(const char* s) { if (n < 8) { strncpy(text[n], s, 63); text[n][63] = '\0'; ++n; } }
        };

        // Helper to draw LEFT-aligned text within right column (like ASS overlay)
        auto draw_block = [&](int y_start, const OsdLines& lines,
                              uint8_t r, uint8_t g, uint8_t b) {
            if (lines.n == 0) return;

            // Fixed block width for consistent alignment
            int block_h = (int)lines.n * line_h + 6;
            int x0 = (int)w - col_width - margin_r;
            int y0 = y_start - 3;

            // Semi-transparent background (>>2 approx /4, avoids integer division)
            // Pre-clamp bounds to avoid per-pixel checks
            const int by0 = std::max(0, y0);
            const int by1 = std::min((int)h, y0 + block_h);
            const int bx0 = std::max(0, x0);
            const int bx1 = std::min((int)w, (int)w - margin_r + 3);
            const size_t stride3 = (size_t)w * 3;
            for (int by = by0; by < by1; ++by) {
                uint8_t *row = rgb + (size_t)by * stride3 + (size_t)bx0 * 3;
                for (int bx = bx0; bx < bx1; ++bx, row += 3) {
                    row[0] >>= 2;
                    row[1] >>= 2;
                    row[2] >>= 2;
                }
            }

            // Draw lines LEFT-aligned, bold (double-stroke at x+1)
            int y = y_start;
            int x = x0 + 4;  // Small padding from left edge of block
            for (uint32_t i = 0; i < lines.n; ++i) {
                draw_text5x7(rgb, w, h, x, y, lines.text[i], scale, r, g, b);
                draw_text5x7(rgb, w, h, x + 1, y, lines.text[i], scale, r, g, b); // faux bold
                y += line_h;
            }
        };

        // --- GPS block at y=40 ---
        // Use current if valid, otherwise use last known (if any)
        if (snap.gps_valid || has_any_gps) {
            const TelemSnapshot& src = snap.gps_valid ? snap : last_gps;
            OsdLines lines;
            lines.add("--- GPS ---");
            snprintf(buf, sizeof(buf), "Lat: %.6f", src.lat);
            lines.add(buf);
            snprintf(buf, sizeof(buf), "Lon: %.6f", src.lon);
            lines.add(buf);
            snprintf(buf, sizeof(buf), "Alt: %.1fm", src.alt);
            lines.add(buf);
            snprintf(buf, sizeof(buf), "Spd: %.1f km/h", src.speed);
            lines.add(buf);
            snprintf(buf, sizeof(buf), "Sat: %u Fix: %u", src.sats, src.fix);
            lines.add(buf);
            draw_block(y_gps, lines, 200, 200, 200);
        }

        // --- CAN block at y=210 ---
        if (snap.can_valid || has_any_can) {
            const TelemSnapshot& src = snap.can_valid ? snap : last_can;
            OsdLines lines;
            lines.add("--- CAN ---");
            snprintf(buf, sizeof(buf), "Spd: %.0f km/h", src.speed_kmh);
            lines.add(buf);
            snprintf(buf, sizeof(buf), "RPM: %.0f  Thr: %.0f%%", src.rpm, src.throttle_pct);
            lines.add(buf);
            snprintf(buf, sizeof(buf), "Cool: %.0f C  Oil: %.0f C", src.coolant_temp, src.oil_temp);
            lines.add(buf);
            snprintf(buf, sizeof(buf), "Fuel: %.0f%%  Brk: %.0f%%", src.fuel_pct, src.brake_pct);
            lines.add(buf);
            const char* turn = (src.turn_sig == 1) ? "LEFT" :
                               (src.turn_sig == 2) ? "RIGHT" :
                               (src.turn_sig == 3) ? "HAZARD" : "-";
            snprintf(buf, sizeof(buf), "Turn: %s  Door: %s", turn, src.door_status ? "OPEN" : "CLOSED");
            lines.add(buf);
            draw_block(y_can, lines, 200, 200, 180);
        }

        // --- SENS block at y=355 ---
        if (snap.sensors_valid || has_any_sensors) {
            const TelemSnapshot& src = snap.sensors_valid ? snap : last_sensors;
            OsdLines lines;
            lines.add("--- SENS ---");
            snprintf(buf, sizeof(buf), "Ax: %.3f", src.ax);
            lines.add(buf);
            snprintf(buf, sizeof(buf), "Ay: %.3f", src.ay);
            lines.add(buf);
            snprintf(buf, sizeof(buf), "Az: %.3f", src.az);
            lines.add(buf);
            snprintf(buf, sizeof(buf), "T: %.1fC H: %.0f%%", src.temp, src.humidity);
            lines.add(buf);
            snprintf(buf, sizeof(buf), "P: %.0f hPa", src.pressure);
            lines.add(buf);
            draw_block(y_sens, lines, 180, 180, 200);
        }
    }

    static inline std::string make_tmp_annexb_path(const std::string &out_path, int cam1, uint32_t chunk_id)
    {
        std::ostringstream ss;
        ss << out_path << ".cam" << std::setw(2) << std::setfill('0') << cam1
           << ".chunk" << std::setw(4) << std::setfill('0') << chunk_id
           << ".annexb.tmp";
        return ss.str();
    }

    static inline bool file_exists_and_nonempty(const std::string &path, uint64_t *out_size = nullptr)
    {
        std::error_code ec;
        if (!std::filesystem::exists(path, ec) || ec)
            return false;

        const auto sz = std::filesystem::file_size(path, ec);
        if (ec)
            return false;

        if (out_size)
            *out_size = (uint64_t)sz;

        return sz > 0;
    }
    static inline const char *detect_annexb_codec_file(const std::string &path)
    {
        std::FILE *f = std::fopen(path.c_str(), "rb");
        if (!f)
            return "hevc";

        uint8_t buf[256];
        size_t n = std::fread(buf, 1, sizeof(buf), f);
        std::fclose(f);

        if (n < 6)
            return "hevc";

        size_t sc = (size_t)-1;
        for (size_t i = 0; i + 4 < n; ++i)
        {
            if (buf[i] == 0 && buf[i + 1] == 0 && buf[i + 2] == 1)
            {
                sc = i + 3;
                break;
            }
            if (buf[i] == 0 && buf[i + 1] == 0 && buf[i + 2] == 0 && buf[i + 3] == 1)
            {
                sc = i + 4;
                break;
            }
        }

        if (sc == (size_t)-1 || sc >= n)
            return "hevc";

        uint8_t b0 = buf[sc];
        uint8_t h264_type = b0 & 0x1F;
        uint8_t h265_type = (b0 >> 1) & 0x3F;

        if (h264_type >= 1 && h264_type <= 12)
            return "h264";

        if (h265_type >= 1 && h265_type <= 40)
            return "hevc";

        return "hevc";
    }

    static inline void debug_dump_annexb_first_nal(const std::string &path, uint16_t cam0, uint32_t chunk_id)
    {
        if (!export_debug_enabled()) return;
        std::FILE *f = std::fopen(path.c_str(), "rb");
        if (!f)
        {
            std::cerr << "[TL-MJPEG][NAL][OPEN_FAIL] cam=" << (int)(cam0 + 1)
                      << " chunk=" << chunk_id
                      << " path=" << path
                      << "\n";
            return;
        }

        uint8_t buf[512];
        size_t n = std::fread(buf, 1, sizeof(buf), f);
        std::fclose(f);

        if (n < 6)
        {
            std::cerr << "[TL-MJPEG][NAL][SHORT] cam=" << (int)(cam0 + 1)
                      << " chunk=" << chunk_id
                      << " bytes=" << n
                      << "\n";
            return;
        }

        // find AnnexB start code (00 00 01) or (00 00 00 01)
        size_t sc = (size_t)-1;
        size_t sc_len = 0;

        for (size_t i = 0; i + 3 < n; ++i)
        {
            if (buf[i] == 0 && buf[i + 1] == 0 && buf[i + 2] == 1)
            {
                sc = i + 3;
                sc_len = 3;
                break;
            }
            if (i + 4 < n && buf[i] == 0 && buf[i + 1] == 0 && buf[i + 2] == 0 && buf[i + 3] == 1)
            {
                sc = i + 4;
                sc_len = 4;
                break;
            }
        }

        if (sc == (size_t)-1 || sc >= n)
        {
            std::cerr << "[TL-MJPEG][NAL][NO_STARTCODE] cam=" << (int)(cam0 + 1)
                      << " chunk=" << chunk_id
                      << " first16=";

            const size_t m = std::min<size_t>(16, n);
            for (size_t i = 0; i < m; ++i)
            {
                std::cerr << std::hex << std::setw(2) << std::setfill('0') << (int)buf[i];
            }
            std::cerr << std::dec << "\n";
            return;
        }

        const uint8_t b0 = buf[sc];
        const uint8_t h264_type = b0 & 0x1F;
        const uint8_t h265_type = (b0 >> 1) & 0x3F;

        const char *codec = detect_annexb_codec_file(path);

        std::cerr << "[TL-MJPEG][NAL] cam=" << (int)(cam0 + 1)
                  << " chunk=" << chunk_id
                  << " sc_len=" << sc_len
                  << " codec=" << codec
                  << " b0=0x" << std::hex << std::setw(2) << std::setfill('0') << (int)b0 << std::dec
                  << " h264_type=" << (int)h264_type
                  << " h265_type=" << (int)h265_type
                  << " bytes_read=" << n
                  << "\n";
    }

    static inline bool tl_build_export_range(uint64_t chunk_t0_ms,
                                             uint64_t chunk_t1_ms,
                                             uint64_t global_t0_ms,
                                             uint64_t global_t1_ms,
                                             uint32_t slot_ms,
                                             uint32_t pre_ms,
                                             uint32_t post_ms,
                                             uint64_t &out_t0_ms,
                                             uint64_t &out_t1_ms)
    {
        if (chunk_t1_ms <= chunk_t0_ms)
            return false;

        uint64_t t0 = chunk_t0_ms;
        uint64_t t1 = chunk_t1_ms;

        if (pre_ms > 0)
        {
            if (t0 > pre_ms)
                t0 -= (uint64_t)pre_ms;
            else
                t0 = global_t0_ms;
        }

        if (post_ms > 0)
        {
            t1 += (uint64_t)post_ms;
        }

        if (t0 < global_t0_ms)
            t0 = global_t0_ms;

        if (t1 > global_t1_ms)
            t1 = global_t1_ms;

        if (t1 <= t0)
            return false;

        if (slot_ms > 0)
        {
            t0 = (t0 / (uint64_t)slot_ms) * (uint64_t)slot_ms;
            t1 = ((t1 + (uint64_t)slot_ms - 1) / (uint64_t)slot_ms) * (uint64_t)slot_ms;
        }

        if (t1 <= t0)
            return false;

        out_t0_ms = t0;
        out_t1_ms = t1;
        return true;
    }

	static inline bool tl_export_video_to_file(tp::TelemetryClient &client,
											   uint16_t camera_id0,
											   uint64_t t0_ms,
											   uint64_t t1_ms,
											   const std::string &out_path,
											   int overlay,
											   uint64_t *actual_start_ms_out = nullptr,
											   uint64_t *actual_end_ms_out = nullptr)
	{
		(void)overlay;

		namespace fs = std::filesystem;

		const uint16_t cam1 = (uint16_t)(camera_id0 + 1u);

		fs::path outp(out_path);
		fs::path parent = outp.parent_path();
		if (parent.empty())
			parent = ".";

		const int pid = (int)::getpid();
		const std::string export_dir_name =
			std::string("export_") + std::to_string(t0_ms) + "_" + std::to_string(pid) +
			"_cam" + std::to_string((int)cam1);

		fs::path export_dir = parent / export_dir_name;

		std::error_code ec;
		fs::create_directories(export_dir, ec);
		if (ec)
		{
			std::cerr << "[TL-MJPEG] export_video: cannot create export_dir=" << export_dir.string()
					  << " err=" << ec.message() << "\n";
			return false;
		}

		// IMPORTANT: daemon expects base_path (dir OR file-path); it will create export_XXXX inside it.
		tp::ResponseHeader rh = client.export_video(t0_ms, t1_ms, (int)camera_id0, export_dir.string());

		// Helper to cleanup export_dir on any exit path
		auto cleanup_export_dir = [&]() {
			std::error_code ec2;
			fs::remove_all(export_dir, ec2);
			// Ignore cleanup errors - best effort
		};

		if (rh.result_code != 0)
		{
			std::cerr << "[TL-MJPEG] export_video failed: cam0=" << (int)camera_id0
					  << " rc=" << rh.result_code
					  << " range=[" << t0_ms << ".." << t1_ms << ")"
					  << " out_dir=" << export_dir.string()
					  << "\n";
			cleanup_export_dir();
			return false;
		}

		// export_manager.c creates subdirectory export_<t0>_<t1>/ and places
        // camera_<cam0>.h26x inside it. Search recursively for the file.

        const int cam_file_id = (int)camera_id0;
        const std::string h265_name = std::string("camera_") + std::to_string(cam_file_id) + ".h265";
        const std::string h264_name = std::string("camera_") + std::to_string(cam_file_id) + ".h264";

		fs::path produced;

		// Search for files recursively (daemon creates subdirectory)
		for (const auto& entry : fs::recursive_directory_iterator(export_dir, ec)) {
			if (ec) break;
			if (!entry.is_regular_file()) continue;
			std::string fname = entry.path().filename().string();
			if (fname == h265_name || fname == h265_name + ".tmp") {
				produced = entry.path();
				break;
			}
			if (fname == h264_name || fname == h264_name + ".tmp") {
				produced = entry.path();
				// Continue searching in case h265 exists
			}
		}

		if (produced.empty())
		{
			std::cerr << "[TL-MJPEG] export_video: no produced file in " << export_dir.string()
					  << " (expected camera_" << (int)camera_id0 << ".h26x[.tmp])\n";
			cleanup_export_dir();
			return false;
		}

		// Also guard against empty file
		std::uintmax_t sz = 0;
		ec.clear();
		sz = fs::file_size(produced, ec);
		if (ec || sz == 0)
		{
			std::cerr << "[TL-MJPEG] export_video: produced file empty or stat failed: " << produced.string()
					  << " err=" << (ec ? ec.message() : "size=0") << "\n";
			cleanup_export_dir();
			return false;
		}

		fs::copy_file(produced, outp, fs::copy_options::overwrite_existing, ec);
		if (ec)
		{
			std::cerr << "[TL-MJPEG] export_video: copy_file failed: " << produced.string()
					  << " -> " << outp.string()
					  << " err=" << ec.message() << "\n";
			cleanup_export_dir();
			return false;
		}

		// Parse metadata.json to get actual exported time range (before cleanup)
		if (actual_start_ms_out || actual_end_ms_out) {
			// Search for metadata.json recursively (daemon creates subdirectory)
			for (const auto& entry : fs::recursive_directory_iterator(export_dir, ec)) {
				if (ec) break;
				if (!entry.is_regular_file()) continue;
				if (entry.path().filename().string() != "metadata.json") continue;
				std::ifstream mf(entry.path());
				if (!mf) break;
				std::string line;
				while (std::getline(mf, line)) {
					auto parse_field = [&](const char* key, uint64_t* out) {
						if (!out) return;
						auto pos = line.find(key);
						if (pos == std::string::npos) return;
						pos += std::strlen(key);
						pos = line.find(':', pos);
						if (pos == std::string::npos) return;
						pos++;
						while (pos < line.size() && (line[pos] == ' ' || line[pos] == '\t')) pos++;
						*out = std::strtoull(line.c_str() + pos, nullptr, 10);
					};
					parse_field("\"actual_start_ms\"", actual_start_ms_out);
					parse_field("\"actual_end_ms\"", actual_end_ms_out);
				}
				break;
			}
		}

		// Clean up temporary export directory (success path)
		cleanup_export_dir();

		return true;
	}

    static inline void log_decode_attempt(uint16_t cam0,
                                          uint32_t chunk_id,
                                          const char *phase,
                                          const std::string &tmp_path,
                                          uint64_t tmp_size,
                                          uint64_t req_t0_ms,
                                          uint64_t req_t1_ms,
                                          uint64_t chunk_t0_ms,
                                          uint64_t chunk_t1_ms,
                                          uint32_t fps,
                                          uint32_t frames_need,
                                          uint32_t frames_got);

    static inline bool export_annexb_for_chunk(tp::TelemetryClient &client,
                                               uint16_t cam0,
                                               uint32_t chunk_id,
                                               const std::string &out_path,
                                               uint64_t chunk_t0_ms,
                                               uint64_t chunk_t1_ms,
                                               uint64_t global_t0_ms,
                                               uint64_t global_t1_ms,
                                               uint32_t slot_ms,
                                               uint32_t pre_ms,
                                               uint32_t post_ms,
                                               std::string &tmp_path,
                                               uint64_t &req_t0_ms,
                                               uint64_t &req_t1_ms,
                                               uint64_t &tmp_size,
                                               uint64_t &actual_start_ms)
    {
        tmp_size = 0;
        req_t0_ms = 0;
        req_t1_ms = 0;
        actual_start_ms = 0;

        uint64_t t0 = 0, t1 = 0;
        if (!tl_build_export_range(chunk_t0_ms, chunk_t1_ms,
                                   global_t0_ms, global_t1_ms,
                                   slot_ms, pre_ms, post_ms,
                                   t0, t1))
        {
            return false;
        }

        const uint16_t cam1 = (uint16_t)(cam0 + 1u);

        if (tl_keep_probe())
        {
            char p[256];
            std::snprintf(p, sizeof(p),
                          "/tmp/tl_mjpeg_cam%02u_chunk%04u.annexb.tmp",
                          (unsigned)cam1, (unsigned)chunk_id);
            tmp_path = p;

            std::cerr << "[TL-MJPEG][ANNEXB] KEEP cam=" << (int)cam1
                      << " chunk=" << chunk_id
                      << " req=[" << t0 << ".." << t1 << ")"
                      << " tmp=" << tmp_path
                      << "\n";
        }
        else
        {
            tmp_path = make_tmp_annexb_path(out_path, (int)cam1, chunk_id);
        }

        if (!tl_keep_probe() && !tl_keep_tmp_chunks())
            dbg_keep_or_unlink(tmp_path);

        uint64_t actual_end_ms = 0;
        if (!tl_export_video_to_file(client, cam0, t0, t1, tmp_path, 0,
                                     &actual_start_ms, &actual_end_ms))
            return false;

        if (!file_exists_and_nonempty(tmp_path, &tmp_size))
            return false;

        req_t0_ms = t0;
        req_t1_ms = t1;
        return true;
    }

    static inline uint32_t calc_frames_out_ceil(uint64_t t0_ms, uint64_t t1_ms, uint32_t fps)
    {
        if (t1_ms <= t0_ms || fps == 0)
            return 0;

        const uint64_t dur_ms = t1_ms - t0_ms;
        uint32_t frames = (uint32_t)((dur_ms * (uint64_t)fps + 999ull) / 1000ull); // ceil
        if (frames == 0)
            frames = 1;

        return frames;
    }
    static inline uint32_t calc_preroll_frames_ceil(uint64_t req_t0_ms, uint64_t chunk_t0_ms, uint32_t fps)
    {
        if (fps == 0)
            return 0;

        if (chunk_t0_ms <= req_t0_ms)
            return 0;

        const uint64_t pre_ms = chunk_t0_ms - req_t0_ms;
        return (uint32_t)((pre_ms * (uint64_t)fps + 999ull) / 1000ull); // ceil
    }
    static inline bool ffmpeg_decode_rgb_timeout(const std::string &in_path,
                                                 uint32_t fps, uint32_t w, uint32_t h,
                                                 uint32_t frames_need,
                                                 uint32_t timeout_sec,
                                                 std::vector<uint8_t> &dst_rgb,
                                                 uint32_t &frames_got)
    {
        frames_got = 0;

        const char *codec = detect_annexb_codec_file(in_path);

        std::ostringstream cmd;
        cmd << "timeout -k 1s " << timeout_sec << "s "
            << "ffmpeg -nostdin -v quiet "
            << "-analyzeduration 0 -probesize 4096 "
            << tl_ffmpeg_hwaccel_opts()  // VAAPI hardware decode if available
            << tl_ffmpeg_decode_opts()   // -skip_loop_filter, -threads
            << " -f " << codec
            << " -i " << std::quoted(in_path)
            << " -vf " << tl_ffmpeg_scale_filter(w, h, fps)
            << " -frames:v " << frames_need  // Limit output frames to avoid broken pipe
            << " -sws_flags fast_bilinear"
            << " -pix_fmt rgb24 -f rawvideo pipe:1";

        UniquePipe pipe(popen(cmd.str().c_str(), "r"));
        if (!pipe)
            return false;

        // Larger pipe buffer for throughput (256KB vs default 4-8KB)
        static thread_local char pipe_iobuf_decode[256 * 1024];
        std::setvbuf(pipe.get(), pipe_iobuf_decode, _IOFBF, sizeof(pipe_iobuf_decode));

        const size_t frame_bytes = (size_t)w * (size_t)h * 3u;
        const size_t need_bytes = (size_t)frames_need * frame_bytes;

        dst_rgb.resize(need_bytes);

        size_t total = 0;
        while (total < need_bytes)
        {
            size_t got = std::fread(dst_rgb.data() + total, 1, need_bytes - total, pipe.get());
            if (got == 0)
                break;
            total += got;
        }

        int prc = pclose(pipe.release());  // release to get exit code
        if (prc != 0) {
            std::fprintf(stderr, "[WARN] ffmpeg decode pipe exited with status %d\n", prc);
        }

        frames_got = (uint32_t)(total / frame_bytes);
        // Zero only unfilled tail (avoid blanking entire buffer upfront)
        if (frames_got < frames_need) {
            std::memset(dst_rgb.data() + (size_t)frames_got * frame_bytes, 0,
                        (size_t)(frames_need - frames_got) * frame_bytes);
        }
        return frames_got > 0;
    }

    // FFmpegDecoder-based decode (direct libavcodec, no subprocess)
    static inline bool ffmpeg_api_decode_rgb(const std::string &in_path,
                                             uint32_t w, uint32_t h,
                                             uint32_t max_frames,
                                             std::vector<uint8_t> &dst_rgb,
                                             uint32_t &frames_got)
    {
        frames_got = 0;

        // Detect codec
        VideoCodec codec = FFmpegDecoder::detect_codec(in_path);
        if (codec == VideoCodec::UNKNOWN) {
            std::cerr << "[TL-MJPEG][API] Unknown codec for: " << in_path << "\n";
            return false;
        }

        FFmpegDecoder decoder;
        FFmpegDecoder::Options opts;
        opts.target_width = w;
        opts.target_height = h;
        opts.try_hwaccel = tl_try_hwaccel();

        uint32_t out_w = 0, out_h = 0;
        frames_got = decoder.decode_to_rgb(in_path, codec, w, h, max_frames, dst_rgb, out_w, out_h);

        if (frames_got == 0) {
            std::cerr << "[TL-MJPEG][API] Decode failed: " << decoder.last_error() << "\n";
            return false;
        }

        return true;
    }

    // Unified decode function - uses FFmpegDecoder if TL_FFMPEG_API=1
    static inline bool decode_rgb_unified(const std::string &in_path,
                                          uint32_t fps, uint32_t w, uint32_t h,
                                          uint32_t frames_need,
                                          uint32_t timeout_sec,
                                          std::vector<uint8_t> &dst_rgb,
                                          uint32_t &frames_got)
    {
        if (tl_use_ffmpeg_api()) {
            return ffmpeg_api_decode_rgb(in_path, w, h, frames_need, dst_rgb, frames_got);
        } else {
            return ffmpeg_decode_rgb_timeout(in_path, fps, w, h, frames_need, timeout_sec, dst_rgb, frames_got);
        }
    }

    // =================== SINGLE PRE-EXPORT OPTIMIZATION ===================
    // Instead of N daemon IPC calls (one per chunk), we export the entire video
    // range once and use FFmpeg seeking to decode each chunk from the pre-exported file.
    // This eliminates:
    //   - N IPC calls → 1 IPC call
    //   - N directory creations → 1 directory creation
    //   - N preroll exports → 1 preroll export at the start

    struct PreExportedVideo {
        std::string path;           // Path to pre-exported annexb file
        uint64_t export_t0_ms = 0;  // Start time of export (for calculating seek positions)
        uint64_t export_t1_ms = 0;  // End time of export
        uint64_t actual_start_ms = 0; // Actual start of data in file (from metadata.json)
        bool valid = false;
        std::string audio_path;     // Path to pre-exported audio PCM (may be empty)
    };

    static inline bool tl_use_single_export()
    {
        // Per-chunk export is FASTER because output seeking in raw annexb is slow.
        // Single export requires decoding from start for each chunk seek position.
        // Per-chunk export does one daemon IPC per chunk but decodes only needed portion.
        // Set TL_USE_SINGLE_EXPORT=1 to enable single pre-export mode (slower but fewer IPC calls).
        return tl_env_flag_true("TL_USE_SINGLE_EXPORT");
    }

    // Decode with FFmpeg seeking to a specific position in pre-exported file
    // Use INPUT seeking (-ss BEFORE -i) for FAST seeking to keyframe
    // Then small output seeking for frame-accurate trim if needed
    static inline bool ffmpeg_decode_rgb_with_seek(
        const std::string &in_path,
        double seek_sec,        // Seek position in seconds from file start
        double duration_sec,    // Duration to decode
        uint32_t fps,
        uint32_t w, uint32_t h,
        uint32_t frames_need,
        uint32_t timeout_sec,
        std::vector<uint8_t> &dst_rgb,
        uint32_t &frames_got)
    {
        frames_got = 0;

        const char *codec = detect_annexb_codec_file(in_path);

        // Raw Annex-B files don't have a keyframe index, so input seeking (-ss before -i)
        // doesn't work correctly. We must use OUTPUT seeking (-ss after -i) which decodes
        // from the start and discards frames until the seek position.
        // This is slower but correct for raw streams.
        std::ostringstream cmd;
        cmd << "timeout -k 1s " << timeout_sec << "s "
            << "ffmpeg -nostdin -v quiet "
            << "-analyzeduration 0 -probesize 4096 "
            << tl_ffmpeg_hwaccel_opts()  // VAAPI hardware decode if available
            << tl_ffmpeg_decode_opts()   // -skip_loop_filter, -threads
            << " -f " << codec
            << " -i " << std::quoted(in_path);

        // OUTPUT seeking (after -i) - works correctly for raw annexb
        if (seek_sec > 0.001) {
            cmd << " -ss " << std::fixed << std::setprecision(3) << seek_sec;
        }

        // Duration limit
        if (duration_sec > 0.001) {
            cmd << " -t " << std::fixed << std::setprecision(3) << duration_sec;
        }

        cmd << " -vf " << tl_ffmpeg_scale_filter(w, h, fps)
            << " -frames:v " << frames_need  // Limit output frames to avoid broken pipe
            << " -sws_flags fast_bilinear"
            << " -pix_fmt rgb24 -f rawvideo pipe:1";

        std::FILE *pipe = popen(cmd.str().c_str(), "r");
        if (!pipe)
            return false;

        // Larger pipe buffer for throughput
        static thread_local char pipe_iobuf_seek[256 * 1024];
        std::setvbuf(pipe, pipe_iobuf_seek, _IOFBF, sizeof(pipe_iobuf_seek));

        const size_t frame_bytes = (size_t)w * (size_t)h * 3u;
        const size_t need_bytes = (size_t)frames_need * frame_bytes;

        dst_rgb.resize(need_bytes);

        size_t total = 0;
        while (total < need_bytes) {
            size_t got = std::fread(dst_rgb.data() + total, 1, need_bytes - total, pipe);
            if (got == 0)
                break;
            total += got;
        }

        int prc = pclose(pipe);
        if (prc != 0) {
            std::fprintf(stderr, "[WARN] ffmpeg seek-decode pipe exited with status %d\n", prc);
        }

        frames_got = (uint32_t)(total / frame_bytes);
        // Zero only unfilled tail
        if (frames_got < frames_need) {
            std::memset(dst_rgb.data() + (size_t)frames_got * frame_bytes, 0,
                        (size_t)(frames_need - frames_got) * frame_bytes);
        }
        return frames_got > 0;
    }

    // Decode chunk from pre-exported file using FFmpeg seeking
    static inline bool decode_chunk_from_preexport(
        const PreExportedVideo &pre,
        uint64_t chunk_t0_ms,
        uint64_t chunk_t1_ms,
        uint32_t fps,
        uint32_t w, uint32_t h,
        uint32_t timeout_sec,
        std::vector<uint8_t> &out_rgb,
        uint32_t &frames_out,
        uint32_t &frames_got)
    {
        out_rgb.clear();
        frames_out = calc_frames_out_ceil(chunk_t0_ms, chunk_t1_ms, fps);
        frames_got = 0;

        if (!pre.valid || pre.path.empty())
            return false;

        if (frames_out == 0)
            return false;

        // Calculate seek position relative to ACTUAL data start in the file.
        // pre.actual_start_ms is the real timestamp of the first video frame in the file
        // (from metadata.json). Using export_t0_ms (requested start) would be WRONG if
        // the daemon returned data starting earlier than requested — seek would be too
        // small, producing video frames from before the requested range.
        const uint64_t file_start_ms = (pre.actual_start_ms > 0) ? pre.actual_start_ms : pre.export_t0_ms;
        double seek_sec = 0.0;
        if (chunk_t0_ms > file_start_ms) {
            seek_sec = (double)(chunk_t0_ms - file_start_ms) / 1000.0;
        }

        double duration_sec = (double)(chunk_t1_ms - chunk_t0_ms) / 1000.0;
        // Add a small buffer to ensure we get all frames
        duration_sec += 0.5;

        // For pre-export case, subprocess ffmpeg with -ss is faster than API with frame-skipping
        // because ffmpeg can seek to keyframe and decode only needed portion,
        // while API has to decode from start for each chunk (no seeking in raw Annex-B)
        bool ok = ffmpeg_decode_rgb_with_seek(
            pre.path,
            seek_sec,
            duration_sec,
            fps, w, h,
            frames_out + 5, // Request slightly more frames to ensure we have enough
            timeout_sec,
            out_rgb,
            frames_got);

        // Trim to exact frame count if we got more
        if (frames_got > frames_out) {
            const size_t frame_bytes = (size_t)w * (size_t)h * 3u;
            out_rgb.resize((size_t)frames_out * frame_bytes);
            frames_got = frames_out;
        }

        return ok && frames_got > 0;
    }
    // =================== END SINGLE PRE-EXPORT ===================

    static inline uint32_t copy_trim_preroll_frames(const std::vector<uint8_t> &src_rgb,
                                                    uint32_t src_frames,
                                                    uint32_t pre_frames,
                                                    uint32_t frames_out,
                                                    uint32_t w, uint32_t h,
                                                    std::vector<uint8_t> &dst_rgb)
    {
        const size_t frame_bytes = (size_t)w * (size_t)h * 3u;

        dst_rgb.resize((size_t)frames_out * frame_bytes);
        std::memset(dst_rgb.data(), 0, dst_rgb.size());

        if (src_frames == 0 || frames_out == 0 || pre_frames >= src_frames)
            return 0;

        const uint32_t can_copy = std::min<uint32_t>(frames_out, src_frames - pre_frames);
        if (can_copy == 0)
            return 0;

        const uint8_t *src0 = src_rgb.data() + (size_t)pre_frames * frame_bytes;
        std::memcpy(dst_rgb.data(), src0, (size_t)can_copy * frame_bytes);

        return can_copy;
    }

    static inline bool decode_chunk_rgb_via_export(tp::TelemetryClient &client,
                                                   uint16_t cam0,
                                                   uint32_t chunk_id,
                                                   const std::string &out_path,
                                                   uint64_t chunk_t0_ms,
                                                   uint64_t chunk_t1_ms,
                                                   uint64_t global_t0_ms,
                                                   uint64_t global_t1_ms,
                                                   uint32_t slot_ms,
                                                   uint32_t pre_ms,
                                                   uint32_t post_ms,
                                                   uint32_t fps,
                                                   uint32_t w,
                                                   uint32_t h,
                                                   uint32_t ffmpeg_timeout_sec,
                                                   std::vector<uint8_t> &out_rgb,
                                                   uint32_t &frames_out,
                                                   uint32_t &frames_got)
    {
        out_rgb.clear();
        frames_out = calc_frames_out_ceil(chunk_t0_ms, chunk_t1_ms, fps);
        frames_got = 0;

        if (frames_out == 0)
            return false;

        std::string tmp_path;
        uint64_t req_t0_ms = 0;
        uint64_t req_t1_ms = 0;
        uint64_t tmp_size = 0;
        uint64_t actual_start_ms = 0;

        if (!export_annexb_for_chunk(client,
                                     cam0,
                                     chunk_id,
                                     out_path,
                                     chunk_t0_ms,
                                     chunk_t1_ms,
                                     global_t0_ms,
                                     global_t1_ms,
                                     slot_ms,
                                     pre_ms,
                                     post_ms,
                                     tmp_path,
                                     req_t0_ms,
                                     req_t1_ms,
                                     tmp_size,
                                     actual_start_ms))
        {
            log_decode_attempt(cam0, chunk_id, "EXPORT_FAIL", std::string(),
                               0,
                               0, 0,
                               chunk_t0_ms, chunk_t1_ms,
                               fps,
                               frames_out,
                               0);

            return false;
        }

        log_decode_attempt(cam0, chunk_id, "EXPORT_OK", tmp_path,
                           tmp_size, req_t0_ms, req_t1_ms, chunk_t0_ms, chunk_t1_ms,
                           fps, frames_out, 0);

        debug_dump_annexb_first_nal(tmp_path, cam0, chunk_id);

        // Use actual_start_ms (from daemon metadata.json) for preroll calculation.
        // Previously used req_t0_ms (requested start), but daemon may return data
        // starting BEFORE that → preroll was underestimated → extra early frames
        // were included, causing A/V desync.
        const uint64_t data_start_ms = (actual_start_ms > 0) ? actual_start_ms : req_t0_ms;
        const uint32_t pre_frames = calc_preroll_frames_ceil(data_start_ms, chunk_t0_ms, fps);
        const uint32_t frames_total_need = frames_out + pre_frames;

        std::vector<uint8_t> src_rgb;
        uint32_t src_frames = 0;

        bool ok = decode_rgb_unified(tmp_path,
                                     fps, w, h,
                                     frames_total_need,
                                     ffmpeg_timeout_sec,
                                     src_rgb,
                                     src_frames);

        if (!ok || src_frames == 0)
        {
            log_decode_attempt(cam0, chunk_id, "DECODE_FAIL", tmp_path,
                               tmp_size, req_t0_ms, req_t1_ms, chunk_t0_ms, chunk_t1_ms,
                               fps, frames_total_need, src_frames);
            if (!tl_keep_tmp_chunks())
                dbg_keep_or_unlink(tmp_path);
            else
            std::cerr << "[TL-MJPEG][TMP] KEEP tmp chunk file: " << tmp_path << "\n";
        }

        frames_got = copy_trim_preroll_frames(src_rgb,
                                              src_frames,
                                              pre_frames,
                                              frames_out,
                                              w, h,
                                              out_rgb);

        log_decode_attempt(cam0, chunk_id, "DECODE_OK", tmp_path,
                           tmp_size, req_t0_ms, req_t1_ms, chunk_t0_ms, chunk_t1_ms,
                           fps, frames_total_need, src_frames);

        if (!tl_keep_probe() && !tl_keep_tmp_chunks())
            dbg_keep_or_unlink(tmp_path);
        else
            std::cerr << "[TL-MJPEG][TMP] KEEP tmp chunk file: " << tmp_path << "\n";

        return frames_got > 0;
    }

    static inline void apply_decode_fallback_no_signal(DecodedChunk &out)
    {
        const uint32_t n = out.m.frames_out;

        out.rgb.clear();

        out.no_signal.resize(n);
        out.telem_present.resize(n);
        out.frame_ts.resize(n);

        for (uint32_t i = 0; i < n; ++i)
        {
            out.no_signal[i] = 1;
        }

        out.m.frames_no_signal = n;
    }

    static inline void log_decode_attempt(uint16_t cam0,
                                          uint32_t chunk_id,
                                          const char *phase,
                                          const std::string &tmp_path,
                                          uint64_t tmp_size,
                                          uint64_t req_t0_ms,
                                          uint64_t req_t1_ms,
                                          uint64_t chunk_t0_ms,
                                          uint64_t chunk_t1_ms,
                                          uint32_t fps,
                                          uint32_t frames_need,
                                          uint32_t frames_got)
    {
        if (!export_debug_enabled()) return;
        const char *codec = "?"; // Skip per-log codec re-detection for performance

        std::cerr << "[TL-MJPEG][DECODE][" << phase << "] cam=" << (int)(cam0 + 1)
                  << " chunk=" << chunk_id
                  << " tmp_sz=" << tmp_size
                  << " codec=" << codec
                  << " fps=" << fps
                  << " frames_need=" << frames_need
                  << " frames_got=" << frames_got
                  << " req=[" << req_t0_ms << ".." << req_t1_ms << ")"
                  << " chunk=[" << chunk_t0_ms << ".." << chunk_t1_ms << ")"
                  << "\n";
    }

    static void dbg_export_video_probe(tp::TelemetryClient &cli, uint16_t cam0,
                                       const std::string &base_out,
                                       uint64_t t0_ms, uint64_t t1_ms)
    {
        if (!tl_keep_probe())
            return;

        const uint64_t mid = (t0_ms + t1_ms) / 2;
        const uint64_t p0 = (mid >= 100) ? (mid - 100) : t0_ms;
        const uint64_t p1 = std::min<uint64_t>(p0 + 200, t1_ms);

        const uint16_t cam1 = (uint16_t)(cam0 + 1u);

        char outp[256];
        std::snprintf(outp, sizeof(outp),
                      "/tmp/tl_probe_cam%02u_%llu_%llu.annexb.tmp",
                      (unsigned)cam1,
                      (unsigned long long)p0,
                      (unsigned long long)p1);

        const std::string out0 = outp;

        std::cerr << "[TL-MJPEG][PROBE] export_video cam=" << (int)cam1
                  << " range=[" << p0 << ".." << p1 << ")"
                  << " out=" << out0 << " (KEEP)\n";

        if (!tl_export_video_to_file(cli, cam0, p0, p1, out0, 0))
        {
            std::cerr << "[TL-MJPEG][PROBE] export_video FAILED cam=" << (int)cam1
                      << " out=" << out0 << "\n";
            return;
        }

        struct stat st {};
        if (::stat(out0.c_str(), &st) != 0)
        {
            std::cerr << "[TL-MJPEG][PROBE] file missing after export: " << out0
                      << " (errno=" << errno << ": " << std::strerror(errno) << ")\n";
            return;
        }
        if (st.st_size <= 0)
        {
            std::cerr << "[TL-MJPEG][PROBE] file size=0: " << out0 << "\n";
            return;
        }

        std::cerr << "[TL-MJPEG][PROBE] ok size=" << (long long)st.st_size
                  << " path=" << out0 << "\n";

        (void)base_out;
    }

    static inline void fill_black_rgb(std::vector<uint8_t> &rgb, uint32_t w, uint32_t h)
    {
        rgb.resize((size_t)w * (size_t)h * 3u);
        std::memset(rgb.data(), 0, rgb.size());
    }

    static inline void draw_timestamp_ms(
        uint8_t *rgb,
        uint32_t w, uint32_t h,
        uint64_t ts_ms,
        uint64_t t0_ms,
        int camera_id)
    {
        (void)t0_ms;  // unused - displaying actual timestamp

        // Convert epoch ms to local time
        time_t sec = (time_t)(ts_ms / 1000);
        uint64_t ms = ts_ms % 1000;
        struct tm tm_buf;
        localtime_r(&sec, &tm_buf);

        // Format: camX DD-MM-YYYY HH:MM:SS.mmm (same as TS export)
        char buf[128];
        snprintf(buf, sizeof(buf), "cam%d %02d-%02d-%04d %02d:%02d:%02d.%03d",
                 camera_id + 1,
                 tm_buf.tm_mday, tm_buf.tm_mon + 1, tm_buf.tm_year + 1900,
                 tm_buf.tm_hour, tm_buf.tm_min, tm_buf.tm_sec,
                 (int)ms);

        // Draw text with simple 5x7 font instead of 7-segment display
        // for TS format compatibility
        const int scale = 2;
        const int x = 20;
        const int y = 20;

        // Semi-transparent background under text (>>2 approx /4, avoids division)
        const int text_w = (int)strlen(buf) * 6 * scale;
        const int text_h = 7 * scale + 4;
        // Pre-clamp bounds to avoid per-pixel checks
        const int bg_y0 = std::max(0, y - 2);
        const int bg_y1 = std::min((int)h, y + text_h);
        const int bg_x0 = std::max(0, x - 4);
        const int bg_x1 = std::min((int)w, x + text_w + 4);
        const size_t stride3 = (size_t)w * 3;
        for (int by = bg_y0; by < bg_y1; ++by) {
            uint8_t *row = rgb + (size_t)by * stride3 + (size_t)bg_x0 * 3;
            for (int bx = bg_x0; bx < bg_x1; ++bx, row += 3) {
                row[0] >>= 2;
                row[1] >>= 2;
                row[2] >>= 2;
            }
        }

        draw_text5x7(rgb, w, h, x, y, buf, scale, 255, 255, 255);
    }

    // ----------------- TEMPORARY TL-mask fetch via CMD_GET_TIMELINE_SLICE_MULTI -----------------
    // Uses existing daemon RPC (0x0313), compress returned 2-bit state into 1-bit present-mask.
    //
    // Mapping (your streams_total=24):
    //   0..19  : video cams
    //   20     : audio
    //   21..23 : gps/sensors/can
    //
    struct SliceMasks
    {
        uint64_t t0_ms = 0;
        uint64_t t1_ms = 0;
        uint32_t slot_ms = 10;
        uint32_t slots_count = 0;
        uint32_t mask_bytes = 0;

        std::vector<uint8_t> video_mask;
        std::vector<uint8_t> audio_mask;
        std::vector<uint8_t> telem_mask; // OR(gps|sensors|can)
    };

    static std::vector<uint8_t> pack_tl_slice_multi(uint16_t n, uint64_t t0_ms, uint64_t t1_ms, const std::vector<uint16_t> &ids)
    {
        tp::TimelineSliceMultiCmdHeader hdr{};
        hdr.stream_count = n;
        hdr.reserved = 0;
        hdr.t0_ms = t0_ms;
        hdr.t1_ms = t1_ms;

        const uint32_t payload_size = (uint32_t)(sizeof(hdr) + ids.size() * sizeof(uint16_t));
        auto h = tp::pack_header(tp::CMD_GET_TIMELINE_SLICE_MULTI, payload_size);

        std::vector<uint8_t> out;
        out.reserve(h.size() + payload_size);
        out.insert(out.end(), h.begin(), h.end());

        const uint8_t *ph = (const uint8_t *)&hdr;
        out.insert(out.end(), ph, ph + sizeof(hdr));

        for (uint16_t id : ids)
        {
            const uint8_t *pi = (const uint8_t *)&id;
            out.insert(out.end(), pi, pi + sizeof(uint16_t));
        }
        return out;
    }

    static SliceMasks fetch_masks_via_export_slice(tp::TelemetryClient &cli,
                                                   uint16_t cam0,
                                                   uint64_t t0_ms,
                                                   uint64_t t1_ms,
                                                   uint32_t slot_ms_expected)
    {
        auto [hdr, body] = cli.tl_export_slice(cam0, t0_ms, t1_ms);
        if (hdr.result_code != 0)
        {
            throw std::runtime_error("TL_EXPORT_SLICE: daemon error rc=" + std::to_string(hdr.result_code));
        }

        // Accept both daemon variants:
        //  v0: 28 bytes header (t0,t1,slot_ms,slots_count,bytes_needed)  [legacy-style header]
        //  v1: 32 bytes header (t0,t1,slot_ms,slots_count,mask_bytes,flags)
        if (body.size() < 28)
        {
            throw std::runtime_error("TL_EXPORT_SLICE: response too small (body=" + std::to_string(body.size()) + ")");
        }

#pragma pack(push, 1)
        struct RespV0
        {
            uint64_t t0_ms;
            uint64_t t1_ms;
            uint32_t slot_ms;
            uint32_t slots_count;
            uint32_t bytes_needed; // legacy (2-bit slice size) - ignored for masks
        };
        struct RespV1
        {
            uint64_t t0_ms;
            uint64_t t1_ms;
            uint32_t slot_ms;
            uint32_t slots_count;
            uint32_t mask_bytes;
            uint32_t flags;
        };
#pragma pack(pop)

        uint64_t rt0 = 0, rt1 = 0;
        uint32_t rslot = 0, rslots = 0;
        uint32_t mask_bytes = 0;
        size_t header_len = 0;

        if (body.size() >= sizeof(RespV1))
        {
            RespV1 rh{};
            std::memcpy(&rh, body.data(), sizeof(rh));
            rt0 = rh.t0_ms;
            rt1 = rh.t1_ms;
            rslot = rh.slot_ms;
            rslots = rh.slots_count;

            // trust mask_bytes only if it matches computed value
            const uint32_t calc = (rslots + 7u) / 8u;
            mask_bytes = (rh.mask_bytes == calc) ? rh.mask_bytes : calc;

            header_len = sizeof(RespV1);
        }
        else
        {
            RespV0 rh{};
            std::memcpy(&rh, body.data(), sizeof(rh));
            rt0 = rh.t0_ms;
            rt1 = rh.t1_ms;
            rslot = rh.slot_ms;
            rslots = rh.slots_count;

            // v0: no mask_bytes, compute ourselves
            mask_bytes = (rslots + 7u) / 8u;

            header_len = sizeof(RespV0);
        }

        if (rslot != slot_ms_expected)
        {
            throw std::runtime_error("TL_EXPORT_SLICE: slot_ms mismatch resp=" + std::to_string(rslot) +
                                     " exp=" + std::to_string(slot_ms_expected));
        }
        if (rt0 != t0_ms || rt1 != t1_ms)
        {
            throw std::runtime_error("TL_EXPORT_SLICE: range mismatch resp=[" + std::to_string(rt0) + ".." +
                                     std::to_string(rt1) + ") exp=[" + std::to_string(t0_ms) + ".." +
                                     std::to_string(t1_ms) + ")");
        }

        const uint64_t need = (uint64_t)header_len + (uint64_t)mask_bytes * 3ull;
        if (body.size() < need)
        {
            throw std::runtime_error("TL_EXPORT_SLICE: body truncated (body=" + std::to_string(body.size()) +
                                     " need=" + std::to_string(need) + " header=" + std::to_string(header_len) +
                                     " mask_bytes=" + std::to_string(mask_bytes) + ")");
        }

        SliceMasks out{};
        out.t0_ms = t0_ms;
        out.t1_ms = t1_ms;
        out.slot_ms = rslot;
        out.slots_count = rslots;
        out.mask_bytes = mask_bytes;

        const uint8_t *p = body.data() + header_len;

        out.video_mask.assign(p, p + mask_bytes);
        p += mask_bytes;
        out.audio_mask.assign(p, p + mask_bytes);
        p += mask_bytes;
        out.telem_mask.assign(p, p + mask_bytes);

        return out;
    }

    static SliceMasks fetch_masks_via_multi(tp::TelemetryClient &client, uint8_t cam0, uint64_t t0_ms, uint64_t t1_ms, uint32_t slot_ms)
    {
        SliceMasks sm{};
        sm.t0_ms = t0_ms;
        sm.t1_ms = t1_ms;
        sm.slot_ms = slot_ms;
        sm.slots_count = (uint32_t)((t1_ms - t0_ms) / slot_ms);
        sm.mask_bytes = (sm.slots_count + 7u) / 8u;

        sm.video_mask.assign(sm.mask_bytes, 0);
        sm.audio_mask.assign(sm.mask_bytes, 0);
        sm.telem_mask.assign(sm.mask_bytes, 0);

        /*
         * IMPORTANT (must match daemon common.h):
         *   video streams:   0..19  (camera_id0)
         *   audio stream:    20
         *   CAN stream:      21
         *   GPS stream:      22
         *   SENSORS stream:  23
         *
         * MULTI reads raw_storage states "as-is" (no +1 mapping in daemon).
         */
        const uint16_t sid_video = (uint16_t)cam0; /* 0..19 */
        const uint16_t sid_audio = 20;             /* audio */
        const uint16_t sid_can = 21;               /* telem part */
        const uint16_t sid_gps = 22;               /* telem part */
        const uint16_t sid_sens = 23;              /* telem part */

        std::vector<uint16_t> ids = {sid_video, sid_audio, sid_can, sid_gps, sid_sens};
        const auto req = pack_tl_slice_multi((uint16_t)ids.size(), t0_ms, t1_ms, ids);

        auto [rh, body] = client.send_and_recv(req);
        if (rh.result_code != 0)
        {
            throw std::runtime_error("TL_SLICE_MULTI: daemon error rc=" + std::to_string(rh.result_code));
        }

        if (body.size() < sizeof(tp::TimelineSliceRespHeader))
        {
            throw std::runtime_error("TL_SLICE_MULTI: short body");
        }

        tp::TimelineSliceRespHeader sh{};
        std::memcpy(&sh, body.data(), sizeof(sh));

        const uint16_t n = sh.stream_count;
        const uint32_t bps = sh.bytes_per_stream;
        const uint32_t total = sh.total_bytes;

        const size_t expect = sizeof(tp::TimelineSliceRespHeader) + (size_t)total;
        if (body.size() < expect)
        {
            throw std::runtime_error("TL_SLICE_MULTI: body smaller than declared blob");
        }
        if (n != ids.size())
        {
            throw std::runtime_error("TL_SLICE_MULTI: stream_count mismatch");
        }

        const uint8_t *blob = body.data() + sizeof(tp::TimelineSliceRespHeader);

        auto stream_ptr = [&](uint32_t i) -> const uint8_t *
        {
            return blob + (size_t)i * (size_t)bps;
        };

        const uint8_t *st_video = stream_ptr(0);
        const uint8_t *st_audio = stream_ptr(1);
        const uint8_t *st_can = stream_ptr(2);
        const uint8_t *st_gps = stream_ptr(3);
        const uint8_t *st_sens = stream_ptr(4);

        for (uint32_t s = 0; s < sm.slots_count; ++s)
        {
            if (get2bits(st_video, s) != 0)
                mask_set(sm.video_mask.data(), s);

            if (get2bits(st_audio, s) != 0)
                mask_set(sm.audio_mask.data(), s);

            const uint8_t c = get2bits(st_can, s);
            const uint8_t g = get2bits(st_gps, s);
            const uint8_t z = get2bits(st_sens, s);
            if ((c | g | z) != 0)
                mask_set(sm.telem_mask.data(), s);
        }

        return sm;
    }

    // =================== FAST SINGLE-PASS H.265 EXPORT ===================

    // Segment descriptor for gap-filling: either a DATA segment (with annexb trim range)
    // or a GAP segment (black frames with NO SIGNAL overlay).
    struct FastSeg {
        bool     is_gap;
        double   trim_start;      // DATA: start in annexb PTS (seconds)
        double   trim_end;        // DATA: end in annexb PTS (seconds)
        double   duration;        // segment duration (seconds)
        uint64_t wall_start_ms;   // wall-clock time at segment start
    };

    // Compute DATA/GAP segments from timeline video mask.
    // Walks the 1-bit-per-slot mask, builds RLE runs, merges short gaps (RTP jitter),
    // and converts to FastSeg with cumulative annexb PTS offsets.
    static std::vector<FastSeg> compute_segments_from_mask(
        const SliceMasks& masks, uint64_t t0_ms, uint64_t t1_ms,
        double min_gap_sec = 0.5)
    {
        std::vector<FastSeg> segs;
        if (masks.video_mask.empty() || masks.slots_count == 0) return segs;

        const uint32_t slot_ms = masks.slot_ms;
        const uint32_t total = masks.slots_count;

        // Step 1: RLE — build runs of DATA (has_data=true) / GAP (has_data=false)
        struct Run { bool has_data; uint32_t start; uint32_t count; };
        std::vector<Run> runs;

        bool cur = mask_get(masks.video_mask.data(), 0);
        uint32_t run_start = 0;
        for (uint32_t s = 1; s <= total; ++s) {
            bool state = (s < total) ? mask_get(masks.video_mask.data(), s) : !cur;
            if (state != cur) {
                runs.push_back({cur, run_start, s - run_start});
                cur = state;
                run_start = s;
            }
        }

        // Step 2: Merge short GAPs (< min_gap_sec) into adjacent DATA runs.
        // Short gaps are typically RTP jitter, not real signal loss.
        uint32_t min_gap_slots = (uint32_t)(min_gap_sec * 1000.0 / slot_ms);
        if (min_gap_slots < 1) min_gap_slots = 1;

        std::vector<Run> merged;
        for (size_t i = 0; i < runs.size(); ++i) {
            if (!runs[i].has_data && runs[i].count < min_gap_slots) {
                // Short gap — merge with surrounding DATA
                if (!merged.empty() && merged.back().has_data) {
                    merged.back().count += runs[i].count;
                } else {
                    merged.push_back(runs[i]);
                    merged.back().has_data = true; // promote to data
                }
            } else {
                // Merge adjacent same-type runs
                if (!merged.empty() && merged.back().has_data == runs[i].has_data) {
                    merged.back().count += runs[i].count;
                } else {
                    merged.push_back(runs[i]);
                }
            }
        }

        // Step 3: Convert runs to FastSeg with cumulative annexb offset
        double video_offset = 0.0;
        for (const auto& r : merged) {
            double dur = (double)(r.count * slot_ms) / 1000.0;
            uint64_t wall = t0_ms + (uint64_t)r.start * slot_ms;

            FastSeg seg{};
            seg.wall_start_ms = wall;
            seg.duration = dur;

            if (r.has_data) {
                seg.is_gap = false;
                seg.trim_start = video_offset;
                seg.trim_end = video_offset + dur;
                video_offset += dur;
            } else {
                seg.is_gap = true;
                // video_offset does NOT advance — no frames in annexb for gaps
            }
            segs.push_back(seg);
        }

        return segs;
    }

    // Generate ASS subtitles with telemetry data for ffmpeg subtitles filter
    // Layout matches chunked mode OSD: right side, vertical blocks for GPS/CAN/SENS
    static bool generate_telemetry_ass(
        const std::string& ass_path,
        uint64_t t0_ms,
        uint64_t t1_ms,
        uint32_t fps,
        uint16_t camera_id,
        const TelemetryCache& telem,
        const SliceMasks* masks = nullptr)
    {
        std::ofstream out(ass_path);
        if (!out) return false;

        // ASS header - layout matches draw_telemetry_osd():
        // GPS at y=60, CAN at y=200, SENS at y=360, right side, white text
        // PlayResX/Y must match output resolution for pixel-accurate positioning
        out << "[Script Info]\n"
            << "Title: Telemetry OSD\n"
            << "ScriptType: v4.00+\n"
            << "PlayResX: 1280\n"
            << "PlayResY: 720\n"
            << "ScaledBorderAndShadow: yes\n\n"
            << "[V4+ Styles]\n"
            << "Format: Name, Fontname, Fontsize, PrimaryColour, SecondaryColour, OutlineColour, BackColour, "
            << "Bold, Italic, Underline, StrikeOut, ScaleX, ScaleY, Spacing, Angle, BorderStyle, Outline, Shadow, "
            << "Alignment, MarginL, MarginR, MarginV, Encoding\n"
            // Timestamp style (top-left, white text, black outline for visibility on any background)
            << "Style: Timestamp,Monospace,16,&H00FFFFFF,&H00000000,&H00000000,&H80000000,1,0,0,0,100,100,0,0,1,2,1,7,10,10,10,1\n"
            // GPS block style (right side, white text, bold, black outline)
            << "Style: GPS,Monospace,14,&H00FFFFFF,&H00000000,&H00000000,&H80000000,1,0,0,0,100,100,0,0,1,2,1,9,0,10,60,1\n"
            // CAN block style (right side, white text, bold, black outline)
            << "Style: CAN,Monospace,14,&H00FFFFFF,&H00000000,&H00000000,&H80000000,1,0,0,0,100,100,0,0,1,2,1,9,0,10,200,1\n"
            // SENS block style (right side, white text, bold, black outline)
            << "Style: SENS,Monospace,14,&H00FFFFFF,&H00000000,&H00000000,&H80000000,1,0,0,0,100,100,0,0,1,2,1,9,0,10,360,1\n"
            // Audio status style (right side, below SENS, y=480)
            << "Style: Audio,Monospace,14,&H00FFFFFF,&H00000000,&H00000000,&H80000000,1,0,0,0,100,100,0,0,1,2,1,9,0,10,480,1\n\n"
            << "[Events]\n"
            << "Format: Layer, Start, End, Style, Name, MarginL, MarginR, MarginV, Effect, Text\n";

        // Format time as H:MM:SS.cc (centiseconds for ASS)
        auto fmt_time = [](uint64_t ms) -> std::string {
            uint32_t cs = (ms % 1000) / 10;
            uint32_t sec = (ms / 1000) % 60;
            uint32_t min = (ms / 60000) % 60;
            uint32_t hr = ms / 3600000;
            char buf[32];
            snprintf(buf, sizeof(buf), "%u:%02u:%02u.%02u", hr, min, sec, cs);
            return buf;
        };

        // Track last valid values (same as draw_telemetry_osd)
        TelemSnapshot last_gps, last_can, last_sensors;
        bool has_any_gps = false, has_any_can = false, has_any_sensors = false;

        // Generate subtitle events — one per second with RLE batching.
        // Previous per-frame approach produced ~22,500 ASS events for 300s@15fps.
        // Per-second + RLE reduces to ~300-600 events, making libass ~15-40x faster.
        const uint64_t step_ms = 1000;  // 1 event per second
        uint64_t ev_ts = t0_ms;
        uint32_t no_telem_sec = 0;  // consecutive seconds without telemetry

        // RLE: pending events per block — extend end time when text is unchanged
        struct Pending { uint64_t rel_start = 0; uint64_t rel_end = 0; std::string text; };
        Pending pg, pc, ps, pa;  // gps, can, sens, audio

        auto flush = [&](Pending& p, const char* style) {
            if (!p.text.empty()) {
                out << "Dialogue: 0," << fmt_time(p.rel_start) << "," << fmt_time(p.rel_end)
                    << "," << style << ",,0,0,0,," << p.text << "\n";
                p.text.clear();
            }
        };
        auto emit = [&](Pending& p, uint64_t rs, uint64_t re, const std::string& txt, const char* style) {
            if (p.text == txt) {
                p.rel_end = re;  // extend existing event
            } else {
                flush(p, style);
                p = {rs, re, txt};
            }
        };

        while (ev_ts < t1_ms) {
            uint64_t ev_end = std::min(ev_ts + step_ms, t1_ms);
            uint64_t rel = ev_ts - t0_ms;
            uint64_t rel_e = ev_end - t0_ms;

            // Timestamp (top-left) — unique per second, written directly
            time_t ts_sec = ev_ts / 1000;
            struct tm tm_local;
            struct tm* tm_v = localtime_r(&ts_sec, &tm_local);
            char ts_buf[64];
            snprintf(ts_buf, sizeof(ts_buf), "cam%u %02d-%02d-%04d %02d:%02d:%02d",
                     camera_id + 1, tm_v->tm_mday, tm_v->tm_mon + 1, tm_v->tm_year + 1900,
                     tm_v->tm_hour, tm_v->tm_min, tm_v->tm_sec);
            out << "Dialogue: 0," << fmt_time(rel) << "," << fmt_time(rel_e)
                << ",Timestamp,,0,0,0,," << ts_buf << "\n";

            // Check masks for this second
            bool slot_has_telem = true;
            bool slot_has_audio = true;
            if (masks && masks->slots_count > 0) {
                uint32_t slot = (uint32_t)((ev_ts - t0_ms) / masks->slot_ms);
                if (slot >= masks->slots_count) slot = masks->slots_count - 1;
                slot_has_telem = mask_get(masks->telem_mask.data(), slot);
                slot_has_audio = mask_get(masks->audio_mask.data(), slot);
            }

            // Debounce telemetry (second-based)
            if (!slot_has_telem) { no_telem_sec++; } else { no_telem_sec = 0; }
            bool telem_no_signal = (no_telem_sec > 2);

            // Lookup telemetry and update last known values
            TelemSnapshot snap = telem.lookup(ev_ts);
            if (snap.gps_valid) { last_gps = snap; has_any_gps = true; }
            if (snap.can_valid) { last_can = snap; has_any_can = true; }
            if (snap.sensors_valid) { last_sensors = snap; has_any_sensors = true; }

            // GPS block
            std::string gps_txt;
            if (telem_no_signal) {
                gps_txt = "--- GPS ---\\NNo Signal";
            } else if (snap.gps_valid || has_any_gps) {
                const TelemSnapshot& src = snap.gps_valid ? snap : last_gps;
                std::ostringstream g;
                g << "--- GPS ---\\N" << std::fixed << std::setprecision(6)
                  << "Lat: " << src.lat << "\\N" << "Lon: " << src.lon << "\\N"
                  << std::setprecision(1)
                  << "Alt: " << src.alt << "m\\N"
                  << "Spd: " << src.speed << " km/h\\N"
                  << "Sat: " << (int)src.sats << " Fix: " << (int)src.fix;
                gps_txt = g.str();
            }
            if (!gps_txt.empty()) emit(pg, rel, rel_e, gps_txt, "GPS");
            else flush(pg, "GPS");

            // CAN block
            std::string can_txt;
            if (telem_no_signal) {
                can_txt = "--- CAN ---\\NNo Signal";
            } else if (snap.can_valid || has_any_can) {
                const TelemSnapshot& src = snap.can_valid ? snap : last_can;
                const char* turn = (src.turn_sig == 1) ? "LEFT" :
                                   (src.turn_sig == 2) ? "RIGHT" :
                                   (src.turn_sig == 3) ? "HAZARD" : "-";
                std::ostringstream c;
                c << "--- CAN ---\\N" << std::fixed << std::setprecision(0)
                  << "Spd: " << src.speed_kmh << " km/h\\N"
                  << "RPM: " << src.rpm << "  Thr: " << src.throttle_pct << "%\\N"
                  << "Cool: " << src.coolant_temp << " C  Oil: " << src.oil_temp << " C\\N"
                  << "Fuel: " << src.fuel_pct << "%  Brk: " << src.brake_pct << "%\\N"
                  << "Turn: " << turn << "  Door: " << (src.door_status ? "OPEN" : "CLOSED");
                can_txt = c.str();
            }
            if (!can_txt.empty()) emit(pc, rel, rel_e, can_txt, "CAN");
            else flush(pc, "CAN");

            // SENS block
            std::string sens_txt;
            if (telem_no_signal) {
                sens_txt = "--- SENS ---\\NNo Signal";
            } else if (snap.sensors_valid || has_any_sensors) {
                const TelemSnapshot& src = snap.sensors_valid ? snap : last_sensors;
                std::ostringstream s;
                s << "--- SENS ---\\N" << std::fixed << std::setprecision(1)
                  << "Temp: " << src.temp << " C\\N"
                  << "Hum: " << (int)src.humidity << " %\\N"
                  << "P: " << std::setprecision(0) << src.pressure << " hPa\\N" << std::setprecision(1)
                  << "Acc: " << src.ax << "/" << src.ay << "/" << src.az;
                sens_txt = s.str();
            }
            if (!sens_txt.empty()) emit(ps, rel, rel_e, sens_txt, "SENS");
            else flush(ps, "SENS");

            // Audio status
            std::string audio_txt;
            if (!slot_has_audio) audio_txt = "No Audio";
            if (!audio_txt.empty()) emit(pa, rel, rel_e, audio_txt, "Audio");
            else flush(pa, "Audio");

            ev_ts = ev_end;
        }
        // Flush remaining pending events
        flush(pg, "GPS"); flush(pc, "CAN"); flush(ps, "SENS"); flush(pa, "Audio");

        out.close();
        return true;
    }

    // Export video and audio from daemon, keeping both files
    // Returns: video path, audio path (empty if no audio), and export range actually used
    // detected_codec_out: "h264" or "h265" based on daemon's output file extension
    static bool tl_export_video_and_audio(
        tp::TelemetryClient &client,
        uint16_t camera_id0,
        uint64_t t0_ms,
        uint64_t t1_ms,
        const std::string &video_out_path,
        const std::string &audio_out_path,
        uint64_t *actual_start_ms_out = nullptr,
        uint64_t *actual_end_ms_out = nullptr,
        std::string *detected_codec_out = nullptr)
    {
        namespace fs = std::filesystem;

        const uint16_t cam1 = (uint16_t)(camera_id0 + 1u);

        fs::path outp(video_out_path);
        fs::path parent = outp.parent_path();
        if (parent.empty())
            parent = ".";

        const int pid = (int)::getpid();
        const std::string export_dir_name =
            std::string("export_") + std::to_string(t0_ms) + "_" + std::to_string(pid) +
            "_cam" + std::to_string((int)cam1);

        fs::path export_dir = parent / export_dir_name;

        std::error_code ec;
        fs::create_directories(export_dir, ec);
        if (ec) {
            std::cerr << "[TL-H265-FAST] cannot create export_dir=" << export_dir.string()
                      << " err=" << ec.message() << "\n";
            return false;
        }

        // Request export from daemon (skip sidecars — fast path doesn't use them)
        tp::ResponseHeader rh = client.export_video(t0_ms, t1_ms, (int)camera_id0,
                                                     export_dir.string(),
                                                     tp::EXPORT_FLAG_SKIP_SIDECARS);

        auto cleanup_export_dir = [&]() {
            std::error_code ec2;
            fs::remove_all(export_dir, ec2);
        };

        if (rh.result_code != 0) {
            std::cerr << "[TL-H265-FAST] export_video failed: cam0=" << (int)camera_id0
                      << " rc=" << rh.result_code << " range=[" << t0_ms << ".." << t1_ms << ")\n";
            cleanup_export_dir();
            return false;
        }

        // Find video file
        const int cam_file_id = (int)camera_id0;
        const std::string h265_name = std::string("camera_") + std::to_string(cam_file_id) + ".h265";
        const std::string h264_name = std::string("camera_") + std::to_string(cam_file_id) + ".h264";

        fs::path video_produced;
        fs::path audio_produced;

        std::cerr << "[TL-H265-FAST] Scanning export_dir: " << export_dir.string() << "\n";
        for (const auto& entry : fs::recursive_directory_iterator(export_dir, ec)) {
            if (ec) break;
            if (!entry.is_regular_file()) continue;
            std::string fname = entry.path().filename().string();
            auto fsize = fs::file_size(entry.path(), ec);
            std::cerr << "[TL-H265-FAST]   file: " << fname << " (" << (ec ? 0 : fsize) << " bytes)\n";
            ec.clear();
            if (fname == h265_name || fname == h265_name + ".tmp") {
                video_produced = entry.path();
                if (detected_codec_out) *detected_codec_out = "h265";
            } else if (fname == h264_name || fname == h264_name + ".tmp") {
                if (video_produced.empty()) video_produced = entry.path();
                if (detected_codec_out) *detected_codec_out = "h264";
            } else if (fname == "audio.pcm") {
                audio_produced = entry.path();
            }
        }

        if (video_produced.empty()) {
            std::cerr << "[TL-H265-FAST] no video file in " << export_dir.string() << "\n";
            cleanup_export_dir();
            return false;
        }

        // Move video (rename is O(1) on same filesystem, avoids ~23MB copy)
        fs::rename(video_produced, video_out_path, ec);
        if (ec) {
            // Fallback to copy if rename fails (cross-device)
            fs::copy_file(video_produced, video_out_path, fs::copy_options::overwrite_existing, ec);
            if (ec) {
                std::cerr << "[TL-H265-FAST] move/copy video failed: " << ec.message() << "\n";
                cleanup_export_dir();
                return false;
            }
        }

        // Move audio if present and non-empty
        if (!audio_produced.empty()) {
            auto audio_sz = fs::file_size(audio_produced, ec);
            if (!ec && audio_sz > 0) {
                fs::rename(audio_produced, audio_out_path, ec);
                if (ec) {
                    fs::copy_file(audio_produced, audio_out_path, fs::copy_options::overwrite_existing, ec);
                }
                if (ec) {
                    std::cerr << "[TL-H265-FAST] move/copy audio failed (non-fatal): " << ec.message() << "\n";
                } else {
                    std::cerr << "[TL-H265-FAST] audio moved: " << audio_sz << " bytes -> " << audio_out_path << "\n";
                }
            } else {
                std::cerr << "[TL-H265-FAST] audio.pcm found but empty (0 bytes) — daemon has no audio data\n";
            }
        } else {
            std::cerr << "[TL-H265-FAST] audio.pcm NOT found in export directory\n";
        }

        // Parse metadata.json to get actual exported time range
        if (actual_start_ms_out || actual_end_ms_out) {
            fs::path meta_path = export_dir / "metadata.json";
            std::ifstream mf(meta_path);
            if (mf) {
                // Simple JSON parse for actual_start_ms / actual_end_ms
                std::string line;
                while (std::getline(mf, line)) {
                    auto parse_field = [&](const char* key, uint64_t* out) {
                        if (!out) return;
                        auto pos = line.find(key);
                        if (pos == std::string::npos) return;
                        pos += std::strlen(key);
                        // skip to colon, then whitespace
                        pos = line.find(':', pos);
                        if (pos == std::string::npos) return;
                        pos++;
                        while (pos < line.size() && (line[pos] == ' ' || line[pos] == '\t')) pos++;
                        *out = std::strtoull(line.c_str() + pos, nullptr, 10);
                    };
                    parse_field("\"actual_start_ms\"", actual_start_ms_out);
                    parse_field("\"actual_end_ms\"", actual_end_ms_out);
                }
            }
        }

        cleanup_export_dir();
        return true;
    }

    // Fast single-pass H.265 export using FFmpeg with VAAPI
    // Eliminates per-chunk IPC and subprocess overhead
    static int run_tl_h265_fast(
        const TlMjpegOptions& opt,
        tp::TelemetryClient& client)
    {
        namespace fs = std::filesystem;
        const auto t_wall0 = std::chrono::steady_clock::now();

        // Create temp directory
        fs::create_directories(opt.tmp_dir);

        // Probe VAAPI encoder: prefer hevc_vaapi, fallback to h264_vaapi
        std::string vaapi_enc = "hevc_vaapi";
        {
            std::string probe = std::string("ffmpeg -nostdin -hide_banner -loglevel error -vaapi_device ") +
                                g_cfg->vaapi_device +
                                " -f lavfi -i nullsrc=s=256x256:d=0.01 -vf 'format=nv12,hwupload' "
                                "-c:v hevc_vaapi -f null - 2>/dev/null";
            if (std::system(probe.c_str()) != 0) {
                std::cerr << "[TL-H265-FAST] hevc_vaapi NOT available, trying h264_vaapi...\n";
                probe = std::string("ffmpeg -nostdin -hide_banner -loglevel error -vaapi_device ") +
                        g_cfg->vaapi_device +
                        " -f lavfi -i nullsrc=s=256x256:d=0.01 -vf 'format=nv12,hwupload' "
                        "-c:v h264_vaapi -f null - 2>/dev/null";
                if (std::system(probe.c_str()) == 0) {
                    vaapi_enc = "h264_vaapi";
                    std::cerr << "[TL-H265-FAST] Using h264_vaapi encoder\n";
                } else {
                    std::cerr << "[TL-H265-FAST] WARNING: no VAAPI encoder available, will fail\n";
                }
            }
        }

        // Fetch telemetry BEFORE video export (sequential, not async).
        // When mqtt_export_service runs the publisher thread, the daemon is under
        // constant IPC load.  Fetching telemetry first (uses the existing client
        // connection's socket path for a short-lived connection) avoids competing
        // with the heavy video export IPC that follows.
        TelemetryCache telem_prefetched;
        {
            std::cerr << "[TL-H265-FAST] Fetching telemetry...\n";
            try {
                tp::TelemetryClient tc(opt.socket_path);
                auto [hdr, data] = tc.get_telemetry_range(opt.t0_ms, opt.t1_ms, true, true, true);
                if (hdr.result_code == 0) {
                    telem_prefetched.load(data);
                    std::cerr << "[TL-H265-FAST] Telemetry loaded: gps=" << data.gps.size()
                              << " sensors=" << data.sensors.size()
                              << " can=" << data.can.size() << "\n";
                }
            } catch (const std::exception& e) {
                std::cerr << "[TL-H265-FAST] Telemetry fetch error: " << e.what()
                          << " (subtitles will have timestamps only)\n";
            }
        }

        // Fetch timeline masks to detect video/audio/telemetry gaps
        SliceMasks masks{};
        bool have_masks = false;
        {
            std::cerr << "[TL-H265-FAST] Fetching timeline masks...\n";
            try {
                tp::TelemetryClient mc(opt.socket_path);
                masks = fetch_masks_via_multi(mc, (uint8_t)opt.camera_id0,
                                               opt.t0_ms, opt.t1_ms, tp::TL_SLOT_MS);
                have_masks = (masks.slots_count > 0);
                if (have_masks) {
                    uint32_t v_pop = popcount_bits_range(masks.video_mask.data(), 0, masks.slots_count);
                    uint32_t a_pop = popcount_bits_range(masks.audio_mask.data(), 0, masks.slots_count);
                    uint32_t t_pop = popcount_bits_range(masks.telem_mask.data(), 0, masks.slots_count);
                    std::cerr << "[TL-H265-FAST] Masks: video=" << v_pop
                              << " audio=" << a_pop << " telem=" << t_pop
                              << " / " << masks.slots_count << " slots\n";
                }
            } catch (const std::exception& e) {
                std::cerr << "[TL-H265-FAST] Mask fetch failed: " << e.what()
                          << " (proceeding without gap detection)\n";
            }
        }

        // Step 1: Export entire video range (single daemon IPC)
        // Include preroll for keyframe, will trim output later
        {
            auto now_tp = std::chrono::system_clock::now();
            uint64_t now_ms = (uint64_t)std::chrono::duration_cast<std::chrono::milliseconds>(
                now_tp.time_since_epoch()).count();
            int64_t age_sec = (int64_t)(now_ms - opt.t1_ms) / 1000;
            std::cerr << "[TL-H265-FAST] Exporting video+audio range [" << opt.t0_ms << ".." << opt.t1_ms << ")"
                      << " now=" << now_ms << " (interval ended " << age_sec << "s ago)\n";
        }

        // No preroll for daemon request: requesting data before the interval
        // triggers daemon's linear scan fallback (~60s wasted) when the ring buffer
        // has no data before opt.t0_ms. FFmpeg handles initial keyframe-less frames
        // gracefully with -err_detect ignore_err (1-2 frames of minor artifacts).
        uint32_t preroll_ms = 0;
        uint64_t exp_t0 = opt.t0_ms;
        uint64_t exp_t1 = opt.t1_ms;

        // Clip export end to current time — avoid asking daemon for future data
        // (causes recv timeout). Gap-filling will handle the missing tail.
        {
            auto now_clip = std::chrono::system_clock::now();
            uint64_t now_clip_ms = (uint64_t)std::chrono::duration_cast<std::chrono::milliseconds>(
                now_clip.time_since_epoch()).count();
            if (exp_t1 > now_clip_ms) {
                uint64_t safe_end = (now_clip_ms > 2000) ? (now_clip_ms - 2000) : now_clip_ms;
                if (safe_end > exp_t0) {
                    std::cerr << "[TL-H265-FAST] Clipping exp_t1: " << exp_t1
                              << " -> " << safe_end << " (end was "
                              << (exp_t1 - now_clip_ms) / 1000 << "s in future)\n";
                    exp_t1 = safe_end;
                }
            }
        }

        fs::path annexb_path = fs::path(opt.tmp_dir) / "full_export.annexb";
        fs::path audio_path = fs::path(opt.tmp_dir) / "audio.pcm";

        // Narrow daemon request to mask-based video range.
        // Avoids scanning empty ring buffer slots — major speedup when
        // video covers only a fraction of the requested interval.
        if (have_masks && masks.slots_count > 0 && masks.slot_ms > 0) {
            uint32_t first_v = masks.slots_count, last_v = 0;
            for (uint32_t s = 0; s < masks.slots_count; s++) {
                if (mask_get(masks.video_mask.data(), s)) {
                    if (s < first_v) first_v = s;
                    last_v = s;
                }
            }
            if (first_v < masks.slots_count) {
                uint64_t vid_start = opt.t0_ms + (uint64_t)first_v * masks.slot_ms;
                uint64_t vid_end   = opt.t0_ms + (uint64_t)(last_v + 1) * masks.slot_ms;
                uint64_t narrow_t0 = (vid_start > preroll_ms) ? (vid_start - preroll_ms) : 0;
                uint64_t narrow_t1 = vid_end;

                if (narrow_t0 > exp_t0 || narrow_t1 < exp_t1) {
                    std::cerr << "[TL-H265-FAST] Narrowing daemon request by mask: "
                              << (exp_t1 - exp_t0) / 1000 << "s -> "
                              << (std::min(exp_t1, narrow_t1) - std::max(exp_t0, narrow_t0)) / 1000 << "s\n";
                    if (narrow_t0 > exp_t0) exp_t0 = narrow_t0;
                    if (narrow_t1 < exp_t1) exp_t1 = narrow_t1;
                }
            }
        }

        uint64_t actual_start_ms = exp_t0;
        uint64_t actual_end_ms = exp_t1;
        std::string daemon_codec; // "h264" or "h265" from daemon's file extension

        // Skip daemon IPC when no video data exists (avoids ~7s hang from 3 retries)
        bool skip_daemon_export = false;
        if (have_masks) {
            uint32_t v_pop = popcount_bits_range(masks.video_mask.data(), 0, masks.slots_count);
            if (v_pop == 0) {
                std::cerr << "[TL-H265-FAST] Masks show 0 video — skipping daemon export\n";
                skip_daemon_export = true;
            }
        }
        if (!skip_daemon_export) {
            auto now_check = std::chrono::system_clock::now();
            uint64_t now_check_ms = (uint64_t)std::chrono::duration_cast<std::chrono::milliseconds>(
                now_check.time_since_epoch()).count();
            if (exp_t0 > now_check_ms) {
                std::cerr << "[TL-H265-FAST] Entire interval in future — skipping daemon export\n";
                skip_daemon_export = true;
            }
        }

        bool force_all_gap = false;
        bool export_ok = false;
        long long exp_ms = 0;

        if (!skip_daemon_export) {
            auto exp_start = std::chrono::steady_clock::now();
            export_ok = tl_export_video_and_audio(client, opt.camera_id0, exp_t0, exp_t1,
                                                    annexb_path.string(), audio_path.string(),
                                                    &actual_start_ms, &actual_end_ms,
                                                    &daemon_codec);

            auto exp_t = std::chrono::steady_clock::now();
            auto call1_ms = std::chrono::duration_cast<std::chrono::milliseconds>(exp_t - exp_start).count();

            // If failing, retry with 1s delay — daemon index may lag for very recent data
            if (!export_ok) {
                std::cerr << "[TL-H265-FAST] Export failed (" << call1_ms << "ms). Retrying after 1s...\n";
                std::this_thread::sleep_for(std::chrono::seconds(1));
                actual_start_ms = exp_t0;
                actual_end_ms = exp_t1;
                export_ok = tl_export_video_and_audio(client, opt.camera_id0, exp_t0, exp_t1,
                                                       annexb_path.string(), audio_path.string(),
                                                       &actual_start_ms, &actual_end_ms,
                                                       &daemon_codec);
            }

            auto exp_end = std::chrono::steady_clock::now();
            exp_ms = std::chrono::duration_cast<std::chrono::milliseconds>(exp_end - exp_start).count();
            std::cerr << "[TL-H265-FAST] Daemon export: " << exp_ms << "ms"
                      << (export_ok ? "" : " (FAILED)") << "\n";

            if (!export_ok) {
                if (have_masks) {
                    std::cerr << "[TL-H265-FAST] Video export failed, but masks available — generating NO SIGNAL output\n";
                    force_all_gap = true;
                } else {
                    std::cerr << "[TL-H265-FAST] ERROR: video export failed after retries\n";
                    std::error_code ec_exp;
                    fs::remove_all(opt.tmp_dir, ec_exp);
                    return 1;
                }
            }
        } else {
            force_all_gap = true;
        }

        std::uintmax_t file_size = 0;
        uint64_t actual_span_ms = 0;
        std::string input_format;

        if (!force_all_gap) {
            file_size = fs::file_size(annexb_path);
            if (export_debug_enabled()) std::cerr << "[TL-H265-FAST] Export done: " << (file_size / 1024.0 / 1024.0) << "MB in " << exp_ms << "ms\n";

            // Check if daemon returned less data than requested
            actual_span_ms = (actual_end_ms > actual_start_ms) ? (actual_end_ms - actual_start_ms) : 0;
            uint64_t requested_span_ms = exp_t1 - exp_t0;
            if (actual_span_ms > 0 && actual_span_ms < requested_span_ms) {
                std::cerr << "[TL-H265-FAST] WARNING: daemon exported " << actual_span_ms
                          << "ms of video (requested " << requested_span_ms << "ms)\n";
            }

            // A/V sync diagnostic: show key timestamps to verify alignment
            if (export_debug_enabled()) {
                int64_t video_audio_offset = (int64_t)actual_start_ms - (int64_t)exp_t0;
                std::cerr << "[TL-H265-FAST] A/V sync diagnostic:\n"
                          << "  export range : [" << exp_t0 << " .. " << exp_t1 << "] ("
                          << requested_span_ms << "ms, preroll=" << preroll_ms << "ms)\n"
                          << "  video actual : [" << actual_start_ms << " .. " << actual_end_ms << "] ("
                          << actual_span_ms << "ms)\n"
                          << "  user range   : [" << opt.t0_ms << " .. " << opt.t1_ms << "] ("
                          << (opt.t1_ms - opt.t0_ms) << "ms)\n"
                          << "  video-audio offset: " << video_audio_offset << "ms"
                          << (std::abs(video_audio_offset) > 1000 ? " <<< SIGNIFICANT" : " (OK)") << "\n";
            }

            // Detect codec: use daemon's file extension (reliable), fallback to NAL scan
            if (!daemon_codec.empty()) {
                input_format = (daemon_codec == "h265") ? "hevc" : "h264";
            } else {
                input_format = detect_annexb_codec_file(annexb_path.string());
            }
        }

        // Get source camera fps from config (all cameras are 15fps).
        // Raw annexb has no timestamps — FFmpeg would default to 25fps without -framerate.
        // We pass -framerate matching the real camera fps so FFmpeg assigns correct PTS.
        int source_fps = (int)opt.output_fps;  // default from TL_EXPORT_DEFAULT_OUTPUT_FPS = 15
        {
            const auto* cam_cfg = emitter_cam_cfg(opt.camera_id0 + 1);
            if (cam_cfg) source_fps = cam_cfg->fps;
        }
        std::cerr << "[TL-H265-FAST] source_fps=" << source_fps
                  << " output_fps=" << opt.output_fps
                  << " format=" << input_format << "\n";

        // Check if audio was exported
        bool have_audio = false;
        std::uintmax_t audio_size = 0;
        {
            std::error_code ec;
            audio_size = fs::file_size(audio_path, ec);
            have_audio = !ec && audio_size > 0;
        }
        if (have_audio) {
            // 48000 Hz × 2 channels × 2 bytes = 192000 bytes/sec
            double audio_dur_sec = (double)audio_size / 192000.0;
            double expected_dur_sec = (double)(exp_t1 - exp_t0) / 1000.0;
            std::cerr << "[TL-H265-FAST] Audio: " << (audio_size / 1024.0) << " KB"
                      << " (" << std::fixed << std::setprecision(1) << audio_dur_sec << "s"
                      << " / expected " << expected_dur_sec << "s)\n";

            // Diagnostic: check if audio PCM has non-zero content
            {
                std::ifstream af(audio_path.string(), std::ios::binary);
                if (af) {
                    const size_t check_bytes = std::min((std::uintmax_t)(192000 * 2), audio_size); // first 2 sec
                    std::vector<uint8_t> buf(check_bytes);
                    af.read(reinterpret_cast<char*>(buf.data()), check_bytes);
                    size_t actually_read = af.gcount();
                    size_t nonzero = 0;
                    int16_t max_abs = 0;
                    for (size_t i = 0; i + 1 < actually_read; i += 2) {
                        int16_t sample = (int16_t)(buf[i] | (buf[i+1] << 8));
                        if (sample != 0) nonzero++;
                        int16_t a = (sample < 0) ? -sample : sample;
                        if (a > max_abs) max_abs = a;
                    }
                    size_t total_samples = actually_read / 2;
                    if (export_debug_enabled()) {
                        std::cerr << "[TL-H265-FAST] Audio PCM diagnostic: checked " << actually_read << " bytes ("
                                  << total_samples << " samples), nonzero=" << nonzero
                                  << " (" << (total_samples > 0 ? (100.0 * nonzero / total_samples) : 0.0) << "%)"
                                  << " max_abs=" << max_abs << "\n";
                    }
                    if (nonzero == 0) {
                        std::cerr << "[TL-H265-FAST] WARNING: audio.pcm is ALL ZEROS — daemon audio capture may not be working!\n";
                    }
                }
            }
        } else {
            std::cerr << "[TL-H265-FAST] No audio data available\n";
        }

        // Step 2: Use pre-fetched telemetry (loaded before video export)
        g_telem_cache = std::make_shared<TelemetryCache>(telem_prefetched);

        // Step 3: Generate ASS subtitles
        fs::path ass_path = fs::path(opt.tmp_dir) / "telemetry.ass";
        std::cerr << "[TL-H265-FAST] Generating subtitles...\n";

        if (!generate_telemetry_ass(ass_path.string(), opt.t0_ms, opt.t1_ms, opt.output_fps, opt.camera_id0, telem_prefetched, have_masks ? &masks : nullptr)) {
            std::cerr << "[TL-H265-FAST] ERROR: subtitle generation failed\n";
            std::error_code ec_sub;
            fs::remove_all(opt.tmp_dir, ec_sub);
            return 1;
        }

        // Step 3.5: Compute video segments (DATA/GAP) from timeline masks
        std::vector<FastSeg> segs;
        bool has_gaps = force_all_gap;
        if (force_all_gap) {
            // Daemon export failed entirely — treat as 100% gap
            FastSeg gap{};
            gap.is_gap = true;
            gap.duration = (double)(opt.t1_ms - opt.t0_ms) / 1000.0;
            gap.wall_start_ms = opt.t0_ms;
            segs.push_back(gap);
        } else if (have_masks) {
            segs = compute_segments_from_mask(masks, opt.t0_ms, opt.t1_ms);
            for (const auto& s : segs) {
                if (s.is_gap) { has_gaps = true; break; }
            }
            if (has_gaps) {
                int n_data = 0, n_gap = 0;
                double data_dur = 0, gap_dur = 0;
                for (const auto& s : segs) {
                    if (s.is_gap) { n_gap++; gap_dur += s.duration; }
                    else { n_data++; data_dur += s.duration; }
                }
                std::cerr << "[TL-H265-FAST] Gap filling: " << n_data << " data segments ("
                          << std::fixed << std::setprecision(1) << data_dur << "s), "
                          << n_gap << " gaps (" << gap_dur << "s)\n";

                // Safeguard: too many segments → skip gap filling
                if (segs.size() > 200) {
                    std::cerr << "[TL-H265-FAST] Too many segments (" << segs.size()
                              << "), skipping gap filling\n";
                    has_gaps = false;
                    segs.clear();
                }
            }
        }

        // Step 3.6: Clamp DATA segments to actual annexb duration.
        // Masks may over-report video (stale ring buffer index) — trim+setpts
        // on non-existent data produces 0 frames, freezing the last frame.
        // Fix: cap total DATA to available video, convert excess to GAP.
        if (!force_all_gap && actual_span_ms > 0) {
            double avail_sec = std::max(0.0,
                (double)actual_span_ms / 1000.0 - (double)preroll_ms / 1000.0);
            double requested_sec = (double)(opt.t1_ms - opt.t0_ms) / 1000.0;

            double total_data = 0;
            if (segs.empty()) {
                total_data = requested_sec;  // no segments = implicit full DATA
            } else {
                for (const auto& s : segs) {
                    if (!s.is_gap) total_data += s.duration;
                }
            }

            if (total_data > avail_sec + 0.5) {
                if (segs.empty() || !has_gaps) {
                    // No mask gaps (or no segs): synthesize DATA + tail GAP
                    segs.clear();
                    FastSeg d{};
                    d.is_gap = false;
                    d.duration = avail_sec;
                    d.trim_start = 0;
                    d.trim_end = avail_sec;
                    d.wall_start_ms = opt.t0_ms;
                    segs.push_back(d);

                    FastSeg g{};
                    g.is_gap = true;
                    g.duration = requested_sec - avail_sec;
                    g.wall_start_ms = opt.t0_ms + (uint64_t)(avail_sec * 1000);
                    segs.push_back(g);
                } else {
                    // Mask-based segments exist — walk them, capping DATA
                    std::vector<FastSeg> fixed;
                    double video_left = avail_sec;
                    for (const auto& s : segs) {
                        if (s.is_gap) {
                            fixed.push_back(s);
                        } else if (video_left >= s.duration) {
                            fixed.push_back(s);
                            video_left -= s.duration;
                        } else if (video_left > 0.1) {
                            // Partial: truncate DATA, add GAP for remainder
                            FastSeg partial = s;
                            partial.duration = video_left;
                            partial.trim_end = partial.trim_start + video_left;
                            fixed.push_back(partial);

                            FastSeg tail{};
                            tail.is_gap = true;
                            tail.duration = s.duration - video_left;
                            tail.wall_start_ms = s.wall_start_ms + (uint64_t)(video_left * 1000);
                            fixed.push_back(tail);
                            video_left = 0;
                        } else {
                            // No video left — entire DATA becomes GAP
                            FastSeg gap = s;
                            gap.is_gap = true;
                            fixed.push_back(gap);
                        }
                    }
                    segs = fixed;
                }
                has_gaps = true;

                double new_data = 0, new_gap = 0;
                for (const auto& s : segs) {
                    if (s.is_gap) new_gap += s.duration;
                    else new_data += s.duration;
                }
                std::cerr << "[TL-H265-FAST] Clamped DATA to annexb: "
                          << std::fixed << std::setprecision(1)
                          << new_data << "s data + " << new_gap << "s gap"
                          << " (annexb=" << avail_sec << "s)\n";
            }
        }

        // Step 3.7: Trim dirty frames at DATA→GAP boundaries.
        // When a camera stream disconnects, the last ~1-2s in the ring buffer
        // contain incomplete H.265 GOPs (missing reference frames). FFmpeg
        // decodes these as visual artifacts. Trim the tail of each DATA segment
        // that precedes a GAP, converting those dirty frames into GAP (NO SIGNAL).
        if (has_gaps && segs.size() >= 2) {
            const double dirty_margin_sec = 5.0;  // incomplete GOPs after stream disconnect
            double trimmed_total = 0;
            for (size_t i = 0; i + 1 < segs.size(); i++) {
                if (!segs[i].is_gap && segs[i + 1].is_gap) {
                    if (segs[i].duration <= dirty_margin_sec + 0.5) {
                        // Very short DATA before GAP — convert entirely to GAP
                        trimmed_total += segs[i].duration;
                        segs[i + 1].duration += segs[i].duration;
                        segs[i + 1].wall_start_ms = segs[i].wall_start_ms;
                        segs[i].is_gap = true;
                        segs[i].duration = 0;  // will be removed below
                    } else {
                        trimmed_total += dirty_margin_sec;
                        segs[i].duration -= dirty_margin_sec;
                        segs[i].trim_end -= dirty_margin_sec;
                        segs[i + 1].duration += dirty_margin_sec;
                        segs[i + 1].wall_start_ms -= (uint64_t)(dirty_margin_sec * 1000);
                    }
                }
            }
            // Remove zero-duration segments
            segs.erase(std::remove_if(segs.begin(), segs.end(),
                [](const FastSeg& s) { return s.duration < 0.01; }), segs.end());
            if (trimmed_total > 0.01) {
                std::cerr << "[TL-H265-FAST] Trimmed " << std::fixed << std::setprecision(1)
                          << trimmed_total << "s of dirty frames at DATA→GAP boundaries\n";
            }
        }

        // Step 4: Single FFmpeg pass with VAAPI + audio

        // Audio boost: internal mic with ALSA capture at max gives ~-18dB raw.
        // Default 0 dB (no boost) — signal already audible, avoids clipping.
        // Override with TL_AUDIO_BOOST_DB env to add boost if needed.
        int audio_boost_db = 0;
        {
            const char* boost_env = std::getenv("TL_AUDIO_BOOST_DB");
            if (boost_env) audio_boost_db = std::atoi(boost_env);
        }
        // Build audio filter chain: volume boost + pad with silence
        std::string af_chain;
        if (audio_boost_db > 0) {
            af_chain = "volume=" + std::to_string(audio_boost_db) + "dB,apad";
        } else {
            af_chain = "apad";
        }

        // All paths now burn ASS subtitles into video pixels (no soft subs).
        // TL_BURN_SUBS=1: alternative CPU decode + libass pipeline (same result, different decode strategy).
        const bool burn_subs = tl_env_flag_true("TL_BURN_SUBS");
        std::cerr << "[TL-H265-FAST] Encoding: VAAPI encode"
                  << (burn_subs ? " + burn-in subs" : " + soft subs")
                  << (have_audio ? " + audio" : "")
                  << (have_audio && audio_boost_db > 0 ? " (boost +" + std::to_string(audio_boost_db) + "dB)" : "")
                  << "...\n";

        // Calculate timing: A/V alignment + preroll offset + output duration.
        //
        // Audio PCM starts from time exp_t0 (padded with silence to first chunk).
        // Video annexb starts from time actual_start_ms (first video chunk found).
        // Both get PTS=0 in FFmpeg. If actual_start_ms != exp_t0, the streams are
        // misaligned: we use -itsoffset on audio to shift it, then a global -ss
        // to skip to opt.t0_ms in both streams.
        //
        // Video PTS 0 → real time actual_start_ms
        // Audio PTS 0 → real time exp_t0
        // We want output second 0 → real time opt.t0_ms
        //   video skip = (opt.t0_ms - actual_start_ms) / 1000
        //   audio skip = (opt.t0_ms - exp_t0) / 1000 = preroll_ms / 1000
        // To use a single -ss, shift audio by (exp_t0 - actual_start_ms) so that
        // audio also needs the same skip as video.

        double requested_sec = (double)(opt.t1_ms - opt.t0_ms) / 1000.0;
        double preroll_sec = (double)preroll_ms / 1000.0;

        // Audio-video alignment: compute itsoffset and effective -ss
        double audio_itsoffset_sec = 0.0;
        double ss_sec = preroll_sec;

        if (actual_start_ms < exp_t0 && actual_start_ms > 0) {
            // Video contains extra data from BEFORE the requested range.
            // This is the main sync bug: without correction, audio would be
            // ahead of video by (exp_t0 - actual_start_ms) milliseconds.
            audio_itsoffset_sec = (double)(exp_t0 - actual_start_ms) / 1000.0;
            ss_sec = (double)(opt.t0_ms - actual_start_ms) / 1000.0;
            std::cerr << "[TL-H265-FAST] A/V FIX: video starts " << std::fixed << std::setprecision(1)
                      << audio_itsoffset_sec << "s before audio. "
                      << "itsoffset=" << audio_itsoffset_sec << "s, ss=" << ss_sec << "s\n";
        } else if (actual_start_ms > exp_t0 + preroll_ms + 1000) {
            // Video starts significantly AFTER the preroll range.
            // Reduce ss to avoid skipping past the available video.
            ss_sec = std::max(0.0, (double)((int64_t)opt.t0_ms - (int64_t)actual_start_ms) / 1000.0);
            // Audio still needs to skip more to align with the later video start
            double audio_excess = preroll_sec - ss_sec;
            if (audio_excess > 0.1) {
                // Negative itsoffset: shift audio backwards (start earlier in timeline)
                audio_itsoffset_sec = -(double)(actual_start_ms - exp_t0) / 1000.0;
            }
            std::cerr << "[TL-H265-FAST] A/V FIX: video starts " << std::fixed << std::setprecision(1)
                      << (double)(actual_start_ms - exp_t0) / 1000.0 << "s after exp_t0. "
                      << "itsoffset=" << audio_itsoffset_sec << "s, ss=" << ss_sec << "s\n";
        }

        // Compute output duration.
        // NEVER cap to available video length — when daemon returns less video
        // than requested (ring buffer overwrites, RTP gaps), the video track
        // ends early while audio continues via apad. The user hears the full
        // audio including events (claps) near the end of the interval.
        //
        // When video starts LATE (actual_start_ms > t0_ms), we also need to
        // ensure the output END aligns with t1_ms. In that case, the output
        // starts at actual_start_ms and should run until t1_ms, not t0_ms+requested.
        double video_avail_sec = (actual_span_ms > 0)
            ? std::max(0.0, (double)actual_span_ms / 1000.0 - ss_sec)
            : requested_sec;

        double duration_sec;
        if (actual_start_ms > opt.t0_ms && ss_sec < 0.01) {
            // Video starts late — output from actual_start_ms to t1_ms.
            // This preserves the END of the interval (where claps are).
            duration_sec = (double)((int64_t)opt.t1_ms - (int64_t)actual_start_ms) / 1000.0;
            if (duration_sec < 1.0) duration_sec = requested_sec; // fallback
            std::cerr << "[TL-H265-FAST] Video starts " << std::fixed << std::setprecision(1)
                      << (double)(actual_start_ms - opt.t0_ms) / 1000.0 << "s late."
                      << " Output covers [actual_start.." << opt.t1_ms << "] = "
                      << duration_sec << "s (preserving end of interval).\n";
        } else {
            duration_sec = requested_sec;
        }

        if (video_avail_sec < duration_sec && !has_gaps) {
            std::cerr << "[TL-H265-FAST] Video shorter than output: "
                      << std::fixed << std::setprecision(1) << video_avail_sec << "s available"
                      << " vs " << duration_sec << "s output."
                      << (has_gaps ? " Gaps will be filled with NO SIGNAL." : " Video will freeze at end, audio continues.")
                      << "\n";
        }

        // ====== GAP-FILLING PATH: filter_complex with trim+concat ======
        // When timeline masks show gaps, build a complex FFmpeg command that
        // trims the annexb into DATA segments and inserts black frames for GAPs.
        if (has_gaps) {
            // Adjust segment trim offsets for preroll
            double preroll_offset = std::max(0.0, (double)((int64_t)opt.t0_ms - (int64_t)actual_start_ms) / 1000.0);
            for (auto& s : segs) {
                if (!s.is_gap) {
                    s.trim_start += preroll_offset;
                    s.trim_end   += preroll_offset;
                }
            }

            // Correct total duration to match requested interval exactly
            {
                double sum = 0;
                for (const auto& s : segs) sum += s.duration;
                double diff = requested_sec - sum;
                if (std::abs(diff) > 0.001 && !segs.empty()) {
                    segs.back().duration += diff;
                    if (!segs.back().is_gap)
                        segs.back().trim_end += diff;
                }
            }

            // Check if ALL segments are gaps (no video at all)
            bool all_gap = true;
            for (const auto& s : segs) {
                if (!s.is_gap) { all_gap = false; break; }
            }

            std::ostringstream cmd;
            cmd << std::fixed << std::setprecision(3);

            if (all_gap) {
                // 100% gap: generate full-duration black frames from lavfi
                std::cerr << "[TL-H265-FAST] 100% gap — generating full NO SIGNAL output\n";
                cmd << "ffmpeg -nostdin -y -hide_banner -loglevel warning "
                    << "-f lavfi -i \"color=c=black:s=" << opt.frame_w << "x" << opt.frame_h
                    << ":r=" << opt.output_fps << ":d=" << requested_sec << "\" "
                    << "-f lavfi -i \"anullsrc=r=48000:cl=stereo\" "
                    << "-t " << requested_sec << " "
                    << "-vaapi_device " << g_cfg->vaapi_device << " "
                    << "-vf \"drawtext=fontfile=/usr/share/fonts/truetype/dejavu/DejaVuSansMono.ttf"
                    << ":fontcolor=white:fontsize=48:x=(w-tw)/2:y=(h-th)/2:text='NO VIDEO SIGNAL',"
                    << "subtitles='" << ass_path.string() << "',"
                    << "format=nv12,hwupload\" "
                    << "-c:v " << vaapi_enc << " -qp " << opt.crf << " "
                    << "-map 0:v -map 1:a "
                    << "-c:a libopus -b:a 64k "
                    << "-f matroska " << std::quoted(opt.out_path);
            } else {
                // Mixed DATA+GAP: build filter_complex
                cmd << "ffmpeg -nostdin -y -hide_banner -loglevel warning "
                    << "-err_detect ignore_err "
                    << "-skip_loop_filter all "
                    << "-framerate " << source_fps << " "
                    << "-f " << input_format << " "
                    << "-i " << std::quoted(annexb_path.string()) << " ";

                int next_input = 1;  // input 0 = video
                int audio_input = -1;
                if (have_audio) {
                    // Gap-fill audio alignment: concat video PTS 0 = opt.t0_ms.
                    // Audio PCM byte 0 = exp_t0. Align with -ss (skip preroll)
                    // or positive itsoffset (delay when audio starts late).
                    // NEVER use negative itsoffset here — it extends output duration.
                    double gf_audio_skip = 0.0;
                    double gf_audio_delay = 0.0;
                    if ((int64_t)exp_t0 < (int64_t)opt.t0_ms) {
                        gf_audio_skip = (double)(opt.t0_ms - exp_t0) / 1000.0;
                    } else if (exp_t0 > opt.t0_ms) {
                        gf_audio_delay = (double)(exp_t0 - opt.t0_ms) / 1000.0;
                    }
                    std::cerr << "[TL-H265-FAST] Gap-fill audio: exp_t0=" << exp_t0
                              << " opt.t0=" << opt.t0_ms
                              << " skip=" << gf_audio_skip << "s"
                              << " delay=" << gf_audio_delay << "s\n";
                    if (gf_audio_delay > 0.01) {
                        cmd << "-itsoffset " << gf_audio_delay << " ";
                    }
                    cmd << "-f s16le -ar 48000 -ac 2 ";
                    if (gf_audio_skip > 0.01) {
                        cmd << "-ss " << gf_audio_skip << " ";
                    }
                    cmd << "-i " << std::quoted(audio_path.string()) << " ";
                    audio_input = next_input++;
                }
                // ASS burned into video via subtitles filter in filter_complex

                cmd << "-t " << requested_sec << " "
                    << "-vaapi_device " << g_cfg->vaapi_device << " ";

                // Build filter_complex
                std::ostringstream fc;
                fc << std::fixed << std::setprecision(3);
                int seg_idx = 0;
                for (const auto& seg : segs) {
                    if (!seg.is_gap) {
                        fc << "[0:v]trim=start=" << seg.trim_start
                           << ":end=" << seg.trim_end
                           << ",setpts=PTS-STARTPTS[v" << seg_idx << "]; ";
                    } else {
                        fc << "color=c=black:s=" << opt.frame_w << "x" << opt.frame_h
                           << ":r=" << source_fps << ":d=" << seg.duration
                           << ",drawtext=fontfile=/usr/share/fonts/truetype/dejavu/DejaVuSansMono.ttf"
                           << "\\:fontcolor=white\\:fontsize=48\\:x=(w-tw)/2\\:y=(h-th)/2"
                           << "\\:text='NO VIDEO SIGNAL'"
                           << "[v" << seg_idx << "]; ";
                    }
                    seg_idx++;
                }

                // Concat
                for (int i = 0; i < seg_idx; i++) fc << "[v" << i << "]";
                fc << "concat=n=" << seg_idx << ":v=1:a=0[vcat]; ";

                // Apply fps conversion + format + hwupload
                fc << "[vcat]";
                if (source_fps != (int)opt.output_fps)
                    fc << "fps=" << opt.output_fps << ",";
                fc << "subtitles='" << ass_path.string() << "',";
                fc << "format=nv12,hwupload[vout]";

                cmd << "-filter_complex \"" << fc.str() << "\" "
                    << "-c:v " << vaapi_enc << " -qp " << opt.crf << " "
                    << "-map \"[vout]\" ";

                if (have_audio) {
                    cmd << "-map " << audio_input << ":a "
                        << "-af " << af_chain << " "
                        << "-c:a libopus -b:a 64k ";
                }
                cmd << "-f matroska " << std::quoted(opt.out_path);
            }

            std::cerr << "[TL-H265-FAST] cmd (gap-fill): " << cmd.str() << "\n";

            auto enc_start = std::chrono::steady_clock::now();
            int rc = std::system(cmd.str().c_str());
            auto enc_end = std::chrono::steady_clock::now();
            auto enc_ms = std::chrono::duration_cast<std::chrono::milliseconds>(enc_end - enc_start).count();

            const bool keep_tmp = tl_env_flag_true("TL_KEEP_TMP");
            if (rc != 0) {
                std::cerr << "[TL-H265-FAST] Gap-fill encode failed (rc=" << rc
                          << "), retrying without gap filling...\n";
                // Fall through to simple path below
                has_gaps = false;
            } else {
                if (!keep_tmp) {
                    std::error_code ec2;
                    fs::remove_all(opt.tmp_dir, ec2);
                }
                auto t_wall1 = std::chrono::steady_clock::now();
                auto wall_ms = std::chrono::duration_cast<std::chrono::milliseconds>(t_wall1 - t_wall0).count();
                double speed = requested_sec / (wall_ms / 1000.0);
                std::cerr << "[TL-H265-FAST] Done (gap-fill): "
                          << "encode=" << enc_ms << "ms "
                          << "total=" << wall_ms << "ms "
                          << "speed=" << std::fixed << std::setprecision(2) << speed << "x realtime\n";
                return 0;
            }
        }

        // ====== SIMPLE PATH (no gaps or gap-fill failed) ======

        std::ostringstream cmd;
        cmd << "ffmpeg -nostdin -y -hide_banner -loglevel warning "
            << "-err_detect ignore_err ";

        // Key timing decisions:
        // 1. -ss and -t as OUTPUT options (after all -i inputs).
        //    CRITICAL: raw HEVC annexb has no index/container — FFmpeg CANNOT seek
        //    in it with -ss as input option ("could not seek to position X").
        //    As output option, FFmpeg decodes all frames then trims output at -ss.
        // 2. -af apad: pads audio with silence when PCM data is shorter than video.
        //    Without this, FFmpeg stops at the end of the shorter (audio) stream,
        //    producing truncated output (e.g. 1:30 instead of 2:00).

        // Full VAAPI decode is opt-in (TL_FULL_HWACCEL=1). Default: software
        // decode + VAAPI encode — much faster on corrupted ring-buffer streams
        // because VAAPI decoder crashes on invalid NALs, wasting 5-10s on a
        // doomed first pass before falling back to software anyway.
        const bool full_vaapi = !burn_subs && tl_try_hwaccel()
                                && tl_env_flag_true("TL_FULL_HWACCEL");

        if (full_vaapi) {
            // Full VAAPI decode + encode (only for clean streams, opt-in)
            // hwdownload→subtitles→hwupload to burn ASS into video
            cmd << "-hwaccel vaapi "
                << "-hwaccel_device " << g_cfg->vaapi_device << " "
                << "-hwaccel_output_format vaapi "
                << "-framerate " << source_fps << " "
                << "-f " << input_format << " "
                << "-i " << std::quoted(annexb_path.string()) << " ";

            if (have_audio) {
                if (std::abs(audio_itsoffset_sec) > 0.01) {
                    cmd << "-itsoffset " << std::fixed << std::setprecision(3) << audio_itsoffset_sec << " ";
                }
                cmd << "-f s16le -ar 48000 -ac 2 "
                    << "-i " << std::quoted(audio_path.string()) << " ";
            }

            cmd << "-ss " << std::fixed << std::setprecision(3) << ss_sec << " "
                << "-t " << std::fixed << std::setprecision(3) << duration_sec << " ";
            {
                bool need_scale = ((int)opt.frame_w != 1280 || (int)opt.frame_h != 720);
                bool need_fps = (source_fps != (int)opt.output_fps);
                cmd << "-vf \"";
                if (need_scale) cmd << "scale_vaapi=" << opt.frame_w << ":" << opt.frame_h << ",";
                if (need_fps) cmd << "fps=" << opt.output_fps << ",";
                cmd << "hwdownload,format=nv12,"
                    << "subtitles='" << ass_path.string() << "',"
                    << "hwupload\" ";
            }
            cmd << "-c:v " << vaapi_enc << " -qp " << opt.crf << " ";

            cmd << "-map 0:v ";
            if (have_audio) {
                cmd << "-map 1:a ";
                cmd << "-af " << af_chain << " ";
                cmd << "-c:a libopus -b:a 64k ";
            }
            cmd << "-f matroska " << std::quoted(opt.out_path);

        } else if (!burn_subs) {
            // Default: software decode + VAAPI encode + burned-in ASS subtitles.
            // Software decoder handles NAL corruption gracefully with -err_detect ignore_err.
            // -skip_loop_filter all: skip deblocking → ~20-30% faster decode.
            cmd << "-skip_loop_filter all "
                << "-framerate " << source_fps << " "
                << "-f " << input_format << " "
                << "-i " << std::quoted(annexb_path.string()) << " ";

            if (have_audio) {
                if (std::abs(audio_itsoffset_sec) > 0.01) {
                    cmd << "-itsoffset " << std::fixed << std::setprecision(3) << audio_itsoffset_sec << " ";
                }
                cmd << "-f s16le -ar 48000 -ac 2 "
                    << "-i " << std::quoted(audio_path.string()) << " ";
            }

            cmd << "-ss " << std::fixed << std::setprecision(3) << ss_sec << " "
                << "-t " << std::fixed << std::setprecision(3) << duration_sec << " "
                << "-vaapi_device " << g_cfg->vaapi_device << " ";
            {
                bool need_scale = ((int)opt.frame_w != 1280 || (int)opt.frame_h != 720);
                bool need_fps = (source_fps != (int)opt.output_fps);
                cmd << "-vf \"";
                if (need_fps) cmd << "fps=" << opt.output_fps << ",";
                if (need_scale)
                    cmd << "scale=" << opt.frame_w << ":" << opt.frame_h << ":flags=fast_bilinear,";
                cmd << "subtitles='" << ass_path.string() << "',";
                cmd << "format=nv12,hwupload\" ";
            }
            cmd << "-c:v " << vaapi_enc << " -qp " << opt.crf << " ";

            cmd << "-map 0:v ";
            if (have_audio) {
                cmd << "-map 1:a ";
                cmd << "-af " << af_chain << " ";
                cmd << "-c:a libopus -b:a 64k ";
            }
            cmd << "-f matroska " << std::quoted(opt.out_path);

        } else {
            // Burn-in mode (TL_BURN_SUBS=1): CPU decode → libass subtitles → hwupload → VAAPI encode.
            // Slower than VAAPI pipeline (~3-4x RT vs ~5-9x RT) but subtitles are baked into video pixels.
            cmd << tl_ffmpeg_decode_opts()   // -skip_loop_filter, -threads
                << "-framerate " << source_fps << " "
                << "-f " << input_format << " "
                << "-i " << std::quoted(annexb_path.string()) << " ";

            if (have_audio) {
                if (std::abs(audio_itsoffset_sec) > 0.01) {
                    cmd << "-itsoffset " << std::fixed << std::setprecision(3) << audio_itsoffset_sec << " ";
                }
                cmd << "-f s16le -ar 48000 -ac 2 "
                    << "-i " << std::quoted(audio_path.string()) << " ";
            }

            cmd << "-ss " << std::fixed << std::setprecision(3) << ss_sec << " "
                << "-t " << std::fixed << std::setprecision(3) << duration_sec << " "
                << "-vaapi_device " << g_cfg->vaapi_device << " "
                << "-vf \"";
            // Only add scale/fps filters when input differs from output.
            // All cameras are 1280x720@15fps — skipping these saves CPU.
            if (source_fps != (int)opt.output_fps)
                cmd << "fps=" << opt.output_fps << ",";
            cmd << "subtitles='" << ass_path.string() << "',"
                << "format=nv12,hwupload\" "
                << "-c:v " << vaapi_enc << " -qp " << opt.crf << " ";

            if (have_audio) {
                cmd << "-map 0:v -map 1:a "
                    << "-af " << af_chain << " "
                    << "-c:a libopus -b:a 64k ";
            }

            cmd << "-f matroska " << std::quoted(opt.out_path);
        }

        std::cerr << "[TL-H265-FAST] cmd: " << cmd.str() << "\n";

        auto enc_start = std::chrono::steady_clock::now();
        int rc = std::system(cmd.str().c_str());
        auto enc_end = std::chrono::steady_clock::now();
        auto enc_ms = std::chrono::duration_cast<std::chrono::milliseconds>(enc_end - enc_start).count();

        // Cleanup helper — remove temp dir unless TL_KEEP_TMP is set
        const bool keep_tmp = tl_env_flag_true("TL_KEEP_TMP");
        auto cleanup_fast_tmp = [&]() {
            if (keep_tmp) {
                std::cerr << "[TL-H265-FAST] TL_KEEP_TMP=1: keeping " << opt.tmp_dir << "\n";
                return;
            }
            std::error_code ec2;
            fs::remove_all(opt.tmp_dir, ec2);
        };

        if (rc != 0 && full_vaapi) {
            // Full VAAPI decode failed on corrupted NALs — fall back to sw decode.
            std::cerr << "[TL-H265-FAST] VAAPI decode failed (rc=" << rc
                      << "), retrying with software decode + VAAPI encode...\n";

            std::ostringstream cmd2;
            cmd2 << "ffmpeg -nostdin -y -hide_banner -loglevel warning "
                 << "-err_detect ignore_err "
                 << "-skip_loop_filter all "
                 << "-framerate " << source_fps << " "
                 << "-f " << input_format << " "
                 << "-i " << std::quoted(annexb_path.string()) << " ";

            if (have_audio) {
                if (std::abs(audio_itsoffset_sec) > 0.01) {
                    cmd2 << "-itsoffset " << std::fixed << std::setprecision(3) << audio_itsoffset_sec << " ";
                }
                cmd2 << "-f s16le -ar 48000 -ac 2 "
                     << "-i " << std::quoted(audio_path.string()) << " ";
            }

            cmd2 << "-ss " << std::fixed << std::setprecision(3) << ss_sec << " "
                 << "-t " << std::fixed << std::setprecision(3) << duration_sec << " "
                 << "-vaapi_device " << g_cfg->vaapi_device << " "
                 << "-vf \"subtitles='" << ass_path.string() << "',format=nv12,hwupload\" "
                 << "-c:v " << vaapi_enc << " -qp " << opt.crf << " ";

            cmd2 << "-map 0:v ";
            if (have_audio) {
                cmd2 << "-map 1:a "
                     << "-af " << af_chain << " "
                     << "-c:a libopus -b:a 64k ";
            }
            cmd2 << "-f matroska " << std::quoted(opt.out_path);

            std::cerr << "[TL-H265-FAST] cmd (sw decode): " << cmd2.str() << "\n";

            auto enc2_start = std::chrono::steady_clock::now();
            rc = std::system(cmd2.str().c_str());
            auto enc2_end = std::chrono::steady_clock::now();
            enc_ms = std::chrono::duration_cast<std::chrono::milliseconds>(enc2_end - enc2_start).count();

            if (rc != 0) {
                std::cerr << "[TL-H265-FAST] ERROR: software decode also failed (rc=" << rc << ")\n";
                cleanup_fast_tmp();
                return 1;
            }

            std::cerr << "[TL-H265-FAST] Software decode + VAAPI encode succeeded\n";
        } else if (rc != 0) {
            std::cerr << "[TL-H265-FAST] ERROR: encode failed (rc=" << rc << ")\n";
            cleanup_fast_tmp();
            return 1;
        }

        cleanup_fast_tmp();

        auto t_wall1 = std::chrono::steady_clock::now();
        auto wall_ms = std::chrono::duration_cast<std::chrono::milliseconds>(t_wall1 - t_wall0).count();

        double speed = duration_sec / (wall_ms / 1000.0);

        std::cerr << "[TL-H265-FAST] Done: "
                  << "export=" << exp_ms << "ms "
                  << "encode=" << enc_ms << "ms "
                  << "total=" << wall_ms << "ms "
                  << "speed=" << std::fixed << std::setprecision(2) << speed << "x realtime\n";

        return 0;
    }

    // ---------------- main entry ----------------
    int run_tl_mjpeg(const TlMjpegOptions &opt_in)
    {
        // IMPORTANT: Initialize locale and warm up iostream facets BEFORE spawning threads.
        // This prevents race conditions in std::locale::operator= during ostringstream creation.
        // The warm-up forces all locale facets used by ostringstream to be initialized in main thread.
        static std::once_flag locale_init_flag;
        std::call_once(locale_init_flag, []() {
            std::locale::global(std::locale::classic());
            // Warm up all iostream facets that workers will use
            std::ostringstream warmup;
            warmup << "warmup" << 123 << std::setw(4) << std::setfill('0') << 42;
            warmup << std::quoted("/tmp/test.tmp");
        });

        TlMjpegOptions opt = opt_in;

        if (opt.t1_ms <= opt.t0_ms)
            throw std::runtime_error("tl-mjpeg: bad time range");
        if (((opt.t1_ms - opt.t0_ms) % tp::TL_SLOT_MS) != 0)
            throw std::runtime_error("tl-mjpeg: (t1-t0) must be multiple of TL_SLOT_MS");

        if (opt.chunk_ms == 0)
            opt.chunk_ms = tp::TL_EXPORT_DEFAULT_CHUNK_MS_fn();
        if (opt.chunk_ms < 200 || opt.chunk_ms > 10000)
            throw std::runtime_error("tl-mjpeg: chunk_ms must be 200..10000");

        if (opt.threads == 0)
            opt.threads = hw_threads_guess();
        if (opt.threads < 1)
            opt.threads = 1;

        if (opt.frame_w == 0 || opt.frame_h == 0)
            throw std::runtime_error("tl-mjpeg: frame_w/frame_h must be set");

        if (opt.out_path.empty())
            throw std::runtime_error("tl-mjpeg: --out <file.mjpeg> required");

        if (opt.tmp_dir.empty())
            opt.tmp_dir = opt.out_path + ".tmp";

        // FPS: use default from config (in production - get from RTSP server via daemon)
        if (opt.output_fps == 0)
            opt.output_fps = tp::TL_EXPORT_DEFAULT_OUTPUT_FPS_fn();
        if (opt.output_fps < 1 || opt.output_fps > 60)
            throw std::runtime_error("tl-mjpeg: output_fps must be 1..60");

        const bool is_fast_path =
            (opt.output_codec == OutputCodec::H265 || opt.output_codec == OutputCodec::H264) &&
            tl_env_flag_true("TL_H265_FAST");

        tp::TelemetryClient client(opt.socket_path);
        dbg_export_video_probe(client,
                               (uint16_t)opt.camera_id0,
                               opt.out_path,
                               opt.t0_ms,
                               opt.t1_ms);

        const auto t_wall0 = std::chrono::steady_clock::now();

        // =================== FAST SINGLE-PASS H.265 PATH ===================
        // Fast path fetches telemetry internally, concurrently with video export.
        if (is_fast_path) {
            int rc = run_tl_h265_fast(opt, client);
            if (rc == 0) {
                return 0;  // Fast path succeeded
            }
            std::cerr << "[TL-MJPEG] *** FAST PATH FAILED (rc=" << rc
                      << ") → falling back to SLOW chunked export! ***\n";
            // Fall through to normal chunked export
        }

        // Slow path: fetch telemetry (fast path does this internally via async)
        {
            try {
                auto [hdr, data] = client.get_telemetry_range(opt.t0_ms, opt.t1_ms, true, true, true);
                if (hdr.result_code == 0) {
                    TelemetryCache cache;
                    cache.load(data);
                    g_telem_cache = std::make_shared<TelemetryCache>(std::move(cache));
                    std::cerr << "[TL-MJPEG] Telemetry loaded: gps=" << data.gps.size()
                              << " sensors=" << data.sensors.size()
                              << " can=" << data.can.size() << "\n";
                }
            } catch (const std::exception& e) {
                std::cerr << "[TL-MJPEG] Telemetry fetch error: " << e.what() << "\n";
            }
        }

        // Fetch masks — only needed for slow chunked export path
        SliceMasks sm = fetch_masks_via_multi(client, (uint8_t)opt.camera_id0, opt.t0_ms, opt.t1_ms, tp::TL_SLOT_MS);
        std::cerr << "[TL-MJPEG][DBG] mask_popcount_total v/a/t="
                  << popcount_bits_range(sm.video_mask.data(), 0, sm.slots_count) << "/"
                  << popcount_bits_range(sm.audio_mask.data(), 0, sm.slots_count) << "/"
                  << popcount_bits_range(sm.telem_mask.data(), 0, sm.slots_count)
                  << "\n";

        std::cerr << "[TL-MJPEG][DBG] slice_range=[" << sm.t0_ms << ".." << sm.t1_ms
                  << ") slot_ms=" << sm.slot_ms
                  << " slots=" << sm.slots_count
                  << " mask_bytes=" << sm.mask_bytes
                  << "\n";
        // =================== END FAST PATH ===================

        // =================== SINGLE PRE-EXPORT PHASE ===================
        // Export the ENTIRE video range once (with preroll for keyframe).
        // This eliminates N daemon IPC calls -> 1 IPC call.
        PreExportedVideo pre_export;
        const uint32_t preroll_ms = 2000;  // Same preroll as per-chunk export

        if (tl_use_single_export()) {
            std::cerr << "[TL-MJPEG][PRE-EXPORT] Starting single video export...\n";

            // Calculate export range with preroll
            uint64_t exp_t0 = opt.t0_ms;
            if (exp_t0 > preroll_ms) {
                exp_t0 -= preroll_ms;
            } else {
                exp_t0 = 0;
            }
            uint64_t exp_t1 = opt.t1_ms + 500; // Small buffer at end

            // Create pre-export file path
            namespace fs = std::filesystem;
            fs::path pre_path = fs::path(opt.tmp_dir) / "pre_export_full.annexb";
            fs::create_directories(opt.tmp_dir);

            auto pre_start = std::chrono::steady_clock::now();

            // Export the entire range (also get actual_start_ms from metadata.json)
            uint64_t pre_actual_start = 0, pre_actual_end = 0;
            if (tl_export_video_to_file(client, (uint16_t)opt.camera_id0, exp_t0, exp_t1, pre_path.string(), 0,
                                        &pre_actual_start, &pre_actual_end)) {
                pre_export.path = pre_path.string();
                pre_export.export_t0_ms = exp_t0;
                pre_export.export_t1_ms = exp_t1;
                pre_export.actual_start_ms = pre_actual_start;
                pre_export.valid = true;

                auto pre_end = std::chrono::steady_clock::now();
                auto pre_ms_elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(pre_end - pre_start).count();

                // Get file size
                std::error_code ec;
                auto file_size = fs::file_size(pre_path, ec);

                std::cerr << "[TL-MJPEG][PRE-EXPORT] SUCCESS: "
                          << "range=[" << exp_t0 << ".." << exp_t1 << ") "
                          << "actual=[" << pre_actual_start << ".." << pre_actual_end << ") "
                          << "duration=" << ((exp_t1 - exp_t0) / 1000.0) << "s "
                          << "file=" << (file_size / (1024.0 * 1024.0)) << "MB "
                          << "elapsed=" << pre_ms_elapsed << "ms\n";
            } else {
                std::cerr << "[TL-MJPEG][PRE-EXPORT] FAILED, falling back to per-chunk export\n";
                pre_export.valid = false;
            }
        } else {
            std::cerr << "[TL-MJPEG][PRE-EXPORT] Disabled (TL_NO_SINGLE_EXPORT=1)\n";
        }
        // =================== END PRE-EXPORT PHASE ===================

        // =================== AUDIO PRE-EXPORT ===================
        // Export audio from daemon (single IPC) for muxing into output.
        // Works independently of video pre-export.
        {
            namespace fs = std::filesystem;
            fs::create_directories(opt.tmp_dir);

            fs::path audio_pcm = fs::path(opt.tmp_dir) / "slow_audio.pcm";
            // Use a temporary video path (we only need the audio, video is discarded)
            fs::path audio_video_tmp = fs::path(opt.tmp_dir) / "audio_export_video.tmp";

            uint64_t audio_actual_start = 0, audio_actual_end = 0;
            bool audio_ok = tl_export_video_and_audio(
                client, opt.camera_id0, opt.t0_ms, opt.t1_ms,
                audio_video_tmp.string(), audio_pcm.string(),
                &audio_actual_start, &audio_actual_end);

            // Remove the unwanted video file
            std::error_code ec_audio;
            fs::remove(audio_video_tmp, ec_audio);

            if (audio_ok) {
                auto audio_sz = fs::file_size(audio_pcm, ec_audio);
                if (!ec_audio && audio_sz > 0) {
                    pre_export.audio_path = audio_pcm.string();
                    double audio_dur = (double)audio_sz / 192000.0;
                    std::cerr << "[TL-MJPEG][AUDIO] Exported " << (audio_sz / 1024) << " KB ("
                              << std::fixed << std::setprecision(1) << audio_dur << "s)\n";
                } else {
                    std::cerr << "[TL-MJPEG][AUDIO] No audio data from daemon\n";
                }
            } else {
                std::cerr << "[TL-MJPEG][AUDIO] Audio export failed (non-fatal)\n";
            }
        }
        // =================== END AUDIO PRE-EXPORT ===================

        const auto chunks = build_chunks(opt.t0_ms, opt.t1_ms, opt.chunk_ms, sm.slot_ms);
        const uint32_t parts_count = (uint32_t)chunks.size();

        std::filesystem::create_directories(opt.tmp_dir);

        const size_t qcap = std::max<size_t>(2, (size_t)opt.threads * 2);
        BoundedQueue<ChunkPlan> q_chunks(qcap);
        BoundedQueue<DecodedChunk> q_decoded(qcap);
        BoundedQueue<EncodedPart> q_encoded(qcap * 2);

        MetricsAggregator agg;
        agg.set_header(opt.t0_ms, opt.t1_ms, opt.chunk_ms, opt.output_fps, opt.threads);

        // H.265 decoding is the major bottleneck (~98% of CPU time)
        // 6 decode workers optimal (tested empirically)
        const bool use_hwaccel = tl_try_hwaccel() && !tl_ffmpeg_hwaccel_opts().empty();
        int env_workers = tl_decode_workers();
        uint32_t decode_workers;
        if (env_workers > 0) {
            decode_workers = std::min<uint32_t>(env_workers, opt.threads);
        } else {
            // Use all available threads for decode (hw_threads_guess already caps)
            decode_workers = opt.threads;
        }
        // Encode workers: configurable via TL_ENCODE_WORKERS (default 2)
        int env_enc = tl_encode_workers();
        uint32_t encode_workers = (env_enc > 0)
            ? std::min<uint32_t>(env_enc, opt.threads)
            : 2;

        std::cerr << "[TL-MJPEG] start cam=" << (int)(opt.camera_id0 + 1)
                  << " range=[" << opt.t0_ms << ".." << opt.t1_ms << ")"
                  << " slot_ms=" << sm.slot_ms
                  << " slots=" << sm.slots_count
                  << " chunk_ms=" << opt.chunk_ms
                  << " fps=" << opt.output_fps
                  << " hwaccel=" << (use_hwaccel ? "VAAPI" : "sw")
                  << " workers{dec=" << decode_workers
                  << ",enc=" << encode_workers
                  << "}"
                  << " frame=" << opt.frame_w << "x" << opt.frame_h
                  << " out=" << opt.out_path
                  << "\n";

        std::atomic<uint32_t> decode_left(decode_workers);
        std::atomic<uint32_t> encode_left(encode_workers);

        // Pool must have enough threads for ALL workers to avoid deadlock!
        // If decode workers block on push to full q_decoded, encode must still run.
        const uint32_t pool_threads = decode_workers + encode_workers;
        ThreadPool pool(pool_threads);
        std::mutex done_mu;
        std::condition_variable done_cv;
        bool writer_done = false;

        // writer OUTSIDE pool (otherwise it may starve for a thread and deadlock q_encoded)
        // IMPORTANT: writer must NOT be scheduled inside the same pool,
        // otherwise it may never get a thread (deadlock on q_encoded).
        // OPTIMIZED: reorder buffer + direct output file (eliminates part files + concat I/O)
        const bool direct_h26x_writer = (opt.output_codec == OutputCodec::H264 || opt.output_codec == OutputCodec::H265);
        const size_t frame_bytes_writer = (size_t)opt.frame_w * (size_t)opt.frame_h * 3u;

        std::thread writer_thr([&, direct_h26x_writer, frame_bytes_writer]
                               {
            // For H.264/H.265: open ffmpeg pipe; for MJPEG: open raw file
            UniquePipe ffmpeg_pipe;
            std::ofstream out_file;

            if (direct_h26x_writer) {
                // Check if VAAPI encoding is available and not disabled
                bool use_vaapi = false;
                bool vaapi_hevc_ok = false;
                bool vaapi_h264_ok = false;
                const char* vaapi_disable = std::getenv("TL_NO_VAAPI_ENCODE");
                if (!vaapi_disable || std::string(vaapi_disable) != "1") {
                    // Test VAAPI encoding availability (min size 130x128 for AMD)
                    std::string vaapi_test = std::string("ffmpeg -nostdin -hide_banner -loglevel error -vaapi_device ") +
                                            g_cfg->vaapi_device +
                                            " -f lavfi -i nullsrc=s=256x256:d=0.01 -vf 'format=nv12,hwupload' "
                                            "-c:v hevc_vaapi -f null - 2>/dev/null";
                    vaapi_hevc_ok = (std::system(vaapi_test.c_str()) == 0);
                    if (!vaapi_hevc_ok) {
                        vaapi_test = std::string("ffmpeg -nostdin -hide_banner -loglevel error -vaapi_device ") +
                                     g_cfg->vaapi_device +
                                     " -f lavfi -i nullsrc=s=256x256:d=0.01 -vf 'format=nv12,hwupload' "
                                     "-c:v h264_vaapi -f null - 2>/dev/null";
                        vaapi_h264_ok = (std::system(vaapi_test.c_str()) == 0);
                    }
                    use_vaapi = vaapi_hevc_ok || vaapi_h264_ok;
                }

                const bool have_slow_audio = !pre_export.audio_path.empty();

                // Audio boost (same as fast path)
                int slow_audio_boost_db = 0;
                {
                    const char* be = std::getenv("TL_AUDIO_BOOST_DB");
                    if (be) slow_audio_boost_db = std::atoi(be);
                }

                std::ostringstream cmd;
                cmd << "ffmpeg -nostdin -y -hide_banner -loglevel warning "
                    << "-f rawvideo -pix_fmt rgb24 -s " << opt.frame_w << "x" << opt.frame_h
                    << " -r " << opt.output_fps << " -i pipe:0 ";

                // Audio input (from pre-exported PCM)
                if (have_slow_audio) {
                    cmd << "-f s16le -ar 48000 -ac 2 -i "
                        << std::quoted(pre_export.audio_path) << " ";
                }

                if (use_vaapi && opt.output_codec == OutputCodec::H265 && vaapi_hevc_ok) {
                    // VAAPI HEVC hardware encoding
                    cmd << "-vaapi_device " << g_cfg->vaapi_device << " "
                        << "-vf 'format=nv12,hwupload' "
                        << "-c:v hevc_vaapi -qp " << opt.crf << " ";
                } else if (use_vaapi && (vaapi_h264_ok || opt.output_codec == OutputCodec::H264)) {
                    // VAAPI H.264 (requested or fallback when HEVC unavailable)
                    cmd << "-vaapi_device " << g_cfg->vaapi_device << " "
                        << "-vf 'format=nv12,hwupload' "
                        << "-c:v h264_vaapi -qp " << opt.crf << " ";
                } else {
                    // CPU encoding fallback
                    const char* codec = (opt.output_codec == OutputCodec::H265) ? "libx265" : "libx264";
                    cmd << "-c:v " << codec << " -preset ultrafast -crf " << opt.crf
                        << " -pix_fmt yuv420p ";
                }

                // Map streams + audio codec
                if (have_slow_audio) {
                    cmd << "-map 0:v -map 1:a ";
                    if (slow_audio_boost_db > 0) {
                        cmd << "-af volume=" << slow_audio_boost_db << "dB ";
                    }
                    cmd << "-c:a aac -b:a 128k ";
                }
                // -shortest: stop when video pipe closes (no -t in slow path)
                if (have_slow_audio) cmd << "-shortest ";
                cmd << "-f matroska " << std::quoted(opt.out_path);

                std::cerr << "[TL-MJPEG] ffmpeg cmd: " << cmd.str() << "\n";
                ffmpeg_pipe.reset(popen(cmd.str().c_str(), "w"));
                if (!ffmpeg_pipe) {
                    std::cerr << "[TL-MJPEG] ERROR: cannot start ffmpeg encoder\n";
                    std::lock_guard<std::mutex> lk(done_mu);
                    writer_done = true;
                    done_cv.notify_one();
                    return;
                }
                std::cerr << "[TL-MJPEG] Direct " << (opt.output_codec == OutputCodec::H265 ? "H.265" : "H.264")
                          << " encoding via ffmpeg pipe (" << (use_vaapi ? "VAAPI" : "CPU") << ", QP/CRF=" << opt.crf << ")\n";
            } else {
                out_file.open(opt.out_path, std::ios::binary | std::ios::trunc);
                if (!out_file) {
                    std::cerr << "[TL-MJPEG] ERROR: cannot open output: " << opt.out_path << "\n";
                    std::lock_guard<std::mutex> lk(done_mu);
                    writer_done = true;
                    done_cv.notify_one();
                    return;
                }
            }

            std::map<uint32_t, EncodedPart> reorder;
            uint32_t next_id = 0;

            EncodedPart p;
            while (q_encoded.pop(p)) {
                reorder[p.plan.chunk_id] = std::move(p);

                // Flush all consecutive ready chunks in order
                while (reorder.count(next_id)) {
                    auto &rp = reorder[next_id];
                    {
                        StageTimer t(rp.m.write_ms);
                        if (direct_h26x_writer) {
                            // Write RGB frames to ffmpeg pipe
                            size_t written = fwrite(rp.bytes.data(), 1, rp.bytes.size(), ffmpeg_pipe.get());
                            if (written != rp.bytes.size()) {
                                std::cerr << "[TL-H265-FAST] fwrite error: wrote " << written << "/" << rp.bytes.size() << "\n";
                            }
                        } else {
                            // Write MJPEG data to file
                            out_file.write(reinterpret_cast<const char *>(rp.bytes.data()),
                                           static_cast<std::streamsize>(rp.bytes.size()));
                        }
                    }
                    agg.add_chunk(rp.m);

                    if (export_debug_enabled())
                        std::cerr << "[TL-MJPEG] chunk#" << rp.m.chunk_id
                                  << " frames=" << rp.m.frames_out
                                  << " nosig=" << rp.m.frames_no_signal
                                  << " slots(v/a/t)=" << rp.m.slots_video_present << "/" << rp.m.slots_audio_present << "/" << rp.m.slots_telem_present
                                  << " ms(d/o/e/w)=" << rp.m.decode_ms << "/" << rp.m.overlay_ms << "/" << rp.m.encode_ms << "/" << rp.m.write_ms
                                  << "\n";

                    reorder.erase(next_id);
                    ++next_id;
                }
            }

            // Flush remaining (should not happen in normal pipeline)
            for (auto it = reorder.begin(); it != reorder.end(); ++it) {
                if (direct_h26x_writer) {
                    size_t written = fwrite(it->second.bytes.data(), 1, it->second.bytes.size(), ffmpeg_pipe.get());
                    if (written != it->second.bytes.size()) {
                        std::cerr << "[TL-H265-FAST] fwrite error: wrote " << written << "/" << it->second.bytes.size() << "\n";
                    }
                } else {
                    out_file.write(reinterpret_cast<const char *>(it->second.bytes.data()),
                                   static_cast<std::streamsize>(it->second.bytes.size()));
                }
                agg.add_chunk(it->second.m);
            }

            // Close pipe/file (UniquePipe handles pclose automatically)
            ffmpeg_pipe.reset();
            if (out_file.is_open()) {
                out_file.close();
            }

		    {
		        std::lock_guard<std::mutex> lk(done_mu);
		        writer_done = true;
		    }
		    done_cv.notify_one(); });

        // ---------------- DECODE STAGE ----------------
        // Consumes q_chunks, produces q_decoded.
        // Currently: "decode" is mask-driven skeleton (no real video decode yet):
        //  - computes per-chunk slot metrics via popcount_bits_range()
        //  - generates frame_ts[]
        //  - generates no_signal[] from sm.video_mask
        //  - generates telem_present[] from sm.telem_mask
        //  - allocates empty rgb (encode stage currently draws on black anyway)
        //
        // IMPORTANT: closes q_decoded when last decode worker exits.
        // ---------------- DECODE STAGE: q_chunks -> q_decoded ----------------
        auto mask_test = [&](const std::vector<uint8_t> &bm, uint32_t bit) -> bool
        {
            if (bm.empty())
                return false;
            const uint32_t bi = bit >> 3;
            const uint32_t sh = bit & 7u;
            if (bi >= bm.size())
                return false;
            return (bm[bi] & (uint8_t)(1u << sh)) != 0;
        };

        // ---------------- decode stage ----------------
        for (uint32_t dw = 0; dw < decode_workers; ++dw)
        {
            pool.submit([&, dw]()
                        {
              try {
                // Each decode worker needs its own TelemetryClient (not thread-safe!)
                tp::TelemetryClient worker_client(opt.socket_path);

                ChunkPlan plan;
                while (q_chunks.pop(plan))
                {
                    DecodedChunk out;
                    out.plan = plan;

                    // metrics per chunk: slot presence
                    {
                        out.m.chunk_id = plan.chunk_id;

                        out.m.slots_video_present = popcount_bits_range(sm.video_mask.data(), plan.slot0, plan.slots);
                        out.m.slots_audio_present = popcount_bits_range(sm.audio_mask.data(), plan.slot0, plan.slots);
                        out.m.slots_telem_present = popcount_bits_range(sm.telem_mask.data(), plan.slot0, plan.slots);

                        const uint64_t dur_ms = (plan.t1_ms - plan.t0_ms);
                        out.m.frames_out = (uint32_t)((dur_ms * (uint64_t)opt.output_fps) / 1000ull);
                        if (out.m.frames_out == 0)
                            out.m.frames_out = 1;
                    }

                    out.frame_ts.resize(out.m.frames_out);
                    out.no_signal.assign(out.m.frames_out, 0);  // assume signal present unless decode fails
                    out.telem_present.assign(out.m.frames_out, 0);
                    out.audio_present.assign(out.m.frames_out, 0);

                    // frame timestamps + masks sampling
                    for (uint32_t i = 0; i < out.m.frames_out; ++i)
                    {
                        const uint64_t ts = plan.t0_ms + (uint64_t)i * 1000ull / (uint64_t)opt.output_fps;
                        out.frame_ts[i] = ts;

                        uint64_t rel_ms = 0;
                        if (ts > opt.t0_ms)
                            rel_ms = ts - opt.t0_ms;

                        uint32_t s = (uint32_t)(rel_ms / (uint64_t)sm.slot_ms);

                        if (s < plan.slot0) s = plan.slot0;
                        const uint32_t s_end = plan.slot0 + plan.slots;
                        if (s >= s_end) s = (s_end > 0) ? (s_end - 1u) : 0u;

                        const bool has_t = mask_test(sm.telem_mask, s);
                        out.telem_present[i] = has_t ? 1 : 0;

                        const bool has_a = mask_test(sm.audio_mask, s);
                        out.audio_present[i] = has_a ? 1 : 0;
                    }

                    // Actually decode video via daemon export + ffmpeg
                    bool decode_ok = false;
                    uint32_t frames_exported = 0;
                    uint32_t frames_decoded = 0;

                    {
                        StageTimer t(out.m.decode_ms);

                        // Use pre-exported file if available (eliminates per-chunk daemon IPC)
                        if (pre_export.valid) {
                            // FAST PATH: Decode from pre-exported file using FFmpeg seek
                            decode_ok = decode_chunk_from_preexport(
                                pre_export,
                                plan.t0_ms,
                                plan.t1_ms,
                                opt.output_fps,
                                opt.frame_w,
                                opt.frame_h,
                                30,    // ffmpeg_timeout_sec
                                out.rgb,
                                frames_exported,
                                frames_decoded);
                        } else {
                            // FALLBACK: Per-chunk daemon export (slower)
                            // IMPORTANT: Always try to decode, even if mask shows no data.
                            // The mask might be inaccurate or stale.
                            // pre_ms=2000 to ensure we capture back to a keyframe (IDR)
                            // H.264/H.265 streams need SPS/PPS + IDR to start decoding
                            decode_ok = decode_chunk_rgb_via_export(
                                worker_client,
                                (uint16_t)opt.camera_id0,
                                plan.chunk_id,
                                opt.out_path,
                                plan.t0_ms,
                                plan.t1_ms,
                                opt.t0_ms,
                                opt.t1_ms,
                                sm.slot_ms,
                                2000,  // pre_ms - back to keyframe
                                100,   // post_ms
                                opt.output_fps,
                                opt.frame_w,
                                opt.frame_h,
                                30,    // ffmpeg_timeout_sec
                                out.rgb,
                                frames_exported,
                                frames_decoded);
                        }
                    }

                    // If decode failed or no video data, mark all frames as no_signal
                    if (!decode_ok || out.rgb.empty()) {
                        out.no_signal.assign(out.m.frames_out, 1);
                        out.rgb.clear();
                    } else {
                        // Decoded successfully, update no_signal based on actual frames
                        // Use frames_decoded (actual count from ffmpeg), not rgb.size() which is pre-allocated
                        const uint32_t actual_frames = frames_decoded;

                        // If we got fewer frames than expected, pad with no_signal markers
                        if (actual_frames < out.m.frames_out) {
                            for (uint32_t i = actual_frames; i < out.m.frames_out; ++i) {
                                out.no_signal[i] = 1;
                            }
                        }
                    }

                    out.m.frames_no_signal = 0;
                    for (uint32_t i = 0; i < out.m.frames_out; ++i)
                        out.m.frames_no_signal += (out.no_signal[i] ? 1u : 0u);

                    if (!q_decoded.push(std::move(out)))
                        break;
                }
              } catch (const std::exception& ex) {
                std::cerr << "[TL-MJPEG][DECODE-WORKER] Exception in decode worker " << dw
                          << ": " << ex.what() << " — treating remaining chunks as no-signal\n";
                // Drain remaining chunks as no-signal so encode stage gets all chunks
                ChunkPlan plan;
                while (q_chunks.pop(plan)) {
                    DecodedChunk out;
                    out.plan = plan;
                    const uint64_t dur_ms = (plan.t1_ms - plan.t0_ms);
                    out.m.chunk_id = plan.chunk_id;
                    out.m.frames_out = (uint32_t)((dur_ms * (uint64_t)opt.output_fps) / 1000ull);
                    if (out.m.frames_out == 0) out.m.frames_out = 1;
                    out.m.frames_no_signal = out.m.frames_out;
                    out.no_signal.assign(out.m.frames_out, 1);
                    out.frame_ts.resize(out.m.frames_out);
                    out.telem_present.assign(out.m.frames_out, 0);
                    out.audio_present.assign(out.m.frames_out, 0);
                    for (uint32_t i = 0; i < out.m.frames_out; ++i)
                        out.frame_ts[i] = plan.t0_ms + (uint64_t)i * 1000ull / (uint64_t)opt.output_fps;
                    if (!q_decoded.push(std::move(out))) break;
                }
              }

                // close q_decoded only after all decode workers exit
                if (decode_left.fetch_sub(1) == 1)
                {
                    q_decoded.close();
                } });
        }

        // -------------- /DECODE STAGE ----------------
        // Overlay stage removed: was a no-op pass-through.
        // Encode workers now read directly from q_decoded.

        // Direct H.264/H.265 mode: skip MJPEG, pass RGB frames to writer for ffmpeg encoding
        const bool direct_h26x = (opt.output_codec == OutputCodec::H264 || opt.output_codec == OutputCodec::H265);

        for (uint32_t ew = 0; ew < encode_workers; ++ew)
        {
            pool.submit([&, ew, direct_h26x]()
                        {
				// Only create JPEG encoder if using MJPEG mode
				std::unique_ptr<JpegEncoderTJ> enc;
				if (!direct_h26x) {
					enc = std::make_unique<JpegEncoderTJ>(tl_mjpeg_quality(opt.jpeg_quality), TJSAMP_420);
				}

				// IMPORTANT: rgb is declared INSIDE the lambda (each worker has its own buffer)
				std::vector<uint8_t> rgb;
				const size_t frame_bytes = (size_t)opt.frame_w * (size_t)opt.frame_h * 3u;
				rgb.reserve(frame_bytes);

				DecodedChunk in;
				while (q_decoded.pop(in))
				{
					EncodedPart part;
					part.plan = in.plan;
					part.m = in.m;
					part.frame_count = 0;

					{
						StageTimer t(part.m.encode_ms);

						// Check if we have decoded RGB data
						const bool has_decoded_rgb = !in.rgb.empty();
						const uint32_t decoded_frames = has_decoded_rgb
						    ? (uint32_t)(in.rgb.size() / frame_bytes)
						    : 0;

						// Batch telemetry lookup (linear scan, O(n) vs O(n log n))
						std::vector<TelemSnapshot> telem_snaps;
						if (g_telem_cache && !g_telem_cache->empty()) {
							telem_snaps = g_telem_cache->lookup_batch(in.frame_ts);
						}

						if (direct_h26x) {
							// H.264/H.265: draw OSD on in.rgb, then move buffer (zero copy)
							// Ensure in.rgb has full size for all frames (pad missing with black)
							const size_t expected_size = (size_t)in.m.frames_out * frame_bytes;
							if (in.rgb.size() < expected_size) {
								in.rgb.resize(expected_size, 0);  // Pad with black (zero)
							}

							// Draw OSD on all frames directly in in.rgb
							for (uint32_t i = 0; i < in.m.frames_out; ++i) {
								uint8_t* frame_ptr = in.rgb.data() + (size_t)i * frame_bytes;
								const uint64_t ts = in.frame_ts[i];

								// NO SIGNAL marker for frames without video
								if (!in.no_signal.empty() && in.no_signal[i]) {
									draw_no_signal_marker(frame_ptr, opt.frame_w, opt.frame_h);
								}

								// timestamp
								draw_timestamp_ms(frame_ptr, opt.frame_w, opt.frame_h, ts, opt.t0_ms, opt.camera_id0);

								// Draw full telemetry OSD
								if (i < telem_snaps.size()) {
									draw_telemetry_osd(frame_ptr, opt.frame_w, opt.frame_h, telem_snaps[i]);
								}
							}

							// Zero-copy: move entire RGB buffer to output
							part.bytes = std::move(in.rgb);
							part.frame_count = in.m.frames_out;
						} else {
							// MJPEG: encode each frame to JPEG
							part.bytes.reserve((size_t)in.m.frames_out * 150000u);

							for (uint32_t i = 0; i < in.m.frames_out; ++i) {
								uint8_t *frame_ptr;

								if (has_decoded_rgb && i < decoded_frames) {
									frame_ptr = in.rgb.data() + (size_t)i * frame_bytes;
								} else {
									fill_black_rgb(rgb, opt.frame_w, opt.frame_h);
									frame_ptr = rgb.data();
								}

								const uint64_t ts = in.frame_ts[i];

								if (!in.no_signal.empty() && in.no_signal[i]) {
									draw_no_signal_marker(frame_ptr, opt.frame_w, opt.frame_h);
								}

								draw_timestamp_ms(frame_ptr, opt.frame_w, opt.frame_h, ts, opt.t0_ms, opt.camera_id0);

								if (i < telem_snaps.size()) {
									draw_telemetry_osd(frame_ptr, opt.frame_w, opt.frame_h, telem_snaps[i]);
								}

								enc->encode_rgb(frame_ptr,
											   (int)opt.frame_w,
											   (int)opt.frame_h,
											   (int)(opt.frame_w * 3),
											   part.bytes);
							}
						}
					}

					if (!q_encoded.push(std::move(part)))
						break;
				}

				if (encode_left.fetch_sub(1) == 1)
				{
					q_encoded.close();
				} });
        }

        // Producer starts AFTER all workers are submitted to avoid race condition.
        // Workers must be ready before chunks are pushed to queues.
        std::thread prod_thr([&]
                             {
            for (size_t i = 0; i < chunks.size(); ++i) {
                if (!q_chunks.push(ChunkPlan(chunks[i]))) {
                    break;
                }
            }
            q_chunks.close(); });

        // Ensure all threads are joined before scope exit (exception safety)
        auto join_all_threads = [&]() {
            // Close queues to unblock any waiting threads
            q_chunks.close();
            q_decoded.close();
            q_encoded.close();
            if (prod_thr.joinable())
                prod_thr.join();
            pool.shutdown();
            if (writer_thr.joinable())
                writer_thr.join();
        };

        try {
            {
                std::unique_lock<std::mutex> lk(done_mu);
                done_cv.wait(lk, [&]
                             { return writer_done; });
            }

            join_all_threads();
        } catch (...) {
            join_all_threads();
            throw;
        }

        // Wrap/transcode raw MJPEG stream into final container
        // Raw MJPEG has no timing info, players show it too fast
        // Post-processing: wrap MJPEG in MKV (H.264/H.265 already encoded by writer)
        if (opt.output_codec == OutputCodec::MJPEG && !tl_no_mkv_wrap()) {
            const std::string raw_mjpeg = opt.out_path;
            const std::string mkv_path = opt.out_path + ".mkv";

            std::ostringstream cmd;
            cmd << "ffmpeg -nostdin -y -hide_banner -loglevel warning "
                << "-f mjpeg -r " << opt.output_fps << " "
                << "-i " << std::quoted(raw_mjpeg) << " "
                << "-c:v copy -r " << opt.output_fps << " "
                << "-f matroska " << std::quoted(mkv_path);

            int rc = std::system(cmd.str().c_str());
            if (rc == 0) {
                std::filesystem::remove(raw_mjpeg);
                std::filesystem::rename(mkv_path, raw_mjpeg);
                std::cerr << "[TL-MJPEG] output: MJPEG in MKV, fps=" << opt.output_fps << "\n";
            } else {
                std::cerr << "[TL-MJPEG] WARNING: ffmpeg wrap failed rc=" << rc << ", keeping raw mjpeg\n";
            }
        } else if (opt.output_codec != OutputCodec::MJPEG) {
            // H.264/H.265: already encoded directly by writer
            const char* codec_name = (opt.output_codec == OutputCodec::H265) ? "H.265" : "H.264";
            std::cerr << "[TL-MJPEG] output: " << codec_name << " (direct encode), fps=" << opt.output_fps << "\n";
        } else {
            std::cerr << "[TL-MJPEG] MKV wrap skipped (TL_NO_MKV_WRAP=1)\n";
        }

        const auto t_wall1 = std::chrono::steady_clock::now();
        const double wall_ms = (double)std::chrono::duration_cast<std::chrono::microseconds>(t_wall1 - t_wall0).count() / 1000.0;

        agg.set_total_wall(wall_ms);
        agg.set_queue_max(q_chunks.max_depth(), q_decoded.max_depth(), 0 /* overlay removed */, q_encoded.max_depth());

        const auto pm = agg.snapshot();
        const std::string metrics_path = opt.out_path + ".metrics.json";
        MetricsAggregator::write_json(pm, metrics_path);

        std::cerr << "[TL-MJPEG] done: out=" << opt.out_path
                  << " parts=" << parts_count
                  << " total_frames=" << pm.total_frames
                  << " nosig_frames=" << pm.total_no_signal_frames
                  << " wall_ms=" << pm.total_wall_ms
                  << " metrics=" << metrics_path
                  << "\n";

        // =================== CLEANUP PRE-EXPORT FILES ===================
        {
            std::error_code ec;
            if (pre_export.valid && !pre_export.path.empty()) {
                std::filesystem::remove(pre_export.path, ec);
            }
            if (!pre_export.audio_path.empty()) {
                std::filesystem::remove(pre_export.audio_path, ec);
            }
            // Clean up tmp dir (may have leftover files from audio export)
            std::filesystem::remove_all(opt.tmp_dir, ec);
        }
        // =================== END CLEANUP ===================

        return 0;
    }

} // namespace tlx
