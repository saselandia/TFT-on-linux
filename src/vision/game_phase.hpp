#pragma once

#include "video_decoder.hpp"

#include <cstdint>
#include <string>
#include <vector>

namespace tft {

// Phase 3: what kind of round the player is in, derived from the round counter ("3-4")
// and confirmed visually where possible (orbs on the board).
enum class GamePhase {
    Unknown,
    Carousel,  // shared draft: x-4 (and 1-1)
    PvE,       // minions/monsters with loot orbs: 1-2..1-4, x-7
    Augment,   // augment choice: 2-1, 3-2, 4-2
    PvP,
};

GamePhase phase_from_round(int stage, int round);
const char* phase_label(GamePhase p); // Spanish, for the panel

// Small RGB copy of the frame (nearest sampling), works for IYUV / NV12 / BGRA frames
struct RgbImage {
    int w = 0;
    int h = 0;
    std::vector<uint8_t> px; // RGB, row-major

    bool empty() const { return w <= 0 || h <= 0; }
    const uint8_t* at(int x, int y) const { return px.data() + (static_cast<size_t>(y) * w + x) * 3; }
};

RgbImage downsample_rgb(const DecodedFrame& frame, int target_w = 480);

struct OrbHit {
    double x = 0;        // normalized center
    double y = 0;
    double diameter = 0; // normalized to frame width
};

// Blue loot orbs: saturated blue disk (~3.5% of the width) with the bright cyan "?" glyph inside.
// Only the board area is searched (shop row and side HUD are excluded). Gray orbs are translucent
// and not detected yet.
std::vector<OrbHit> detect_orbs(const RgbImage& img);

} // namespace tft
