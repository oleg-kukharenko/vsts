#include "video_export_lib.hpp"
#include "telemetry_protocol.hpp"
#include "tl_export_tlmjpeg.hpp"

#include <iostream>
#include <locale>
#include <string>
#include <vector>
#include <stdexcept>
#include <sstream>
#include <cstdlib>
#include <typeinfo>
#include <unistd.h>   // _exit, write
#include <cstring>    // strlen
#include <exception>

static std::string get_arg(int& i, int argc, char** argv) {
    if (i + 1 >= argc) throw std::runtime_error(std::string("missing value for ") + argv[i]);
    return argv[++i];
}

static void usage() {
    std::cerr <<
R"(video_export (production CLI)

Commands:
  raw      --start-ms <ms> --end-ms <ms> --out <dir> [--cam <0..19>] [--sock <path>] [--no-gps] [--no-sensors] [--no-can]
  ts       --start-ms <ms> --end-ms <ms> --cam <0..19> --out <dir> [--threads <n>] [--no-overlay] [--no-ass]
  mjpeg    --start-ms <ms> --end-ms <ms> --cam <0..19> --out <dir> --ss <sec> --to <sec> [--q <1..31>] [--no-audio] [--no-overlay]
  tlmulti  --start-ms <ms> --end-ms <ms> --streams <id,id,...> [--sock <path>]
  tllast   --last-ms <ms>  --streams <id,id,...> [--sock <path>]
  tlinfo  [--sock <path>]
  tl-mjpeg --start-ms <ms> --end-ms <ms> --cam <0..19> --out <file> [--codec mjpeg|h264|h265] [--crf <0-51>] [--chunk-ms <ms>] [--output-fps <n>] [--threads <n>] [--quality <1-100>] [--sock <path>]
  idxstats [--sock <path>]  -- show index statistics
  rebuild  [--sock <path>]  -- force rebuild of indexes

Notes:
  1) raw must be executed first (creates export_<start>_<end> folder)
     Without --cam: exports ALL cameras (slow). With --cam: exports single camera (fast).
  2) ts creates camX_<start>_<end>.ts with timestamp overlay
  3) mjpeg cuts from ts in [ss..to] and overlays telemetry (ASS) and inserts NoSignal gaps
  4) tlmulti asks daemon for timeline state slice for multiple streams and prints a short summary
  5) tllast clamps request into daemon valid_range automatically:
     T1 = TMAX - 1, T0 = T1 - last_ms
)";
}


static std::vector<uint16_t> parse_streams_csv(const std::string& s) {
    std::vector<uint16_t> out;
    std::stringstream ss(s);
    std::string token;
    while (std::getline(ss, token, ',')) {
        if (token.empty()) continue;
        // trim spaces
        while (!token.empty() && (token.front() == ' ' || token.front() == '\t')) token.erase(token.begin());
        while (!token.empty() && (token.back()  == ' ' || token.back()  == '\t')) token.pop_back();
        if (token.empty()) continue;
        unsigned long v = std::stoul(token);
        if (v > 65535) throw std::runtime_error("stream id out of range: " + token);
        out.push_back((uint16_t)v);
    }
    return out;
}

static inline uint8_t get2bits(const uint8_t* buf, size_t slot) {
    // 2-bit packed: 4 slots per byte, little-endian within byte: slot0 -> bits 0..1
    size_t byte = slot >> 2;
    size_t shift = (slot & 3u) << 1;
    return (uint8_t)((buf[byte] >> shift) & 0x3u);
}

int main(int argc, char** argv) {
    // Load configuration from YAML (first thing)
    {
        const char* cfg_path = getenv("TL_CONFIG");
        if (!cfg_path || !cfg_path[0]) cfg_path = "config/system.yaml";
        tl_config_load(cfg_path);
    }

    // Force locale initialization to prevent SEGV in iostream when global locale is corrupted
    try {
        std::locale::global(std::locale::classic());
        std::cerr.imbue(std::locale::classic());
        std::cout.imbue(std::locale::classic());
    } catch (...) {
        // Ignore locale errors
    }

    try {
        if (argc < 2) { usage(); return 2; }
        std::string cmd = argv[1];

        vexp::Options opt{};
        vexp::MjpegOptions mo{};
        vexp::TsOptions tso{};

        uint64_t start_ms = 0, end_ms = 0;
        uint64_t last_ms  = 0;
        int cam = 0;
        bool cam_specified = false;
        uint32_t chunk_ms = 0;
        uint32_t output_fps = 0;
        uint32_t jpeg_quality = 0;
        std::string output_codec_str = "mjpeg";
        uint32_t crf = 36;

        std::string streams_csv;

        for (int i = 2; i < argc; ++i) {
            std::string a = argv[i];

            if (a == "--start-ms") start_ms = std::stoull(get_arg(i, argc, argv));
            else if (a == "--end-ms") end_ms = std::stoull(get_arg(i, argc, argv));
            else if (a == "--last-ms") last_ms = std::stoull(get_arg(i, argc, argv));
            else if (a == "--cam") { cam = std::stoi(get_arg(i, argc, argv)); cam_specified = true; }
            else if (a == "--out") opt.out_dir = get_arg(i, argc, argv);
            else if (a == "--sock") opt.socket_path = get_arg(i, argc, argv);
            else if (a == "--threads") opt.threads = std::stoi(get_arg(i, argc, argv));
            else if (a == "--no-gps") opt.gps = false;
            else if (a == "--no-sensors") opt.sensors = false;
            else if (a == "--no-can") opt.can = false;
            else if (a == "--ss") mo.ss_sec = std::stod(get_arg(i, argc, argv));
            else if (a == "--to") mo.to_sec = std::stod(get_arg(i, argc, argv));
            else if (a == "--q") mo.quality = std::stoi(get_arg(i, argc, argv));
            else if (a == "--no-audio") mo.use_audio = false;
            else if (a == "--streams") streams_csv = get_arg(i, argc, argv);
            else if (a == "--chunk-ms") chunk_ms = (uint32_t)std::stoul(get_arg(i, argc, argv));
            else if (a == "--output-fps") output_fps = (uint32_t)std::stoul(get_arg(i, argc, argv));
            else if (a == "--quality") jpeg_quality = (uint32_t)std::stoul(get_arg(i, argc, argv));
            else if (a == "--codec") output_codec_str = get_arg(i, argc, argv);
            else if (a == "--crf") crf = (uint32_t)std::stoul(get_arg(i, argc, argv));
            else if (a == "--no-overlay") tso.no_overlay = true;
            else if (a == "--no-ass") tso.use_ass_subtitles = false;
            else if (a == "-h" || a == "--help") { usage(); return 0; }
            else throw std::runtime_error("unknown arg: " + a);
        }

        // Defaults
        if (opt.socket_path.empty())
            opt.socket_path = "/tmp/telemetry_daemon.sock";

        if (cmd == "tlinfo") {
            tp::TelemetryClient client(opt.socket_path);
            auto msg = tp::pack_timeline_info();
            auto [hdr, body] = client.send_and_recv(msg);

            std::cerr << "[TL] result_code=" << hdr.result_code
                      << " response_size=" << hdr.response_size << "\n";

            if (hdr.result_code != 0) {
                std::cerr << "[TL] daemon returned error: " << hdr.result_code << "\n";
                return 1;
            }
            if (body.size() < sizeof(tp::TimelineInfoResp))
                throw std::runtime_error("tlinfo: short body");

            tp::TimelineInfoResp inf{};
            std::memcpy(&inf, body.data(), sizeof(inf));

            uint64_t window_ms = inf.total_slots * (uint64_t)inf.slot_ms;
            uint64_t t_min = inf.base_time_ms;
            uint64_t t_max = inf.base_time_ms + window_ms;

            /* data_valid_range — the range where data has actually been written */
            uint64_t data_t_max = inf.last_data_ts_ms;
            if (data_t_max == 0) data_t_max = t_max; /* fallback if no data available */

            std::cerr << "[TL] base_time_ms=" << inf.base_time_ms
                      << " total_slots=" << inf.total_slots
                      << " slot_ms=" << inf.slot_ms
                      << " streams_total=" << inf.streams_total
                      << " write_slot=" << inf.write_slot
                      << " epoch=" << inf.epoch
                      << " valid_range=[" << t_min << ".." << t_max << "]"
                      << " last_data_ts_ms=" << inf.last_data_ts_ms
                      << " data_valid_range=[" << t_min << ".." << data_t_max << "]\n";
            return 0;
        }

        auto run_tlmulti_like = [&](uint64_t req0, uint64_t req1, const std::vector<uint16_t>& ids) -> int {
            tp::TelemetryClient client(opt.socket_path);
            auto msg = tp::pack_timeline_slice_multi(req0, req1, ids);
            auto [hdr, body] = client.send_and_recv(msg);

            std::cerr << "[TL] result_code=" << hdr.result_code
                      << " response_size=" << hdr.response_size << "\n";

            if (hdr.result_code != 0) {
                std::cerr << "[TL] daemon returned error: " << hdr.result_code << "\n";
                return 1;
            }
            if (body.size() < sizeof(tp::TimelineSliceRespHeader))
                throw std::runtime_error("tl*: short body");

            tp::TimelineSliceRespHeader rh{};
            std::memcpy(&rh, body.data(), sizeof(rh));

            std::cerr << "[TL] stream_count=" << rh.stream_count
                      << " bytes_per_stream=" << rh.bytes_per_stream
                      << " total_bytes=" << rh.total_bytes << "\n";

            if (rh.bytes_per_stream == 0 || rh.total_bytes == 0) {
                std::cerr << "[TL] WARNING: empty slice (bytes_per_stream==0). "
                             "If this is tllast -> daemon returned empty even inside valid_range.\n";
                return 0;
            }

            const size_t need = sizeof(tp::TimelineSliceRespHeader) + (size_t)rh.total_bytes;
            if (body.size() < need)
                throw std::runtime_error("tl*: body smaller than declared total_bytes");

            const uint8_t* blob = body.data() + sizeof(tp::TimelineSliceRespHeader);
            const size_t slots_guess = (size_t)rh.bytes_per_stream * 4; // 2-bit packed

            for (size_t i = 0; i < ids.size(); ++i) {
                const uint8_t* p = blob + i * (size_t)rh.bytes_per_stream;

                uint64_t c0 = 0, c1 = 0, c2 = 0, c3 = 0;
                for (size_t k = 0; k < slots_guess; ++k) {
                    uint8_t v = get2bits(p, k);
                    if (v == 0) c0++; else if (v == 1) c1++; else if (v == 2) c2++; else c3++;
                }

                std::cerr << "[TL] stream=" << ids[i]
                          << " slots~=" << slots_guess
                          << " EMPTY=" << c0
                          << " DATA=" << c1
                          << " GAP=" << c2
                          << " RSV=" << c3 << "\n";

                std::cerr << "[TL] first_nonzero:";
                int printed = 0;
                for (size_t k = 0; k < slots_guess && printed < 16; ++k) {
                    uint8_t v = get2bits(p, k);
                    if (v != 0) {
                        std::cerr << " " << k << "=" << (unsigned)v;
                        printed++;
                    }
                }
                if (printed == 0) std::cerr << " (none)";
                std::cerr << "\n";
            }

            return 0;
        };

        if (cmd == "tl-mjpeg") {
            if (start_ms == 0 || end_ms == 0 || end_ms <= start_ms)
                throw std::runtime_error("tl-mjpeg: bad start/end");
            if (!cam_specified)
                throw std::runtime_error("tl-mjpeg: --cam is required");
            if (cam < 0 || cam > 19)
                throw std::runtime_error("tl-mjpeg: --cam must be 0..19 (0-based camera_id)");

            tlx::TlMjpegOptions to;
            to.socket_path = opt.socket_path;
            to.camera_id0 = (uint16_t)cam;
            to.t0_ms = start_ms;
            to.t1_ms = end_ms;

            if (opt.out_dir.empty())
                throw std::runtime_error("tl-mjpeg: --out must be a file path, e.g. --out /tmp/cam1.mjpeg");
            to.out_path = opt.out_dir;

            to.threads = (opt.threads > 0) ? (uint32_t)opt.threads : 0;
            to.chunk_ms = (chunk_ms ? chunk_ms : 0);
            to.output_fps = (output_fps ? output_fps : 0);
            to.jpeg_quality = jpeg_quality;  // 0 = use env or default
            to.crf = crf;

            // Parse output codec
            if (output_codec_str == "h265" || output_codec_str == "hevc") {
                to.output_codec = tlx::OutputCodec::H265;
            } else if (output_codec_str == "h264" || output_codec_str == "avc") {
                to.output_codec = tlx::OutputCodec::H264;
            } else {
                to.output_codec = tlx::OutputCodec::MJPEG;
            }

            return tlx::run_tl_mjpeg(to);
        }

        if (cmd == "ts") {
            if (start_ms == 0 || end_ms == 0 || end_ms <= start_ms)
                throw std::runtime_error("ts: bad start/end");
            if (!cam_specified)
                throw std::runtime_error("ts: --cam is required (0..19)");
            if (cam < 0 || cam > 19)
                throw std::runtime_error("ts: --cam must be 0..19 (0-based camera_id)");
            if (opt.out_dir.empty())
                throw std::runtime_error("ts: --out <dir> is required");
            auto out_ts = vexp::export_ts(start_ms, end_ms, cam, opt, tso);
            std::cerr << "[TS] out=" << out_ts.string() << "\n";
            return 0;
        }

        if (cmd == "mjpeg") {
            if (start_ms == 0 || end_ms == 0 || end_ms <= start_ms)
                throw std::runtime_error("mjpeg: bad start/end");
            if (!cam_specified)
                throw std::runtime_error("mjpeg: --cam is required (0..19)");
            if (cam < 0 || cam > 19)
                throw std::runtime_error("mjpeg: --cam must be 0..19 (0-based camera_id)");
            if (opt.out_dir.empty())
                throw std::runtime_error("mjpeg: --out <dir> is required");

            // Default to_sec to full export duration if not specified
            const double export_dur_sec = (double)(end_ms - start_ms) / 1000.0;
            if (mo.to_sec <= 0.0) {
                mo.to_sec = export_dur_sec;
                std::cerr << "[MJPEG] --to not specified, using full duration: " << mo.to_sec << " sec\n";
            }
            if (mo.to_sec <= mo.ss_sec)
                throw std::runtime_error("mjpeg: bad --ss/--to (to must be > ss)");

            std::cerr << "[MJPEG] start cam=" << cam
                      << " range=[" << start_ms << ".." << end_ms << ")"
                      << " out_dir=" << opt.out_dir.string()
                      << " ss=" << mo.ss_sec
                      << " to=" << mo.to_sec
                      << " q=" << mo.quality
                      << " audio=" << (mo.use_audio ? 1 : 0)
                      << "\n";

            // MJPEG (slow) depends on TS artifacts. Guarantee TS is present by building it here.
            // This avoids GUI ordering issues (RAW -> MJPEG without TS) and keeps CLI deterministic.
            fs::path out_ts;
            try {
                std::cerr << "[MJPEG] stage=build-ts\n";
                out_ts = vexp::export_ts(start_ms, end_ms, cam, opt, tso);
                std::cerr << "[TS] out=" << out_ts.string() << "\n";
            } catch (const std::exception& e) {
                throw std::runtime_error(std::string("mjpeg: export_ts failed: ") + e.what());
            }

            fs::path out_mjpeg;
            try {
                std::cerr << "[MJPEG] stage=build-mjpeg\n";
                out_mjpeg = vexp::export_mjpeg(start_ms, end_ms, cam, opt, mo);
            } catch (const std::exception& e) {
                throw std::runtime_error(std::string("mjpeg: export_mjpeg failed: ") + e.what());
            }

            std::cerr << "[MJPEG] out=" << out_mjpeg.string() << "\n";
            return 0;
        }

        if (cmd == "tlmulti") {
            if (start_ms == 0 || end_ms == 0 || end_ms <= start_ms)
                throw std::runtime_error("tlmulti: bad start/end");
            if (streams_csv.empty())
                throw std::runtime_error("tlmulti: --streams is required, e.g. --streams 0,20");

            auto ids = parse_streams_csv(streams_csv);
            if (ids.empty()) throw std::runtime_error("tlmulti: empty streams list");

            return run_tlmulti_like(start_ms, end_ms, ids);
        }

        if (cmd == "tllast") {
            if (streams_csv.empty())
                throw std::runtime_error("tllast: --streams is required, e.g. --streams 21,22,23");
            if (last_ms == 0) last_ms = 10000; // default: 10 seconds

            auto ids = parse_streams_csv(streams_csv);
            if (ids.empty()) throw std::runtime_error("tllast: empty streams list");

            tp::TelemetryClient client(opt.socket_path);
            auto msg = tp::pack_timeline_info();
            auto [hdr, body] = client.send_and_recv(msg);

            std::cerr << "[TL] result_code=" << hdr.result_code
                      << " response_size=" << hdr.response_size << "\n";

            if (hdr.result_code != 0) {
                std::cerr << "[TL] daemon returned error: " << hdr.result_code << "\n";
                return 1;
            }
            if (body.size() < sizeof(tp::TimelineInfoResp))
                throw std::runtime_error("tllast: tlinfo short body");

            tp::TimelineInfoResp inf{};
            std::memcpy(&inf, body.data(), sizeof(inf));

            uint64_t window_ms = inf.total_slots * (uint64_t)inf.slot_ms;
            uint64_t t_min = inf.base_time_ms;
            uint64_t t_max = inf.base_time_ms + window_ms;

            if (t_max == 0 || t_max <= t_min)
                throw std::runtime_error("tllast: invalid timeline window from daemon");

            uint64_t T1 = (t_max > 0) ? (t_max - 1) : t_min;
            uint64_t span = last_ms;

            if (span >= window_ms) span = (window_ms > 1) ? (window_ms - 1) : 0;

            uint64_t T0 = (T1 > span) ? (T1 - span) : t_min;
            if (T0 < t_min) T0 = t_min;

            uint64_t req0 = T0;
            uint64_t req1 = T1;
            if (req1 <= req0) req1 = req0 + 1;

            std::cerr << "[TL] tllast: requested_inside_valid_range t0=" << req0
                      << " t1=" << req1
                      << " (valid_range=[" << t_min << ".." << t_max << "])\n";

            return run_tlmulti_like(req0, req1, ids);
        }

        if (opt.out_dir.empty()) {
            if (cmd != "tlmulti" && cmd != "tllast" && cmd != "tlinfo" && cmd != "idxstats" && cmd != "rebuild")
                throw std::runtime_error("--out is required");
        }

        if (start_ms == 0 || end_ms == 0 || end_ms <= start_ms) {
            if (cmd != "tlmulti" && cmd != "tllast" && cmd != "tlinfo" && cmd != "idxstats" && cmd != "rebuild")
                throw std::runtime_error("bad start/end");
        }

        if (cmd == "raw") {
            // Validate cam if specified
            if (cam_specified && (cam < 0 || cam > 19))
                throw std::runtime_error("raw: --cam must be 0..19 (0-based camera_id)");

            // cam_to_export: -1 = all cameras, 0..19 = single camera
            const int cam_to_export = cam_specified ? cam : -1;

            // Helper to suppress warn_unused_result
            auto log_raw = [](const char* msg, size_t len) {
                ssize_t r = ::write(2, msg, len);
                (void)r;
            };

            log_raw("[RAW] entered\n", 14);

            // compute once (so an exception/corruption does not interfere later)
            const char* hard = std::getenv("TL_RAW_HARD_EXIT");
            const bool hard_exit = (hard && hard[0] == '1' && hard[1] == '\0');

            auto hard_exit_now = [&](int rc, const char* reason) -> void {
                log_raw(reason, std::strlen(reason));
                ::_exit(rc);
            };

            log_raw("[RAW] before export_raw\n", 24);

            try {
                vexp::export_raw(start_ms, end_ms, cam_to_export, opt);
            } catch (const std::exception& e) {
                log_raw("[RAW] export_raw threw std::exception: ", 39);
                const char* w = e.what();
                if (w) log_raw(w, std::strlen(w));
                log_raw("\n", 1);

                if (hard_exit) hard_exit_now(111, "[RAW] hard-exit on exception\n");
                throw;
            } catch (...) {
                log_raw("[RAW] export_raw threw unknown exception\n", 41);
                if (hard_exit) hard_exit_now(112, "[RAW] hard-exit on unknown exception\n");
                throw;
            }

            // if execution reaches here — export_raw returned normally
            if (hard_exit) {
                hard_exit_now(0, "[RAW] hard-exit enabled\n");
            }

            log_raw("[RAW] hard-exit disabled\n", 25);
            return 0;
        }

        if (cmd == "idxstats") {
            tp::TelemetryClient client(opt.socket_path);
            auto msg = tp::pack_index_stats();
            auto [hdr, body] = client.send_and_recv(msg);

            std::cerr << "[IDXSTATS] result_code=" << hdr.result_code
                      << " response_size=" << hdr.response_size << "\n";

            if (hdr.result_code != 0) {
                std::cerr << "[IDXSTATS] daemon returned error: " << hdr.result_code << "\n";
                return 1;
            }

            if (body.size() < sizeof(tp::IndexStatsResp)) {
                std::cerr << "[IDXSTATS] short body: " << body.size() << " < " << sizeof(tp::IndexStatsResp) << "\n";
                return 1;
            }

            tp::IndexStatsResp stats;
            std::memcpy(&stats, body.data(), sizeof(stats));

            std::cerr << "[IDXSTATS] total_entries=" << stats.total_entries
                      << " checkpoint_seq=" << stats.checkpoint_seq
                      << " overflow_pending=" << (int)stats.overflow_pending << "\n";

            std::cerr << "[IDXSTATS] global_time_range=[" << stats.global_min_timestamp
                      << ".." << stats.global_max_timestamp << "] ("
                      << (stats.global_max_timestamp - stats.global_min_timestamp) / 1000 << " sec)\n";

            // Check for garbage timestamp values
            if (stats.global_max_timestamp > 2000000000000ULL) {  // > year 2033 in ms
                std::cerr << "[IDXSTATS] WARNING: global_max_timestamp looks corrupted!\n";
            }

            std::cerr << "[IDXSTATS] per-camera stats:\n";
            for (int i = 0; i < 20; i++) {
                if (stats.entries_per_camera[i] > 0) {
                    std::cerr << "  cam[" << i << "] count=" << stats.entries_per_camera[i]
                              << " range=[" << stats.cam_min_timestamp[i]
                              << ".." << stats.cam_max_timestamp[i] << "]\n";
                }
            }

            return 0;
        }

        if (cmd == "rebuild") {
            tp::TelemetryClient client(opt.socket_path);
            auto msg = tp::pack_rebuild_index();

            std::cerr << "[REBUILD] sending rebuild command...\n";
            auto [hdr, body] = client.send_and_recv(msg);

            std::cerr << "[REBUILD] result_code=" << hdr.result_code << "\n";

            if (hdr.result_code != 0) {
                std::cerr << "[REBUILD] daemon returned error: " << hdr.result_code << "\n";
                return 1;
            }

            std::cerr << "[REBUILD] index rebuild completed successfully\n";
            return 0;
        }

        usage();
        return 2;

    } catch (const std::exception& e) {
        std::cerr << "[ERR] exception(" << typeid(e).name() << "): " << e.what() << "\n";
        return 1;
    }
}

