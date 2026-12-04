#pragma once
#include <cstdint>
#include <filesystem>
#include <string>

namespace fs = std::filesystem;

namespace vexp {

struct Options {
    fs::path out_dir;                 // e.g. <repo>/src/output
    std::string socket_path = "/tmp/telemetry_daemon.sock";

    bool gps     = true;
    bool sensors = true;
    bool can     = true;

    int threads = 6;                  // default for Ryzen
};

struct TsOptions {
    bool no_overlay = false;          // true = -c copy (fast, lossless), false = re-encode with overlay
    bool use_ass_subtitles = true;    // true = ASS subs (no re-encode), false = burned-in drawtext
};

struct MjpegOptions {
    double ss_sec = 0.0;              // start offset in seconds (within TS)
    double to_sec = 0.0;              // end offset in seconds (within TS)
    int quality = 2;                  // mjpeg q:v (1=best, 31=worst)
    bool use_audio = true;            // include audio.pcm if available
};

// cam = -1 means all cameras, cam = 0..19 means single camera
void export_raw(uint64_t start_ms, uint64_t end_ms, int cam, const Options& opt);

fs::path export_ts(uint64_t start_ms, uint64_t end_ms, int cam, const Options& opt, const TsOptions& tso = {});

// Produces MJPEG from an existing TS (camX_start_end.ts) + telemetry.ass overlay + black+silence for gaps
fs::path export_mjpeg(uint64_t start_ms, uint64_t end_ms, int cam, const Options& opt, const MjpegOptions& mo);

} // namespace vexp
