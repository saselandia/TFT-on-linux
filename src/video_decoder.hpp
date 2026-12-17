#pragma once

#include <atomic>
#include <cstdint>
#include <functional>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace tft {

enum class FramePixelFormat {
    None,
    IYUV, // Y, U, V planar 4:2:0
    NV12, // Y plane + interleaved UV plane
    BGRA, // 32-bit BGRA/ARGB (used for RGBA fallback or demo scene)
};

struct DecodedFrame {
    FramePixelFormat format = FramePixelFormat::None;
    int width = 0;
    int height = 0;
    uint64_t sequence = 0;

    // Plane buffers & strides (used according to format)
    std::vector<uint8_t> plane0;
    std::vector<uint8_t> plane1;
    std::vector<uint8_t> plane2;
    int stride0 = 0;
    int stride1 = 0;
    int stride2 = 0;
};

struct VideoStats {
    int width = 0;
    int height = 0;
    double fps = 0.0;
    double mbps = 0.0;
    std::string codec_name;
    std::string hwdec_name; // "cuda", "vaapi", "vulkan", "sw"
    uint64_t frames_decoded = 0;
    bool ended = false;
};

class VideoDecoder {
public:
    VideoDecoder() = default;
    ~VideoDecoder();

    VideoDecoder(const VideoDecoder&) = delete;
    VideoDecoder& operator=(const VideoDecoder&) = delete;

    // Starts background demux + decode thread on video_fd.
    // on_new_frame is called on the decode thread whenever a new frame is ready (e.g. SDL_PushEvent).
    bool start(int video_fd, const std::string& hwdec_pref, std::function<void()> on_new_frame);
    void stop();

    // Non-blocking: swaps out the latest decoded frame if sequence > last_seq.
    bool consume_latest_frame(uint64_t last_seq, DecodedFrame& out);
    VideoStats stats() const;
    bool has_ended() const { return ended_.load(); }

private:
    void run_loop(int fd, std::string hwdec_pref);

    std::atomic<bool> stop_flag_{false};
    std::atomic<bool> ended_{false};
    std::thread thread_;
    std::function<void()> on_new_frame_;

    mutable std::mutex frame_mu_;
    DecodedFrame latest_;
    uint64_t frame_seq_ = 0;

    mutable std::mutex stats_mu_;
    VideoStats stats_;
};

} // namespace tft
