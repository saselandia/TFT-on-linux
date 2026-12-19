#pragma once

#include "meta/comps.hpp"
#include "meta/set_data.hpp"
#include "profile.hpp"
#include "video_decoder.hpp"
#include "vision/shop_reader.hpp"

#include <cairo/cairo.h>

#include <array>
#include <chrono>
#include <map>
#include <string>
#include <vector>

namespace tft {

class TftInputEngine;
struct SystemCommand;

// Everything the HUD needs to draw the OP.GG-style layer for one frame
struct MetaOverlayModel {
    const SetData* set = nullptr;
    const std::vector<Comp>* comps = nullptr;
    int comp_index = 0;
    bool panel_visible = false;
    bool highlight_shop = true;
    bool reader_active = false;
    ShopSnapshot shop;
    std::string data_status;
    // Copies bought this game (purchase = a shop slot that showed champion X turns into an empty banner)
    std::map<int, int> owned;
    size_t learned_total = 0;

    const Comp* active_comp() const;
    bool wants_drawing() const;
};

// Lazily loaded CommunityDragon PNG icons (relative to meta_data_dir()); failures are cached too
class IconCache {
public:
    IconCache() = default;
    ~IconCache();
    IconCache(const IconCache&) = delete;
    IconCache& operator=(const IconCache&) = delete;
    cairo_surface_t* get(const std::string& rel_path);
    void clear();

private:
    std::map<std::string, cairo_surface_t*> cache_;
};

// Draws shop card borders (comp targets / carries) and the F3 side panel
void draw_meta_overlay(cairo_t* cr, const ViewportTransform& vp, const TftProfile& profile,
                       const MetaOverlayModel& model, IconCache& icons);

// Owns set data, comps and the live ShopReader; shared by `play` and `demo` loops
class MetaOverlayController {
public:
    // Loads set.json + comps and starts the OCR worker. Returns a toast-worthy status line.
    std::string init(bool enabled, const std::string& ocr_langs);
    void shutdown();

    void feed(const DecodedFrame& frame, const TftProfile& profile);
    // Handles F3 / F6 / F7 / F10 and shop-change hints coming from TftInputEngine
    void handle(const SystemCommand& cmd, const DecodedFrame& last_frame, TftInputEngine& input);

    const MetaOverlayModel& model();
    const SetData& set() const { return set_; }

private:
    bool enabled_ = false;
    SetData set_;
    std::vector<Comp> comps_;
    ShopReader reader_;
    MetaOverlayModel model_;
    size_t learned_synced_ = 0;
    uint64_t seen_version_ = 0;
    std::array<ShopSlotReading, kShopSlots> prev_slots_{};
    HudStats prev_stats_;
    TftInputEngine* input_ = nullptr; // for purchase toasts (set by handle())
    // Purchases wait ~1 s: 3+ slots emptying together is a fade/loading screen, not buys
    std::vector<std::pair<int, std::chrono::steady_clock::time_point>> pending_buys_;

    void sync_snapshot();
};

// Purchase / new-game bookkeeping, exposed for tests. Returns champions bought in this update.
std::vector<int> track_purchases(const std::array<ShopSlotReading, kShopSlots>& before,
                                 const std::array<ShopSlotReading, kShopSlots>& after, std::map<int, int>& owned);
// True when the HUD counters show a fresh game (round 1-x after a later round, or level going down)
bool looks_like_new_game(const HudStats& before, const HudStats& after);

} // namespace tft
