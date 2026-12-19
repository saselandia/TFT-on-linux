#pragma once

#include "profile.hpp"
#include "server.hpp"
#include "video_decoder.hpp"

#include <mutex>
#include <string>
#include <vector>

namespace tft {

// Interactive offline 16:9 TFT Arena Simulator (implements ControlSink)
// Lets users test D/F/1-5/E/W/Q/R/Space/Right-Click & F9 Calibrator without a phone plugged in!
class DemoTftArena : public ControlSink {
public:
    explicit DemoTftArena(const TftProfile& profile, int width = 1920, int height = 1080);

    // ControlSink implementation
    bool send_touch(
        proto::MotionAction action, uint64_t pointer_id,
        int32_t x, int32_t y, uint16_t screen_w, uint16_t screen_h,
        float pressure, uint32_t action_button = proto::kButtonNone,
        uint32_t buttons = proto::kButtonNone
    ) override;

    bool send_keycode(proto::KeyAction action, uint32_t android_keycode,
                      uint32_t repeat = 0, uint32_t metastate = 0) override;
    bool send_text(const std::string& utf8) override;
    bool send_scroll(int32_t x, int32_t y, uint16_t screen_w, uint16_t screen_h,
                     float hscroll, float vscroll) override;
    bool send_back_or_screen_on(proto::KeyAction action) override;
    bool send_set_display_power(bool on) override;
    bool send_start_app(const std::string& package_name) override;
    bool send_resize_display(uint16_t width, uint16_t height) override;

    void update_profile_ref(const TftProfile& profile);
    // Use real set champions (name, cost) for the shop so the OCR overlay can be tested offline
    void set_champion_pool(const std::vector<std::pair<std::string, int>>& pool);
    void render_frame(DecodedFrame& out_frame, double dt_sec);

    // State getters for testing/inspection
    int gold() const;
    int level() const;
    int active_board() const;
    int units_count() const;
    std::vector<std::string> shop_names() const; // "" for bought cards

private:
    struct Unit {
        std::string name;
        int cost = 1;
        double x = 0.5;
        double y = 0.5;
        bool on_bench = false;
    };

    struct ShopCard {
        std::string name;
        int cost = 1;
        bool bought = false;
    };

    void reroll_shop();
    void handle_tap(double nx, double ny);

    mutable std::mutex mu_;
    TftProfile profile_;
    int width_ = 1920;
    int height_ = 1080;

    int gold_ = 50;
    int level_ = 6;
    int xp_ = 8;
    int xp_max_ = 20;
    bool shop_open_ = true;
    bool shop_locked_ = false;
    int active_board_ = 0;

    double tactician_x_ = 0.42;
    double tactician_y_ = 0.56;
    double tactician_tx_ = 0.42;
    double tactician_ty_ = 0.56;

    std::vector<Unit> units_;
    std::vector<ShopCard> shop_;
    int dragging_unit_idx_ = -1;
    uint64_t drag_pointer_id_ = 0;
    std::string last_event_ = "Demo Arena ready — try D, F, 1-5, hover unit + E (Sell) / W (Bench), Right-Click to walk!";
    uint64_t seq_ = 0;
    int reroll_seed_ = 1;
    std::vector<std::pair<std::string, int>> pool_;
};

} // namespace tft
