#pragma once

// FFmpeg direct decoding for H.265/H.264 -> RGB24
// Uses libavcodec with optional hardware acceleration (VAAPI on Linux)

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/imgutils.h>
#include <libavutil/hwcontext.h>
#include <libswscale/swscale.h>
}

#include <cstdint>
#include <memory>
#include <string>
#include <vector>
#include <functional>
#include <atomic>

namespace tlx {

// Detected codec from raw Annex-B stream
enum class VideoCodec { H264, HEVC, UNKNOWN };

// Callback for each decoded frame (rgb24 buffer, width, height, pts_ms)
using FrameCallback = std::function<void(const uint8_t* rgb, uint32_t w, uint32_t h, int64_t pts_ms)>;

/**
 * FFmpegDecoder - direct H.265/H.264 to RGB24 decoder
 *
 * Features:
 * - Zero-copy where possible
 * - Hardware acceleration via VAAPI (Linux) with automatic fallback
 * - Thread-safe for single decoder instance (not shared across threads)
 * - Memory-efficient with internal buffer reuse
 */
class FFmpegDecoder {
public:
    struct Options {
        uint32_t target_width = 0;   // 0 = keep original
        uint32_t target_height = 0;  // 0 = keep original
        bool try_hwaccel = true;     // Try VAAPI first
        uint32_t max_ref_frames = 4; // For H.265 decoder
        uint32_t thread_count = 2;   // FFmpeg internal threads (0=auto, 1-4 recommended)
        bool skip_loop_filter = true;// Skip deblock filter (faster, slight quality loss)
        bool fast_bilinear = true;   // Use fast bilinear scaling
    };

    FFmpegDecoder();
    ~FFmpegDecoder();

    // Non-copyable
    FFmpegDecoder(const FFmpegDecoder&) = delete;
    FFmpegDecoder& operator=(const FFmpegDecoder&) = delete;

    // Move-constructible
    FFmpegDecoder(FFmpegDecoder&&) noexcept;
    FFmpegDecoder& operator=(FFmpegDecoder&&) noexcept;

    /**
     * Decode raw Annex-B stream from file
     * @param annexb_path Path to raw H.265/H.264 Annex-B file
     * @param codec Detected or forced codec
     * @param opts Decoding options
     * @param on_frame Callback for each decoded frame
     * @return Number of frames decoded
     */
    uint32_t decode_file(const std::string& annexb_path,
                         VideoCodec codec,
                         const Options& opts,
                         const FrameCallback& on_frame);

    /**
     * Decode raw Annex-B stream from memory
     * @param data Pointer to Annex-B data
     * @param size Size of data
     * @param codec Codec type
     * @param opts Decoding options
     * @param on_frame Callback for each decoded frame
     * @return Number of frames decoded
     */
    uint32_t decode_buffer(const uint8_t* data, size_t size,
                           VideoCodec codec,
                           const Options& opts,
                           const FrameCallback& on_frame);

    /**
     * Batch decode to RGB buffer (convenience method)
     * @param annexb_path Path to raw Annex-B file
     * @param codec Codec type
     * @param target_w Target width (0 = original)
     * @param target_h Target height (0 = original)
     * @param max_frames Maximum frames to decode (0 = all)
     * @param out_rgb Output RGB24 buffer (resized automatically)
     * @param out_width Actual frame width
     * @param out_height Actual frame height
     * @return Number of frames decoded
     */
    uint32_t decode_to_rgb(const std::string& annexb_path,
                           VideoCodec codec,
                           uint32_t target_w, uint32_t target_h,
                           uint32_t max_frames,
                           std::vector<uint8_t>& out_rgb,
                           uint32_t& out_width, uint32_t& out_height);

    // Detect codec from Annex-B file header
    static VideoCodec detect_codec(const std::string& path);
    static VideoCodec detect_codec(const uint8_t* data, size_t size);

    // Check if hardware acceleration is available
    static bool is_hwaccel_available();

    // Get last error message
    const std::string& last_error() const { return m_last_error; }

private:
    struct Impl;
    std::unique_ptr<Impl> m_impl;
    std::string m_last_error;

    bool init_decoder(VideoCodec codec, const Options& opts);
    void cleanup();
    uint32_t decode_packets(const FrameCallback& on_frame);

    // Hardware format negotiation callback (needs access to Impl)
    static enum AVPixelFormat get_hw_format(AVCodecContext* ctx, const enum AVPixelFormat* pix_fmts);
};

} // namespace tlx
