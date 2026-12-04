#pragma once
#include "telemetry_protocol.hpp"
#include "tl_pipeline.hpp"
#include "tl_metrics.hpp"

#include <cstdint>
#include <string>
#include <vector>
#include <memory>

namespace tlx {

enum class OverlayBackendKind { CPU, AUTO, OPENCL };

enum class OutputCodec { MJPEG, H264, H265 };

struct TlMjpegOptions {
    std::string socket_path;  // empty = use g_cfg->command_socket

    uint16_t camera_id0 = 0;   // 0-based internal
    uint64_t t0_ms = 0;        // inclusive
    uint64_t t1_ms = 0;        // exclusive

    std::string out_path;      // final .mjpeg/.mp4/.mkv
    std::string tmp_dir;       // directory for parts (default: out_path+".tmp")

    uint32_t chunk_ms = 0;      // 0 = use g_cfg->export_default_chunk_ms
    uint32_t output_fps = 0;    // 0 = use g_cfg->export_default_fps
    uint32_t threads = 0;      // 0=auto

    uint32_t telem_stale_ms = tp::TL_EXPORT_DEFAULT_TELEM_STALE_MS;
    OverlayBackendKind overlay_backend = OverlayBackendKind::CPU;

    // v1 skeleton frame size (until real decode)
    uint32_t frame_w = 1280;
    uint32_t frame_h = 720;

    // JPEG quality for MJPEG output (1-100, default 85)
    // Lower values = faster encoding, smaller files, lower quality
    // Recommended: 75-85 for surveillance, 90+ for archival
    uint32_t jpeg_quality = 0;  // 0 = use TL_MJPEG_QUALITY env or default 85

    // Output codec selection (MJPEG, H264, H265)
    OutputCodec output_codec = OutputCodec::MJPEG;

    // CRF for H.264/H.265 (0-51, lower=better quality, default 36)
    // Recommended: 18-23 for good quality, 28-36 for smaller files
    uint32_t crf = 36;
};

int run_tl_mjpeg(const TlMjpegOptions& opt);

} // namespace tlx
