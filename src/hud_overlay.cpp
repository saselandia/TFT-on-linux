#include "hud_overlay.hpp"

#include <cairo/cairo.h>
#include <pango/pangocairo.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace tft {

namespace {

void set_rgba(cairo_t* cr, uint32_t rgba, double alpha_scale = 1.0) {
    double r = ((rgba >> 24) & 0xFF) / 255.0;
    double g = ((rgba >> 16) & 0xFF) / 255.0;
    double b = ((rgba >> 8)  & 0xFF) / 255.0;
    double a = ((rgba)       & 0xFF) / 255.0;
    cairo_set_source_rgba(cr, r, g, b, std::clamp(a * alpha_scale, 0.0, 1.0));
}

void rounded_rect(cairo_t* cr, double x, double y, double w, double h, double r) {
    r = std::min(r, std::min(w, h) * 0.5);
    cairo_new_sub_path(cr);
    cairo_arc(cr, x + w - r, y + r, r, -M_PI * 0.5, 0.0);
    cairo_arc(cr, x + w - r, y + h - r, r, 0.0, M_PI * 0.5);
    cairo_arc(cr, x + r, y + h - r, r, M_PI * 0.5, M_PI);
    cairo_arc(cr, x + r, y + r, r, M_PI, M_PI * 1.5);
    cairo_close_path(cr);
}

struct TextMetrics {
    int w = 0;
    int h = 0;
};

TextMetrics measure_text(cairo_t* cr, const std::string& text, const char* font_desc) {
    PangoLayout* layout = pango_cairo_create_layout(cr);
    PangoFontDescription* desc = pango_font_description_from_string(font_desc);
    pango_layout_set_font_description(layout, desc);
    pango_layout_set_text(layout, text.c_str(), -1);
    int w = 0, h = 0;
    pango_layout_get_pixel_size(layout, &w, &h);
    pango_font_description_free(desc);
    g_object_unref(layout);
    return {w, h};
}

void draw_text(cairo_t* cr, double x, double y, const std::string& text,
               const char* font_desc, uint32_t rgba, double alpha = 1.0, bool centered = false) {
    PangoLayout* layout = pango_cairo_create_layout(cr);
    PangoFontDescription* desc = pango_font_description_from_string(font_desc);
    pango_layout_set_font_description(layout, desc);
    pango_layout_set_text(layout, text.c_str(), -1);
    int w = 0, h = 0;
    pango_layout_get_pixel_size(layout, &w, &h);

    double dx = centered ? (x - w * 0.5) : x;
    double dy = centered ? (y - h * 0.5) : y;

    // Subtle dark drop-shadow for contrast over bright TFT animations
    cairo_move_to(cr, dx + 1.0, dy + 1.0);
    cairo_set_source_rgba(cr, 0.0, 0.0, 0.0, 0.70 * alpha);
    pango_cairo_show_layout(cr, layout);

    cairo_move_to(cr, dx, dy);
    set_rgba(cr, rgba, alpha);
    pango_cairo_show_layout(cr, layout);

    pango_font_description_free(desc);
    g_object_unref(layout);
}

void draw_pill(cairo_t* cr, double cx, double cy, const std::string& text,
               const char* font_desc, uint32_t bg_rgba, uint32_t border_rgba,
               uint32_t fg_rgba, double pad_x = 8.0, double pad_y = 3.0) {
    auto m = measure_text(cr, text, font_desc);
    double w = m.w + pad_x * 2.0;
    double h = m.h + pad_y * 2.0;
    double x = cx - w * 0.5;
    double y = cy - h * 0.5;

    rounded_rect(cr, x, y, w, h, h * 0.45);
    set_rgba(cr, bg_rgba);
    cairo_fill_preserve(cr);
    set_rgba(cr, border_rgba);
    cairo_set_line_width(cr, 1.3);
    cairo_stroke(cr);

    draw_text(cr, cx, cy, text, font_desc, fg_rgba, 1.0, true);
}

} // namespace

HudOverlay::~HudOverlay() {
    destroy();
}

void HudOverlay::destroy() {
    if (tex_) {
        SDL_DestroyTexture(tex_);
        tex_ = nullptr;
    }
    tex_w_ = tex_h_ = 0;
    pixels_.clear();
    icons_.clear();
}

bool HudOverlay::ensure_surface(SDL_Renderer* renderer, int w, int h) {
    if (w <= 0 || h <= 0) return false;
    if (tex_ && tex_w_ == w && tex_h_ == h) return true;
    destroy();
    tex_ = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STREAMING, w, h);
    if (!tex_) return false;
    SDL_SetTextureBlendMode(tex_, SDL_BLENDMODE_BLEND);
    tex_w_ = w;
    tex_h_ = h;
    pixels_.resize(static_cast<size_t>(w) * static_cast<size_t>(h) * 4u);
    return true;
}

void HudOverlay::render(
    SDL_Renderer* renderer,
    const ViewportTransform& vp,
    const TftProfile& profile,
    const TftInputEngine& input,
    const HudRenderState& state
) {
    bool calibrating = (input.mode() == InputMode::Calibrating);
    bool has_effects = !input.effects().empty() || !input.toasts().empty();
    bool has_meta = state.meta && state.meta->wants_drawing();
    if (!state.show_hud && !state.show_status_bar && !calibrating && !has_effects && !has_meta) {
        return;
    }

    bool size_changed = !tex_ || tex_w_ != vp.win_w || tex_h_ != vp.win_h;
    if (!ensure_surface(renderer, vp.win_w, vp.win_h)) return;

    auto now = std::chrono::steady_clock::now();
    bool animating = calibrating || has_effects;
    if (!animating && !size_changed && has_content_ &&
        now - last_raster_ < std::chrono::milliseconds(33)) {
        SDL_RenderCopy(renderer, tex_, nullptr, nullptr);
        return;
    }
    last_raster_ = now;
    has_content_ = true;

    std::memset(pixels_.data(), 0, pixels_.size());
    int stride = tex_w_ * 4;
    cairo_surface_t* surf = cairo_image_surface_create_for_data(
        pixels_.data(), CAIRO_FORMAT_ARGB32, tex_w_, tex_h_, stride);
    cairo_t* cr = cairo_create(surf);

    // 1. Calibration backdrop grid + Bench/Board split line
    if (calibrating) {
        cairo_set_source_rgba(cr, 0.03, 0.06, 0.12, 0.36);
        cairo_rectangle(cr, vp.dst_x, vp.dst_y, vp.dst_w, vp.dst_h);
        cairo_fill(cr);

        // Subtle alignment grid (10x10)
        cairo_set_source_rgba(cr, 0.78, 0.61, 0.24, 0.14);
        cairo_set_line_width(cr, 1.0);
        for (int i = 1; i < 10; ++i) {
            double gx = vp.dst_x + (vp.dst_w * i) / 10.0;
            double gy = vp.dst_y + (vp.dst_h * i) / 10.0;
            cairo_move_to(cr, gx, vp.dst_y);
            cairo_line_to(cr, gx, vp.dst_y + vp.dst_h);
            cairo_move_to(cr, vp.dst_x, gy);
            cairo_line_to(cr, vp.dst_x + vp.dst_w, gy);
        }
        cairo_stroke(cr);

        // Bench/Board split line for smart [W] deploy/bench
        double split_y = vp.dst_y + profile.bench_y_threshold * vp.dst_h;
        double dashes[] = {10.0, 6.0};
        cairo_set_dash(cr, dashes, 2, 0.0);
        cairo_set_source_rgba(cr, 0.22, 0.74, 0.97, 0.85);
        cairo_set_line_width(cr, 2.0);
        cairo_move_to(cr, vp.dst_x + 12.0, split_y);
        cairo_line_to(cr, vp.dst_x + vp.dst_w - 12.0, split_y);
        cairo_stroke(cr);
        cairo_set_dash(cr, nullptr, 0, 0.0);

        draw_pill(cr, vp.dst_x + vp.dst_w * 0.5, split_y - 14.0,
                  "Board ↑ / Bench ↓ split [W] (drag line or Shift+Y)",
                  "Sans Bold 9", 0x0B1320DDu, 0x38BDF8DDu, 0xE0F2FEFFu);
    }

    // 2. Keybind Badges (HUD mode or Calibration mode)
    if (state.show_hud || calibrating) {
        for (const auto& [id, pt] : profile.points) {
            double wx = 0.0, wy = 0.0;
            vp.norm_to_window(pt.x, pt.y, wx, wy);

            bool selected = calibrating && (input.selected_calib_id() == id);
            uint32_t border = 0xC89B3CCCu;
            uint32_t bg = 0x091428B8u;
            uint32_t fg = 0xF0E6D2FFu;

            if (id == "sell_zone") {
                border = 0xF43F5EDDu;
                fg = 0xFFE4E6FFu;
            } else if (id == "board_drop" || id == "bench_drop") {
                if (!calibrating) continue; // Only show drop anchors during calibration
                border = 0x38BDF8DDu;
                fg = 0xE0F2FEFFu;
            } else if (id == "home_board") {
                border = 0x34D399DDu;
            }

            if (calibrating) {
                double rad = selected ? 17.0 : 13.0;
                cairo_arc(cr, wx, wy, rad, 0, 2.0 * M_PI);
                set_rgba(cr, selected ? 0xF5C54255u : 0x0B1320AAu);
                cairo_fill_preserve(cr);
                set_rgba(cr, selected ? 0xFFFFFFFFu : border);
                cairo_set_line_width(cr, selected ? 2.5 : 1.8);
                cairo_stroke(cr);

                // Crosshair center dot
                cairo_arc(cr, wx, wy, 2.5, 0, 2.0 * M_PI);
                set_rgba(cr, border);
                cairo_fill(cr);

                std::string caption = "[" + pt.key + "] " + pt.label;
                draw_pill(cr, wx, wy - 23.0, caption, "Sans Bold 9", bg, border, fg, 6.0, 2.0);
            } else {
                std::string badge = pt.key;
                if (id == "sell_zone") badge = "E · SELL";
                else if (id == "shop_toggle") badge = "S";
                else if (id == "home_board") continue; // Shown on scout P1 pip
                draw_pill(cr, wx, wy, badge, "Sans Bold 9", 0x09142899u, border, fg, 6.0, 2.0);
            }
        }

        // Scout portraits P1..P8
        for (size_t i = 0; i < profile.scouts.size(); ++i) {
            const auto& sc = profile.scouts[i];
            double wx = 0.0, wy = 0.0;
            vp.norm_to_window(sc.x, sc.y, wx, wy);
            bool active = (static_cast<int>(i) == input.scout_index());
            bool selected = calibrating && (input.selected_calib_scout() == static_cast<int>(i));

            if (calibrating) {
                cairo_arc(cr, wx, wy, selected ? 14.0 : 10.0, 0, 2.0 * M_PI);
                set_rgba(cr, selected ? 0xA78BFA66u : 0x0B1320AAu);
                cairo_fill_preserve(cr);
                set_rgba(cr, selected ? 0xFFFFFFFFu : 0xA78BFADDu);
                cairo_set_line_width(cr, 1.8);
                cairo_stroke(cr);
                draw_pill(cr, wx - 36.0, wy, "S" + std::to_string(i + 1) + " (" + sc.label + ")",
                          "Sans Bold 8", 0x091428CCu, 0xA78BFADDu, 0xEDE9FEFFu, 5.0, 1.5);
            } else {
                uint32_t border = active ? 0x34D399EEu : 0xA78BFA77u;
                uint32_t bg = active ? 0x064E3BCCu : 0x09142888u;
                std::string tag = (static_cast<int>(i) == profile.home_scout_index) ? "⌂" : sc.label;
                draw_pill(cr, wx - 22.0, wy, tag, "Sans Bold 8", bg, border, 0xF8FAFCFFu, 5.0, 1.5);
            }
        }
    }

    // 3. Animated Tap Ripples & Sell/Deploy Drag Trails
    for (const auto& ef : input.effects()) {
        double age = std::chrono::duration<double>(now - ef.created).count();
        double t = std::clamp(age / ef.duration_sec, 0.0, 1.0);
        double fade = 1.0 - t;

        double x0 = 0, y0 = 0, x1 = 0, y1 = 0;
        vp.norm_to_window(ef.x0, ef.y0, x0, y0);
        vp.norm_to_window(ef.x1, ef.y1, x1, y1);

        if (ef.kind == VisualEffect::Kind::TapRipple) {
            double rad = 10.0 + 28.0 * (1.0 - (1.0 - t) * (1.0 - t));
            cairo_arc(cr, x0, y0, rad, 0, 2.0 * M_PI);
            set_rgba(cr, ef.rgba, fade * 0.9);
            cairo_set_line_width(cr, 2.5 * fade + 0.8);
            cairo_stroke(cr);

            if (!ef.label.empty()) {
                draw_text(cr, x0, y0 - rad - 8.0, ef.label, "Sans Bold 10", ef.rgba, fade, true);
            }
        } else {
            // Glowing drag vector arrow (E Sell / W Deploy-Bench)
            cairo_move_to(cr, x0, y0);
            cairo_line_to(cr, x1, y1);
            set_rgba(cr, ef.rgba, fade * 0.9);
            cairo_set_line_width(cr, 3.2);
            cairo_stroke(cr);

            // Moving spark along the path
            double st = std::min(1.0, t * 2.2);
            double sx = x0 + (x1 - x0) * st;
            double sy = y0 + (y1 - y0) * st;
            cairo_arc(cr, sx, sy, 6.5, 0, 2.0 * M_PI);
            set_rgba(cr, 0xFFFFFFFFu, fade);
            cairo_fill(cr);

            // Destination ring
            cairo_arc(cr, x1, y1, 14.0 + 14.0 * t, 0, 2.0 * M_PI);
            set_rgba(cr, ef.rgba, fade * 0.85);
            cairo_set_line_width(cr, 2.2);
            cairo_stroke(cr);

            if (!ef.label.empty()) {
                draw_text(cr, (x0 + x1) * 0.5, (y0 + y1) * 0.5 - 14.0,
                          ef.label, "Sans Bold 11", ef.rgba, fade, true);
            }
        }
    }

    // 3b. OP.GG-style meta layer: comp borders on shop cards + F3 side panel
    if (has_meta && !calibrating) {
        draw_meta_overlay(cr, vp, profile, *state.meta, icons_);
    }

    // 3c. Calibrator: show vision crop regions (card = gold, OCR name strip = blue)
    if (calibrating) {
        for (int i = 0; i < 5; ++i) {
            for (int k = 0; k < 2; ++k) {
                NormRect r = (k == 0) ? shop_card_rect(profile, i) : shop_name_rect(profile, i);
                double x0, y0, x1, y1;
                vp.norm_to_window(r.x, r.y, x0, y0);
                vp.norm_to_window(r.x + r.w, r.y + r.h, x1, y1);
                double dashes[] = {6.0, 4.0};
                cairo_set_dash(cr, dashes, 2, 0.0);
                set_rgba(cr, k == 0 ? 0xF5C54299u : 0x38BDF8CCu);
                cairo_set_line_width(cr, 1.4);
                cairo_rectangle(cr, x0, y0, x1 - x0, y1 - y0);
                cairo_stroke(cr);
                cairo_set_dash(cr, nullptr, 0, 0.0);
            }
        }
    }

    // 4. Compact Top Hextech Status Bar
    if (state.show_status_bar || calibrating) {
        const char* mode_text = "TFT MODE";
        uint32_t mode_color = 0x34D399FFu;
        if (input.mode() == InputMode::Typing) {
            mode_text = "TYPING [F12]";
            mode_color = 0x38BDF8FFu;
        } else if (calibrating) {
            mode_text = "CALIBRATOR [F9]";
            mode_color = 0xF5C542FFu;
        }

        char info_buf[256];
        std::snprintf(info_buf, sizeof(info_buf),
                      "%s  │  %dx%d  │  %s (%s)  │  %.0f FPS  │  Audio:%s  │  RMB:%s  │  F1 HUD  F3 Meta  F9 Calib  F12 Chat",
                      state.device_label.c_str(),
                      vp.frame_w, vp.frame_h,
                      state.is_demo ? "DEMO" : state.video.codec_name.c_str(),
                      state.is_demo ? "sim" : state.video.hwdec_name.c_str(),
                      state.video.fps,
                      state.audio_active ? "ON" : "OFF",
                      profile.right_click_moves_tactician ? "Tactician" : "Back");

        auto m_mode = measure_text(cr, mode_text, "Sans Bold 9");
        auto m_info = measure_text(cr, info_buf, "Sans 9");
        double bar_w = std::min(static_cast<double>(vp.win_w - 24), m_mode.w + m_info.w + 46.0);
        double bar_h = 28.0;
        double bx = (vp.win_w - bar_w) * 0.5;
        double by = 8.0;

        rounded_rect(cr, bx, by, bar_w, bar_h, 14.0);
        set_rgba(cr, 0x091428CCu);
        cairo_fill_preserve(cr);
        set_rgba(cr, calibrating ? 0xF5C542DDu : 0xC89B3C88u);
        cairo_set_line_width(cr, 1.2);
        cairo_stroke(cr);

        // Mode dot + label
        cairo_arc(cr, bx + 14.0, by + bar_h * 0.5, 4.0, 0, 2.0 * M_PI);
        set_rgba(cr, mode_color);
        cairo_fill(cr);
        draw_text(cr, bx + 24.0, by + 6.0, mode_text, "Sans Bold 9", mode_color);
        draw_text(cr, bx + 34.0 + m_mode.w, by + 6.0, info_buf, "Sans 9", 0xCBD5E1EEu);
    }

    // 5. Calibration Instruction Banner at bottom
    if (calibrating) {
        std::string help =
            "CALIBRATION: Drag any handle OR hover over a TFT button & press its key "
            "(Space/D=Reroll, F, E, S, A, T, G, H=Home, 1-5, Shift+1..8 Scouts, Shift+B Board, Shift+N Bench)  •  F9 / Esc saves";
        draw_pill(cr, vp.win_w * 0.5, vp.win_h - 24.0, help, "Sans Bold 9",
                  0x0B1320E8u, 0xF5C542EEu, 0xFEF08AFFu, 14.0, 6.0);
    }

    // 6. Toast Notification Stack (top-right)
    double ty = 46.0;
    for (const auto& toast : input.toasts()) {
        double age = std::chrono::duration<double>(now - toast.created).count();
        double rem = toast.duration_sec - age;
        double alpha = std::clamp(rem * 2.5, 0.0, 1.0);
        auto tm = measure_text(cr, toast.text, "Sans Bold 10");
        double tw = tm.w + 26.0;
        double th = tm.h + 12.0;
        double tx = vp.win_w - tw - 16.0;

        rounded_rect(cr, tx, ty, tw, th, 8.0);
        set_rgba(cr, 0x091428DDu, alpha);
        cairo_fill_preserve(cr);
        set_rgba(cr, toast.accent_rgba, alpha);
        cairo_set_line_width(cr, 1.5);
        cairo_stroke(cr);

        draw_text(cr, tx + 13.0, ty + 6.0, toast.text, "Sans Bold 10", 0xF8FAFCFFu, alpha);
        ty += th + 6.0;
    }

    cairo_destroy(cr);
    cairo_surface_destroy(surf);

    SDL_UpdateTexture(tex_, nullptr, pixels_.data(), stride);
    SDL_RenderCopy(renderer, tex_, nullptr, nullptr);
}

} // namespace tft
