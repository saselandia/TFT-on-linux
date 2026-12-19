#include "vision/game_phase.hpp"

#include <algorithm>

namespace tft {

GamePhase phase_from_round(int stage, int round) {
    if (stage < 1 || round < 1) return GamePhase::Unknown;
    if (stage == 1) return round == 1 ? GamePhase::Carousel : GamePhase::PvE;
    if (round == 4) return GamePhase::Carousel;
    if (round == 7) return GamePhase::PvE;
    if ((stage == 2 && round == 1) || (stage == 3 && round == 2) || (stage == 4 && round == 2)) return GamePhase::Augment;
    return GamePhase::PvP;
}

const char* phase_label(GamePhase p) {
    switch (p) {
        case GamePhase::Carousel: return "Carrusel";
        case GamePhase::PvE: return "Ronda PvE (orbes)";
        case GamePhase::Augment: return "Elección de aumento";
        case GamePhase::PvP: return "Combate PvP";
        default: return "";
    }
}

namespace {

inline uint8_t clamp8(int v) { return static_cast<uint8_t>(std::clamp(v, 0, 255)); }

void yuv_to_rgb(int y, int u, int v, uint8_t* out) {
    int c = y - 16, d = u - 128, e = v - 128;
    out[0] = clamp8((298 * c + 409 * e + 128) >> 8);
    out[1] = clamp8((298 * c - 100 * d - 208 * e + 128) >> 8);
    out[2] = clamp8((298 * c + 516 * d + 128) >> 8);
}

} // namespace

RgbImage downsample_rgb(const DecodedFrame& f, int target_w) {
    RgbImage img;
    if (f.format == FramePixelFormat::None || f.width <= 0 || f.height <= 0) return img;
    img.w = std::min(target_w, f.width);
    img.h = std::max(1, static_cast<int>(static_cast<long>(f.height) * img.w / f.width));
    img.px.resize(static_cast<size_t>(img.w) * img.h * 3);
    for (int y = 0; y < img.h; ++y) {
        int sy = std::min(f.height - 1, static_cast<int>((y + 0.5) * f.height / img.h));
        for (int x = 0; x < img.w; ++x) {
            int sx = std::min(f.width - 1, static_cast<int>((x + 0.5) * f.width / img.w));
            uint8_t* o = img.px.data() + (static_cast<size_t>(y) * img.w + x) * 3;
            if (f.format == FramePixelFormat::IYUV) {
                int Y = f.plane0[static_cast<size_t>(sy) * f.stride0 + sx];
                int U = f.plane1[static_cast<size_t>(sy / 2) * f.stride1 + sx / 2];
                int V = f.plane2[static_cast<size_t>(sy / 2) * f.stride2 + sx / 2];
                yuv_to_rgb(Y, U, V, o);
            } else if (f.format == FramePixelFormat::NV12) {
                int Y = f.plane0[static_cast<size_t>(sy) * f.stride0 + sx];
                const uint8_t* uv = f.plane1.data() + static_cast<size_t>(sy / 2) * f.stride1 + (sx / 2) * 2;
                yuv_to_rgb(Y, uv[0], uv[1], o);
            } else { // BGRA
                const uint8_t* s = f.plane0.data() + static_cast<size_t>(sy) * f.stride0 + sx * 4;
                o[0] = s[2];
                o[1] = s[1];
                o[2] = s[0];
            }
        }
    }
    return img;
}

std::vector<OrbHit> detect_orbs(const RgbImage& img) {
    std::vector<OrbHit> out;
    if (img.empty()) return out;
    const int w = img.w, h = img.h;
    std::vector<uint8_t> mask(static_cast<size_t>(w) * h, 0);
    // Board area only: below the shop row, left of the gold/reroll buttons, right of the item column
    const int x_lo = static_cast<int>(w * 0.10), x_hi = static_cast<int>(w * 0.90);
    const int y_lo = static_cast<int>(h * 0.20), y_hi = static_cast<int>(h * 0.82);
    for (int y = y_lo; y < y_hi; ++y) {
        for (int x = x_lo; x < x_hi; ++x) {
            const uint8_t* p = img.at(x, y);
            int r = p[0], g = p[1], b = p[2];
            if (b > 140 && b - r > 90 && b - g > 25) mask[static_cast<size_t>(y) * w + x] = 1;
        }
    }
    std::vector<uint8_t> seen(mask.size(), 0);
    std::vector<std::pair<int, int>> stack, pts;
    for (int y = y_lo; y < y_hi; ++y) {
        for (int x = x_lo; x < x_hi; ++x) {
            size_t i = static_cast<size_t>(y) * w + x;
            if (!mask[i] || seen[i]) continue;
            stack.assign(1, {x, y});
            seen[i] = 1;
            pts.clear();
            int minx = x, maxx = x, miny = y, maxy = y;
            while (!stack.empty()) {
                auto [cx, cy] = stack.back();
                stack.pop_back();
                pts.emplace_back(cx, cy);
                minx = std::min(minx, cx);
                maxx = std::max(maxx, cx);
                miny = std::min(miny, cy);
                maxy = std::max(maxy, cy);
                const int dx[4] = {1, -1, 0, 0}, dy[4] = {0, 0, 1, -1};
                for (int k = 0; k < 4; ++k) {
                    int nx = cx + dx[k], ny = cy + dy[k];
                    if (nx < x_lo || nx >= x_hi || ny < y_lo || ny >= y_hi) continue;
                    size_t ni = static_cast<size_t>(ny) * w + nx;
                    if (mask[ni] && !seen[ni]) {
                        seen[ni] = 1;
                        stack.emplace_back(nx, ny);
                    }
                }
            }
            int bw = maxx - minx + 1, bh = maxy - miny + 1;
            double d = static_cast<double>(bw) / w;
            double aspect = static_cast<double>(bw) / bh;
            double fill = static_cast<double>(pts.size()) / (bw * bh);
            if (d < 0.026 || d > 0.05 || aspect < 0.7 || aspect > 1.4 || fill < 0.45) continue;
            // The "?" glyph: bright cyan pixels in the central 60% of the disk
            int glyph = 0, total = 0;
            for (int yy = miny + bh / 5; yy < miny + bh * 4 / 5; ++yy) {
                for (int xx = minx + bw / 5; xx < minx + bw * 4 / 5; ++xx) {
                    const uint8_t* p = img.at(xx, yy);
                    ++total;
                    if (p[1] > 170 && p[2] > 190 && p[0] < 170) ++glyph;
                }
            }
            if (total == 0 || static_cast<double>(glyph) / total < 0.08) continue;
            out.push_back({(minx + bw * 0.5) / w, (miny + bh * 0.5) / h, d});
        }
    }
    return out;
}

} // namespace tft
