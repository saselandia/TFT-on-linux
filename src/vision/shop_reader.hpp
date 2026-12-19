#pragma once

#include "meta/set_data.hpp"
#include "profile.hpp"
#include "video_decoder.hpp"
#include "vision/fuzzy.hpp"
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
};

struct ShopSnapshot {
    std::array<ShopSlotReading, kShopSlots> slots{};
    uint64_t version = 0;   // bumps whenever any slot changes
    uint64_t ocr_runs = 0;
    bool ocr_ready = false;
    std::string status;     // human readable state for the side panel
};

NameMatcher build_champion_matcher(const SetData& set);

// One-shot read of a single name crop (used by the worker, `tft-linux vision` and tests)
ShopSlotReading read_shop_slot(OcrEngine& ocr, const NameMatcher& matcher, const GrayImage& name_crop,
                               GrayImage* prepared_out = nullptr);

// Passive live shop reader. feed() runs on the render thread and only computes tiny block
// signatures of the 5 name strips (~every 120 ms); Tesseract runs on a worker thread and only
// for slots whose strip changed and then settled (or after a reroll/buy hint).
class ShopReader {
public:
    ShopReader() = default;
    ~ShopReader();
    ShopReader(const ShopReader&) = delete;
    ShopReader& operator=(const ShopReader&) = delete;

    void start(const SetData& set, const std::string& langs = "spa+eng");
    void stop();
    bool running() const { return worker_.joinable(); }

    void feed(const DecodedFrame& frame, const TftProfile& profile);
    // Hint from input engine (Space reroll, 1-5 buy, shop toggle/lock): rescan once settled
    void request_rescan(double delay_sec = 0.30);

    ShopSnapshot snapshot() const;

private:
    struct Job {
        int slot = 0;
        GrayImage crop;
        std::vector<uint8_t> sig;
    };

    void worker_loop(std::string langs);

    NameMatcher matcher_;
    std::thread worker_;
    std::atomic<bool> stop_{false};

    mutable std::mutex mu_;
    std::condition_variable cv_;
    std::map<int, Job> pending_; // newest crop per slot (coalesced)
    ShopSnapshot snap_;

    // Render-thread only state
    std::chrono::steady_clock::time_point last_sample_{};
    std::chrono::steady_clock::time_point rescan_at_{};
    bool rescan_requested_ = false;
    std::array<std::vector<uint8_t>, kShopSlots> prev_sig_{};
    std::array<std::vector<uint8_t>, kShopSlots> ocr_sig_{};
};

} // namespace tft
