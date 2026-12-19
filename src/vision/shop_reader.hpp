#pragma once

#include "meta/augments.hpp"
#include "meta/set_data.hpp"
#include "profile.hpp"
#include "video_decoder.hpp"
#include "vision/fuzzy.hpp"
#include "vision/game_phase.hpp"
#include "vision/gray_image.hpp"
#include "vision/ocr.hpp"

#include <array>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <map>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace tft {

constexpr int kShopSlots = 5;

struct ShopSlotReading {
    std::string raw;       // raw Tesseract text
    int champion = -1;     // index into SetData::champions, -1 = unknown / empty slot
    double score = 0.0;    // fuzzy match score 0..1
    int confidence = 0;    // Tesseract mean confidence 0..100
    bool blank = false;    // dark, featureless banner: the card was bought (empty slot)
    int cost = 0;          // gold cost read from the banner (0 = unknown)
};

// HUD counters read with a digits-only OCR pass (-1 = not read / region not calibrated)
struct HudStats {
    int gold = -1;
    int level = -1;
    int xp = -1;
    int xp_max = -1;
    int stage = -1;
    int round = -1;
    int streak = -1;

    bool any() const { return gold >= 0 || level >= 0 || xp >= 0 || stage >= 0 || streak >= 0; }
};

// Region ids read by the stats pass (all optional, see profiles/tft-mobile-compact.json)
constexpr std::array<const char*, 5> kStatRegions = {"gold", "level", "xp", "round", "streak"};

// Champion names that CommunityDragon does not know yet (TFT Mobile sets) but OCR read
// cleanly several times: they become matchable champions and are kept in learned.json.
struct LearnedChampion {
    std::string name;
    int cost = 0;
};

// Trait names printed on the card (localized, as the client shows them)
using ChampionTraits = std::map<int, std::vector<std::string>>;

// An augment name read on the augment-choice screen, with its tier (S/A/B/C)
struct AugmentHit {
    std::string name;
    std::string tier;
    double x = 0, y = 0, w = 0, h = 0; // normalized frame rect of the text line
};

// Area searched for augment names (the three cards sit in the middle of the screen)
constexpr NormRect kAugmentBand{0.08, 0.12, 0.84, 0.74};

// Sparse OCR of `band` (a crop of `band_rect`) + fuzzy match against the tier list. Lines are also
// tried joined with the line below (long names wrap on the cards).
std::vector<AugmentHit> find_augments(OcrEngine& ocr, const NameMatcher& matcher,
                                      const std::vector<AugmentTier>& tiers, const GrayImage& band,
                                      const NormRect& band_rect);

struct ShopSnapshot {
    std::array<ShopSlotReading, kShopSlots> slots{};
    HudStats stats;
    std::vector<LearnedChampion> learned; // indices start at the set size passed to start()
    ChampionTraits card_traits;           // champion index -> traits read from its shop card
    std::vector<OrbHit> orbs;             // blue loot orbs on the board (Phase 3)
    std::vector<AugmentHit> augments;     // augment choice screen: names + tiers
    uint64_t version = 0;   // bumps whenever any slot, stat or learned name changes
    uint64_t ocr_runs = 0;
    bool ocr_ready = false;
    std::string status;     // human readable state for the side panel
};

NameMatcher build_champion_matcher(const SetData& set);

// True for clean OCR output that looks like a proper name ("Yunara", "K'Sante", "Miss Fortune")
bool plausible_champion_name(const std::string& raw, int confidence);
// Banner without text (bought card): low mean and low contrast
bool is_blank_banner(const GrayImage& crop);
// "3-7" / "12/20" / "87" -> numbers; returns how many integers were parsed (max 2)
int parse_counter(const std::string& text, int& a, int& b);

// One-shot read of a single name crop (used by the worker, `tft-linux vision` and tests)
ShopSlotReading read_shop_slot(OcrEngine& ocr, const NameMatcher& matcher, const GrayImage& name_crop,
                               GrayImage* prepared_out = nullptr);
// Applies one stats region reading ("gold", "level", ...) read by a digits-only engine
bool read_stat_region(OcrEngine& digits, const std::string& id, const GrayImage& crop, HudStats& stats,
                      std::string* raw_out = nullptr);
int read_cost(OcrEngine& digits, const GrayImage& crop);
// "Pentakill E" -> "Pentakill", "lonic Spark > |" -> "Ionic Spark", garbage -> ""
std::string clean_trait_line(const std::string& raw, int confidence);
// Reads the (up to 3) trait lines of one card
std::vector<std::string> read_card_traits(OcrEngine& ocr, const std::array<GrayImage, 3>& lines);

// Passive live reader. feed() runs on the render thread and only computes tiny block
// signatures of the 5 name strips (~every 120 ms) and the HUD counters (~every 0.5 s);
// Tesseract runs on a worker thread and only for regions whose content changed and settled.
class ShopReader {
public:
    ShopReader() = default;
    ~ShopReader();
    ShopReader(const ShopReader&) = delete;
    ShopReader& operator=(const ShopReader&) = delete;

    // learn: accept unknown but clean names as new champions (indices from set.champions.size())
    void start(const SetData& set, const std::string& langs = "spa+eng", bool learn = true);
    // Augment tier list used during augment rounds (call before start())
    void set_augment_tiers(std::vector<AugmentTier> tiers) { augment_tiers_ = std::move(tiers); }
    void stop();
    bool running() const { return worker_.joinable(); }

    void feed(const DecodedFrame& frame, const TftProfile& profile);
    // Hint from input engine (Space reroll, 1-5 buy, shop toggle/lock): rescan once settled
    void request_rescan(double delay_sec = 0.30);

    ShopSnapshot snapshot() const;

private:
    struct Job {
        int slot = 0;          // 0..4 shop slot, 100+k stat region k
        GrayImage crop;
        GrayImage cost_crop;
        std::array<GrayImage, 3> trait_crops;
        RgbImage rgb; // slot 300: orb detection
    };

    void worker_loop(std::string langs);
    void learn_name(ShopSlotReading& r);

    NameMatcher matcher_;
    std::vector<AugmentTier> augment_tiers_;
    NameMatcher augment_matcher_;
    size_t base_champions_ = 0;
    bool learn_ = true;
    std::map<std::string, int> sightings_; // worker only: normalized name -> clean reads
    std::map<int, int> trait_reads_;       // worker only: champion -> card trait reads done
    std::thread worker_;
    std::atomic<bool> stop_{false};

    mutable std::mutex mu_;
    std::condition_variable cv_;
    std::map<int, Job> pending_; // newest crop per slot (coalesced)
    ShopSnapshot snap_;

    // Render-thread only state
    std::chrono::steady_clock::time_point last_sample_{};
    std::chrono::steady_clock::time_point last_stats_sample_{};
    std::chrono::steady_clock::time_point last_orb_sample_{};
    std::chrono::steady_clock::time_point last_augment_sample_{};
    std::chrono::steady_clock::time_point rescan_at_{};
    bool rescan_requested_ = false;
    std::array<std::vector<uint8_t>, kShopSlots> prev_sig_{};
    std::array<std::vector<uint8_t>, kShopSlots> ocr_sig_{};
    std::array<std::vector<uint8_t>, kStatRegions.size()> stat_prev_sig_{};
    std::array<std::vector<uint8_t>, kStatRegions.size()> stat_ocr_sig_{};
};

} // namespace tft
