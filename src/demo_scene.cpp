#include "demo_scene.hpp"

#include <cairo/cairo.h>
#include <pango/pangocairo.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>

namespace tft {

namespace {

struct ChampDef {
    const char* name;
    int cost;
};

constexpr std::array<ChampDef, 12> kChamps = {{
    {"Jinx", 4}, {"Vi", 3}, {"Ekko", 4}, {"Ahri", 3},
    {"Yasuo", 2}, {"Lux", 1}, {"Garen", 4}, {"Zoe", 3},
    {"Silco", 5}, {"Caitlyn", 5}, {"Amumu", 1}, {"Ezreal", 2},
}};

void cost_color(int cost, double& r, double& g, double& b) {
    switch (cost) {
        case 1: r = 0.55; g = 0.62; b = 0.70; break;
        case 2: r = 0.16; g = 0.73; b = 0.51; break;
        case 3: r = 0.22; g = 0.59; b = 0.96; break;
        case 4: r = 0.75; g = 0.32; b = 0.90; break;
        default: r = 0.96; g = 0.76; b = 0.22; break;
    }
}

void draw_hex(cairo_t* cr, double cx, double cy, double rad) {
    for (int i = 0; i < 6; ++i) {
        double ang = (M_PI / 3.0) * i - M_PI / 6.0;
        double px = cx + rad * std::cos(ang);
        double py = cy + rad * std::sin(ang);
        if (i == 0) cairo_move_to(cr, px, py);
        else cairo_line_to(cr, px, py);
    }
    cairo_close_path(cr);
}

void draw_label(cairo_t* cr, double x, double y, const std::string& text,
                const char* font, double r, double g, double b, double a = 1.0, bool centered = true) {
    PangoLayout* layout = pango_cairo_create_layout(cr);
    PangoFontDescription* desc = pango_font_description_from_string(font);
    pango_layout_set_font_description(layout, desc);
    pango_layout_set_text(layout, text.c_str(), -1);
    int tw = 0, th = 0;
    pango_layout_get_pixel_size(layout, &tw, &th);
    double dx = centered ? x - tw * 0.5 : x;
    double dy = centered ? y - th * 0.5 : y;
    cairo_move_to(cr, dx, dy);
    cairo_set_source_rgba(cr, r, g, b, a);
    pango_cairo_show_layout(cr, layout);
    pango_font_description_free(desc);
    g_object_unref(layout);
}

void rounded_box(cairo_t* cr, double x, double y, double w, double h, double rad) {
    rad = std::min(rad, std::min(w, h) * 0.5);
    cairo_new_sub_path(cr);
    cairo_arc(cr, x + w - rad, y + rad, rad, -M_PI * 0.5, 0);
    cairo_arc(cr, x + w - rad, y + h - rad, rad, 0, M_PI * 0.5);
    cairo_arc(cr, x + rad, y + h - rad, rad, M_PI * 0.5, M_PI);
    cairo_arc(cr, x + rad, y + rad, rad, M_PI, M_PI * 1.5);
    cairo_close_path(cr);
}

} // namespace

DemoTftArena::DemoTftArena(const TftProfile& profile, int width, int height)
    : profile_(profile), width_(width), height_(height) {
    units_ = {
        {"Vi",    3, 0.44, 0.44, false},
        {"Garen", 4, 0.54, 0.44, false},
        {"Jinx",  4, 0.49, 0.57, false},
        {"Ekko",  4, 0.34, 0.72, true},
        {"Ahri",  3, 0.44, 0.72, true},
        {"Silco", 5, 0.54, 0.72, true},
    };
    reroll_shop();
}

void DemoTftArena::update_profile_ref(const TftProfile& profile) {
    std::lock_guard<std::mutex> lk(mu_);
    profile_ = profile;
}

void DemoTftArena::set_champion_pool(const std::vector<std::pair<std::string, int>>& pool) {
    std::lock_guard<std::mutex> lk(mu_);
    pool_ = pool;
    reroll_shop();
}

void DemoTftArena::reroll_shop() {
    shop_.clear();
    for (int i = 0; i < 5; ++i) {
        if (!pool_.empty()) {
            const auto& c = pool_[static_cast<size_t>(reroll_seed_ * 7 + i * 13) % pool_.size()];
            shop_.push_back({c.first, c.second, false});
            continue;
        }
        const auto& c = kChamps[(reroll_seed_ * 7 + i * 3) % kChamps.size()];
        shop_.push_back({c.name, c.cost, false});
    }
    reroll_seed_++;
}

void DemoTftArena::handle_tap(double nx, double ny) {
    auto near_pt = [&](const std::string& id, double r) -> bool {
        if (const auto* pt = profile_.find_point(id)) {
            return std::hypot(pt->x - nx, pt->y - ny) <= r;
        }
        return false;
    };

    if (near_pt("reroll", 0.065)) {
        if (gold_ >= 2) {
            gold_ -= 2;
            reroll_shop();
            last_event_ = "Reroll [D] (-2g) — fresh shop rolled!";
        } else {
            last_event_ = "Not enough gold for Reroll!";
        }
        return;
    }
    if (near_pt("buy_xp", 0.065)) {
        if (gold_ >= 4 && level_ < 10) {
            gold_ -= 4;
            xp_ += 4;
            if (xp_ >= xp_max_) {
                xp_ -= xp_max_;
                level_++;
                xp_max_ += 12;
                last_event_ = "LEVEL UP! Now Level " + std::to_string(level_) + " [F]";
            } else {
                last_event_ = "Buy XP [F] (-4g) — " + std::to_string(xp_) + "/" + std::to_string(xp_max_);
            }
        }
        return;
    }
    if (near_pt("shop_toggle", 0.055)) {
        shop_open_ = !shop_open_;
        last_event_ = shop_open_ ? "Shop Opened [S]" : "Shop Collapsed [S]";
        return;
    }
    if (near_pt("shop_lock", 0.050)) {
        shop_locked_ = !shop_locked_;
        last_event_ = shop_locked_ ? "Shop Locked [A]" : "Shop Unlocked [A]";
        return;
    }
    // Scout portraits win over the shop row (they overlap at the top-right on mobile)
    for (size_t i = 0; i < profile_.scouts.size(); ++i) {
        if (std::hypot(profile_.scouts[i].x - nx, profile_.scouts[i].y - ny) <= 0.04) {
            active_board_ = static_cast<int>(i);
            last_event_ = (active_board_ == profile_.home_scout_index)
                              ? "Centered on YOUR Board [H]"
                              : ("Scouting Opponent " + profile_.scouts[i].label + " [Q/R]");
            return;
        }
    }
    if (shop_open_) {
        for (int i = 0; i < 5; ++i) {
            std::string key = "shop_" + std::to_string(i + 1);
            if (near_pt(key, 0.072) && i < static_cast<int>(shop_.size()) && !shop_[i].bought) {
                if (gold_ >= shop_[i].cost) {
                    gold_ -= shop_[i].cost;
                    shop_[i].bought = true;
                    double bx = 0.24 + (units_.size() % 8) * 0.075;
                    units_.push_back({shop_[i].name, shop_[i].cost, bx, 0.72, true});
                    last_event_ = "Bought " + shop_[i].name + " (" + std::to_string(shop_[i].cost) +
                                  "g) via [" + std::to_string(i + 1) + "]";
                }
                return;
            }
        }
    }

    // Anywhere else on arena -> move Tactician!
    tactician_tx_ = std::clamp(nx, 0.14, 0.86);
    tactician_ty_ = std::clamp(ny, 0.18, 0.76);
    last_event_ = "Tactician moving to target (Right-Click / Tap)";
}

bool DemoTftArena::send_touch(
    proto::MotionAction action, uint64_t pointer_id,
    int32_t x, int32_t y, uint16_t screen_w, uint16_t screen_h,
    float /*pressure*/, uint32_t /*action_button*/, uint32_t /*buttons*/
) {
    std::lock_guard<std::mutex> lk(mu_);
    double nx = static_cast<double>(x) / std::max<int>(1, screen_w - 1);
    double ny = static_cast<double>(y) / std::max<int>(1, screen_h - 1);

    if (action == proto::MotionAction::Down) {
        // Right-click pointer immediately steers Tactician
        if (pointer_id == proto::kPointerIdTftRightClick) {
            tactician_tx_ = std::clamp(nx, 0.14, 0.86);
            tactician_ty_ = std::clamp(ny, 0.18, 0.76);
            last_event_ = "Right-Click: Steering Tactician!";
            return true;
        }
        // Check if grabbing a unit for drag (left click or E/W gesture drag)
        int hit = -1;
        double best = 0.055;
        for (size_t i = 0; i < units_.size(); ++i) {
            double d = std::hypot(units_[i].x - nx, units_[i].y - ny);
            if (d < best) {
                best = d;
                hit = static_cast<int>(i);
            }
        }
        if (hit >= 0) {
            dragging_unit_idx_ = hit;
            drag_pointer_id_ = pointer_id;
            return true;
        }
        handle_tap(nx, ny);
        return true;
    }

    if (action == proto::MotionAction::Move) {
        if (pointer_id == proto::kPointerIdTftRightClick) {
            tactician_tx_ = std::clamp(nx, 0.14, 0.86);
            tactician_ty_ = std::clamp(ny, 0.18, 0.76);
            return true;
        }
        if (dragging_unit_idx_ >= 0 && pointer_id == drag_pointer_id_ &&
            dragging_unit_idx_ < static_cast<int>(units_.size())) {
            units_[dragging_unit_idx_].x = nx;
            units_[dragging_unit_idx_].y = ny;
        }
        return true;
    }

    if (action == proto::MotionAction::Up) {
        if (dragging_unit_idx_ >= 0 && pointer_id == drag_pointer_id_ &&
            dragging_unit_idx_ < static_cast<int>(units_.size())) {
            auto& u = units_[dragging_unit_idx_];
            const auto* sell = profile_.find_point("sell_zone");
            if (sell && std::hypot(sell->x - nx, sell->y - ny) <= 0.09) {
                gold_ += u.cost;
                last_event_ = "SOLD " + u.name + " (+" + std::to_string(u.cost) + "g) via [E] drag!";
                units_.erase(units_.begin() + dragging_unit_idx_);
            } else {
                u.x = std::clamp(nx, 0.16, 0.84);
                u.y = std::clamp(ny, 0.24, 0.75);
                u.on_bench = (u.y >= profile_.bench_y_threshold);
                last_event_ = u.name + (u.on_bench ? " moved to Bench [W]" : " deployed to Board [W]");
            }
            dragging_unit_idx_ = -1;
            drag_pointer_id_ = 0;
        }
        return true;
    }
    return true;
}

bool DemoTftArena::send_keycode(proto::KeyAction action, uint32_t android_keycode, uint32_t, uint32_t) {
    if (action == proto::KeyAction::Down) {
        std::lock_guard<std::mutex> lk(mu_);
        last_event_ = "Android Keycode injected: " + std::to_string(android_keycode);
    }
    return true;
}

bool DemoTftArena::send_text(const std::string& utf8) {
    std::lock_guard<std::mutex> lk(mu_);
    last_event_ = "Chat/Typing injected: \"" + utf8 + "\"";
    return true;
}

bool DemoTftArena::send_scroll(int32_t, int32_t, uint16_t, uint16_t, float, float) { return true; }
bool DemoTftArena::send_back_or_screen_on(proto::KeyAction action) {
    if (action == proto::KeyAction::Down) {
        std::lock_guard<std::mutex> lk(mu_);
        last_event_ = "Android BACK pressed (Alt+Right-Click / F4)";
    }
    return true;
}
bool DemoTftArena::send_set_display_power(bool on) {
    std::lock_guard<std::mutex> lk(mu_);
    last_event_ = on ? "Phone physical display: ON" : "Phone physical display: OFF";
    return true;
}
bool DemoTftArena::send_start_app(const std::string&) { return true; }
bool DemoTftArena::send_resize_display(uint16_t, uint16_t) { return true; }

int DemoTftArena::gold() const { std::lock_guard<std::mutex> lk(mu_); return gold_; }
int DemoTftArena::level() const { std::lock_guard<std::mutex> lk(mu_); return level_; }
int DemoTftArena::active_board() const { std::lock_guard<std::mutex> lk(mu_); return active_board_; }
std::vector<std::string> DemoTftArena::shop_names() const {
    std::lock_guard<std::mutex> lk(mu_);
    std::vector<std::string> out;
    for (const auto& c : shop_) out.push_back(c.bought ? std::string{} : c.name);
    return out;
}
int DemoTftArena::units_count() const { std::lock_guard<std::mutex> lk(mu_); return static_cast<int>(units_.size()); }

void DemoTftArena::render_frame(DecodedFrame& out, double dt_sec) {
    std::lock_guard<std::mutex> lk(mu_);

    // Smoothly glide Tactician toward target
    double speed = std::min(1.0, dt_sec * 6.0);
    tactician_x_ += (tactician_tx_ - tactician_x_) * speed;
    tactician_y_ += (tactician_ty_ - tactician_y_) * speed;

    out.format = FramePixelFormat::BGRA;
    out.width = width_;
    out.height = height_;
    out.stride0 = width_ * 4;
    out.plane0.resize(static_cast<size_t>(out.stride0) * static_cast<size_t>(height_));
    out.sequence = ++seq_;

    cairo_surface_t* surf = cairo_image_surface_create_for_data(
        out.plane0.data(), CAIRO_FORMAT_ARGB32, width_, height_, out.stride0);
    cairo_t* cr = cairo_create(surf);

    const double W = width_;
    const double H = height_;

    // Background gradient (changes subtle hue when scouting opponents)
    cairo_pattern_t* bg = cairo_pattern_create_radial(W * 0.5, H * 0.45, 80.0, W * 0.5, H * 0.45, W * 0.72);
    if (active_board_ == profile_.home_scout_index) {
        cairo_pattern_add_color_stop_rgb(bg, 0.0, 0.09, 0.16, 0.25);
        cairo_pattern_add_color_stop_rgb(bg, 1.0, 0.04, 0.07, 0.12);
    } else {
        cairo_pattern_add_color_stop_rgb(bg, 0.0, 0.16, 0.10, 0.25);
        cairo_pattern_add_color_stop_rgb(bg, 1.0, 0.06, 0.04, 0.11);
    }
    cairo_set_source(cr, bg);
    cairo_paint(cr);
    cairo_pattern_destroy(bg);

    // Arena Stage Banner
    char stage_buf[128];
    std::snprintf(stage_buf, sizeof(stage_buf),
                  "TFTLinux Interactive Arena  •  Board: %s  •  Lvl %d (%d/%d XP)  •  %d Gold",
                  active_board_ == profile_.home_scout_index
                      ? "YOU (Home)"
                      : ("Opponent " + profile_.scouts[active_board_].label).c_str(),
                  level_, xp_, xp_max_, gold_);
    draw_label(cr, W * 0.5, H * 0.09, stage_buf, "Sans Bold 17", 0.94, 0.87, 0.68);
    draw_label(cr, W * 0.5, H * 0.135, last_event_, "Sans 13", 0.56, 0.82, 0.96);

    // 7x4 Hex Board Grid
    double hex_r = W * 0.036;
    double dx_hex = hex_r * 1.82;
    double dy_hex = hex_r * 1.56;
    double start_x = W * 0.5 - dx_hex * 3.0;
    double start_y = H * 0.28;
    for (int row = 0; row < 4; ++row) {
        for (int col = 0; col < 7; ++col) {
            double cx = start_x + col * dx_hex + ((row % 2) ? dx_hex * 0.5 : 0.0);
            double cy = start_y + row * dy_hex;
            draw_hex(cr, cx, cy, hex_r * 0.92);
            cairo_set_source_rgba(cr, 0.14, 0.24, 0.36, row >= 2 ? 0.55 : 0.28);
            cairo_fill_preserve(cr);
            cairo_set_source_rgba(cr, 0.78, 0.61, 0.24, row >= 2 ? 0.55 : 0.22);
            cairo_set_line_width(cr, 1.8);
            cairo_stroke(cr);
        }
    }

    // 9-Slot Bench Bar
    double bench_y = H * 0.695;
    double slot_w = W * 0.068;
    double slot_h = H * 0.068;
    double bench_x0 = W * 0.5 - (slot_w * 9.0) * 0.5;
    for (int i = 0; i < 9; ++i) {
        rounded_box(cr, bench_x0 + i * slot_w + 3, bench_y, slot_w - 6, slot_h, 8.0);
        cairo_set_source_rgba(cr, 0.11, 0.18, 0.28, 0.75);
        cairo_fill_preserve(cr);
        cairo_set_source_rgba(cr, 0.45, 0.60, 0.78, 0.45);
        cairo_set_line_width(cr, 1.5);
        cairo_stroke(cr);
    }

    // Units on Board & Bench
    for (const auto& u : units_) {
        double ux = u.x * W;
        double uy = u.y * H;
        double cr_r, cr_g, cr_b;
        cost_color(u.cost, cr_r, cr_g, cr_b);

        cairo_arc(cr, ux, uy, 30.0, 0, 2.0 * M_PI);
        cairo_set_source_rgba(cr, cr_r * 0.35, cr_g * 0.35, cr_b * 0.35, 0.92);
        cairo_fill_preserve(cr);
        cairo_set_source_rgba(cr, cr_r, cr_g, cr_b, 1.0);
        cairo_set_line_width(cr, 3.2);
        cairo_stroke(cr);

        draw_label(cr, ux, uy - 4.0, u.name, "Sans Bold 11", 0.98, 0.98, 1.0);
        draw_label(cr, ux, uy + 13.0, std::to_string(u.cost) + "g", "Sans Bold 9", cr_r, cr_g, cr_b);
    }

    // Tactician (Little Legend)
    double tx = tactician_x_ * W;
    double ty = tactician_y_ * H;
    cairo_arc(cr, tx, ty, 20.0, 0, 2.0 * M_PI);
    cairo_set_source_rgba(cr, 0.20, 0.83, 0.60, 0.28);
    cairo_fill(cr);
    cairo_arc(cr, tx, ty, 13.0, 0, 2.0 * M_PI);
    cairo_set_source_rgba(cr, 0.20, 0.83, 0.60, 0.95);
    cairo_fill_preserve(cr);
    cairo_set_source_rgba(cr, 1.0, 1.0, 1.0, 0.9);
    cairo_set_line_width(cr, 2.0);
    cairo_stroke(cr);
    draw_label(cr, tx, ty - 25.0, "Tactician", "Sans Bold 9", 0.55, 0.96, 0.80);

    // Helper to draw mock mobile UI button at calibrated point
    auto draw_btn = [&](const std::string& id, double bw, double bh,
                        const std::string& title, const std::string& sub,
                        double r, double g, double b) {
        const auto* pt = profile_.find_point(id);
        if (!pt) return;
        double cx = pt->x * W;
        double cy = pt->y * H;
        rounded_box(cr, cx - bw * 0.5, cy - bh * 0.5, bw, bh, 12.0);
        cairo_set_source_rgba(cr, r * 0.28, g * 0.28, b * 0.28, 0.88);
        cairo_fill_preserve(cr);
        cairo_set_source_rgba(cr, r, g, b, 0.9);
        cairo_set_line_width(cr, 2.2);
        cairo_stroke(cr);
        draw_label(cr, cx, cy - (sub.empty() ? 0.0 : 10.0), title, "Sans Bold 13", 0.98, 0.96, 0.92);
        if (!sub.empty()) {
            draw_label(cr, cx, cy + 12.0, sub, "Sans 10", 0.82, 0.86, 0.92);
        }
    };

    draw_btn("reroll", 190, 84, "REROLL", "2 Gold", 0.95, 0.77, 0.26);
    draw_btn("buy_xp", 190, 84, "BUY XP", "4 Gold", 0.22, 0.74, 0.97);
    draw_btn("sell_zone", 150, 118, "SELL ZONE", "Drop / [E]", 0.95, 0.25, 0.37);
    draw_btn("shop_toggle", 150, 84, shop_open_ ? "HIDE SHOP" : "OPEN SHOP", "Drawer", 0.78, 0.61, 0.24);
    draw_btn("shop_lock", 120, 48, shop_locked_ ? "LOCKED" : "LOCK", "", 0.85, 0.65, 0.30);
    draw_btn("team_planner", 140, 46, "PLANNER", "", 0.58, 0.64, 0.72);
    draw_btn("extra_action", 110, 46, "EXTRA", "", 0.58, 0.64, 0.72);

    // 5 Shop Cards
    if (shop_open_) {
        for (int i = 0; i < 5 && i < static_cast<int>(shop_.size()); ++i) {
            // Same geometry as the default vision regions (shop_card_N / shop_name_N)
            NormRect cr_card = shop_card_rect(profile_, i);
            NormRect cr_name = shop_name_rect(profile_, i);
            double cw = cr_card.w * W, ch = cr_card.h * H;
            double cx = (cr_card.x + cr_card.w * 0.5) * W;
            double cy = (cr_card.y + cr_card.h * 0.5) * H;
            const auto& card = shop_[i];
            double r, g, b;
            cost_color(card.cost, r, g, b);

            rounded_box(cr, cx - cw * 0.5, cy - ch * 0.5, cw, ch, 12.0);
            if (card.bought) {
                cairo_set_source_rgba(cr, 0.07, 0.10, 0.15, 0.55);
                cairo_fill_preserve(cr);
                cairo_set_source_rgba(cr, 0.35, 0.40, 0.48, 0.45);
                cairo_set_line_width(cr, 1.5);
                cairo_stroke(cr);
                draw_label(cr, cx, cy, "BOUGHT", "Sans Bold 13", 0.5, 0.56, 0.64);
            } else {
                cairo_set_source_rgba(cr, r * 0.20, g * 0.20, b * 0.20, 0.90);
                cairo_fill_preserve(cr);
                cairo_set_source_rgba(cr, r, g, b, 0.92);
                cairo_set_line_width(cr, 2.5);
                cairo_stroke(cr);
                // Dark name banner at the bottom, like the real TFT shop card
                double ny = (cr_name.y + cr_name.h * 0.5) * H;
                cairo_rectangle(cr, cx - cw * 0.5 + 3, ny - cr_name.h * H * 0.5, cw - 6, cr_name.h * H);
                cairo_set_source_rgba(cr, 0.03, 0.04, 0.07, 0.95);
                cairo_fill(cr);
                draw_label(cr, cx, ny, card.name, "Sans Bold 17", 0.98, 0.98, 1.0);
                draw_label(cr, cx, cy - ch * 0.22, std::to_string(card.cost) + " Gold", "Sans Bold 13", r, g, b);
            }
        }
    }

    // 8 Opponent Portraits on right sidebar
    for (size_t i = 0; i < profile_.scouts.size(); ++i) {
        const auto& sc = profile_.scouts[i];
        // Like TFT Mobile: the open shop row covers the portraits behind it
        bool hidden = false;
        for (int k = 0; shop_open_ && k < 5; ++k) {
            NormRect c = shop_card_rect(profile_, k);
            hidden |= sc.x >= c.x && sc.x <= c.x + c.w && sc.y >= c.y && sc.y <= c.y + c.h;
        }
        if (hidden) continue;
        double sx = sc.x * W;
        double sy = sc.y * H;
        bool active = (static_cast<int>(i) == active_board_);
        cairo_arc(cr, sx, sy, 28.0, 0, 2.0 * M_PI);
        cairo_set_source_rgba(cr, active ? 0.10 : 0.08, active ? 0.42 : 0.12, active ? 0.34 : 0.20, 0.92);
        cairo_fill_preserve(cr);
        cairo_set_source_rgba(cr, active ? 0.20 : 0.65, active ? 0.85 : 0.55, active ? 0.62 : 0.95, 0.95);
        cairo_set_line_width(cr, active ? 3.2 : 1.8);
        cairo_stroke(cr);
        draw_label(cr, sx, sy, sc.label, "Sans Bold 11", 0.96, 0.98, 1.0);
    }

    cairo_destroy(cr);
    cairo_surface_destroy(surf);
}

} // namespace tft
