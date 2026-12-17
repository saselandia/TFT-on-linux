#include "video_decoder.hpp"
#include "log.hpp"
#include "protocol.hpp"
#include "server.hpp"

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavutil/hwcontext.h>
#include <libavutil/imgutils.h>
#include <libavutil/pixdesc.h>
#include <libswscale/swscale.h>
}

#include <algorithm>
#include <chrono>
#include <cstring>

namespace tft {

namespace {

AVCodecID to_av_video_codec(uint32_t codec_id) {
    switch (codec_id) {
        case proto::kCodecH264: return AV_CODEC_ID_H264;
        case proto::kCodecH265: return AV_CODEC_ID_HEVC;
        case proto::kCodecAV1:  return AV_CODEC_ID_AV1;
        case proto::kCodecVP8:  return AV_CODEC_ID_VP8;
        case proto::kCodecVP9:  return AV_CODEC_ID_VP9;
        default:                return AV_CODEC_ID_NONE;
    }
}

struct HwState {
    AVPixelFormat hw_pix_fmt = AV_PIX_FMT_NONE;
    AVBufferRef* hw_device_ctx = nullptr;
    std::string name = "sw";
};

AVPixelFormat hw_get_format_cb(AVCodecContext* ctx, const AVPixelFormat* pix_fmts) {
    auto* hw = static_cast<HwState*>(ctx->opaque);
    if (hw && hw->hw_pix_fmt != AV_PIX_FMT_NONE) {
        for (const AVPixelFormat* p = pix_fmts; *p != AV_PIX_FMT_NONE; ++p) {
            if (*p == hw->hw_pix_fmt) {
                return *p;
            }
        }
    }
    return pix_fmts[0];
}

void try_init_hwdec(AVCodecContext* ctx, const AVCodec* codec, const std::string& pref, HwState& hw) {
    if (pref == "off" || pref == "none") return;

    std::vector<AVHWDeviceType> candidates;
    if (pref == "auto") {
        candidates = {AV_HWDEVICE_TYPE_CUDA, AV_HWDEVICE_TYPE_VAAPI, AV_HWDEVICE_TYPE_VULKAN};
    } else if (pref == "cuda") {
        candidates = {AV_HWDEVICE_TYPE_CUDA};
    } else if (pref == "vaapi") {
        candidates = {AV_HWDEVICE_TYPE_VAAPI};
    } else if (pref == "vulkan") {
        candidates = {AV_HWDEVICE_TYPE_VULKAN};
    }

    for (AVHWDeviceType dev_type : candidates) {
        AVPixelFormat matched = AV_PIX_FMT_NONE;
        for (int i = 0;; ++i) {
            const AVCodecHWConfig* cfg = avcodec_get_hw_config(codec, i);
            if (!cfg) break;
            if ((cfg->methods & AV_CODEC_HW_CONFIG_METHOD_HW_DEVICE_CTX) && cfg->device_type == dev_type) {
                matched = cfg->pix_fmt;
                break;
            }
        }
        if (matched == AV_PIX_FMT_NONE) continue;

        AVBufferRef* dev_ctx = nullptr;
        if (av_hwdevice_ctx_create(&dev_ctx, dev_type, nullptr, nullptr, 0) == 0) {
            hw.hw_pix_fmt = matched;
            hw.hw_device_ctx = dev_ctx;
            hw.name = av_hwdevice_get_type_name(dev_type);
            ctx->hw_device_ctx = av_buffer_ref(dev_ctx);
            ctx->opaque = &hw;
            ctx->get_format = hw_get_format_cb;
            LOGI("video", "Hardware decoding enabled: %s (%s)",
                 hw.name.c_str(), av_get_pix_fmt_name(matched));
            return;
        }
    }
    LOGI("video", "Using low-latency software video decoding");
}

void copy_plane(std::vector<uint8_t>& dst, int& dst_stride, const uint8_t* src, int src_stride, int row_bytes, int rows) {
    dst_stride = row_bytes;
    dst.resize(static_cast<size_t>(row_bytes) * static_cast<size_t>(rows));
    for (int y = 0; y < rows; ++y) {
        std::memcpy(dst.data() + static_cast<size_t>(y) * row_bytes,
                    src + static_cast<size_t>(y) * src_stride,
                    static_cast<size_t>(row_bytes));
    }
}

struct SwsConverter {
    SwsContext* ctx = nullptr;
    int src_w = 0;
    int src_h = 0;
    AVPixelFormat src_fmt = AV_PIX_FMT_NONE;

    ~SwsConverter() {
        if (ctx) sws_freeContext(ctx);
    }

    bool to_iyuv(const AVFrame* frame, DecodedFrame& out) {
        if (!ctx || src_w != frame->width || src_h != frame->height || src_fmt != frame->format) {
            if (ctx) sws_freeContext(ctx);
            src_w = frame->width;
            src_h = frame->height;
            src_fmt = static_cast<AVPixelFormat>(frame->format);
            ctx = sws_getContext(src_w, src_h, src_fmt,
                                 src_w, src_h, AV_PIX_FMT_YUV420P,
                                 SWS_BILINEAR, nullptr, nullptr, nullptr);
            if (!ctx) return false;
        }
        int w = frame->width;
        int h = frame->height;
        int cw = (w + 1) / 2;
        int ch = (h + 1) / 2;
        out.format = FramePixelFormat::IYUV;
        out.width = w;
        out.height = h;
        out.stride0 = w;
        out.stride1 = cw;
        out.stride2 = cw;
        out.plane0.resize(static_cast<size_t>(w) * h);
        out.plane1.resize(static_cast<size_t>(cw) * ch);
        out.plane2.resize(static_cast<size_t>(cw) * ch);

        uint8_t* dst_data[4] = {out.plane0.data(), out.plane1.data(), out.plane2.data(), nullptr};
        int dst_linesize[4] = {w, cw, cw, 0};
        sws_scale(ctx, frame->data, frame->linesize, 0, h, dst_data, dst_linesize);
        return true;
    }
};

} // namespace

VideoDecoder::~VideoDecoder() {
    stop();
}

bool VideoDecoder::start(int video_fd, const std::string& hwdec_pref, std::function<void()> on_new_frame) {
    stop();
    if (video_fd < 0) return false;
    stop_flag_.store(false);
    ended_.store(false);
    on_new_frame_ = std::move(on_new_frame);
    thread_ = std::thread(&VideoDecoder::run_loop, this, video_fd, hwdec_pref);
    return true;
}

void VideoDecoder::stop() {
    stop_flag_.store(true);
    if (thread_.joinable()) {
        thread_.join();
    }
}

bool VideoDecoder::consume_latest_frame(uint64_t last_seq, DecodedFrame& out) {
    std::lock_guard<std::mutex> lk(frame_mu_);
    if (latest_.format == FramePixelFormat::None || latest_.sequence <= last_seq) {
        return false;
    }
    out = latest_;
    return true;
}

VideoStats VideoDecoder::stats() const {
    std::lock_guard<std::mutex> lk(stats_mu_);
    return stats_;
}

void VideoDecoder::run_loop(int fd, std::string hwdec_pref) {
    uint8_t codec_buf[4] = {};
    if (!ScrcpyServerSession::recv_all(fd, codec_buf, 4)) {
        LOGE("video", "Failed to read video codec header");
        ended_.store(true);
        return;
    }
    uint32_t raw_codec_id = proto::read_u32be(codec_buf);
    if (raw_codec_id == 0 || raw_codec_id == 1) {
        LOGE("video", "Device disabled or failed video stream (code=%u)", raw_codec_id);
        ended_.store(true);
        return;
    }

    AVCodecID av_codec_id = to_av_video_codec(raw_codec_id);
    const AVCodec* codec = avcodec_find_decoder(av_codec_id);
    if (!codec) {
        LOGE("video", "FFmpeg decoder not found for codec %s (0x%08x)",
             proto::codec_id_name(raw_codec_id), raw_codec_id);
        ended_.store(true);
        return;
    }

    // Read mandatory initial 12-byte session header
    uint8_t hdr_buf[proto::kPacketHeaderSize] = {};
    if (!ScrcpyServerSession::recv_all(fd, hdr_buf, sizeof(hdr_buf))) {
        LOGE("video", "Failed to read initial video session header");
        ended_.store(true);
        return;
    }
    proto::PacketHeader init_hdr = proto::parse_packet_header(hdr_buf);
    if (!init_hdr.is_session || init_hdr.width == 0 || init_hdr.height == 0) {
        LOGE("video", "Expected valid initial video session header");
        ended_.store(true);
        return;
    }

    int cur_w = static_cast<int>(init_hdr.width);
    int cur_h = static_cast<int>(init_hdr.height);
    LOGI("video", "Stream opened: %s %dx%d", proto::codec_id_name(raw_codec_id), cur_w, cur_h);

    AVCodecContext* ctx = nullptr;
    HwState hw{};
    auto open_decoder = [&](int w, int h, const std::string& pref) -> bool {
        if (ctx) avcodec_free_context(&ctx);
        if (hw.hw_device_ctx) {
            av_buffer_unref(&hw.hw_device_ctx);
            hw.hw_pix_fmt = AV_PIX_FMT_NONE;
            hw.name = "sw";
        }
        ctx = avcodec_alloc_context3(codec);
        if (!ctx) return false;
        ctx->width = w;
        ctx->height = h;
        ctx->pix_fmt = AV_PIX_FMT_YUV420P;
        ctx->flags |= AV_CODEC_FLAG_LOW_DELAY;
        ctx->flags2 |= AV_CODEC_FLAG2_FAST;

        try_init_hwdec(ctx, codec, pref, hw);
        if (hw.hw_device_ctx == nullptr) {
            ctx->thread_count = 4;
            ctx->thread_type = FF_THREAD_SLICE;
        }
        if (avcodec_open2(ctx, codec, nullptr) < 0) {
            LOGW("video", "avcodec_open2 failed with hwdec=%s, falling back to software", hw.name.c_str());
            avcodec_free_context(&ctx);
            if (hw.hw_device_ctx) av_buffer_unref(&hw.hw_device_ctx);
            hw = {};
            ctx = avcodec_alloc_context3(codec);
            if (!ctx) return false;
            ctx->width = w;
            ctx->height = h;
            ctx->flags |= AV_CODEC_FLAG_LOW_DELAY;
            ctx->thread_count = 4;
            ctx->thread_type = FF_THREAD_SLICE;
            if (avcodec_open2(ctx, codec, nullptr) < 0) {
                avcodec_free_context(&ctx);
                return false;
            }
        }
        {
            std::lock_guard<std::mutex> lk(stats_mu_);
            stats_.width = w;
            stats_.height = h;
            stats_.codec_name = proto::codec_id_name(raw_codec_id);
            stats_.hwdec_name = hw.name;
        }
        return true;
    };

    if (!open_decoder(cur_w, cur_h, hwdec_pref)) {
        LOGE("video", "Failed to initialize video decoder");
        ended_.store(true);
        return;
    }

    const bool must_merge_config = (raw_codec_id == proto::kCodecH264 || raw_codec_id == proto::kCodecH265);
    std::vector<uint8_t> config_blob;
    AVPacket* pkt = av_packet_alloc();
    AVFrame* frame = av_frame_alloc();
    AVFrame* sw_frame = av_frame_alloc();
    SwsConverter sws;
    DecodedFrame staging;

    auto win_start = std::chrono::steady_clock::now();
    uint64_t win_frames = 0;
    uint64_t win_bytes = 0;
    bool hw_fallback_done = false;

    while (!stop_flag_.load()) {
        if (!ScrcpyServerSession::recv_all(fd, hdr_buf, sizeof(hdr_buf))) {
            break;
        }
        proto::PacketHeader ph = proto::parse_packet_header(hdr_buf);
        if (ph.is_session) {
            if (ph.width > 0 && ph.height > 0) {
                cur_w = static_cast<int>(ph.width);
                cur_h = static_cast<int>(ph.height);
                LOGI("video", "Dynamic resolution change -> %dx%d", cur_w, cur_h);
                config_blob.clear();
                if (!open_decoder(cur_w, cur_h, hw_fallback_done ? "off" : hwdec_pref)) {
                    break;
                }
            }
            continue;
        }

        if (ph.size == 0 || ph.size > proto::kMaxPacketSize) {
            LOGE("video", "Invalid packet size: %u", ph.size);
            break;
        }

        av_packet_unref(pkt);
        if (av_new_packet(pkt, static_cast<int>(ph.size)) < 0) {
            break;
        }
        if (!ScrcpyServerSession::recv_all(fd, pkt->data, ph.size)) {
            break;
        }
        win_bytes += ph.size;

        if (ph.is_config) {
            if (must_merge_config) {
                config_blob.assign(pkt->data, pkt->data + pkt->size);
            }
            // Do not feed bare H.264/H.265 SPS/PPS config packets to the decoder
            // (CUDA/NVDEC returns AVERROR_INVALIDDATA for config-only packets);
            // they are prepended to the immediately following keyframe instead.
            continue;
        } else {
            pkt->pts = ph.pts;
            if (ph.is_keyframe) {
                pkt->flags |= AV_PKT_FLAG_KEY;
                if (must_merge_config && !config_blob.empty()) {
                    size_t cfg_sz = config_blob.size();
                    size_t media_sz = static_cast<size_t>(pkt->size);
                    if (av_grow_packet(pkt, static_cast<int>(cfg_sz)) == 0) {
                        std::memmove(pkt->data + cfg_sz, pkt->data, media_sz);
                        std::memcpy(pkt->data, config_blob.data(), cfg_sz);
                    }
                }
            }
        }
        pkt->dts = pkt->pts;

        int ret = avcodec_send_packet(ctx, pkt);
        if (ret < 0 && hw.hw_device_ctx && !hw_fallback_done) {
            LOGW("video", "HW decode packet error (%d), falling back to software", ret);
            hw_fallback_done = true;
            if (!open_decoder(cur_w, cur_h, "off")) break;
            ret = avcodec_send_packet(ctx, pkt);
        }
        if (ret < 0) {
            continue;
        }

        while (!stop_flag_.load()) {
            ret = avcodec_receive_frame(ctx, frame);
            if (ret == AVERROR(EAGAIN) || ret == AVERROR_EOF) break;
            if (ret < 0) break;

            AVFrame* src = frame;
            if (hw.hw_pix_fmt != AV_PIX_FMT_NONE && frame->format == hw.hw_pix_fmt) {
                av_frame_unref(sw_frame);
                if (av_hwframe_transfer_data(sw_frame, frame, 0) < 0) {
                    av_frame_unref(frame);
                    continue;
                }
                src = sw_frame;
            }

            bool ok_copy = false;
            if (src->format == AV_PIX_FMT_YUV420P || src->format == AV_PIX_FMT_YUVJ420P) {
                staging.format = FramePixelFormat::IYUV;
                staging.width = src->width;
                staging.height = src->height;
                copy_plane(staging.plane0, staging.stride0, src->data[0], src->linesize[0], src->width, src->height);
                copy_plane(staging.plane1, staging.stride1, src->data[1], src->linesize[1], (src->width + 1) / 2, (src->height + 1) / 2);
                copy_plane(staging.plane2, staging.stride2, src->data[2], src->linesize[2], (src->width + 1) / 2, (src->height + 1) / 2);
                ok_copy = true;
            } else if (src->format == AV_PIX_FMT_NV12) {
                staging.format = FramePixelFormat::NV12;
                staging.width = src->width;
                staging.height = src->height;
                copy_plane(staging.plane0, staging.stride0, src->data[0], src->linesize[0], src->width, src->height);
                copy_plane(staging.plane1, staging.stride1, src->data[1], src->linesize[1], ((src->width + 1) / 2) * 2, (src->height + 1) / 2);
                staging.plane2.clear();
                staging.stride2 = 0;
                ok_copy = true;
            } else {
                ok_copy = sws.to_iyuv(src, staging);
            }

            if (ok_copy) {
                {
                    std::lock_guard<std::mutex> lk(frame_mu_);
                    staging.sequence = ++frame_seq_;
                    std::swap(latest_, staging);
                }
                win_frames++;
                auto now = std::chrono::steady_clock::now();
                double dt = std::chrono::duration<double>(now - win_start).count();
                if (dt >= 0.5) {
                    std::lock_guard<std::mutex> lk(stats_mu_);
                    stats_.fps = static_cast<double>(win_frames) / dt;
                    stats_.mbps = (static_cast<double>(win_bytes) * 8.0) / (dt * 1'000'000.0);
                    stats_.width = src->width;
                    stats_.height = src->height;
                    stats_.frames_decoded += win_frames;
                    win_frames = 0;
                    win_bytes = 0;
                    win_start = now;
                }
                if (on_new_frame_) {
                    on_new_frame_();
                }
            }

            av_frame_unref(frame);
        }
    }

    av_frame_free(&sw_frame);
    av_frame_free(&frame);
    av_packet_free(&pkt);
    if (ctx) avcodec_free_context(&ctx);
    if (hw.hw_device_ctx) av_buffer_unref(&hw.hw_device_ctx);

    {
        std::lock_guard<std::mutex> lk(stats_mu_);
        stats_.ended = true;
    }
    ended_.store(true);
    if (on_new_frame_) on_new_frame_();
}

} // namespace tft
