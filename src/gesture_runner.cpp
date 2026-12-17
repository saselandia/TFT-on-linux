#include "gesture_runner.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>

namespace tft {

GestureRunner::GestureRunner(ControlSink& sink, bool async_mode)
    : sink_(sink), async_mode_(async_mode) {
    if (async_mode_) {
        worker_ = std::thread(&GestureRunner::worker_loop, this);
    }
}

GestureRunner::~GestureRunner() {
    stop();
}

void GestureRunner::stop() {
    stop_flag_.store(true);
    cv_.notify_all();
    if (worker_.joinable()) {
        worker_.join();
    }
}

void GestureRunner::enqueue_tap(int32_t x, int32_t y, uint16_t w, uint16_t h,
                                int hold_ms, uint64_t pointer_id) {
    TouchGesture g;
    g.kind = TouchGesture::Kind::Tap;
    g.pointer_id = pointer_id;
    g.x0 = g.x1 = x;
    g.y0 = g.y1 = y;
    g.screen_w = w;
    g.screen_h = h;
    g.duration_ms = std::clamp(hold_ms, 5, 250);
    g.steps = 1;

    if (!async_mode_) {
        execute_gesture(g, false);
        return;
    }
    {
        std::lock_guard<std::mutex> lk(mu_);
        if (queue_.size() < 16) {
            queue_.push_back(g);
        }
    }
    cv_.notify_one();
}

void GestureRunner::enqueue_drag(int32_t x0, int32_t y0, int32_t x1, int32_t y1,
                                 uint16_t w, uint16_t h, int duration_ms, int steps,
                                 uint64_t pointer_id) {
    TouchGesture g;
    g.kind = TouchGesture::Kind::Drag;
    g.pointer_id = pointer_id;
    g.x0 = x0;
    g.y0 = y0;
    g.x1 = x1;
    g.y1 = y1;
    g.screen_w = w;
    g.screen_h = h;
    g.duration_ms = std::clamp(duration_ms, 15, 500);
    g.steps = std::clamp(steps, 2, 30);

    if (!async_mode_) {
        execute_gesture(g, false);
        return;
    }
    {
        std::lock_guard<std::mutex> lk(mu_);
        if (queue_.size() < 16) {
            queue_.push_back(g);
        }
    }
    cv_.notify_one();
}

void GestureRunner::execute_gesture(const TouchGesture& g, bool sleep_enabled) {
    auto wait_ms = [&](int ms) {
        if (sleep_enabled && ms > 0 && !stop_flag_.load()) {
            std::this_thread::sleep_for(std::chrono::milliseconds(ms));
        }
    };

    if (g.kind == TouchGesture::Kind::Tap) {
        sink_.send_touch(proto::MotionAction::Down, g.pointer_id, g.x0, g.y0,
                         g.screen_w, g.screen_h, 1.0f);
        wait_ms(g.duration_ms);
        sink_.send_touch(proto::MotionAction::Up, g.pointer_id, g.x0, g.y0,
                         g.screen_w, g.screen_h, 0.0f);
        return;
    }

    // Smooth Drag:
    // 1) Press down at source and settle briefly (~12ms) so TFT Mobile grabs the unit
    sink_.send_touch(proto::MotionAction::Down, g.pointer_id, g.x0, g.y0,
                     g.screen_w, g.screen_h, 1.0f);
    wait_ms(12);

    // 2) Interpolate smoothly (ease-out quad) across g.steps points to destination
    int move_budget = std::max(8, g.duration_ms - 22);
    int step_ms = std::max(2, move_budget / g.steps);
    for (int i = 1; i <= g.steps; ++i) {
        double t = static_cast<double>(i) / static_cast<double>(g.steps);
        // Smooth ease-out curve for natural finger acceleration
        double eased = 1.0 - (1.0 - t) * (1.0 - t);
        int32_t x = static_cast<int32_t>(std::lround(g.x0 + (g.x1 - g.x0) * eased));
        int32_t y = static_cast<int32_t>(std::lround(g.y0 + (g.y1 - g.y0) * eased));
        sink_.send_touch(proto::MotionAction::Move, g.pointer_id, x, y,
                         g.screen_w, g.screen_h, 1.0f);
        wait_ms(step_ms);
    }

    // 3) Brief settle on destination (~10ms) so Sell/Drop zone highlights before release
    wait_ms(10);
    sink_.send_touch(proto::MotionAction::Up, g.pointer_id, g.x1, g.y1,
                     g.screen_w, g.screen_h, 0.0f);
}

void GestureRunner::worker_loop() {
    while (!stop_flag_.load()) {
        TouchGesture g;
        {
            std::unique_lock<std::mutex> lk(mu_);
            cv_.wait(lk, [&] { return stop_flag_.load() || !queue_.empty(); });
            if (stop_flag_.load()) break;
            g = queue_.front();
            queue_.pop_front();
        }
        execute_gesture(g, true);
    }
}

} // namespace tft
