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

// Canonical trait names: OCR spellings of the same trait ("Pentakili", "Pentakill") are merged by
// fuzzy match and the most frequently read spelling (accents preferred on ties) is displayed.
class TraitRegistry {
public:
    int canon(const std::string& spelling, bool vote = true); // trait id (adds unknown names)
    // Known-correct spelling (comp files' "known_traits"): always wins the display name
    void seed(const std::string& name);
    // Canonical names, duplicates removed, order kept
    std::vector<std::string> canon_list(const std::vector<std::string>& spellings, bool vote = true);
    const std::string& name(int id) const { return entries_[static_cast<size_t>(id)].best; }
    size_t size() const { return entries_.size(); }

private:
    struct Entry {
        std::map<std::string, int> votes;
        std::string best;
    };
    std::vector<Entry> entries_;
    NameMatcher matcher_;
};

struct SynergyCount {
    std::string name;
    int units = 0;
    std::vector<int> breakpoints; // empty when the trait is unknown to CommunityDragon
};

// Unique owned champions -> trait counts (sorted by count desc). Champions without traits are skipped.
std::vector<SynergyCount> estimate_synergies(const SetData& set, const std::map<int, int>& owned, TraitRegistry& reg);

// TFT sell value of a champion of `cost` at `stars` (1★ = cost, 2★ = 3·cost - 1, 1-cost 2★ = 3)
int sell_value(int cost, int stars);
// Which owned champion was sold for `gold_delta`? Returns {champion, copies} or {-1, 0} when ambiguous.
std::pair<int, int> infer_sold_unit(const SetData& set, const std::map<int, int>& owned, int gold_delta);

// How well a comp fits what you already bought (and what the shop offers right now)
struct CompFit {
    int index = -1;      // into the comps vector
    double score = 0;
    int have = 0;        // distinct comp units you own
    int total = 0;       // distinct comp units (core + early)
    int in_shop = 0;     // comp units in the current shop that you don't own yet
    bool carry_owned = false;
};
// Comps sorted best-first: owned units count most (carries double), shop units a little, tier breaks ties
std::vector<CompFit> rank_comps(const std::vector<Comp>& comps, const std::map<int, int>& owned,
                                const std::array<ShopSlotReading, kShopSlots>& shop);

// Clickable spot in the F3 panel (window pixels), filled while drawing
struct PanelHit {
    double x0 = 0, y0 = 0, x1 = 0, y1 = 0;
    int comp = -1;         // >= 0: make this comp the active one
    int suggest_mode = -1; // >= 0: switch the comps list mode
    bool collapse = false; // header: fold/unfold the panel
    bool swallow = false;  // panel background: the click stays on the PC and does nothing
    int item = -1;         // hover only: completed item index (tooltip with its components)
    std::string label;     // hover only: item name when it is unknown to the set
};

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
    std::vector<SynergyCount> synergies;
    std::vector<CompFit> suggestions; // rank_comps() of the current game
    int suggest_mode = 0;             // 0: your units (bought + shop) · 1: only the current shop · 2: meta by tier
    bool collapsed = false;           // panel folded to its header (click the header)
    double mouse_x = -1, mouse_y = -1; // window pixels, for item tooltips
    mutable std::vector<PanelHit> hits; // rebuilt by draw_meta_overlay()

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
    // Left click at window pixels: true when it hit the F3 panel (the click must not reach the phone)
    bool click(double wx, double wy, TftInputEngine& input);
    void set_mouse(double wx, double wy) { model_.mouse_x = wx; model_.mouse_y = wy; }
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

    TraitRegistry traits_;
    std::map<int, size_t> traits_applied_;  // champion -> card traits already applied/saved
    bool sell_pending_ = false;
    int sell_gold_before_ = -1;
    std::chrono::steady_clock::time_point sell_at_{};
    int suggest_toasted_ = -1; // last comp announced as "fits better" (one toast per change)

    void sync_snapshot();
    void refresh_synergies();
    void refresh_suggestions();
};

// Purchase / new-game bookkeeping, exposed for tests. Returns champions bought in this update.
std::vector<int> track_purchases(const std::array<ShopSlotReading, kShopSlots>& before,
                                 const std::array<ShopSlotReading, kShopSlots>& after, std::map<int, int>& owned);
// True when the HUD counters show a fresh game (round 1-x after a later round, or level going down)
bool looks_like_new_game(const HudStats& before, const HudStats& after);

} // namespace tft
