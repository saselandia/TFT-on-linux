#pragma once

#include "gesture_runner.hpp"
#include "profile.hpp"
#include "server.hpp"

#include <SDL2/SDL.h>
#include <chrono>
#include <cstdint>
#include <deque>
#include <string>

namespace tft {

enum class InputMode {
    Game,
    Typing,
    Calibrating,
};

struct VisualEffect {
    enum class Kind { TapRipple, DragTrail } kind = Kind::TapRipple;
    double x0 = 0.0;
    double y0 = 0.0;
    double x1 = 0.0;
    double y1 = 0.0;
    std::string label;
    uint32_t rgba = 0xD4AF37FFu; // TFT gold
    std::chrono::steady_clock::time_point created;
    double duration_sec = 0.40;
};

struct ToastMessage {
    std::string text;
    uint32_t accent_rgba = 0x38BDF8FFu;
    std::chrono::steady_clock::time_point created;
    double duration_sec = 2.2;
};

struct SystemCommand {
    bool quit = false;
    bool toggle_fullscreen = false;
    bool toggle_hud = false;
    bool toggle_status_bar = false;
    bool toggle_screen_power = false;
    bool reload_profile = false;
    bool save_profile = false;
    // Meta overlay
    bool toggle_meta_panel = false; // F3
    bool next_comp = false;         // F7
    bool prev_comp = false;         // F6
    bool pick_suggested_comp = false; // Ctrl+F7: jump to the comp that best fits this game
    bool toggle_suggest_mode = false; // Ctrl+F6: comps list by your units <-> best meta comps
    bool capture_frame = false;     // F10: dump raw decoded frame to PNG (OCR calibration)
    bool shop_changed = false;      // reroll / buy / shop toggle / lock: rescan shop
    bool sold_unit = false;         // E: the overlay infers which unit from the gold delta
};

class TftInputEngine {
public:
    TftInputEngine(ControlSink& sink, GestureRunner& gestures, TftProfile& profile);

    InputMode mode() const { return mode_; }
    void set_mode(InputMode m);
    int scout_index() const { return scout_index_; }
    uint64_t total_hotkeys_fired() const { return total_hotkeys_fired_; }
    bool cursor_inside_video() const { return cursor_inside_; }
    double cursor_nx() const { return cursor_nx_; }
    double cursor_ny() const { return cursor_ny_; }
    const std::string& selected_calib_id() const { return calib_drag_id_; }
    int selected_calib_scout() const { return calib_drag_scout_; }
    bool profile_dirty() const { return profile_dirty_; }
    void clear_profile_dirty() { profile_dirty_ = false; }

    // Event handlers called from SDL2 main loop
    void on_mouse_motion(double wx, double wy, const ViewportTransform& vp);
    void on_mouse_button(uint8_t button, bool down, uint16_t mod, double wx, double wy, const ViewportTransform& vp);
    void on_mouse_wheel(float dx, float dy, const ViewportTransform& vp);
    SystemCommand on_key(SDL_Keycode key, uint16_t mod, bool down, bool repeat, const ViewportTransform& vp);
    void on_text_input(const char* utf8);
    // Sends the newest coalesced drag position (call once after each SDL event batch)
    void flush_pending_motion();

    // Visual effects & toasts for HUD rendering
    void push_toast(const std::string& text, uint32_t accent_rgba = 0x38BDF8FFu, double sec = 2.2);
    void prune_expired_effects();
    const std::deque<VisualEffect>& effects() const { return effects_; }
    const std::deque<ToastMessage>& toasts() const { return toasts_; }

    // Programmatic triggers (also used by unit tests)
    void trigger_named_tap(const std::string& point_id, const ViewportTransform& vp, const std::string& badge_override = {});
    void trigger_sell_under_cursor(const ViewportTransform& vp);
    void trigger_deploy_or_bench_under_cursor(const ViewportTransform& vp);
    void trigger_scout_step(int delta, const ViewportTransform& vp);
    void trigger_home_board(const ViewportTransform& vp);

private:
    bool handle_calibration_mouse_down(double nx, double ny);
    bool handle_calibration_key(SDL_Keycode key, uint16_t mod);
    void push_tap_effect(double nx, double ny, const std::string& label, uint32_t rgba);
    void push_drag_effect(double x0, double y0, double x1, double y1, const std::string& label, uint32_t rgba);

    ControlSink& sink_;
    GestureRunner& gestures_;
    TftProfile& profile_;

    InputMode mode_ = InputMode::Game;
    int scout_index_ = 0;
    uint64_t total_hotkeys_fired_ = 0;

    // Tracked cursor state
    bool cursor_inside_ = false;
    double cursor_nx_ = 0.5;
    double cursor_ny_ = 0.5;
    bool left_down_ = false;
    bool right_tactician_down_ = false; // follow mode: held touch tracks the cursor (carousel)
    bool right_pressed_ = false;
    std::chrono::steady_clock::time_point right_press_time_{};

    // Drag-move coalescing: high-polling mice emit up to 1000 motion events/s; flooding Android's
    // input queue with touch MOVEs makes drags lag behind the cursor. Cap at ~250 Hz, keep newest.
    std::chrono::steady_clock::time_point last_move_sent_{};
    bool move_pending_ = false;
    int32_t pending_fx_ = 0;
    int32_t pending_fy_ = 0;
    uint16_t pending_fw_ = 0;
    uint16_t pending_fh_ = 0;
    void send_drag_moves(int32_t fx, int32_t fy, uint16_t fw, uint16_t fh);

    // Calibration drag state
    std::string calib_drag_id_;
    int calib_drag_scout_ = -1;
    bool calib_drag_bench_line_ = false;
    bool profile_dirty_ = false;

    std::deque<VisualEffect> effects_;
    std::deque<ToastMessage> toasts_;
};

} // namespace tft
