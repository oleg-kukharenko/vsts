/**
 * tl_ffmpeg_decoder.cpp - Direct FFmpeg H.265/H.264 decoder implementation
 *
 * Uses libavcodec for software decoding with optional VAAPI hardware acceleration.
 * Optimized for batch decoding of video chunks in timeline export pipeline.
 */

#include "tl_ffmpeg_decoder.hpp"

#include <algorithm>
#include <cstring>
#include <fstream>
#include <iostream>

namespace tlx {

// ============================================================================
// FFmpegDecoder::Impl
// ============================================================================

struct FFmpegDecoder::Impl {
    AVCodecContext* codec_ctx = nullptr;
    AVFrame* frame = nullptr;
    AVFrame* sw_frame = nullptr;  // For HW -> SW transfer
    AVFrame* rgb_frame = nullptr;
    SwsContext* sws_ctx = nullptr;
    AVPacket* packet = nullptr;

    AVBufferRef* hw_device_ctx = nullptr;
    enum AVPixelFormat hw_pix_fmt = AV_PIX_FMT_NONE;

    uint32_t target_w = 0;
    uint32_t target_h = 0;
    bool use_hw = false;

    std::vector<uint8_t> rgb_buffer;

    // Input data for memory-based decoding
    const uint8_t* input_data = nullptr;
    size_t input_size = 0;
    size_t input_pos = 0;

    void reset() {
        if (sws_ctx) {
            sws_freeContext(sws_ctx);
            sws_ctx = nullptr;
        }
        if (rgb_frame) {
            av_frame_free(&rgb_frame);
        }
        if (sw_frame) {
            av_frame_free(&sw_frame);
        }
        if (frame) {
            av_frame_free(&frame);
        }
        if (packet) {
            av_packet_free(&packet);
        }
        if (codec_ctx) {
            avcodec_free_context(&codec_ctx);
        }
        if (hw_device_ctx) {
            av_buffer_unref(&hw_device_ctx);
        }
        hw_pix_fmt = AV_PIX_FMT_NONE;
        use_hw = false;
    }
};

// ============================================================================
// Static member function for hardware format negotiation
// ============================================================================

enum AVPixelFormat FFmpegDecoder::get_hw_format(AVCodecContext* ctx,
                                                 const enum AVPixelFormat* pix_fmts) {
    auto* impl = static_cast<Impl*>(ctx->opaque);
    for (const auto* p = pix_fmts; *p != AV_PIX_FMT_NONE; p++) {
        if (*p == impl->hw_pix_fmt) {
            return *p;
        }
    }
    // Fallback to software format
    return pix_fmts[0];
}

// ============================================================================
// FFmpegDecoder implementation
// ============================================================================

FFmpegDecoder::FFmpegDecoder()
    : m_impl(std::make_unique<Impl>()) {
}

FFmpegDecoder::~FFmpegDecoder() {
    cleanup();
}

FFmpegDecoder::FFmpegDecoder(FFmpegDecoder&&) noexcept = default;
FFmpegDecoder& FFmpegDecoder::operator=(FFmpegDecoder&&) noexcept = default;

void FFmpegDecoder::cleanup() {
    if (m_impl) {
        m_impl->reset();
    }
}

bool FFmpegDecoder::is_hwaccel_available() {
    // Check for VAAPI support
    AVBufferRef* hw_ctx = nullptr;
    int ret = av_hwdevice_ctx_create(&hw_ctx, AV_HWDEVICE_TYPE_VAAPI, nullptr, nullptr, 0);
    if (ret >= 0 && hw_ctx) {
        av_buffer_unref(&hw_ctx);
        return true;
    }
    return false;
}

VideoCodec FFmpegDecoder::detect_codec(const std::string& path) {
    std::ifstream f(path, std::ios::binary);
    if (!f) return VideoCodec::UNKNOWN;

    uint8_t buf[64];
    f.read(reinterpret_cast<char*>(buf), sizeof(buf));
    size_t n = static_cast<size_t>(f.gcount());
    return detect_codec(buf, n);
}

VideoCodec FFmpegDecoder::detect_codec(const uint8_t* data, size_t size) {
    if (size < 8) return VideoCodec::UNKNOWN;

    // Find start code (00 00 01 or 00 00 00 01)
    for (size_t i = 0; i + 4 < size; i++) {
        bool sc3 = (data[i] == 0 && data[i+1] == 0 && data[i+2] == 1);
        bool sc4 = (data[i] == 0 && data[i+1] == 0 && data[i+2] == 0 && data[i+3] == 1);

        if (sc3 || sc4) {
            size_t hdr_pos = sc4 ? (i + 4) : (i + 3);
            if (hdr_pos >= size) break;

            uint8_t nal_byte = data[hdr_pos];

            // H.264: NAL type is in bits 0-4 of first byte
            // H.265: NAL type is in bits 1-6 of first byte

            // H.264 detection: SPS NAL type = 7
            uint8_t h264_type = nal_byte & 0x1F;
            if (h264_type == 7 || h264_type == 8 || h264_type == 5 || h264_type == 1) {
                return VideoCodec::H264;
            }

            // H.265 detection: VPS NAL type = 32, SPS = 33, PPS = 34
            uint8_t h265_type = (nal_byte >> 1) & 0x3F;
            if (h265_type == 32 || h265_type == 33 || h265_type == 34 ||
                h265_type == 19 || h265_type == 20 || h265_type == 1) {
                return VideoCodec::HEVC;
            }
        }
    }

    // Default to HEVC if ambiguous
    return VideoCodec::HEVC;
}

bool FFmpegDecoder::init_decoder(VideoCodec codec, const Options& opts) {
    cleanup();

    AVCodecID codec_id = (codec == VideoCodec::H264) ? AV_CODEC_ID_H264 : AV_CODEC_ID_HEVC;
    const AVCodec* dec = nullptr;

    // Find the software decoder first (VAAPI works with software decoder + hw context)
    dec = avcodec_find_decoder(codec_id);
    if (!dec) {
        m_last_error = "No decoder found for codec";
        return false;
    }

    // Try VAAPI hardware acceleration with the software decoder
    if (opts.try_hwaccel) {
        int ret = av_hwdevice_ctx_create(&m_impl->hw_device_ctx,
                                         AV_HWDEVICE_TYPE_VAAPI,
                                         nullptr, nullptr, 0);
        if (ret >= 0) {
            m_impl->hw_pix_fmt = AV_PIX_FMT_VAAPI;
            m_impl->use_hw = true;
            std::cerr << "[FFmpegDecoder] VAAPI hardware acceleration enabled\n";
        } else {
            std::cerr << "[FFmpegDecoder] VAAPI init failed (err=" << ret << "), using software decoder\n";
            m_impl->use_hw = false;
        }
    } else {
        m_impl->use_hw = false;
    }

    m_impl->codec_ctx = avcodec_alloc_context3(dec);
    if (!m_impl->codec_ctx) {
        m_last_error = "Failed to allocate codec context";
        return false;
    }

    if (m_impl->use_hw && m_impl->hw_device_ctx) {
        m_impl->codec_ctx->hw_device_ctx = av_buffer_ref(m_impl->hw_device_ctx);
        m_impl->codec_ctx->get_format = &FFmpegDecoder::get_hw_format;
        m_impl->codec_ctx->opaque = m_impl.get();
    }

    // Set decoder options for performance
    // thread_count: 0=auto (may oversubscribe), 1-4 recommended per decoder instance
    m_impl->codec_ctx->thread_count = (opts.thread_count > 0) ? opts.thread_count : 2;
    m_impl->codec_ctx->thread_type = FF_THREAD_SLICE;  // Slice threading is faster for real-time

    // Skip loop filter for faster decoding (slight quality loss, ~20-30% speedup)
    if (opts.skip_loop_filter) {
        m_impl->codec_ctx->skip_loop_filter = AVDISCARD_ALL;
        // Also skip IDCT for non-reference frames (~10% additional speedup)
        m_impl->codec_ctx->skip_idct = AVDISCARD_NONREF;
    }

    // Additional speed optimizations
    m_impl->codec_ctx->flags2 |= AV_CODEC_FLAG2_FAST;  // Enable speed optimizations

    // Error concealment - faster recovery from errors
    m_impl->codec_ctx->error_concealment = FF_EC_FAVOR_INTER;

    if (avcodec_open2(m_impl->codec_ctx, dec, nullptr) < 0) {
        m_last_error = "Failed to open codec";
        return false;
    }

    m_impl->frame = av_frame_alloc();
    m_impl->sw_frame = av_frame_alloc();
    m_impl->rgb_frame = av_frame_alloc();
    m_impl->packet = av_packet_alloc();

    if (!m_impl->frame || !m_impl->sw_frame || !m_impl->rgb_frame || !m_impl->packet) {
        m_last_error = "Failed to allocate frames/packet";
        return false;
    }

    m_impl->target_w = opts.target_width;
    m_impl->target_h = opts.target_height;

    return true;
}

uint32_t FFmpegDecoder::decode_file(const std::string& annexb_path,
                                    VideoCodec codec,
                                    const Options& opts,
                                    const FrameCallback& on_frame) {
    if (!init_decoder(codec, opts)) {
        return 0;
    }

    // Read entire file into memory (typically small chunks)
    std::ifstream f(annexb_path, std::ios::binary | std::ios::ate);
    if (!f) {
        m_last_error = "Cannot open file: " + annexb_path;
        return 0;
    }

    size_t file_size = static_cast<size_t>(f.tellg());
    f.seekg(0);

    std::vector<uint8_t> data(file_size);
    f.read(reinterpret_cast<char*>(data.data()), file_size);

    return decode_buffer(data.data(), data.size(), codec, opts, on_frame);
}

uint32_t FFmpegDecoder::decode_buffer(const uint8_t* data, size_t size,
                                       VideoCodec codec,
                                       const Options& opts,
                                       const FrameCallback& on_frame) {
    if (!m_impl->codec_ctx && !init_decoder(codec, opts)) {
        return 0;
    }

    uint32_t frames_decoded = 0;
    AVCodecParserContext* parser = av_parser_init(m_impl->codec_ctx->codec_id);
    if (!parser) {
        m_last_error = "Failed to init parser";
        return 0;
    }
    struct ParserGuard {
        AVCodecParserContext* p;
        ~ParserGuard() { if (p) av_parser_close(p); }
    };
    ParserGuard parser_guard{parser};

    const uint8_t* ptr = data;
    size_t remaining = size;

    while (remaining > 0) {
        int ret = av_parser_parse2(parser, m_impl->codec_ctx,
                                   &m_impl->packet->data, &m_impl->packet->size,
                                   ptr, static_cast<int>(remaining),
                                   AV_NOPTS_VALUE, AV_NOPTS_VALUE, 0);
        if (ret < 0) {
            break;
        }

        ptr += ret;
        remaining -= ret;

        if (m_impl->packet->size > 0) {
            ret = avcodec_send_packet(m_impl->codec_ctx, m_impl->packet);
            if (ret < 0 && ret != AVERROR(EAGAIN)) {
                continue;  // Skip bad packets
            }

            while (ret >= 0) {
                ret = avcodec_receive_frame(m_impl->codec_ctx, m_impl->frame);
                if (ret == AVERROR(EAGAIN) || ret == AVERROR_EOF) {
                    break;
                }
                if (ret < 0) {
                    break;
                }

                // Convert frame to RGB
                AVFrame* src_frame = m_impl->frame;

                // If hardware frame, transfer to software
                if (m_impl->use_hw && m_impl->frame->format == m_impl->hw_pix_fmt) {
                    if (av_hwframe_transfer_data(m_impl->sw_frame, m_impl->frame, 0) < 0) {
                        continue;
                    }
                    src_frame = m_impl->sw_frame;
                }

                uint32_t src_w = src_frame->width;
                uint32_t src_h = src_frame->height;
                uint32_t dst_w = (m_impl->target_w > 0) ? m_impl->target_w : src_w;
                uint32_t dst_h = (m_impl->target_h > 0) ? m_impl->target_h : src_h;

                // Setup scaler if needed
                if (!m_impl->sws_ctx ||
                    dst_w != static_cast<uint32_t>(m_impl->rgb_frame->width) ||
                    dst_h != static_cast<uint32_t>(m_impl->rgb_frame->height)) {

                    if (m_impl->sws_ctx) {
                        sws_freeContext(m_impl->sws_ctx);
                    }

                    m_impl->sws_ctx = sws_getContext(
                        src_w, src_h, static_cast<AVPixelFormat>(src_frame->format),
                        dst_w, dst_h, AV_PIX_FMT_RGB24,
                        SWS_FAST_BILINEAR, nullptr, nullptr, nullptr);

                    if (!m_impl->sws_ctx) {
                        continue;
                    }

                    // Reallocate RGB buffer
                    size_t rgb_size = (size_t)dst_w * (size_t)dst_h * 3u;
                    m_impl->rgb_buffer.resize(rgb_size);

                    m_impl->rgb_frame->width = dst_w;
                    m_impl->rgb_frame->height = dst_h;
                    m_impl->rgb_frame->format = AV_PIX_FMT_RGB24;
                }

                // Setup RGB frame pointers
                uint8_t* rgb_planes[4] = { m_impl->rgb_buffer.data(), nullptr, nullptr, nullptr };
                int rgb_strides[4] = { static_cast<int>(dst_w * 3), 0, 0, 0 };

                // Scale/convert to RGB
                sws_scale(m_impl->sws_ctx,
                          src_frame->data, src_frame->linesize,
                          0, src_h,
                          rgb_planes, rgb_strides);

                // Calculate timestamp
                int64_t pts_ms = 0;
                if (m_impl->frame->pts != AV_NOPTS_VALUE && m_impl->codec_ctx->time_base.den > 0) {
                    pts_ms = av_rescale_q(m_impl->frame->pts,
                                          m_impl->codec_ctx->time_base,
                                          {1, 1000});
                }

                // Callback
                on_frame(m_impl->rgb_buffer.data(), dst_w, dst_h, pts_ms);
                frames_decoded++;

                av_frame_unref(m_impl->frame);
                if (m_impl->use_hw) {
                    av_frame_unref(m_impl->sw_frame);
                }
            }
        }
    }

    // Flush decoder
    avcodec_send_packet(m_impl->codec_ctx, nullptr);
    while (true) {
        int ret = avcodec_receive_frame(m_impl->codec_ctx, m_impl->frame);
        if (ret == AVERROR_EOF || ret == AVERROR(EAGAIN)) {
            break;
        }
        if (ret < 0) {
            break;
        }

        // Same conversion as above (could refactor to shared function)
        AVFrame* src_frame = m_impl->frame;
        if (m_impl->use_hw && m_impl->frame->format == m_impl->hw_pix_fmt) {
            if (av_hwframe_transfer_data(m_impl->sw_frame, m_impl->frame, 0) < 0) {
                av_frame_unref(m_impl->frame);
                continue;  // Skip this frame on transfer failure
            }
            src_frame = m_impl->sw_frame;
        }

        if (m_impl->sws_ctx) {
            uint32_t dst_w = m_impl->rgb_frame->width;
            uint32_t dst_h = m_impl->rgb_frame->height;
            uint8_t* rgb_planes[4] = { m_impl->rgb_buffer.data(), nullptr, nullptr, nullptr };
            int rgb_strides[4] = { static_cast<int>(dst_w * 3), 0, 0, 0 };

            sws_scale(m_impl->sws_ctx,
                      src_frame->data, src_frame->linesize,
                      0, src_frame->height,
                      rgb_planes, rgb_strides);

            int64_t pts_ms = 0;
            if (m_impl->frame->pts != AV_NOPTS_VALUE && m_impl->codec_ctx->time_base.den > 0) {
                pts_ms = av_rescale_q(m_impl->frame->pts,
                                      m_impl->codec_ctx->time_base,
                                      {1, 1000});
            }

            on_frame(m_impl->rgb_buffer.data(), dst_w, dst_h, pts_ms);
            frames_decoded++;
        }

        av_frame_unref(m_impl->frame);
        if (m_impl->use_hw) {
            av_frame_unref(m_impl->sw_frame);
        }
    }

    return frames_decoded;
}

uint32_t FFmpegDecoder::decode_to_rgb(const std::string& annexb_path,
                                       VideoCodec codec,
                                       uint32_t target_w, uint32_t target_h,
                                       uint32_t max_frames,
                                       std::vector<uint8_t>& out_rgb,
                                       uint32_t& out_width, uint32_t& out_height) {
    out_rgb.clear();
    out_width = 0;
    out_height = 0;

    Options opts;
    opts.target_width = target_w;
    opts.target_height = target_h;
    opts.try_hwaccel = true;
    // New defaults for faster decoding are set in Options struct:
    // thread_count=2, skip_loop_filter=true, fast_bilinear=true

    uint32_t frame_count = 0;
    size_t frame_size = 0;

    auto on_frame = [&](const uint8_t* rgb, uint32_t w, uint32_t h, int64_t) {
        if (max_frames > 0 && frame_count >= max_frames) {
            return;
        }

        if (frame_count == 0) {
            out_width = w;
            out_height = h;
            frame_size = static_cast<size_t>(w) * h * 3;
            if (max_frames > 0) {
                out_rgb.reserve(frame_size * max_frames);
            }
        }

        size_t offset = out_rgb.size();
        out_rgb.resize(offset + frame_size);
        std::memcpy(out_rgb.data() + offset, rgb, frame_size);
        frame_count++;
    };

    decode_file(annexb_path, codec, opts, on_frame);
    return frame_count;
}

} // namespace tlx
