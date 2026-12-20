#include "overlay/meta_overlay.hpp"

#include <set>

#include "log.hpp"
#include "meta/augments.hpp"
#include "meta/comps_update.hpp"
#include "tft_input.hpp"
#include "vision/fuzzy.hpp"
#include "vision/game_phase.hpp"
#include "vision/gray_image.hpp"

#include <pango/pangocairo.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <ctime>
#include <filesystem>
#include <set>

namespace fs = std::filesystem;

namespace tft {

namespace {

constexpr uint32_t kGold = 0xF5C542FFu;
constexpr uint32_t kCarry = 0xFF7A45FFu;
constexpr uint32_t kPanelBg = 0x0A1220E6u;
constexpr uint32_t kText = 0xF0E6D2FFu;
constexpr uint32_t kMuted = 0x94A3B8FFu;
constexpr uint32_t kAccent = 0x38BDF8FFu;

void set_rgba(cairo_t* cr, uint32_t rgba, double alpha_scale = 1.0) {
    cairo_set_source_rgba(cr, ((rgba >> 24) & 0xFF) / 255.0, ((rgba >> 16) & 0xFF) / 255.0,
                          ((rgba >> 8) & 0xFF) / 255.0, std::clamp((rgba & 0xFF) / 255.0 * alpha_scale, 0.0, 1.0));
}

uint32_t cost_rgba(int cost) {
    switch (cost) {
        case 1: return 0x9CA3AFFFu;
        case 2: return 0x22C55EFFu;
        case 3: return 0x3B82F6FFu;
        case 4: return 0xC026D3FFu;
        case 5: return 0xF59E0BFFu;
        default: return 0xF43F5EFFu;
    }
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

std::string font(const char* family_style, double px) {
    char buf[64];
    std::snprintf(buf, sizeof(buf), "%s %dpx", family_style, std::max(8, static_cast<int>(std::lround(px))));
    return buf;
}

// Draws (optionally wrapped) text, returns its pixel height
double text(cairo_t* cr, double x, double y, const std::string& s, const std::string& fdesc,
            uint32_t rgba, double wrap_w = -1.0, bool center = false, double* out_w = nullptr) {
    PangoLayout* layout = pango_cairo_create_layout(cr);
    PangoFontDescription* desc = pango_font_description_from_string(fdesc.c_str());
    pango_layout_set_font_description(layout, desc);
    if (wrap_w > 0) {
        pango_layout_set_width(layout, static_cast<int>(wrap_w * PANGO_SCALE));
        pango_layout_set_wrap(layout, PANGO_WRAP_WORD_CHAR);
    }
    pango_layout_set_text(layout, s.c_str(), -1);
    int w = 0, h = 0;
    pango_layout_get_pixel_size(layout, &w, &h);
    double dx = center ? x - w * 0.5 : x;
    cairo_move_to(cr, dx + 1, y + 1);
    cairo_set_source_rgba(cr, 0, 0, 0, 0.65);
    pango_cairo_show_layout(cr, layout);
    cairo_move_to(cr, dx, y);
    set_rgba(cr, rgba);
    pango_cairo_show_layout(cr, layout);
    pango_font_description_free(desc);
    g_object_unref(layout);
    if (out_w) *out_w = w;
    return h;
}

void pill(cairo_t* cr, double cx, double cy, const std::string& s, const std::string& fdesc,
          uint32_t bg, uint32_t border) {
    PangoLayout* layout = pango_cairo_create_layout(cr);
    PangoFontDescription* desc = pango_font_description_from_string(fdesc.c_str());
    pango_layout_set_font_description(layout, desc);
    pango_layout_set_text(layout, s.c_str(), -1);
    int w = 0, h = 0;
    pango_layout_get_pixel_size(layout, &w, &h);
    pango_font_description_free(desc);
    g_object_unref(layout);
    double pw = w + 12, ph = h + 4;
    rounded_rect(cr, cx - pw * 0.5, cy - ph * 0.5, pw, ph, ph * 0.5);
    set_rgba(cr, bg);
    cairo_fill_preserve(cr);
    set_rgba(cr, border);
    cairo_set_line_width(cr, 1.3);
    cairo_stroke(cr);
    text(cr, cx, cy - h * 0.5, s, fdesc, 0xFFFFFFFFu, -1, true);
}

// Square icon with cost/plain border; falls back to initials when the PNG is missing
void icon(cairo_t* cr, IconCache& icons, const std::string& rel, double x, double y, double size,
          uint32_t border, const std::string& fallback, double border_w = 2.0) {
    rounded_rect(cr, x, y, size, size, size * 0.16);
    cairo_set_source_rgba(cr, 0.05, 0.08, 0.13, 1.0);
    cairo_fill_preserve(cr);
    cairo_save(cr);
    cairo_clip(cr);
    if (cairo_surface_t* s = icons.get(rel)) {
        int iw = cairo_image_surface_get_width(s), ih = cairo_image_surface_get_height(s);
        double sc = size / std::max(1, std::min(iw, ih));
        cairo_translate(cr, x + (size - iw * sc) * 0.5, y + (size - ih * sc) * 0.5);
        cairo_scale(cr, sc, sc);
        cairo_set_source_surface(cr, s, 0, 0);
        cairo_pattern_set_filter(cairo_get_source(cr), CAIRO_FILTER_GOOD);
        cairo_paint(cr);
    } else {
        std::string ini = fallback.substr(0, std::min<size_t>(2, fallback.size()));
        text(cr, x + size * 0.5, y + size * 0.28, ini, font("Sans Bold", size * 0.34), kMuted, -1, true);
    }
    cairo_restore(cr);
    rounded_rect(cr, x, y, size, size, size * 0.16);
    set_rgba(cr, border);
    cairo_set_line_width(cr, border_w);
    cairo_stroke(cr);
}

void glow_border(cairo_t* cr, double x, double y, double w, double h, uint32_t rgba, double pulse) {
    const double widths[] = {14.0, 8.0, 3.0};
    const double alphas[] = {0.14, 0.30, 0.95};
    for (int i = 0; i < 3; ++i) {
        rounded_rect(cr, x, y, w, h, 10.0);
        set_rgba(cr, rgba, alphas[i] * (i < 2 ? (0.6 + 0.4 * pulse) : 1.0));
        cairo_set_line_width(cr, widths[i]);
        cairo_stroke(cr);
    }
}

// Unknown to the set data but clearly read (new mobile set): still worth showing
bool looks_like_name(const ShopSlotReading& s) {
    if (s.confidence < 80) return false;
    std::string n = normalize_for_match(s.raw);
    return n.size() >= 3 && n.size() <= 16;
}

// Labels go under the card when the shop is at the top (TFT Mobile), above it otherwise
double label_y(const ViewportTransform& vp, double y0, double y1, double scale) {
    return (y1 + 14 * scale > vp.dst_y + vp.dst_h * 0.9) ? y0 - 12 * scale : y1 + 14 * scale;
}

int owned_count(const MetaOverlayModel& m, int champion) {
    auto it = m.owned.find(champion);
    return it == m.owned.end() ? 0 : it->second;
}

// Buying one more copy completes a 2★ (3 copies) or a 3★ (9 copies)
int star_up_after_buy(int owned) {
    if (owned == 2 || owned == 5) return 2;
    if (owned == 8) return 3;
    return 0;
}

bool in_shop(const MetaOverlayModel& m, int champion) {
    if (champion < 0) return false;
    for (const auto& s : m.shop.slots) if (s.champion == champion) return true;
    return false;
}

void draw_shop_highlights(cairo_t* cr, const ViewportTransform& vp, const TftProfile& profile,
                          const MetaOverlayModel& m, double pulse, double scale) {
    const Comp* comp = m.active_comp();
    for (int i = 0; i < kShopSlots; ++i) {
        const auto& slot = m.shop.slots[static_cast<size_t>(i)];
        if (slot.champion < 0 || !m.set || slot.champion >= static_cast<int>(m.set->champions.size())) {
            if (m.panel_visible && looks_like_name(slot)) {
                NormRect r = shop_card_rect(profile, i);
                double x0, y0, x1, y1;
                vp.norm_to_window(r.x, r.y, x0, y0);
                vp.norm_to_window(r.x + r.w, r.y + r.h, x1, y1);
                pill(cr, (x0 + x1) * 0.5, label_y(vp, y0, y1, scale), slot.raw, font("Sans", 11 * scale),
                     0x0A1220BBu, 0x47556999u);
            }
            continue;
        }
        const auto& champ = m.set->champions[static_cast<size_t>(slot.champion)];
        NormRect r = shop_card_rect(profile, i);
        double x0, y0, x1, y1;
        vp.norm_to_window(r.x, r.y, x0, y0);
        vp.norm_to_window(r.x + r.w, r.y + r.h, x1, y1);

        bool wanted = comp && comp->wants(slot.champion);
        bool carry = comp && comp->is_carry(slot.champion);
        int copies = owned_count(m, slot.champion);
        int star_up = star_up_after_buy(copies);
        if (copies > 0) {
            // Copies badge on the card's top-right corner; teal/gold glow when buying it stars up
            std::string badge = star_up == 3 ? "×" + std::to_string(copies) + " → ★★★"
                              : star_up == 2 ? "×" + std::to_string(copies) + " → ★★"
                                             : "×" + std::to_string(copies);
            uint32_t bc = star_up == 3 ? kGold : star_up == 2 ? 0x2DD4BFFFu : 0x47556999u;
            if (star_up && !wanted) glow_border(cr, x0, y0, x1 - x0, y1 - y0, bc, pulse);
            pill(cr, x1 - 34 * scale, y0 + 14 * scale, badge, font("Sans Bold", 11 * scale), 0x0A1220EEu, bc);
        }
        if (wanted) {
            uint32_t c = carry ? kCarry : kGold;
            glow_border(cr, x0, y0, x1 - x0, y1 - y0, c, pulse);
            pill(cr, (x0 + x1) * 0.5, label_y(vp, y0, y1, scale), carry ? "★ CARRY · " + champ.name : "✓ " + champ.name,
                 font("Sans Bold", 12 * scale), 0x0A1220EEu, c);
        } else if (m.panel_visible) {
            // Debug/learning aid: show what the reader recognized
            pill(cr, (x0 + x1) * 0.5, label_y(vp, y0, y1, scale), champ.name, font("Sans", 11 * scale), 0x0A1220BBu, 0x47556999u);
        }
    }
}

double section_title(cairo_t* cr, double x, double y, const std::string& t, double scale) {
    return text(cr, x, y, t, font("Sans Bold", 11 * scale), kAccent) + 4 * scale;
}

void draw_panel(cairo_t* cr, const ViewportTransform& vp, const MetaOverlayModel& m, IconCache& icons,
                double pulse, double scale) {
    const double pad = 12 * scale;
    const double pw = 340 * scale;
    // Right of TFT's item column (left edge, ~6.5% of the width) so items stay visible and draggable
    const double px = vp.dst_x + vp.dst_w * 0.068;
    const double py = vp.dst_y + 48 * scale;
    const double inner = pw - pad * 2;
    const double max_h = vp.dst_h - 60 * scale;

    cairo_push_group(cr);
    double x = px + pad;
    double y = py + pad;

    std::string title = "TFT META";
    if (m.set && !m.set->set_mutator.empty()) title += " · Set " + std::to_string(m.set->set_number);
    {
        double hy = y;
        double th = text(cr, x, y, title, font("Sans Bold", 15 * scale), kGold);
        text(cr, x + inner - 14 * scale, y, m.collapsed ? "▸" : "▾", font("Sans Bold", 15 * scale), kGold);
        y += th;
        PanelHit hh;
        hh.x0 = px; hh.y0 = py; hh.x1 = px + pw; hh.y1 = hy + th;
        hh.collapse = true;
        m.hits.push_back(hh);
    }
    if (m.collapsed) {
        const Comp* ac = m.active_comp();
        if (ac) y += text(cr, x, y, (ac->tier.empty() ? "" : ac->tier + " · ") + ac->name, font("Sans", 10.5 * scale), kText, inner);
        y += pad;
        cairo_pattern_t* content = cairo_pop_group(cr);
        rounded_rect(cr, px, py, pw, y - py, 12 * scale);
        set_rgba(cr, kPanelBg);
        cairo_fill_preserve(cr);
        set_rgba(cr, 0xC89B3CAAu);
        cairo_set_line_width(cr, 1.5);
        cairo_stroke(cr);
        cairo_set_source(cr, content);
        cairo_paint(cr);
        cairo_pattern_destroy(content);
        PanelHit bg;
        bg.x0 = px; bg.y0 = py; bg.x1 = px + pw; bg.y1 = y;
        bg.swallow = true;
        m.hits.push_back(bg);
        return;
    }
    y += text(cr, x, y, "Clic en el título: plegar · F3 ocultar · F6/F7 comp · F10 captura", font("Sans", 10 * scale), kMuted) + 6 * scale;

    // Live HUD counters (Phase 2): round, gold + interest, level/XP, streak
    const HudStats& st = m.shop.stats;
    if (st.any()) {
        std::string line;
        auto add = [&](const std::string& s) { line += (line.empty() ? "" : "  ·  ") + s; };
        if (st.stage > 0) add("Ronda " + std::to_string(st.stage) + "-" + std::to_string(st.round));
        if (st.gold >= 0) {
            int interest = std::min(st.gold / 10, 5);
            std::string g = "Oro " + std::to_string(st.gold) + " (+" + std::to_string(interest) + ")";
            if (interest < 5) g += " · " + std::to_string((interest + 1) * 10 - st.gold) + " para +1";
            add(g);
        }
        if (st.level > 0) {
            std::string l = "Nv " + std::to_string(st.level);
            if (st.xp >= 0) l += " " + std::to_string(st.xp) + "/" + std::to_string(st.xp_max);
            add(l);
        }
        if (st.streak > 0) add("Racha " + std::to_string(st.streak));
        y += text(cr, x, y, line, font("Sans Bold", 11 * scale), kGold, inner) + 6 * scale;
    }

    // Phase 3: round type + what to do in it
    GamePhase phase = phase_from_round(st.stage, st.round);
    if (phase != GamePhase::Unknown) {
        std::string tip = phase_label(phase);
        const Comp* pc = m.active_comp();
        if (phase == GamePhase::Carousel && pc) {
            std::string want;
            for (const auto& u : pc->units) {
                if (!u.carry || u.items.empty()) continue;
                want += (want.empty() ? "" : " · ") + u.name + ": " + u.items.front();
            }
            if (!want.empty()) tip += " — coge componentes para " + want;
        } else if (phase == GamePhase::PvE) {
            tip += m.shop.orbs.empty() ? "" : " — " + std::to_string(m.shop.orbs.size()) + " orbe(s) azul(es) marcados";
        } else if (phase == GamePhase::Augment) {
            tip += " — prioriza aumentos que encajen con " + (pc ? pc->name : std::string("tu comp"));
        }
        if (phase != GamePhase::PvP) {
            y += text(cr, x, y, tip, font("Sans Bold", 10.5 * scale), kAccent, inner) + 6 * scale;
        }
    }
    if (!m.owned.empty() && m.set) {
        std::string line = "Copias: ";
        bool first = true;
        for (const auto& [c, n] : m.owned) {
            if (c < 0 || c >= static_cast<int>(m.set->champions.size())) continue;
            line += (first ? "" : " · ") + m.set->champions[static_cast<size_t>(c)].name + " ×" + std::to_string(n);
            first = false;
        }
        y += text(cr, x, y, line, font("Sans", 10.5 * scale), kText, inner) + 6 * scale;
    }
    if (!m.synergies.empty()) {
        std::string line = "Sinergias (según compras): ";
        for (size_t i = 0; i < m.synergies.size() && i < 8; ++i) {
            const auto& s = m.synergies[i];
            std::string n = std::to_string(s.units);
            if (!s.breakpoints.empty()) {
                int next = 0;
                for (int b : s.breakpoints) if (b > s.units) { next = b; break; }
                if (next) n += "/" + std::to_string(next);
            }
            line += (i ? " · " : "") + s.name + " " + n;
        }
        y += text(cr, x, y, line, font("Sans", 10.5 * scale), kText, inner) + 6 * scale;
    }
    // Which comp to go for: two clickable tabs, then clickable rows (click = make it the active comp)
    if (m.comps && !m.suggestions.empty()) {
        // Panel content is drawn in a group at the same origin, so window coords == drawing coords
        const double tab_h = 20 * scale;
        double tx = x;
        const char* tabs[3] = {"Mis unidades", "Tienda", "Meta"};
        for (int t = 0; t < 3; ++t) {
            bool on = m.suggest_mode == t;
            double tw = 0;
            cairo_save(cr);
            cairo_push_group(cr);
            text(cr, 0, 0, tabs[t], font("Sans Bold", 10.5 * scale), 0, -1, false, &tw);
            cairo_pattern_destroy(cairo_pop_group(cr));
            cairo_restore(cr);
            double bw = tw + 16 * scale;
            rounded_rect(cr, tx, y, bw, tab_h, 6 * scale);
            set_rgba(cr, on ? 0xC89B3CFFu : 0x1E293BFFu);
            cairo_fill(cr);
            text(cr, tx + 8 * scale, y + 2 * scale, tabs[t], font("Sans Bold", 10.5 * scale), on ? 0x0A1220FFu : kText);
            PanelHit h;
            h.x0 = tx; h.y0 = y; h.x1 = tx + bw; h.y1 = y + tab_h;
            h.suggest_mode = t;
            m.hits.push_back(h);
            tx += bw + 6 * scale;
        }
        y += tab_h + 4 * scale;

        std::vector<CompFit> rows = m.suggestions;
        if (m.suggest_mode == 1) {
            // Only what the shop offers right now: most comp units in the shop first
            std::stable_sort(rows.begin(), rows.end(), [](const CompFit& a, const CompFit& b) { return a.in_shop > b.in_shop; });
        } else if (m.suggest_mode == 2) {
            auto rank = [](const std::string& t) { return t == "S" ? 0 : t == "A" ? 1 : t == "B" ? 2 : t == "C" ? 3 : 4; };
            std::stable_sort(rows.begin(), rows.end(), [&](const CompFit& a, const CompFit& b) {
                return rank((*m.comps)[static_cast<size_t>(a.index)].tier) < rank((*m.comps)[static_cast<size_t>(b.index)].tier);
            });
        }
        bool any = false;
        for (const auto& f : rows) any |= f.have > 0 || f.in_shop > 0;
        std::string hint = m.suggest_mode == 2 ? "Las mejores por tier · clic para elegir · Ctrl+F6 cambia de lista"
                         : m.suggest_mode == 1 ? "Por lo que sale ahora en la tienda · clic para elegir"
                         : any ? "Por lo que compras y la tienda · clic para elegir · Ctrl+F7 la 1ª"
                               : "Compra unidades y se ordenan solas · clic para elegir";
        y += text(cr, x, y, hint, font("Sans", 9.5 * scale), kMuted, inner) + 3 * scale;
        size_t max_rows = m.suggest_mode == 2 ? 5 : 4;
        for (size_t i = 0; i < rows.size() && i < max_rows; ++i) {
            const CompFit& f = rows[i];
            const Comp& c = (*m.comps)[static_cast<size_t>(f.index)];
            std::string line = (c.tier.empty() ? "" : c.tier + " · ") + c.name;
            if (f.have > 0 || m.suggest_mode == 0) line += " — " + std::to_string(f.have) + "/" + std::to_string(f.total);
            if (f.carry_owned) line += " · carry ✓";
            if (f.in_shop) line += " · " + std::to_string(f.in_shop) + " en tienda";
            if (f.index == m.comp_index) line += "  ◀";
            double row_y = y;
            // Carry portraits first, then the text
            const double rsz = 20 * scale;
            double rx = x;
            int shown = 0;
            for (const auto& u : c.units) {
                if (!u.carry || shown == 2) continue;
                const SetChampion* ch = (u.champion >= 0 && m.set) ? &m.set->champions[static_cast<size_t>(u.champion)] : nullptr;
                icon(cr, icons, ch ? ch->icon_file : "", rx, y, rsz, ch ? cost_rgba(ch->cost) : 0x475569FFu, u.name, 1.2);
                rx += rsz + 3 * scale;
                ++shown;
            }
            if (shown) rx += 3 * scale;
            double th = text(cr, rx, y + 2 * scale, line, font(f.index == m.comp_index ? "Sans Bold" : "Sans", 10.5 * scale),
                             f.index == m.comp_index ? kGold : kText, x + inner - rx);
            y += std::max(rsz, th + 2 * scale) + 4 * scale;
            PanelHit h;
            h.x0 = x; h.y0 = row_y - 1 * scale; h.x1 = x + inner; h.y1 = y;
            h.comp = f.index;
            m.hits.push_back(h);
        }
        y += 6 * scale;
    }
    y += 2 * scale;

    const Comp* comp = m.active_comp();
    if (!m.set || m.set->empty()) {
        y += text(cr, x, y, m.data_status.empty() ? "Sin datos del set.\nEjecuta: tft-linux data update" : m.data_status,
                  font("Sans", 12 * scale), kText, inner) + 8 * scale;
    } else if (!comp) {
        y += text(cr, x, y, "Sin composiciones. Añade JSON en ~/.config/tft-linux/comps/ (ver data/comps/)",
                  font("Sans", 12 * scale), kText, inner) + 8 * scale;
    } else {
        // Comp header
        char idx[32];
        std::snprintf(idx, sizeof(idx), "%d/%zu", m.comp_index + 1, m.comps->size());
        double tw = 0;
        if (!comp->tier.empty()) {
            std::string tier = comp->tier;
            double th = 22 * scale;
            double tbw = std::max(th, 10 * scale + 8 * scale * static_cast<double>(tier.size()));
            rounded_rect(cr, x, y, tbw, th, 5 * scale);
            set_rgba(cr, tier == "S" ? 0xEF4444FFu : tier == "A" ? 0xF59E0BFFu : tier == "B" ? 0x22C55EFFu : 0x64748BFFu);
            cairo_fill(cr);
            text(cr, x + tbw * 0.5, y + 2 * scale, tier, font("Sans Bold", 13 * scale), 0xFFFFFFFFu, -1, true);
            tw = tbw + 8 * scale;
        }
        double nh = text(cr, x + tw, y, comp->name, font("Sans Bold", 14 * scale), kText, inner - tw - 40 * scale);
        text(cr, px + pw - pad - 34 * scale, y + 2 * scale, idx, font("Sans", 11 * scale), kMuted);
        y += std::max(nh, 22 * scale) + 8 * scale;

        // Traits
        if (!comp->traits.empty()) {
            double tx = x;
            const double isz = 20 * scale;
            for (const auto& t : comp->traits) {
                std::string label = t.name + (t.count > 0 ? " " + std::to_string(t.count) : "");
                std::string rel = (t.trait >= 0) ? m.set->traits[static_cast<size_t>(t.trait)].icon_file : "";
                double lw = 0;
                // measure by drawing off-panel is costly; estimate width conservatively
                double est = isz + 6 * scale + 7.2 * scale * static_cast<double>(label.size());
                if (tx + est > x + inner && tx > x) {
                    tx = x;
                    y += isz + 4 * scale;
                }
                icon(cr, icons, rel, tx, y, isz, 0xC89B3CCCu, t.name, 1.2);
                text(cr, tx + isz + 4 * scale, y + 2 * scale, label, font("Sans", 11 * scale), kText, -1, false, &lw);
                tx += isz + 4 * scale + lw + 10 * scale;
            }
            y += isz + 10 * scale;
        }

        // What to buy right now: comp units that the shop shows
        {
            std::vector<std::pair<int, const CompUnit*>> buy; // (slot, unit)
            for (int i = 0; i < kShopSlots; ++i) {
                int champ = m.shop.slots[static_cast<size_t>(i)].champion;
                if (champ < 0) continue;
                for (const auto& u : comp->units) if (u.champion == champ) { buy.emplace_back(i, &u); break; }
            }
            if (!buy.empty()) {
                y += section_title(cr, x, y, "COMPRA AHORA", scale);
                const double bsz = 30 * scale;
                double bx = x;
                for (const auto& [slot, u] : buy) {
                    const SetChampion& ch = m.set->champions[static_cast<size_t>(u->champion)];
                    icon(cr, icons, ch.icon_file, bx, y, bsz, u->carry ? kCarry : kGold, ch.name, 2.0 * scale);
                    double lw = 0;
                    text(cr, bx + bsz + 4 * scale, y + 7 * scale, ch.name + " [" + std::to_string(slot + 1) + "]",
                         font("Sans Bold", 10.5 * scale), u->carry ? kCarry : kGold, -1, false, &lw);
                    bx += bsz + lw + 14 * scale;
                    if (bx > x + inner - 60 * scale) {
                        bx = x;
                        y += bsz + 4 * scale;
                    }
                }
                if (bx > x) y += bsz;
                y += 8 * scale;
            }
        }

        // Units grid: portrait, name and its items underneath (hover an item: what it is made of)
        y += section_title(cr, x, y, "UNIDADES Y OBJETOS", scale);
        const double usz = 50 * scale;
        const double gap = (inner - usz * 5) / 4.0;
        const double isz = (usz - 4 * scale) / 3.0;
        bool row_items = false;
        int col = 0;
        auto end_row = [&]() {
            y += usz + 16 * scale + (row_items ? isz + 4 * scale : 0);
            row_items = false;
        };
        for (const auto& u : comp->units) {
            double ux = x + col * (usz + gap);
            const SetChampion* ch = (u.champion >= 0) ? &m.set->champions[static_cast<size_t>(u.champion)] : nullptr;
            bool shop_hit = in_shop(m, u.champion);
            if (shop_hit) {
                rounded_rect(cr, ux - 4 * scale, y - 4 * scale, usz + 8 * scale, usz + 8 * scale, 10 * scale);
                set_rgba(cr, u.carry ? kCarry : kGold, 0.35 + 0.45 * pulse);
                cairo_set_line_width(cr, 3 * scale);
                cairo_stroke(cr);
            }
            icon(cr, icons, ch ? ch->icon_file : "", ux, y, usz, ch ? cost_rgba(ch->cost) : 0x475569FFu, u.name,
                 2.2 * scale);
            if (u.carry) text(cr, ux + usz - 13 * scale, y - 2 * scale, "★", font("Sans Bold", 13 * scale), kCarry);
            if (int n = owned_count(m, u.champion)) {
                text(cr, ux + 3 * scale, y + usz - 15 * scale, "×" + std::to_string(n), font("Sans Bold", 10 * scale), 0x2DD4BFFFu);
            }
            std::string nm = ch ? ch->name : u.name + "?";
            text(cr, ux + usz * 0.5, y + usz + 1 * scale, nm, font("Sans", 9.5 * scale), ch ? kText : 0xF87171FFu,
                 -1, true);
            double iy = y + usz + 14 * scale;
            for (size_t k = 0; k < u.items.size() && k < 3; ++k) {
                int id = k < u.item_ids.size() ? u.item_ids[k] : -1;
                double ix = ux + k * (isz + 2 * scale);
                icon(cr, icons, id >= 0 ? m.set->items[static_cast<size_t>(id)].icon_file : "", ix, iy, isz,
                     0xC89B3C99u, u.items[k], 1.0);
                PanelHit h;
                h.x0 = ix; h.y0 = iy; h.x1 = ix + isz; h.y1 = iy + isz;
                h.item = id;
                h.label = u.items[k];
                m.hits.push_back(h);
                row_items = true;
            }
            if (++col == 5) {
                col = 0;
                end_row();
            }
        }
        if (col != 0) end_row();
        y += 4 * scale;

        // Positioning
        bool any_pos = false;
        for (const auto& u : comp->units) any_pos |= !u.position.empty();
        if (any_pos) {
            y += section_title(cr, x, y, "POSICIONAMIENTO", scale);
            for (const auto& u : comp->units) {
                if (u.position.empty()) continue;
                std::string nm = u.champion >= 0 ? m.set->champions[static_cast<size_t>(u.champion)].name : u.name;
                y += text(cr, x, y, "• " + nm + ": " + u.position, font("Sans", 10.5 * scale), kText, inner) + 2 * scale;
            }
            y += 6 * scale;
        }

        if (!comp->notes.empty()) {
            y += section_title(cr, x, y, "NOTAS", scale);
            y += text(cr, x, y, comp->notes, font("Sans", 10.5 * scale), kText, inner) + 8 * scale;
        }
    }

    // Live shop reader footer
    y += section_title(cr, x, y, "TIENDA (OCR)", scale);
    if (!m.reader_active) {
        y += text(cr, x, y, m.shop.status.empty() ? "Lector inactivo" : m.shop.status, font("Sans", 10 * scale),
                  kMuted, inner);
    } else {
        std::string line;
        for (int i = 0; i < kShopSlots; ++i) {
            const auto& s = m.shop.slots[static_cast<size_t>(i)];
            std::string nm = (s.champion >= 0 && m.set) ? m.set->champions[static_cast<size_t>(s.champion)].name
                           : (looks_like_name(s) ? s.raw + "?" : "—");
            line += std::to_string(i + 1) + " " + nm + (i + 1 < kShopSlots ? "   " : "");
        }
        y += text(cr, x, y, line, font("Sans", 10.5 * scale), kText, inner) + 2 * scale;
        std::string learned = m.learned_total ? " · " + std::to_string(m.learned_total) + " nombres aprendidos" : "";
        y += text(cr, x, y, m.shop.status + " · " + std::to_string(m.shop.ocr_runs) + " lecturas" + learned,
                  font("Sans", 9 * scale), kMuted, inner);
    }
    y += pad;

    cairo_pattern_t* content = cairo_pop_group(cr);
    double ph = std::min(y - py, max_h);
    {
        // Hits are checked in order: drop the ones cut off by the panel height, then the background
        std::vector<PanelHit> kept;
        for (const auto& h : m.hits) if (h.y0 < py + ph) kept.push_back(h);
        m.hits = std::move(kept);
        PanelHit bg;
        bg.x0 = px; bg.y0 = py; bg.x1 = px + pw; bg.y1 = py + ph;
        bg.swallow = true;
        m.hits.push_back(bg);
    }
    rounded_rect(cr, px, py, pw, ph, 12 * scale);
    set_rgba(cr, kPanelBg);
    cairo_fill_preserve(cr);
    set_rgba(cr, 0xC89B3CAAu, 0.7 + 0.3 * pulse);
    cairo_set_line_width(cr, 1.5);
    cairo_stroke(cr);
    cairo_save(cr);
    rounded_rect(cr, px, py, pw, ph, 12 * scale);
    cairo_clip(cr);
    cairo_set_source(cr, content);
    cairo_paint(cr);
    cairo_restore(cr);
    cairo_pattern_destroy(content);
}

// Hovering an item under a unit: its name and the two components it is crafted from
void draw_item_tooltip(cairo_t* cr, const MetaOverlayModel& m, IconCache& icons, double scale) {
    const PanelHit* hit = nullptr;
    for (const auto& h : m.hits) {
        if ((h.item >= 0 || !h.label.empty()) && m.mouse_x >= h.x0 && m.mouse_x <= h.x1 && m.mouse_y >= h.y0 &&
            m.mouse_y <= h.y1) {
            hit = &h;
            break;
        }
    }
    if (!hit || !m.set) return;
    const SetItem* it = hit->item >= 0 && hit->item < static_cast<int>(m.set->items.size())
                            ? &m.set->items[static_cast<size_t>(hit->item)] : nullptr;
    const double pad = 8 * scale, csz = 26 * scale;
    const double w = 250 * scale;
    double x = hit->x1 + 8 * scale, y = hit->y0;
    bool has_parts = it && it->components.size() == 2;
    double h = pad * 2 + 18 * scale + (has_parts ? csz + 6 * scale : 16 * scale);
    rounded_rect(cr, x, y, w, h, 8 * scale);
    set_rgba(cr, 0x0A1220F5u);
    cairo_fill_preserve(cr);
    set_rgba(cr, 0xC89B3CFFu);
    cairo_set_line_width(cr, 1.5);
    cairo_stroke(cr);
    double ty = y + pad;
    ty += text(cr, x + pad, ty, it ? it->name : hit->label, font("Sans Bold", 11.5 * scale), kGold, w - pad * 2) + 4 * scale;
    if (has_parts) {
        double cx = x + pad;
        for (size_t k = 0; k < 2; ++k) {
            const SetItem& part = m.set->components[static_cast<size_t>(it->components[k])];
            icon(cr, icons, part.icon_file, cx, ty, csz, 0x94A3B8FFu, part.name, 1.0);
            double lw = 0;
            text(cr, cx + csz + 4 * scale, ty + 5 * scale, part.name, font("Sans", 10 * scale), kText, -1, false, &lw);
            cx += csz + lw + 8 * scale;
            if (k == 0) {
                text(cr, cx, ty + 4 * scale, "+", font("Sans Bold", 12 * scale), kMuted);
                cx += 12 * scale;
            }
        }
    } else {
        text(cr, x + pad, ty, it ? "Componentes: ejecuta 'tft-linux data update'" : "Objeto no reconocido en el set",
             font("Sans", 9.5 * scale), kMuted, w - pad * 2);
    }
}

} // namespace

const Comp* MetaOverlayModel::active_comp() const {
    if (!comps || comps->empty()) return nullptr;
    int i = std::clamp(comp_index, 0, static_cast<int>(comps->size()) - 1);
    return &(*comps)[static_cast<size_t>(i)];
}

bool MetaOverlayModel::wants_drawing() const {
    if (panel_visible || !shop.orbs.empty() || !shop.augments.empty()) return true;
    if (!highlight_shop) return false;
    for (const auto& s : shop.slots) {
        if (s.champion < 0) continue;
        if (active_comp() || owned.count(s.champion)) return true;
    }
    return false;
}

IconCache::~IconCache() { clear(); }

void IconCache::clear() {
    for (auto& [k, s] : cache_) if (s) cairo_surface_destroy(s);
    cache_.clear();
}

cairo_surface_t* IconCache::get(const std::string& rel) {
    if (rel.empty()) return nullptr;
    if (auto it = cache_.find(rel); it != cache_.end()) return it->second;
    std::string path = (fs::path(meta_data_dir()) / rel).string();
    cairo_surface_t* s = cairo_image_surface_create_from_png(path.c_str());
    if (cairo_surface_status(s) != CAIRO_STATUS_SUCCESS) {
        cairo_surface_destroy(s);
        s = nullptr;
    }
    cache_[rel] = s;
    return s;
}

void draw_meta_overlay(cairo_t* cr, const ViewportTransform& vp, const TftProfile& profile,
                       const MetaOverlayModel& m, IconCache& icons) {
    m.hits.clear();
    double t = std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
    double pulse = 0.5 + 0.5 * std::sin(t * 4.0);
    double scale = std::clamp(vp.dst_h / 1080.0, 0.75, 1.8);
    if (m.highlight_shop) draw_shop_highlights(cr, vp, profile, m, pulse, scale);
    // Augment choice: tier badge above every recognized augment name
    for (const auto& a : m.shop.augments) {
        double x0, y0, x1, y1;
        vp.norm_to_window(a.x, a.y, x0, y0);
        vp.norm_to_window(a.x + a.w, a.y + a.h, x1, y1);
        uint32_t c = a.tier == "S" ? 0xEF4444FFu : a.tier == "A" ? 0xF59E0BFFu : a.tier == "B" ? 0x22C55EFFu : 0x64748BFFu;
        pill(cr, (x0 + x1) * 0.5, y0 - 16 * scale, "TIER " + a.tier, font("Sans Bold", 14 * scale), 0x0A1220EEu, c);
    }
    // Loot orbs: pulsing ring so they are not forgotten on the board
    for (const auto& o : m.shop.orbs) {
        double cx, cy;
        vp.norm_to_window(o.x, o.y, cx, cy);
        double r = o.diameter * vp.dst_w * 0.5 * (1.25 + 0.1 * pulse);
        cairo_new_path(cr);
        cairo_arc(cr, cx, cy, r, 0, 2 * M_PI);
        set_rgba(cr, 0x38BDF8FFu, 0.55 + 0.45 * pulse);
        cairo_set_line_width(cr, 3.0 * scale);
        cairo_stroke(cr);
    }
    if (m.panel_visible) {
        draw_panel(cr, vp, m, icons, pulse, scale);
        draw_item_tooltip(cr, m, icons, scale);
    }
}

// ---------------------------------------------------------------------------------------------

int TraitRegistry::canon(const std::string& spelling, bool vote) {
    if (spelling.empty()) return -1;
    NameMatch m = matcher_.match(spelling, 0.8);
    int id = m.index;
    if (id < 0) {
        id = static_cast<int>(entries_.size());
        entries_.push_back({});
        matcher_.add(id, spelling);
    }
    auto& e = entries_[static_cast<size_t>(id)];
    if (!vote && !e.best.empty()) return id;
    int v = ++e.votes[spelling];
    auto has_accent = [](const std::string& s) {
        for (unsigned char c : s) if (c >= 0x80) return true;
        return false;
    };
    if (e.best.empty()) {
        e.best = spelling;
    } else if (spelling != e.best) {
        int bv = e.votes[e.best];
        if (v > bv || (v == bv && has_accent(spelling) && !has_accent(e.best))) e.best = spelling;
    }
    return id;
}

void TraitRegistry::seed(const std::string& name) {
    int id = canon(name, true);
    if (id < 0) return;
    auto& e = entries_[static_cast<size_t>(id)];
    e.votes[name] += 1000;
    e.best = name;
}

std::vector<std::string> TraitRegistry::canon_list(const std::vector<std::string>& spellings, bool vote) {
    std::vector<int> ids;
    std::vector<std::string> out;
    for (const auto& s : spellings) {
        int id = canon(s, vote);
        if (id < 0 || std::find(ids.begin(), ids.end(), id) != ids.end()) continue;
        ids.push_back(id);
        out.push_back(name(id));
    }
    return out;
}

std::vector<SynergyCount> estimate_synergies(const SetData& set, const std::map<int, int>& owned, TraitRegistry& reg) {
    std::map<int, int> counts;
    for (const auto& [c, n] : owned) {
        if (n <= 0 || c < 0 || c >= static_cast<int>(set.champions.size())) continue;
        std::vector<int> seen;
        for (const auto& t : set.champions[static_cast<size_t>(c)].traits) {
            int id = reg.canon(t, false);
            if (id < 0 || std::find(seen.begin(), seen.end(), id) != seen.end()) continue;
            seen.push_back(id);
            counts[id]++;
        }
    }
    std::vector<SynergyCount> out;
    for (const auto& [id, n] : counts) {
        SynergyCount s;
        s.name = reg.name(id);
        s.units = n;
        if (int ti = set.find_trait(s.name); ti >= 0) s.breakpoints = set.traits[static_cast<size_t>(ti)].breakpoints;
        out.push_back(std::move(s));
    }
    std::stable_sort(out.begin(), out.end(), [](const auto& a, const auto& b) { return a.units > b.units; });
    return out;
}

int sell_value(int cost, int stars) {
    if (cost <= 0) return -1;
    if (stars <= 1) return cost;
    if (stars == 2) return cost == 1 ? 3 : 3 * cost - 1;
    return cost == 1 ? 9 : 9 * cost - 1;
}

std::pair<int, int> infer_sold_unit(const SetData& set, const std::map<int, int>& owned, int gold_delta) {
    std::pair<int, int> found{-1, 0};
    int matches = 0;
    for (const auto& [c, n] : owned) {
        if (n <= 0 || c < 0 || c >= static_cast<int>(set.champions.size())) continue;
        int cost = set.champions[static_cast<size_t>(c)].cost;
        for (int stars = 1; stars <= 3; ++stars) {
            int copies = stars == 1 ? 1 : stars == 2 ? 3 : 9;
            if (n < copies || sell_value(cost, stars) != gold_delta) continue;
            found = {c, copies};
            ++matches;
        }
    }
    return matches == 1 ? found : std::pair<int, int>{-1, 0};
}

std::string MetaOverlayController::init(bool enabled, const std::string& ocr_langs) {
    enabled_ = enabled;
    model_ = MetaOverlayModel{};
    if (!enabled) return {};
    std::string err, from;
    bool have_set = load_set_data(set_, &from, &err);
    if (!have_set) {
        LOGW("overlay", "%s", err.c_str());
        set_ = SetData{};
    }
    maybe_update_comps_in_background(); // daily refresh of the comps JSON (applies next launch)
    size_t learned = append_learned_champions(set_);
    if (learned) LOGI("overlay", "%zu champion names learned in earlier games loaded", learned);
    model_.learned_total = learned;
    learned_synced_ = 0;
    seen_version_ = 0;
    traits_ = TraitRegistry{};
    traits_applied_.clear();
    sell_pending_ = false;
    for (const auto& t : set_.traits) traits_.canon(t.name);
    for (const auto& t : load_known_traits()) traits_.seed(t);
    // Traits saved from earlier games may hold OCR typos: map them onto the canonical names
    for (auto& ch : set_.champions) {
        if (ch.api.rfind("learned:", 0) == 0 || ch.api.rfind("custom:", 0) == 0 || !ch.traits.empty()) {
            ch.traits = traits_.canon_list(ch.traits, false);
        }
    }
    prev_slots_ = {};
    prev_stats_ = HudStats{};
    std::vector<std::string> warnings;
    comps_ = load_comps(set_, &warnings);
    for (const auto& w : warnings) LOGD("overlay", "%s", w.c_str());

    // Sets that CommunityDragon does not have yet (e.g. a newer TFT Mobile set): every unit name
    // written in a comp becomes a recognizable champion (no icon, unknown cost) so OCR + borders work.
    size_t added = 0;
    for (const auto& c : comps_) {
        for (const auto& u : c.units) {
            if (u.champion >= 0 || set_.find_champion(u.name) >= 0) continue;
            SetChampion ch;
            ch.api = "custom:" + u.name;
            ch.name = u.name;
            ch.name_en = u.name;
            ch.cost = 0;
            set_.champions.push_back(std::move(ch));
            ++added;
        }
    }
    if (added > 0) {
        resolve_comps(comps_, set_);
        LOGI("overlay", "%zu comp units not in CommunityDragon data added as custom champions", added);
    }
    if (set_.champions.empty()) {
        // Still useful: the reader learns names from the live shop and reads gold/level/round
        model_.data_status = "Sin datos del set: aprendiendo nombres de la tienda (tft-linux data update para iconos)";
    }
    model_.set = &set_;
    model_.comps = &comps_;
    auto aug = load_augment_tiers();
    LOGI("overlay", "%zu augment tiers loaded", aug.size());
    reader_.set_augment_tiers(std::move(aug));
    reader_.start(set_, ocr_langs);
    LOGI("overlay", "Loaded %s (%zu champions) and %zu comps from %s", set_.set_mutator.c_str(),
         set_.champions.size(), comps_.size(), from.empty() ? "(comps only)" : from.c_str());
    return "Overlay " + (set_.set_mutator.empty() ? std::string("custom") : set_.set_mutator) + ": " + std::to_string(comps_.size()) + " comps · F3 panel";
}

void MetaOverlayController::shutdown() { reader_.stop(); }

void MetaOverlayController::feed(const DecodedFrame& frame, const TftProfile& profile) {
    if (enabled_) reader_.feed(frame, profile);
}

void MetaOverlayController::handle(const SystemCommand& cmd, const DecodedFrame& last_frame, TftInputEngine& input) {
    if (cmd.capture_frame) {
        std::error_code ec;
        fs::path dir = fs::path(meta_cache_dir()).parent_path() / "captures";
        fs::create_directories(dir, ec);
        char name[64];
        std::time_t now = std::time(nullptr);
        std::strftime(name, sizeof(name), "frame-%Y%m%d-%H%M%S.png", std::localtime(&now));
        fs::path out = dir / name;
        if (save_frame_png(last_frame, out.string())) {
            input.push_toast("Frame guardado: " + out.string(), 0x34D399FFu, 4.0);
            LOGI("overlay", "Saved raw frame to %s (tft-linux vision --image ...)", out.c_str());
        } else {
            input.push_toast("No hay frame para capturar", 0xF43F5EFFu);
        }
    }
    if (!enabled_) {
        if (cmd.toggle_meta_panel) input.push_toast("Overlay desactivado (--no-overlay)", 0xF59E0BFFu);
        return;
    }
    if (cmd.toggle_meta_panel) model_.panel_visible = !model_.panel_visible;
    if ((cmd.next_comp || cmd.prev_comp) && !comps_.empty()) {
        int n = static_cast<int>(comps_.size());
        model_.comp_index = (model_.comp_index + (cmd.next_comp ? 1 : n - 1)) % n;
        input.push_toast("Comp: " + comps_[static_cast<size_t>(model_.comp_index)].name, kGold);
    }
    if (cmd.toggle_suggest_mode) {
        model_.suggest_mode = (model_.suggest_mode + 1) % 3;
        model_.panel_visible = true;
        model_.collapsed = false;
        const char* names[3] = {"según mis unidades", "solo lo que hay en la tienda", "mejores del meta"};
        input.push_toast(std::string("Comps: ") + names[model_.suggest_mode], kGold);
    }
    if (cmd.pick_suggested_comp) {
        sync_snapshot();
        const CompFit* best = model_.suggestions.empty() ? nullptr : &model_.suggestions.front();
        if (best && best->have > 0) {
            model_.comp_index = best->index;
            suggest_toasted_ = best->index;
            input.push_toast("Comp sugerida: " + comps_[static_cast<size_t>(best->index)].name + " (" +
                                 std::to_string(best->have) + "/" + std::to_string(best->total) + " unidades)",
                             kGold, 3.0);
        } else {
            input.push_toast("Aún no has comprado unidades de ninguna comp", 0xF59E0BFFu);
        }
    }
    if (cmd.shop_changed) reader_.request_rescan();
    if (cmd.sold_unit) {
        sell_pending_ = true;
        sell_gold_before_ = model_.shop.stats.gold;
        sell_at_ = std::chrono::steady_clock::now();
    }
    input_ = &input;
}

std::vector<int> track_purchases(const std::array<ShopSlotReading, kShopSlots>& before,
                                 const std::array<ShopSlotReading, kShopSlots>& after, std::map<int, int>& owned) {
    std::vector<int> bought;
    for (size_t i = 0; i < before.size(); ++i) {
        if (before[i].champion >= 0 && !before[i].blank && after[i].blank) {
            owned[before[i].champion]++;
            bought.push_back(before[i].champion);
        }
    }
    return bought;
}

bool looks_like_new_game(const HudStats& before, const HudStats& after) {
    if (before.stage > 1 && after.stage == 1) return true;
    if (before.level > 2 && after.level >= 1 && after.level < before.level) return true;
    return false;
}

void MetaOverlayController::sync_snapshot() {
    ShopSnapshot snap = reader_.snapshot();
    // Names learned live become champions (same index the reader assigned) and are persisted
    while (learned_synced_ < snap.learned.size()) {
        const auto& l = snap.learned[learned_synced_++];
        SetChampion ch;
        ch.api = "learned:" + l.name;
        ch.name = l.name;
        ch.cost = l.cost;
        set_.champions.push_back(std::move(ch));
        save_learned_champion(l.name, l.cost);
        model_.learned_total++;
        if (input_) input_->push_toast("Nuevo campeón aprendido: " + l.name, kAccent, 3.0);
    }
    // Traits read from the cards override CDragon ones (the mobile set differs) and are persisted
    for (const auto& [c, traits] : snap.card_traits) {
        if (c < 0 || c >= static_cast<int>(set_.champions.size())) continue;
        size_t& applied = traits_applied_[c];
        if (traits.size() <= applied) continue;
        applied = traits.size();
        std::vector<std::string> canon = traits_.canon_list(traits);
        auto& ch = set_.champions[static_cast<size_t>(c)];
        ch.traits = canon;
        save_learned_champion(ch.name, ch.cost, learned_champions_path(), &canon);
        refresh_synergies();
    }

    // Costs printed on the cards fill champions that came from comps/learned names without one
    for (const auto& s : snap.slots) {
        if (s.champion < 0 || s.cost <= 0 || s.champion >= static_cast<int>(set_.champions.size())) continue;
        auto& ch = set_.champions[static_cast<size_t>(s.champion)];
        if (ch.cost == s.cost) continue;
        if (ch.cost <= 0 || ch.api.rfind("learned:", 0) == 0 || ch.api.rfind("custom:", 0) == 0) {
            ch.cost = s.cost;
            save_learned_champion(ch.name, ch.cost, learned_champions_path(), ch.traits.empty() ? nullptr : &ch.traits);
        }
    }

    // Sell (E): the gold jump tells which owned unit left (only when unambiguous)
    if (sell_pending_) {
        double age = std::chrono::duration<double>(std::chrono::steady_clock::now() - sell_at_).count();
        int g = snap.stats.gold;
        if (sell_gold_before_ >= 0 && g > sell_gold_before_) {
            sell_pending_ = false;
            auto [c, copies] = infer_sold_unit(set_, model_.owned, g - sell_gold_before_);
            if (c >= 0) {
                int& n = model_.owned[c];
                n -= copies;
                LOGI("overlay", "Sold %s (%d copies, +%d gold)", set_.champions[static_cast<size_t>(c)].name.c_str(),
                     copies, g - sell_gold_before_);
                if (n <= 0) model_.owned.erase(c);
                refresh_synergies();
            } else {
                LOGD("overlay", "Sell of %d gold: no unique owned unit matches", g - sell_gold_before_);
            }
        } else if (age > 3.0) {
            sell_pending_ = false;
        }
    }

    if (snap.version != seen_version_) {
        seen_version_ = snap.version;
        if (looks_like_new_game(prev_stats_, snap.stats)) {
            model_.owned.clear();
            model_.synergies.clear();
            suggest_toasted_ = -1;
            LOGI("overlay", "New game detected: copies counter reset");
        }
        std::map<int, int> scratch;
        auto now = std::chrono::steady_clock::now();
        for (int c : track_purchases(prev_slots_, snap.slots, scratch)) pending_buys_.emplace_back(c, now);
        prev_slots_ = snap.slots;
        if (snap.stats.any()) prev_stats_ = snap.stats;
    }
    if (!pending_buys_.empty()) {
        auto now = std::chrono::steady_clock::now();
        auto first = pending_buys_.front().second;
        if (std::chrono::duration<double>(now - first).count() >= 1.0) {
            size_t burst = 0;
            for (const auto& [c, t] : pending_buys_) burst += (std::chrono::duration<double>(t - first).count() < 1.0);
            if (burst >= 3) {
                LOGD("overlay", "Ignoring %zu simultaneous empty slots (screen transition)", burst);
                pending_buys_.erase(pending_buys_.begin(), pending_buys_.begin() + static_cast<long>(burst));
            } else {
                int c = pending_buys_.front().first;
                pending_buys_.erase(pending_buys_.begin());
                if (c >= 0 && c < static_cast<int>(set_.champions.size())) {
                    int n = ++model_.owned[c];
                    refresh_synergies();
                    const std::string& name = set_.champions[static_cast<size_t>(c)].name;
                    LOGI("overlay", "Bought %s (%d copies)", name.c_str(), n);
                    if (input_ && (n == 3 || n == 9)) input_->push_toast(name + (n == 3 ? " ★★" : " ★★★"), kGold, 3.0);
                }
            }
        }
    }
    model_.shop = std::move(snap);
    refresh_suggestions();
}

void MetaOverlayController::refresh_synergies() {
    model_.synergies = estimate_synergies(set_, model_.owned, traits_);
}

bool MetaOverlayController::click(double wx, double wy, TftInputEngine& input) {
    if (!enabled_ || !model_.panel_visible) return false;
    for (const auto& h : model_.hits) {
        if (wx < h.x0 || wx > h.x1 || wy < h.y0 || wy > h.y1) continue;
        if (h.item >= 0 || !h.label.empty()) continue; // hover-only spots
        if (h.swallow) return true;
        if (h.collapse) {
            model_.collapsed = !model_.collapsed;
        } else if (h.suggest_mode >= 0) {
            model_.suggest_mode = h.suggest_mode;
        } else if (h.comp >= 0 && h.comp < static_cast<int>(comps_.size())) {
            model_.comp_index = h.comp;
            suggest_toasted_ = h.comp;
            input.push_toast("Comp: " + comps_[static_cast<size_t>(h.comp)].name, kGold);
        }
        return true;
    }
    return false;
}

void MetaOverlayController::refresh_suggestions() {
    model_.suggestions = rank_comps(comps_, model_.owned, model_.shop.slots);
    if (model_.suggestions.empty()) return;
    // Tell once when another comp clearly fits better than the one highlighted (never switch on our own)
    const CompFit& best = model_.suggestions.front();
    if (best.index == model_.comp_index || best.have < 3 || best.index == suggest_toasted_) return;
    int active_have = 0;
    for (const auto& f : model_.suggestions) if (f.index == model_.comp_index) active_have = f.have;
    if (best.have <= active_have) return;
    suggest_toasted_ = best.index;
    if (input_) {
        input_->push_toast("Encaja mejor: " + comps_[static_cast<size_t>(best.index)].name + " (" +
                               std::to_string(best.have) + "/" + std::to_string(best.total) + ") · Ctrl+F7",
                           kAccent, 4.0);
    }
}

std::vector<CompFit> rank_comps(const std::vector<Comp>& comps, const std::map<int, int>& owned,
                                const std::array<ShopSlotReading, kShopSlots>& shop) {
    std::vector<CompFit> out;
    for (size_t i = 0; i < comps.size(); ++i) {
        const Comp& c = comps[i];
        std::set<int> ids;
        std::set<int> carries;
        for (const auto& u : c.units) {
            if (u.champion < 0) continue;
            ids.insert(u.champion);
            if (u.carry) carries.insert(u.champion);
        }
        for (int e : c.early_ids) if (e >= 0) ids.insert(e);
        CompFit f;
        f.index = static_cast<int>(i);
        f.total = static_cast<int>(ids.size());
        for (int id : ids) {
            auto it = owned.find(id);
            bool have = it != owned.end() && it->second > 0;
            if (have) {
                f.have++;
                // Copies matter: a 2★ (3+ copies) is worth more than a single copy
                f.score += 1.0 + (it->second >= 3 ? 0.5 : 0.0);
                if (carries.count(id)) {
                    f.score += 1.0;
                    f.carry_owned = true;
                }
            } else {
                for (const auto& s : shop) {
                    if (s.champion == id) {
                        f.in_shop++;
                        f.score += 0.25;
                        break;
                    }
                }
            }
        }
        f.score += c.tier == "S" ? 0.3 : c.tier == "A" ? 0.2 : c.tier == "B" ? 0.1 : 0.0;
        out.push_back(f);
    }
    std::stable_sort(out.begin(), out.end(), [](const CompFit& a, const CompFit& b) { return a.score > b.score; });
    return out;
}

const MetaOverlayModel& MetaOverlayController::model() {
    if (enabled_) sync_snapshot();
    model_.reader_active = model_.shop.ocr_ready;
    return model_;
}

} // namespace tft
