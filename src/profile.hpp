#pragma once

#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace tft {

struct ControlPoint {
    double x = 0.5;
    double y = 0.5;
    std::string key;
    std::string label;
};

// Normalized rectangle in frame space ([0,1] on both axes)
struct NormRect {
    double x = 0.0;
    double y = 0.0;
    double w = 0.0;
    double h = 0.0;
    bool valid() const { return w > 0.0 && h > 0.0; }
};

struct ScoutSlot {
    double x = 0.945;
    double y = 0.2;
    std::string label;
};

struct TftProfile {
    std::string name = "tft-16x9-virtual";
    std::string description;
    std::string aspect_hint = "16:9";

    bool right_click_moves_tactician = true;
    int sell_drag_duration_ms = 55;
    int sell_drag_steps = 8;
    int deploy_drag_duration_ms = 55;
    int deploy_drag_steps = 8;
    double bench_y_threshold = 0.67;
    int home_scout_index = 0;

    std::map<std::string, ControlPoint> points;
    std::vector<ScoutSlot> scouts;

    // Optional vision crop regions (e.g. "shop_card_1", "shop_name_1").
    // Missing entries are derived from the matching shop_N tap point.
    std::map<std::string, NormRect> regions;

    const ControlPoint* find_point(const std::string& id) const;
    ControlPoint* find_point_mut(const std::string& id);
};

// Pure geometry mapping between desktop SDL window and Android video frame
struct ViewportTransform {
    int win_w = 1280;
    int win_h = 720;
    int frame_w = 1920;
    int frame_h = 1080;

    // Rendered destination rect inside window (aspect-preserving letterbox)
    int dst_x = 0;
    int dst_y = 0;
    int dst_w = 1280;
    int dst_h = 720;

    void recompute(int window_w, int window_h, int video_w, int video_h);

    // Returns true if (wx, wy) falls inside the rendered video area
    bool window_to_norm(double wx, double wy, double& nx, double& ny, bool clamp = true) const;
    void norm_to_window(double nx, double ny, double& wx, double& wy) const;
    void norm_to_frame(double nx, double ny, int32_t& fx, int32_t& fy) const;
};

// Vision regions for shop slot `slot` (0..4): explicit profile region or default derived from shop_N
NormRect shop_card_rect(const TftProfile& profile, int slot);
NormRect shop_name_rect(const TftProfile& profile, int slot);
// Cost digit at the right end of the name banner ("shop_cost_N" or derived from the card rect)
NormRect shop_cost_rect(const TftProfile& profile, int slot);
// Trait line `line` (0..2, top to bottom) printed over the card art ("shop_trait_N_L" or derived)
NormRect shop_trait_rect(const TftProfile& profile, int slot, int line);
// Named region or an invalid rect (w == 0) when the profile does not define it
NormRect profile_region(const TftProfile& profile, const std::string& id);

// Built-in default presets
TftProfile make_builtin_profile(const std::string& name);

// JSON serialization / parsing
std::string serialize_profile_json(const TftProfile& profile);
bool parse_profile_json(const std::string& json_text, TftProfile& out, std::string* err_out = nullptr);

// Disk I/O (searches ~/.config/tft-linux/profiles, ./profiles, installed share dir)
std::string user_profiles_dir();
std::string resolve_profile_path(const std::string& name_or_path);
TftProfile load_profile(const std::string& name_or_path, std::string* loaded_from = nullptr);
bool save_profile(const TftProfile& profile, std::string* saved_path = nullptr);
std::vector<std::string> list_available_profiles();

} // namespace tft
