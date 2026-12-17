#pragma once

#include <atomic>
#include <cstdint>
#include <string>
#include <thread>

namespace tft {

class AudioPlayer {
public:
    AudioPlayer() = default;
    ~AudioPlayer();

    AudioPlayer(const AudioPlayer&) = delete;
    AudioPlayer& operator=(const AudioPlayer&) = delete;

    bool start(int audio_fd);
    void stop();

    bool is_active() const { return active_.load(); }
    void set_muted(bool muted) { muted_.store(muted); }
    bool is_muted() const { return muted_.load(); }

private:
    void run_loop(int fd);

    std::atomic<bool> stop_flag_{false};
    std::atomic<bool> active_{false};
    std::atomic<bool> muted_{false};
    std::thread thread_;
};

} // namespace tft
