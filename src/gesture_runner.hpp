#pragma once

#include "server.hpp"

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <mutex>
#include <thread>

namespace tft {

struct TouchGesture {
    enum class Kind { Tap, Drag } kind = Kind::Tap;
    uint64_t pointer_id = proto::kPointerIdTftTap;
    int32_t x0 = 0;
    int32_t y0 = 0;
    int32_t x1 = 0;
    int32_t y1 = 0;
    uint16_t screen_w = 1920;
    uint16_t screen_h = 1080;
    int duration_ms = 18;
    int steps = 1;
};

class GestureRunner {
public:
    explicit GestureRunner(ControlSink& sink, bool async_mode = true);
    ~GestureRunner();

    GestureRunner(const GestureRunner&) = delete;
    GestureRunner& operator=(const GestureRunner&) = delete;

    void enqueue_tap(int32_t x, int32_t y, uint16_t w, uint16_t h,
                     int hold_ms = 18, uint64_t pointer_id = proto::kPointerIdTftTap);

    void enqueue_drag(int32_t x0, int32_t y0, int32_t x1, int32_t y1,
                      uint16_t w, uint16_t h, int duration_ms = 55, int steps = 8,
                      uint64_t pointer_id = proto::kPointerIdTftDrag);

    // Executes one gesture directly (when sleep_enabled == false, zero delay for unit tests)
    void execute_gesture(const TouchGesture& g, bool sleep_enabled);

    void stop();

private:
    void worker_loop();

    ControlSink& sink_;
    bool async_mode_ = true;
    std::atomic<bool> stop_flag_{false};
    std::mutex mu_;
    std::condition_variable cv_;
    std::deque<TouchGesture> queue_;
    std::thread worker_;
};

} // namespace tft
