#include "audio_player.hpp"
#include "log.hpp"
#include "protocol.hpp"
#include "server.hpp"

#include <SDL2/SDL.h>

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavutil/channel_layout.h>
#include <libavutil/opt.h>
#include <libswresample/swresample.h>
}

#include <cstring>
#include <vector>

namespace tft {

namespace {

AVCodecID to_av_audio_codec(uint32_t codec_id) {
    switch (codec_id) {
        case proto::kCodecOpus: return AV_CODEC_ID_OPUS;
        case proto::kCodecAAC:  return AV_CODEC_ID_AAC;
        case proto::kCodecFLAC: return AV_CODEC_ID_FLAC;
        case proto::kCodecRaw:  return AV_CODEC_ID_PCM_S16LE;
        default:                return AV_CODEC_ID_NONE;
    }
}

constexpr int kTargetSampleRate = 48000;
constexpr int kTargetChannels = 2;
constexpr uint32_t kBytesPerSecond = kTargetSampleRate * kTargetChannels * sizeof(int16_t);
// Keep latency tight: cap audio queue to ~90ms
constexpr uint32_t kMaxQueuedBytes = (kBytesPerSecond * 90) / 1000;

} // namespace

AudioPlayer::~AudioPlayer() {
    stop();
}

bool AudioPlayer::start(int audio_fd) {
    stop();
    if (audio_fd < 0) return false;
    stop_flag_.store(false);
    thread_ = std::thread(&AudioPlayer::run_loop, this, audio_fd);
    return true;
}

void AudioPlayer::stop() {
    stop_flag_.store(true);
    if (thread_.joinable()) {
        thread_.join();
    }
    active_.store(false);
}

void AudioPlayer::run_loop(int fd) {
    uint8_t codec_buf[4] = {};
    if (!ScrcpyServerSession::recv_all(fd, codec_buf, 4)) {
        LOGW("audio", "Audio stream closed before codec header");
        return;
    }
    uint32_t raw_codec_id = proto::read_u32be(codec_buf);
    if (raw_codec_id == 0) {
        LOGW("audio", "Audio capture disabled by Android device (requires Android 11+)");
        return;
    }
    if (raw_codec_id == 1) {
        LOGW("audio", "Android audio encoder configuration error; continuing without audio");
        return;
    }

    AVCodecID av_codec_id = to_av_audio_codec(raw_codec_id);
    if (av_codec_id == AV_CODEC_ID_NONE) {
        LOGW("audio", "Unsupported audio codec id 0x%08x", raw_codec_id);
        return;
    }

    SDL_AudioSpec want{};
    want.freq = kTargetSampleRate;
    want.format = AUDIO_S16SYS;
    want.channels = kTargetChannels;
    want.samples = 512; // ~10.6 ms buffer for low-latency audio
    SDL_AudioSpec have{};
    SDL_AudioDeviceID dev = SDL_OpenAudioDevice(nullptr, 0, &want, &have, 0);
    if (dev == 0) {
        LOGW("audio", "SDL_OpenAudioDevice failed: %s (continuing without audio)", SDL_GetError());
        return;
    }
    SDL_PauseAudioDevice(dev, 0);

    AVCodecContext* ctx = nullptr;
    SwrContext* swr = nullptr;
    AVPacket* pkt = av_packet_alloc();
    AVFrame* frame = av_frame_alloc();
    const bool is_raw_pcm = (raw_codec_id == proto::kCodecRaw);

    if (!is_raw_pcm) {
        const AVCodec* codec = avcodec_find_decoder(av_codec_id);
        if (!codec) {
            LOGW("audio", "FFmpeg audio decoder not found for %s", proto::codec_id_name(raw_codec_id));
            SDL_CloseAudioDevice(dev);
            av_packet_free(&pkt);
            av_frame_free(&frame);
            return;
        }
        ctx = avcodec_alloc_context3(codec);
        ctx->sample_rate = kTargetSampleRate;
        av_channel_layout_default(&ctx->ch_layout, kTargetChannels);
        if (raw_codec_id == proto::kCodecFLAC) {
            ctx->sample_fmt = AV_SAMPLE_FMT_S16;
        }
        if (avcodec_open2(ctx, codec, nullptr) < 0) {
            LOGW("audio", "Failed to open audio decoder %s", proto::codec_id_name(raw_codec_id));
            avcodec_free_context(&ctx);
            SDL_CloseAudioDevice(dev);
            av_packet_free(&pkt);
            av_frame_free(&frame);
            return;
        }
    }

    active_.store(true);
    LOGI("audio", "Audio stream active: %s 48kHz stereo (driver: %s)",
         proto::codec_id_name(raw_codec_id),
         SDL_GetCurrentAudioDriver() ? SDL_GetCurrentAudioDriver() : "unknown");

    std::vector<int16_t> out_pcm;
    uint8_t hdr_buf[proto::kPacketHeaderSize] = {};

    auto queue_pcm = [&](const void* data, uint32_t bytes) {
        if (muted_.load() || bytes == 0) return;
        if (SDL_GetQueuedAudioSize(dev) > kMaxQueuedBytes) {
            SDL_ClearQueuedAudio(dev);
        }
        SDL_QueueAudio(dev, data, bytes);
    };

    while (!stop_flag_.load()) {
        if (!ScrcpyServerSession::recv_all(fd, hdr_buf, sizeof(hdr_buf))) {
            break;
        }
        proto::PacketHeader ph = proto::parse_packet_header(hdr_buf);
        if (ph.is_session) continue;
        if (ph.size == 0 || ph.size > 4u * 1024u * 1024u) break;

        av_packet_unref(pkt);
        if (av_new_packet(pkt, static_cast<int>(ph.size)) < 0) break;
        if (!ScrcpyServerSession::recv_all(fd, pkt->data, ph.size)) break;

        if (ph.is_config) {
            // Opus CSD (OpusHead) is not a raw Opus audio packet; skip it for Opus.
            // Pass config packets only for codecs that consume in-band config (e.g. AAC/FLAC).
            if (ctx && !is_raw_pcm && raw_codec_id != proto::kCodecOpus) {
                avcodec_send_packet(ctx, pkt);
            }
            continue;
        }

        if (is_raw_pcm) {
            queue_pcm(pkt->data, static_cast<uint32_t>(pkt->size));
            continue;
        }

        if (avcodec_send_packet(ctx, pkt) < 0) {
            continue;
        }
        while (!stop_flag_.load()) {
            int ret = avcodec_receive_frame(ctx, frame);
            if (ret == AVERROR(EAGAIN) || ret == AVERROR_EOF) break;
            if (ret < 0) break;

            if (!swr) {
                AVChannelLayout out_layout = AV_CHANNEL_LAYOUT_STEREO;
                if (swr_alloc_set_opts2(&swr,
                                        &out_layout, AV_SAMPLE_FMT_S16, kTargetSampleRate,
                                        &frame->ch_layout, static_cast<AVSampleFormat>(frame->format),
                                        frame->sample_rate > 0 ? frame->sample_rate : kTargetSampleRate,
                                        0, nullptr) < 0 ||
                    swr_init(swr) < 0) {
                    av_frame_unref(frame);
                    break;
                }
            }

            int max_out_samples = swr_get_out_samples(swr, frame->nb_samples) + 64;
            out_pcm.resize(static_cast<size_t>(max_out_samples) * kTargetChannels);
            uint8_t* out_ptr[1] = {reinterpret_cast<uint8_t*>(out_pcm.data())};
            int converted = swr_convert(swr, out_ptr, max_out_samples,
                                        const_cast<const uint8_t**>(frame->extended_data),
                                        frame->nb_samples);
            if (converted > 0) {
                queue_pcm(out_pcm.data(), static_cast<uint32_t>(converted * kTargetChannels * sizeof(int16_t)));
            }
            av_frame_unref(frame);
        }
    }

    if (swr) swr_free(&swr);
    if (ctx) avcodec_free_context(&ctx);
    av_frame_free(&frame);
    av_packet_free(&pkt);
    SDL_CloseAudioDevice(dev);
    active_.store(false);
}

} // namespace tft
