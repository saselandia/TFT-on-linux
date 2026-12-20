#include "tft_input.hpp"
#include "log.hpp"

#include <algorithm>
#include <cmath>

namespace tft {

namespace {

// Minimal Android keycode table for Typing Mode (nav / enter / backspace / esc)
constexpr uint32_t kAKeycodeBack       = 4;
constexpr uint32_t kAKeycodeDpadUp     = 19;
constexpr uint32_t kAKeycodeDpadDown   = 20;
constexpr uint32_t kAKeycodeDpadLeft   = 21;
constexpr uint32_t kAKeycodeDpadRight  = 22;
constexpr uint32_t kAKeycodeTab        = 61;
constexpr uint32_t kAKeycodeEnter      = 66;
constexpr uint32_t kAKeycodeDel        = 67;  // Backspace
constexpr uint32_t kAKeycodeEscape     = 111;
constexpr uint32_t kAKeycodeForwardDel = 112;

uint32_t sdl_key_to_android_special(SDL_Keycode key) {
    switch (key) {
        case SDLK_RETURN:
        case SDLK_KP_ENTER: return kAKeycodeEnter;
        case SDLK_BACKSPACE: return kAKeycodeDel;
        case SDLK_DELETE:    return kAKeycodeForwardDel;
        case SDLK_ESCAPE:    return kAKeycodeEscape;
        case SDLK_TAB:       return kAKeycodeTab;
        case SDLK_UP:        return kAKeycodeDpadUp;
        case SDLK_DOWN:      return kAKeycodeDpadDown;
        case SDLK_LEFT:      return kAKeycodeDpadLeft;
        case SDLK_RIGHT:     return kAKeycodeDpadRight;
        default:             return 0;
    }
}

constexpr uint32_t kColorGold    = 0xF5C542FFu;
constexpr uint32_t kColorCyan    = 0x38BDF8FFu;
constexpr uint32_t kColorCrimson = 0xF43F5EFFu;
constexpr uint32_t kColorEmerald = 0x34D399FFu;
constexpr uint32_t kColorViolet  = 0xA78BFAFFu;

} // namespace

TftInputEngine::TftInputEngine(ControlSink& sink, GestureRunner& gestures, TftProfile& profile)
    : sink_(sink), gestures_(gestures), profile_(profile), scout_index_(profile.home_scout_index) {}

void TftInputEngine::set_mode(InputMode m) {
    mode_ = m;
    calib_drag_id_.clear();
    calib_drag_scout_ = -1;
    calib_drag_bench_line_ = false;
    if (m == InputMode::Game) {
        push_toast("TFT Game Mode ON (hotkeys active)", kColorEmerald);
    } else if (m == InputMode::Typing) {
        push_toast("Typing Mode ON (F12 to return to TFT hotkeys)", kColorCyan);
    } else if (m == InputMode::Calibrating) {
        push_toast("Calibrator ON: drag nodes or hover + press key. F9 saves.", kColorGold, 4.0);
    }
}

void TftInputEngine::push_toast(const std::string& text, uint32_t accent_rgba, double sec) {
    ToastMessage t;
    t.text = text;
    t.accent_rgba = accent_rgba;
    t.created = std::chrono::steady_clock::now();
    t.duration_sec = sec;
    toasts_.push_back(std::move(t));
    while (toasts_.size() > 4) toasts_.pop_front();
}

void TftInputEngine::push_tap_effect(double nx, double ny, const std::string& label, uint32_t rgba) {
    VisualEffect e;
    e.kind = VisualEffect::Kind::TapRipple;
    e.x0 = e.x1 = nx;
    e.y0 = e.y1 = ny;
    e.label = label;
    e.rgba = rgba;
    e.created = std::chrono::steady_clock::now();
    e.duration_sec = 0.38;
    effects_.push_back(std::move(e));
    while (effects_.size() > 24) effects_.pop_front();
}

void TftInputEngine::push_drag_effect(double x0, double y0, double x1, double y1,
                                      const std::string& label, uint32_t rgba) {
    VisualEffect e;
    e.kind = VisualEffect::Kind::DragTrail;
    e.x0 = x0;
    e.y0 = y0;
    e.x1 = x1;
    e.y1 = y1;
    e.label = label;
    e.rgba = rgba;
    e.created = std::chrono::steady_clock::now();
    e.duration_sec = 0.55;
    effects_.push_back(std::move(e));
    while (effects_.size() > 24) effects_.pop_front();
}

void TftInputEngine::prune_expired_effects() {
    auto now = std::chrono::steady_clock::now();
    while (!effects_.empty()) {
        double age = std::chrono::duration<double>(now - effects_.front().created).count();
        if (age > effects_.front().duration_sec) effects_.pop_front();
        else break;
    }
    while (!toasts_.empty()) {
        double age = std::chrono::duration<double>(now - toasts_.front().created).count();
        if (age > toasts_.front().duration_sec) toasts_.pop_front();
        else break;
    }
}

void TftInputEngine::on_mouse_motion(double wx, double wy, const ViewportTransform& vp) {
    cursor_inside_ = vp.window_to_norm(wx, wy, cursor_nx_, cursor_ny_, true);

    if (mode_ == InputMode::Calibrating) {
        if (!calib_drag_id_.empty()) {
            if (auto* pt = profile_.find_point_mut(calib_drag_id_)) {
                pt->x = cursor_nx_;
                pt->y = cursor_ny_;
                profile_dirty_ = true;
            }
        } else if (calib_drag_scout_ >= 0 &&
                   static_cast<size_t>(calib_drag_scout_) < profile_.scouts.size()) {
            profile_.scouts[static_cast<size_t>(calib_drag_scout_)].x = cursor_nx_;
            profile_.scouts[static_cast<size_t>(calib_drag_scout_)].y = cursor_ny_;
            profile_dirty_ = true;
        } else if (calib_drag_bench_line_) {
            profile_.bench_y_threshold = std::clamp(cursor_ny_, 0.25, 0.90);
            profile_dirty_ = true;
        }
        return;
    }

    int32_t fx = 0, fy = 0;
    vp.norm_to_frame(cursor_nx_, cursor_ny_, fx, fy);
    uint16_t fw = static_cast<uint16_t>(vp.frame_w);
    uint16_t fh = static_cast<uint16_t>(vp.frame_h);

    auto now = std::chrono::steady_clock::now();
    if (right_pressed_ && !right_tactician_down_ &&
        now - right_press_time_ > std::chrono::milliseconds(150)) {
        right_tactician_down_ = true;
        sink_.send_touch(proto::MotionAction::Down, proto::kPointerIdTftRightClick, fx, fy, fw, fh, 1.0f);
        last_move_sent_ = now;
        return;
    }
    if (!left_down_ && !right_tactician_down_) return;
    if (now - last_move_sent_ < std::chrono::microseconds(4000)) {
        move_pending_ = true;
        pending_fx_ = fx;
        pending_fy_ = fy;
        pending_fw_ = fw;
        pending_fh_ = fh;
        return;
    }
    send_drag_moves(fx, fy, fw, fh);
}

void TftInputEngine::send_drag_moves(int32_t fx, int32_t fy, uint16_t fw, uint16_t fh) {
    last_move_sent_ = std::chrono::steady_clock::now();
    move_pending_ = false;
    if (left_down_) {
        sink_.send_touch(proto::MotionAction::Move, proto::kPointerIdMouse,
                         fx, fy, fw, fh, 1.0f, proto::kButtonNone, proto::kButtonPrimary);
    }
    if (right_tactician_down_) {
        sink_.send_touch(proto::MotionAction::Move, proto::kPointerIdTftRightClick,
                         fx, fy, fw, fh, 1.0f);
    }
}

void TftInputEngine::flush_pending_motion() {
    if (move_pending_ && (left_down_ || right_tactician_down_)) {
        send_drag_moves(pending_fx_, pending_fy_, pending_fw_, pending_fh_);
    }
    move_pending_ = false;
}

bool TftInputEngine::handle_calibration_mouse_down(double nx, double ny) {
    constexpr double kHitRadius = 0.032;
    double best_dist = kHitRadius;
    std::string best_id;
    int best_scout = -1;

    for (const auto& [id, pt] : profile_.points) {
        double d = std::hypot(pt.x - nx, pt.y - ny);
        if (d < best_dist) {
            best_dist = d;
            best_id = id;
            best_scout = -1;
        }
    }
    for (size_t i = 0; i < profile_.scouts.size(); ++i) {
        double d = std::hypot(profile_.scouts[i].x - nx, profile_.scouts[i].y - ny);
        if (d < best_dist) {
            best_dist = d;
            best_id.clear();
            best_scout = static_cast<int>(i);
        }
    }

    if (!best_id.empty()) {
        calib_drag_id_ = best_id;
        return true;
    }
    if (best_scout >= 0) {
        calib_drag_scout_ = best_scout;
        return true;
    }
    if (std::fabs(ny - profile_.bench_y_threshold) < 0.018) {
        calib_drag_bench_line_ = true;
        return true;
    }
    return false;
}

void TftInputEngine::on_mouse_button(uint8_t button, bool down, uint16_t mod,
                                     double wx, double wy, const ViewportTransform& vp) {
    cursor_inside_ = vp.window_to_norm(wx, wy, cursor_nx_, cursor_ny_, true);

    if (mode_ == InputMode::Calibrating) {
        if (button == SDL_BUTTON_LEFT) {
            if (down) {
                handle_calibration_mouse_down(cursor_nx_, cursor_ny_);
            } else {
                calib_drag_id_.clear();
                calib_drag_scout_ = -1;
                calib_drag_bench_line_ = false;
            }
        }
        return;
    }

    if (!cursor_inside_ && down) {
        return;
    }

    int32_t fx = 0, fy = 0;
    vp.norm_to_frame(cursor_nx_, cursor_ny_, fx, fy);
    uint16_t fw = static_cast<uint16_t>(vp.frame_w);
    uint16_t fh = static_cast<uint16_t>(vp.frame_h);

    move_pending_ = false;
    if (button == SDL_BUTTON_LEFT) {
        left_down_ = down;
        sink_.send_touch(down ? proto::MotionAction::Down : proto::MotionAction::Up,
                         proto::kPointerIdMouse, fx, fy, fw, fh,
                         down ? 1.0f : 0.0f,
                         proto::kButtonPrimary,
                         down ? proto::kButtonPrimary : proto::kButtonNone);
        return;
    }

    if (button == SDL_BUTTON_RIGHT) {
        bool alt_held = (mod & KMOD_ALT) != 0;
        if (!alt_held && mode_ == InputMode::Game && profile_.right_click_moves_tactician) {
            // PC TFT muscle memory: Right-Click moves Tactician / steers on Carousel!
            // Like PC: every press is a clean, complete tap right away (same path as the hotkeys,
            // 30 ms hold) so TFT Mobile always registers it. Holding the button and moving the
            // mouse for >150 ms switches to follow mode (steer on Carousel).
            if (down) {
                right_pressed_ = true;
                right_press_time_ = std::chrono::steady_clock::now();
                gestures_.enqueue_tap(fx, fy, fw, fh, 30, proto::kPointerIdTftRightClick);
                push_tap_effect(cursor_nx_, cursor_ny_, "Move", kColorEmerald);
            } else {
                if (right_tactician_down_) {
                    sink_.send_touch(proto::MotionAction::Up, proto::kPointerIdTftRightClick,
                                     fx, fy, fw, fh, 0.0f);
                }
                right_tactician_down_ = false;
                right_pressed_ = false;
            }
        } else {
            sink_.send_back_or_screen_on(down ? proto::KeyAction::Down : proto::KeyAction::Up);
        }
        return;
    }

    if (button == SDL_BUTTON_MIDDLE && down) {
        // Middle click snaps back to Home Board in Game mode
        if (mode_ == InputMode::Game) {
            trigger_home_board(vp);
        }
    }
}

void TftInputEngine::on_mouse_wheel(float dx, float dy, const ViewportTransform& vp) {
    if (mode_ == InputMode::Calibrating || !cursor_inside_) return;
    int32_t fx = 0, fy = 0;
    vp.norm_to_frame(cursor_nx_, cursor_ny_, fx, fy);
    sink_.send_scroll(fx, fy, static_cast<uint16_t>(vp.frame_w), static_cast<uint16_t>(vp.frame_h), dx, dy);
}

void TftInputEngine::trigger_named_tap(const std::string& point_id, const ViewportTransform& vp,
                                       const std::string& badge_override) {
    const ControlPoint* pt = profile_.find_point(point_id);
    if (!pt) return;
    int32_t fx = 0, fy = 0;
    vp.norm_to_frame(pt->x, pt->y, fx, fy);
    gestures_.enqueue_tap(fx, fy, static_cast<uint16_t>(vp.frame_w), static_cast<uint16_t>(vp.frame_h));
    total_hotkeys_fired_++;
    push_tap_effect(pt->x, pt->y, badge_override.empty() ? pt->key : badge_override, kColorGold);
}

void TftInputEngine::trigger_sell_under_cursor(const ViewportTransform& vp) {
    const ControlPoint* sell = profile_.find_point("sell_zone");
    if (!sell) return;
    int32_t sx = 0, sy = 0, dx = 0, dy = 0;
    vp.norm_to_frame(cursor_nx_, cursor_ny_, sx, sy);
    vp.norm_to_frame(sell->x, sell->y, dx, dy);
    gestures_.enqueue_drag(sx, sy, dx, dy,
                           static_cast<uint16_t>(vp.frame_w), static_cast<uint16_t>(vp.frame_h),
                           profile_.sell_drag_duration_ms, profile_.sell_drag_steps,
                           proto::kPointerIdTftDrag);
    total_hotkeys_fired_++;
    push_drag_effect(cursor_nx_, cursor_ny_, sell->x, sell->y, "SELL [E]", kColorCrimson);
}

void TftInputEngine::trigger_deploy_or_bench_under_cursor(const ViewportTransform& vp) {
    bool from_bench = (cursor_ny_ >= profile_.bench_y_threshold);
    const ControlPoint* target = profile_.find_point(from_bench ? "board_drop" : "bench_drop");
    if (!target) return;
    int32_t sx = 0, sy = 0, dx = 0, dy = 0;
    vp.norm_to_frame(cursor_nx_, cursor_ny_, sx, sy);
    vp.norm_to_frame(target->x, target->y, dx, dy);
    gestures_.enqueue_drag(sx, sy, dx, dy,
                           static_cast<uint16_t>(vp.frame_w), static_cast<uint16_t>(vp.frame_h),
                           profile_.deploy_drag_duration_ms, profile_.deploy_drag_steps,
                           proto::kPointerIdTftDrag);
    total_hotkeys_fired_++;
    push_drag_effect(cursor_nx_, cursor_ny_, target->x, target->y,
                     from_bench ? "DEPLOY [W]" : "BENCH [W]", kColorCyan);
}

void TftInputEngine::trigger_scout_step(int delta, const ViewportTransform& vp) {
    if (profile_.scouts.empty()) return;
    int n = static_cast<int>(profile_.scouts.size());
    scout_index_ = (scout_index_ + delta % n + n) % n;
    const auto& slot = profile_.scouts[static_cast<size_t>(scout_index_)];
    int32_t fx = 0, fy = 0;
    vp.norm_to_frame(slot.x, slot.y, fx, fy);
    gestures_.enqueue_tap(fx, fy, static_cast<uint16_t>(vp.frame_w), static_cast<uint16_t>(vp.frame_h));
    total_hotkeys_fired_++;
    std::string lbl = "Scout " + slot.label;
    push_tap_effect(slot.x, slot.y, lbl, kColorViolet);
    push_toast(lbl + " (" + std::to_string(scout_index_ + 1) + "/" + std::to_string(n) + ")", kColorViolet, 1.2);
}

void TftInputEngine::trigger_home_board(const ViewportTransform& vp) {
    scout_index_ = std::clamp(profile_.home_scout_index, 0,
                              std::max(0, static_cast<int>(profile_.scouts.size()) - 1));
    if (const ControlPoint* home = profile_.find_point("home_board")) {
        int32_t fx = 0, fy = 0;
        vp.norm_to_frame(home->x, home->y, fx, fy);
        gestures_.enqueue_tap(fx, fy, static_cast<uint16_t>(vp.frame_w), static_cast<uint16_t>(vp.frame_h));
        total_hotkeys_fired_++;
        push_tap_effect(home->x, home->y, "HOME", kColorEmerald);
    }
}

bool TftInputEngine::handle_calibration_key(SDL_Keycode key, uint16_t mod) {
    bool shift = (mod & KMOD_SHIFT) != 0;
    auto snap_point = [&](const std::string& id) {
        if (auto* pt = profile_.find_point_mut(id)) {
            pt->x = cursor_nx_;
            pt->y = cursor_ny_;
            profile_dirty_ = true;
            push_tap_effect(cursor_nx_, cursor_ny_, pt->label, kColorGold);
            push_toast("Calibrated " + pt->label + " [" + pt->key + "]", kColorGold, 1.5);
        }
    };

    if (shift && key >= SDLK_1 && key <= SDLK_8) {
        size_t idx = static_cast<size_t>(key - SDLK_1);
        if (idx < profile_.scouts.size()) {
            profile_.scouts[idx].x = cursor_nx_;
            profile_.scouts[idx].y = cursor_ny_;
            profile_dirty_ = true;
            push_tap_effect(cursor_nx_, cursor_ny_, profile_.scouts[idx].label, kColorViolet);
            push_toast("Calibrated Scout " + profile_.scouts[idx].label, kColorViolet, 1.5);
            return true;
        }
    }
    if (shift && key == SDLK_b) { snap_point("board_drop"); return true; }
    if (shift && key == SDLK_n) { snap_point("bench_drop"); return true; }
    if (shift && key == SDLK_y) {
        profile_.bench_y_threshold = std::clamp(cursor_ny_, 0.25, 0.90);
        profile_dirty_ = true;
        push_toast("Bench/Board split Y updated", kColorCyan, 1.5);
        return true;
    }

    switch (key) {
        case SDLK_SPACE:
        case SDLK_d:     snap_point("reroll"); return true;
        case SDLK_f:     snap_point("buy_xp"); return true;
        case SDLK_e:     snap_point("sell_zone"); return true;
        case SDLK_s:     snap_point("shop_toggle"); return true;
        case SDLK_a:     snap_point("shop_lock"); return true;
        case SDLK_t:     snap_point("team_planner"); return true;
        case SDLK_g:     snap_point("extra_action"); return true;
        case SDLK_h:     snap_point("home_board"); return true;
        case SDLK_1:     snap_point("shop_1"); return true;
        case SDLK_2:     snap_point("shop_2"); return true;
        case SDLK_3:     snap_point("shop_3"); return true;
        case SDLK_4:     snap_point("shop_4"); return true;
        case SDLK_5:     snap_point("shop_5"); return true;
        default:         return false;
    }
}

SystemCommand TftInputEngine::on_key(SDL_Keycode key, uint16_t mod, bool down, bool repeat,
                                     const ViewportTransform& vp) {
    SystemCommand sys{};
    bool ctrl = (mod & KMOD_CTRL) != 0;

    // Global system hotkeys (act on keydown, ignore key repeat)
    if (down && !repeat) {
        if (ctrl && key == SDLK_q) { sys.quit = true; return sys; }
        if (ctrl && key == SDLK_s) { sys.save_profile = true; return sys; }
        if (ctrl && key == SDLK_r) { sys.reload_profile = true; return sys; }
        if (key == SDLK_F1) { sys.toggle_hud = true; return sys; }
        if (key == SDLK_F2) { sys.toggle_status_bar = true; return sys; }
        if (key == SDLK_F3) { sys.toggle_meta_panel = true; return sys; }
        if (key == SDLK_F5) { sys.toggle_screen_power = true; return sys; }
        if (ctrl && key == SDLK_F7) { sys.pick_suggested_comp = true; return sys; }
        if (ctrl && key == SDLK_F6) { sys.toggle_suggest_mode = true; return sys; }
        if (key == SDLK_F6) { sys.prev_comp = true; return sys; }
        if (key == SDLK_F7) { sys.next_comp = true; return sys; }
        if (key == SDLK_F10) { sys.capture_frame = true; return sys; }
        if (key == SDLK_F8) {
            profile_.right_click_moves_tactician = !profile_.right_click_moves_tactician;
            profile_dirty_ = true;
            push_toast(profile_.right_click_moves_tactician
                           ? "Right-Click: Move Tactician (PC TFT)"
                           : "Right-Click: Android BACK",
                       kColorEmerald);
            return sys;
        }
        if (key == SDLK_F9) {
            if (mode_ == InputMode::Calibrating) {
                sys.save_profile = true;
                set_mode(InputMode::Game);
            } else {
                set_mode(InputMode::Calibrating);
            }
            return sys;
        }
        if (key == SDLK_F11) { sys.toggle_fullscreen = true; return sys; }
        if (key == SDLK_F12) {
            set_mode(mode_ == InputMode::Typing ? InputMode::Game : InputMode::Typing);
            return sys;
        }
    }

    if (key == SDLK_F4) {
        sink_.send_keycode(down ? proto::KeyAction::Down : proto::KeyAction::Up, kAKeycodeBack);
        return sys;
    }

    if (mode_ == InputMode::Calibrating) {
        if (down && !repeat) {
            if (key == SDLK_ESCAPE) {
                sys.save_profile = true;
                set_mode(InputMode::Game);
                return sys;
            }
            handle_calibration_key(key, mod);
        }
        return sys;
    }

    if (mode_ == InputMode::Typing) {
        if (uint32_t akc = sdl_key_to_android_special(key); akc != 0) {
            sink_.send_keycode(down ? proto::KeyAction::Down : proto::KeyAction::Up, akc, repeat ? 1 : 0);
        }
        return sys;
    }

    // InputMode::Game — fire TFT hotkeys on clean keydown (no repeats, no Ctrl/Alt modifiers)
    if (!down || repeat || (mod & (KMOD_CTRL | KMOD_ALT | KMOD_GUI))) {
        return sys;
    }

    switch (key) {
        case SDLK_SPACE:
        case SDLK_d:     trigger_named_tap("reroll", vp, "REROLL"); break;
        case SDLK_f:     trigger_named_tap("buy_xp", vp, "F"); break;
        case SDLK_1:     trigger_named_tap("shop_1", vp, "1"); break;
        case SDLK_2:     trigger_named_tap("shop_2", vp, "2"); break;
        case SDLK_3:     trigger_named_tap("shop_3", vp, "3"); break;
        case SDLK_4:     trigger_named_tap("shop_4", vp, "4"); break;
        case SDLK_5:     trigger_named_tap("shop_5", vp, "5"); break;
        case SDLK_s:
        case SDLK_TAB:   trigger_named_tap("shop_toggle", vp, "SHOP"); break;
        case SDLK_a:     trigger_named_tap("shop_lock", vp, "LOCK"); break;
        case SDLK_t:     trigger_named_tap("team_planner", vp, "PLAN"); break;
        case SDLK_g:     trigger_named_tap("extra_action", vp, "G"); break;
        case SDLK_e:     trigger_sell_under_cursor(vp); sys.sold_unit = true; break;
        case SDLK_w:     trigger_deploy_or_bench_under_cursor(vp); break;
        case SDLK_q:     trigger_scout_step(-1, vp); break;
        case SDLK_r:     trigger_scout_step(+1, vp); break;
        case SDLK_h:     trigger_home_board(vp); break;
        default: break;
    }
    switch (key) {
        case SDLK_d: case SDLK_SPACE: case SDLK_1: case SDLK_2: case SDLK_3: case SDLK_4: case SDLK_5:
        case SDLK_s: case SDLK_TAB: case SDLK_a:
            sys.shop_changed = true;
            break;
        default: break;
    }
    return sys;
}

void TftInputEngine::on_text_input(const char* utf8) {
    if (mode_ != InputMode::Typing || !utf8 || !*utf8) return;
    sink_.send_text(utf8);
}

} // namespace tft
