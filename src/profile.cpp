#include "profile.hpp"
#include "adb.hpp"
#include "log.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <set>
#include <sstream>

namespace fs = std::filesystem;

namespace tft {

const ControlPoint* TftProfile::find_point(const std::string& id) const {
    auto it = points.find(id);
    return it == points.end() ? nullptr : &it->second;
}

ControlPoint* TftProfile::find_point_mut(const std::string& id) {
    auto it = points.find(id);
    return it == points.end() ? nullptr : &it->second;
}

void ViewportTransform::recompute(int window_w, int window_h, int video_w, int video_h) {
    win_w = std::max(1, window_w);
    win_h = std::max(1, window_h);
    frame_w = std::max(1, video_w);
    frame_h = std::max(1, video_h);

    double win_aspect = static_cast<double>(win_w) / static_cast<double>(win_h);
    double vid_aspect = static_cast<double>(frame_w) / static_cast<double>(frame_h);

    if (win_aspect > vid_aspect) {
        dst_h = win_h;
        dst_w = std::max(1, static_cast<int>(std::lround(win_h * vid_aspect)));
        dst_x = (win_w - dst_w) / 2;
        dst_y = 0;
    } else {
        dst_w = win_w;
        dst_h = std::max(1, static_cast<int>(std::lround(win_w / vid_aspect)));
        dst_x = 0;
        dst_y = (win_h - dst_h) / 2;
    }
}

bool ViewportTransform::window_to_norm(double wx, double wy, double& nx, double& ny, bool clamp) const {
    bool inside = (wx >= dst_x && wx <= dst_x + dst_w && wy >= dst_y && wy <= dst_y + dst_h);
    nx = (wx - dst_x) / static_cast<double>(std::max(1, dst_w));
    ny = (wy - dst_y) / static_cast<double>(std::max(1, dst_h));
    if (clamp) {
        nx = std::clamp(nx, 0.0, 1.0);
        ny = std::clamp(ny, 0.0, 1.0);
    }
    return inside;
}

void ViewportTransform::norm_to_window(double nx, double ny, double& wx, double& wy) const {
    wx = dst_x + std::clamp(nx, 0.0, 1.0) * dst_w;
    wy = dst_y + std::clamp(ny, 0.0, 1.0) * dst_h;
}

void ViewportTransform::norm_to_frame(double nx, double ny, int32_t& fx, int32_t& fy) const {
    double cx = std::clamp(nx, 0.0, 1.0);
    double cy = std::clamp(ny, 0.0, 1.0);
    fx = static_cast<int32_t>(std::lround(cx * static_cast<double>(std::max(1, frame_w - 1))));
    fy = static_cast<int32_t>(std::lround(cy * static_cast<double>(std::max(1, frame_h - 1))));
}

TftProfile make_builtin_profile(const std::string& name) {
    TftProfile p;
    p.name = name.empty() ? "tft-16x9-virtual" : name;
    p.description = "Built-in default TFT layout (press F9 in-game to calibrate)";
    p.aspect_hint = "16:9";
    p.right_click_moves_tactician = true;
    p.sell_drag_duration_ms = 55;
    p.sell_drag_steps = 8;
    p.deploy_drag_duration_ms = 55;
    p.deploy_drag_steps = 8;
    p.bench_y_threshold = 0.67;
    p.home_scout_index = 0;

    if (p.name == "tft-20x9-phone") {
        p.aspect_hint = "20:9";
        p.bench_y_threshold = 0.68;
        p.points = {
            {"reroll",       {0.105, 0.900, "Space", "Reroll"}},
            {"buy_xp",       {0.105, 0.780, "F",     "Buy XP"}},
            {"shop_toggle",  {0.910, 0.895, "S",     "Shop"}},
            {"shop_lock",    {0.835, 0.735, "A",     "Lock"}},
            {"sell_zone",    {0.905, 0.560, "E",     "Sell Zone"}},
            {"shop_1",       {0.250, 0.875, "1",     "Shop 1"}},
            {"shop_2",       {0.375, 0.875, "2",     "Shop 2"}},
            {"shop_3",       {0.500, 0.875, "3",     "Shop 3"}},
            {"shop_4",       {0.625, 0.875, "4",     "Shop 4"}},
            {"shop_5",       {0.750, 0.875, "5",     "Shop 5"}},
            {"home_board",   {0.940, 0.165, "H",     "Home"}},
            {"board_drop",   {0.500, 0.500, "W",     "Board Drop"}},
            {"bench_drop",   {0.500, 0.740, "W",     "Bench Drop"}},
            {"team_planner", {0.805, 0.065, "T",     "Planner"}},
            {"extra_action", {0.070, 0.075, "G",     "Extra"}},
        };
        for (int i = 0; i < 8; ++i) {
            p.scouts.push_back({0.940, 0.165 + i * 0.080, "P" + std::to_string(i + 1)});
        }
        return p;
    }

    // TFT Mobile on a 16:9 virtual display (measured on a real 2560x1440 match):
    // shop row at the top, "Cambiar" (reroll) bottom-right, EXP bottom-left.
    p.points = {
        {"reroll",       {0.949, 0.715, "Space", "Reroll"}},
        {"buy_xp",       {0.055, 0.889, "F",     "Buy XP"}},
        {"shop_toggle",  {0.949, 0.900, "S",     "Shop"}},
        {"shop_lock",    {0.973, 0.413, "A",     "Lock"}},
        {"sell_zone",    {0.925, 0.560, "E",     "Sell Zone"}},
        {"home_board",   {0.945, 0.165, "H",     "Home"}},
        {"board_drop",   {0.500, 0.500, "W",     "Board Drop"}},
        {"bench_drop",   {0.500, 0.870, "W",     "Bench Drop"}},
        {"team_planner", {0.875, 0.413, "T",     "Planner"}},
        {"extra_action", {0.055, 0.075, "G",     "Extra"}},
    };
    p.bench_y_threshold = 0.80;
    for (int i = 0; i < 5; ++i) {
        double cx = 0.2406 + 0.1516 * i;
        std::string n = std::to_string(i + 1);
        p.points["shop_" + n] = {cx + 0.073, 0.190, n, "Shop " + n};
        p.regions["shop_card_" + n] = {cx, 0.039, 0.146, 0.308};
        p.regions["shop_name_" + n] = {cx + 0.003, 0.302, 0.104, 0.038};
    }
    p.regions["gold"]   = {0.946, 0.870, 0.038, 0.068};
    p.regions["level"]  = {0.082, 0.916, 0.032, 0.050};
    p.regions["xp"]     = {0.025, 0.785, 0.056, 0.035};
    p.regions["round"]      = {0.362, 0.002, 0.036, 0.036};
    p.regions["round_open"] = {0.320, 0.002, 0.044, 0.036};
    p.regions["streak"]     = {0.912, 0.818, 0.024, 0.035};
    for (int i = 0; i < 8; ++i) {
        p.scouts.push_back({0.972, 0.165 + i * 0.080, "P" + std::to_string(i + 1)});
    }
    return p;
}

// ---------------- Minimal, strict recursive-descent JSON parser ----------------
namespace {

struct JsonValue {
    enum class Type { Null, Bool, Number, String, Array, Object } type = Type::Null;
    bool b = false;
    double num = 0.0;
    std::string str;
    std::vector<JsonValue> arr;
    std::map<std::string, JsonValue> obj;
};

class JsonParser {
public:
    explicit JsonParser(const std::string& src) : s_(src) {}

    bool parse(JsonValue& out, std::string* err) {
        skip_ws();
        if (!parse_value(out)) {
            if (err) *err = err_;
            return false;
        }
        skip_ws();
        if (pos_ != s_.size()) {
            if (err) *err = "Unexpected trailing characters in JSON";
            return false;
        }
        return true;
    }

private:
    void skip_ws() {
        while (pos_ < s_.size() && std::isspace(static_cast<unsigned char>(s_[pos_]))) ++pos_;
    }

    bool consume(char c) {
        skip_ws();
        if (pos_ < s_.size() && s_[pos_] == c) {
            ++pos_;
            return true;
        }
        return false;
    }

    bool parse_value(JsonValue& out) {
        skip_ws();
        if (pos_ >= s_.size()) {
            err_ = "Unexpected end of JSON";
            return false;
        }
        char c = s_[pos_];
        if (c == '{') return parse_object(out);
        if (c == '[') return parse_array(out);
        if (c == '"') {
            out.type = JsonValue::Type::String;
            return parse_string(out.str);
        }
        if (c == 't' && s_.compare(pos_, 4, "true") == 0) {
            pos_ += 4;
            out.type = JsonValue::Type::Bool;
            out.b = true;
            return true;
        }
        if (c == 'f' && s_.compare(pos_, 5, "false") == 0) {
            pos_ += 5;
            out.type = JsonValue::Type::Bool;
            out.b = false;
            return true;
        }
        if (c == 'n' && s_.compare(pos_, 4, "null") == 0) {
            pos_ += 4;
            out.type = JsonValue::Type::Null;
            return true;
        }
        if (c == '-' || std::isdigit(static_cast<unsigned char>(c))) {
            return parse_number(out);
        }
        err_ = std::string("Unexpected token in JSON at offset ") + std::to_string(pos_);
        return false;
    }

    bool parse_string(std::string& out) {
        if (pos_ >= s_.size() || s_[pos_] != '"') {
            err_ = "Expected '\"'";
            return false;
        }
        ++pos_;
        out.clear();
        while (pos_ < s_.size()) {
            char c = s_[pos_++];
            if (c == '"') return true;
            if (c == '\\') {
                if (pos_ >= s_.size()) {
                    err_ = "Unterminated escape";
                    return false;
                }
                char e = s_[pos_++];
                switch (e) {
                    case '"': out.push_back('"'); break;
                    case '\\': out.push_back('\\'); break;
                    case '/': out.push_back('/'); break;
                    case 'n': out.push_back('\n'); break;
                    case 'r': out.push_back('\r'); break;
                    case 't': out.push_back('\t'); break;
                    default: out.push_back(e); break;
                }
            } else {
                out.push_back(c);
            }
        }
        err_ = "Unterminated JSON string";
        return false;
    }

    bool parse_number(JsonValue& out) {
        const char* start = s_.c_str() + pos_;
        char* end = nullptr;
        double v = std::strtod(start, &end);
        if (end == start) {
            err_ = "Invalid number in JSON";
            return false;
        }
        pos_ = static_cast<size_t>(end - s_.c_str());
        out.type = JsonValue::Type::Number;
        out.num = v;
        return true;
    }

    bool parse_array(JsonValue& out) {
        if (!consume('[')) return false;
        out.type = JsonValue::Type::Array;
        out.arr.clear();
        skip_ws();
        if (pos_ < s_.size() && s_[pos_] == ']') {
            ++pos_;
            return true;
        }
        while (true) {
            JsonValue elem;
            if (!parse_value(elem)) return false;
            out.arr.push_back(std::move(elem));
            if (consume(']')) return true;
            if (!consume(',')) {
                err_ = "Expected ',' or ']' in array";
                return false;
            }
        }
    }

    bool parse_object(JsonValue& out) {
        if (!consume('{')) return false;
        out.type = JsonValue::Type::Object;
        out.obj.clear();
        skip_ws();
        if (pos_ < s_.size() && s_[pos_] == '}') {
            ++pos_;
            return true;
        }
        while (true) {
            skip_ws();
            std::string key;
            if (!parse_string(key)) return false;
            if (!consume(':')) {
                err_ = "Expected ':' in object";
                return false;
            }
            JsonValue val;
            if (!parse_value(val)) return false;
            out.obj[std::move(key)] = std::move(val);
            if (consume('}')) return true;
            if (!consume(',')) {
                err_ = "Expected ',' or '}' in object";
                return false;
            }
        }
    }

    const std::string& s_;
    size_t pos_ = 0;
    std::string err_;
};

std::string json_escape(const std::string& s) {
    std::string out;
    out.reserve(s.size() + 2);
    for (char c : s) {
        switch (c) {
            case '"':  out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default:   out.push_back(c); break;
        }
    }
    return out;
}

} // namespace

std::string serialize_profile_json(const TftProfile& p) {
    std::ostringstream oss;
    oss << std::fixed << std::setprecision(4);
    oss << "{\n";
    oss << "  \"name\": \"" << json_escape(p.name) << "\",\n";
    oss << "  \"description\": \"" << json_escape(p.description) << "\",\n";
    oss << "  \"aspect_hint\": \"" << json_escape(p.aspect_hint) << "\",\n";
    oss << "  \"right_click_moves_tactician\": " << (p.right_click_moves_tactician ? "true" : "false") << ",\n";
    oss << "  \"sell_drag_duration_ms\": " << p.sell_drag_duration_ms << ",\n";
    oss << "  \"sell_drag_steps\": " << p.sell_drag_steps << ",\n";
    oss << "  \"deploy_drag_duration_ms\": " << p.deploy_drag_duration_ms << ",\n";
    oss << "  \"deploy_drag_steps\": " << p.deploy_drag_steps << ",\n";
    oss << "  \"bench_y_threshold\": " << std::clamp(p.bench_y_threshold, 0.1, 0.95) << ",\n";
    oss << "  \"home_scout_index\": " << p.home_scout_index << ",\n";

    oss << "  \"points\": {\n";
    size_t idx = 0;
    for (const auto& [id, pt] : p.points) {
        oss << "    \"" << json_escape(id) << "\": { "
            << "\"x\": " << std::clamp(pt.x, 0.0, 1.0) << ", "
            << "\"y\": " << std::clamp(pt.y, 0.0, 1.0) << ", "
            << "\"key\": \"" << json_escape(pt.key) << "\", "
            << "\"label\": \"" << json_escape(pt.label) << "\" }";
        if (++idx < p.points.size()) oss << ",";
        oss << "\n";
    }
    oss << "  },\n";

    oss << "  \"scouts\": [\n";
    for (size_t i = 0; i < p.scouts.size(); ++i) {
        const auto& sc = p.scouts[i];
        oss << "    { \"x\": " << std::clamp(sc.x, 0.0, 1.0)
            << ", \"y\": " << std::clamp(sc.y, 0.0, 1.0)
            << ", \"label\": \"" << json_escape(sc.label) << "\" }";
        if (i + 1 < p.scouts.size()) oss << ",";
        oss << "\n";
    }
    oss << "  ]";
    if (!p.regions.empty()) {
        oss << ",\n  \"regions\": {\n";
        size_t ridx = 0;
        for (const auto& [id, r] : p.regions) {
            oss << "    \"" << json_escape(id) << "\": { "
                << "\"x\": " << std::clamp(r.x, 0.0, 1.0) << ", "
                << "\"y\": " << std::clamp(r.y, 0.0, 1.0) << ", "
                << "\"w\": " << std::clamp(r.w, 0.0, 1.0) << ", "
                << "\"h\": " << std::clamp(r.h, 0.0, 1.0) << " }";
            if (++ridx < p.regions.size()) oss << ",";
            oss << "\n";
        }
        oss << "  }";
    }
    oss << "\n}\n";
    return oss.str();
}

bool parse_profile_json(const std::string& json_text, TftProfile& out, std::string* err_out) {
    JsonValue root;
    JsonParser parser(json_text);
    if (!parser.parse(root, err_out)) return false;
    if (root.type != JsonValue::Type::Object) {
        if (err_out) *err_out = "Profile root must be a JSON object";
        return false;
    }

    // Start from sensible defaults so missing optional fields stay populated
    std::string base_name = "tft-16x9-virtual";
    if (auto it = root.obj.find("name"); it != root.obj.end() && it->second.type == JsonValue::Type::String) {
        base_name = it->second.str;
    }
    out = make_builtin_profile(base_name);

    auto get_str = [&](const char* k, std::string& dst) {
        if (auto it = root.obj.find(k); it != root.obj.end() && it->second.type == JsonValue::Type::String) {
            dst = it->second.str;
        }
    };
    auto get_bool = [&](const char* k, bool& dst) {
        if (auto it = root.obj.find(k); it != root.obj.end() && it->second.type == JsonValue::Type::Bool) {
            dst = it->second.b;
        }
    };
    auto get_int = [&](const char* k, int& dst, int lo, int hi) {
        if (auto it = root.obj.find(k); it != root.obj.end() && it->second.type == JsonValue::Type::Number) {
            dst = std::clamp(static_cast<int>(std::lround(it->second.num)), lo, hi);
        }
    };
    auto get_double = [&](const char* k, double& dst, double lo, double hi) {
        if (auto it = root.obj.find(k); it != root.obj.end() && it->second.type == JsonValue::Type::Number) {
            dst = std::clamp(it->second.num, lo, hi);
        }
    };

    get_str("name", out.name);
    get_str("description", out.description);
    get_str("aspect_hint", out.aspect_hint);
    get_bool("right_click_moves_tactician", out.right_click_moves_tactician);
    get_int("sell_drag_duration_ms", out.sell_drag_duration_ms, 15, 500);
    get_int("sell_drag_steps", out.sell_drag_steps, 2, 30);
    get_int("deploy_drag_duration_ms", out.deploy_drag_duration_ms, 15, 500);
    get_int("deploy_drag_steps", out.deploy_drag_steps, 2, 30);
    get_double("bench_y_threshold", out.bench_y_threshold, 0.1, 0.95);
    get_int("home_scout_index", out.home_scout_index, 0, 7);

    if (auto it = root.obj.find("points"); it != root.obj.end() && it->second.type == JsonValue::Type::Object) {
        for (const auto& [id, val] : it->second.obj) {
            if (val.type != JsonValue::Type::Object) continue;
            ControlPoint pt = out.points.count(id) ? out.points[id] : ControlPoint{};
            if (auto x = val.obj.find("x"); x != val.obj.end() && x->second.type == JsonValue::Type::Number) {
                pt.x = std::clamp(x->second.num, 0.0, 1.0);
            }
            if (auto y = val.obj.find("y"); y != val.obj.end() && y->second.type == JsonValue::Type::Number) {
                pt.y = std::clamp(y->second.num, 0.0, 1.0);
            }
            if (auto k = val.obj.find("key"); k != val.obj.end() && k->second.type == JsonValue::Type::String) {
                pt.key = k->second.str;
            }
            if (auto lbl = val.obj.find("label"); lbl != val.obj.end() && lbl->second.type == JsonValue::Type::String) {
                pt.label = lbl->second.str;
            }
            out.points[id] = std::move(pt);
        }
    }

    if (auto it = root.obj.find("scouts"); it != root.obj.end() && it->second.type == JsonValue::Type::Array) {
        if (!it->second.arr.empty()) {
            out.scouts.clear();
            int idx = 1;
            for (const auto& elem : it->second.arr) {
                if (elem.type != JsonValue::Type::Object) continue;
                ScoutSlot s;
                s.label = "P" + std::to_string(idx++);
                if (auto x = elem.obj.find("x"); x != elem.obj.end() && x->second.type == JsonValue::Type::Number) {
                    s.x = std::clamp(x->second.num, 0.0, 1.0);
                }
                if (auto y = elem.obj.find("y"); y != elem.obj.end() && y->second.type == JsonValue::Type::Number) {
                    s.y = std::clamp(y->second.num, 0.0, 1.0);
                }
                if (auto lbl = elem.obj.find("label"); lbl != elem.obj.end() && lbl->second.type == JsonValue::Type::String) {
                    s.label = lbl->second.str;
                }
                out.scouts.push_back(std::move(s));
            }
        }
    }

    if (auto it = root.obj.find("regions"); it != root.obj.end() && it->second.type == JsonValue::Type::Object) {
        for (const auto& [id, val] : it->second.obj) {
            if (val.type != JsonValue::Type::Object) continue;
            NormRect r;
            auto num = [&](const char* k, double& dst) {
                if (auto f = val.obj.find(k); f != val.obj.end() && f->second.type == JsonValue::Type::Number) {
                    dst = std::clamp(f->second.num, 0.0, 1.0);
                }
            };
            num("x", r.x);
            num("y", r.y);
            num("w", r.w);
            num("h", r.h);
            if (r.valid()) out.regions[id] = r;
        }
    }
    return true;
}

namespace {

NormRect region_or_default(const TftProfile& p, const std::string& id, int slot,
                           double w, double h, double dy) {
    if (auto it = p.regions.find(id); it != p.regions.end() && it->second.valid()) {
        return it->second;
    }
    double cx = 0.225 + 0.135 * slot;
    double cy = 0.875;
    if (const auto* pt = p.find_point("shop_" + std::to_string(slot + 1))) {
        cx = pt->x;
        cy = pt->y;
    }
    NormRect r;
    r.w = w;
    r.h = h;
    r.x = std::clamp(cx - w * 0.5, 0.0, 1.0 - w);
    r.y = std::clamp(cy + dy - h * 0.5, 0.0, 1.0 - h);
    return r;
}

} // namespace

NormRect shop_card_rect(const TftProfile& profile, int slot) {
    return region_or_default(profile, "shop_card_" + std::to_string(slot + 1), slot, 0.125, 0.165, 0.0);
}

NormRect shop_name_rect(const TftProfile& profile, int slot) {
    // Name banner sits on the lower strip of the card (PC/mobile TFT layout)
    return region_or_default(profile, "shop_name_" + std::to_string(slot + 1), slot, 0.115, 0.038, 0.058);
}

NormRect shop_cost_rect(const TftProfile& profile, int slot) {
    if (auto it = profile.regions.find("shop_cost_" + std::to_string(slot + 1));
        it != profile.regions.end() && it->second.valid()) {
        return it->second;
    }
    NormRect card = shop_card_rect(profile, slot);
    NormRect name = shop_name_rect(profile, slot);
    NormRect r;
    r.x = card.x + card.w * 0.875;
    r.w = card.w * 0.115;
    r.y = name.y;
    r.h = name.h;
    return r;
}

NormRect shop_trait_rect(const TftProfile& profile, int slot, int line) {
    std::string id = "shop_trait_" + std::to_string(slot + 1) + "_" + std::to_string(line + 1);
    if (auto it = profile.regions.find(id); it != profile.regions.end() && it->second.valid()) return it->second;
    // Measured on TFT Mobile cards (2560x1448): up to 3 lines, bottom-aligned above the name banner
    NormRect card = shop_card_rect(profile, slot);
    NormRect r;
    r.x = card.x + card.w * 0.168;
    r.w = card.w * 0.76;
    r.y = card.y + card.h * (0.394 + 0.1326 * line);
    r.h = card.h * 0.1136;
    return r;
}

NormRect profile_region(const TftProfile& profile, const std::string& id) {
    if (auto it = profile.regions.find(id); it != profile.regions.end() && it->second.valid()) return it->second;
    return NormRect{};
}

std::string user_profiles_dir() {
    return (fs::path(xdg_config_dir()) / "profiles").string();
}

static std::vector<fs::path> profile_search_dirs() {
    return {
        fs::path(user_profiles_dir()),
        fs::path("profiles"),
        fs::path(xdg_data_dir()) / "profiles",
        fs::path("/usr/local/share/tft-linux/profiles"),
        fs::path("/usr/share/tft-linux/profiles"),
    };
}

std::string resolve_profile_path(const std::string& name_or_path) {
    if (name_or_path.empty()) return {};
    std::error_code ec;
    fs::path direct(name_or_path);
    if (fs::is_regular_file(direct, ec)) return direct.string();

    std::string filename = name_or_path;
    if (filename.size() < 5 || filename.substr(filename.size() - 5) != ".json") {
        filename += ".json";
    }
    for (const auto& dir : profile_search_dirs()) {
        fs::path cand = dir / filename;
        if (fs::is_regular_file(cand, ec)) {
            return cand.string();
        }
    }
    return {};
}

TftProfile load_profile(const std::string& name_or_path, std::string* loaded_from) {
    std::string target = name_or_path.empty() ? "tft-16x9-virtual" : name_or_path;
    std::string path = resolve_profile_path(target);
    if (!path.empty()) {
        std::ifstream f(path);
        if (f) {
            std::ostringstream ss;
            ss << f.rdbuf();
            TftProfile prof;
            std::string err;
            if (parse_profile_json(ss.str(), prof, &err)) {
                if (loaded_from) *loaded_from = path;
                LOGI("profile", "Loaded profile '%s' from %s", prof.name.c_str(), path.c_str());
                return prof;
            }
            LOGW("profile", "Failed parsing %s (%s); falling back to builtin preset", path.c_str(), err.c_str());
        }
    }
    if (loaded_from) *loaded_from = "<builtin>";
    return make_builtin_profile(target);
}

bool save_profile(const TftProfile& profile, std::string* saved_path) {
    std::error_code ec;
    fs::path dir(user_profiles_dir());
    fs::create_directories(dir, ec);
    if (ec) {
        LOGE("profile", "Failed creating directory %s: %s", dir.c_str(), ec.message().c_str());
        return false;
    }

    std::string safe_name = profile.name.empty() ? "tft-16x9-virtual" : profile.name;
    for (char& c : safe_name) {
        if (!std::isalnum(static_cast<unsigned char>(c)) && c != '-' && c != '_') c = '_';
    }
    fs::path out_path = dir / (safe_name + ".json");
    std::ofstream f(out_path, std::ios::trunc);
    if (!f) {
        LOGE("profile", "Failed writing profile %s", out_path.c_str());
        return false;
    }
    f << serialize_profile_json(profile);
    f.flush();
    if (!f.good()) return false;
    if (saved_path) *saved_path = out_path.string();
    LOGI("profile", "Saved profile '%s' to %s", profile.name.c_str(), out_path.c_str());
    return true;
}

std::vector<std::string> list_available_profiles() {
    std::set<std::string> names = {"tft-16x9-virtual", "tft-20x9-phone", "tft-16x10-tablet"};
    std::error_code ec;
    for (const auto& dir : profile_search_dirs()) {
        if (!fs::is_directory(dir, ec)) continue;
        for (const auto& entry : fs::directory_iterator(dir, ec)) {
            if (entry.is_regular_file(ec) && entry.path().extension() == ".json") {
                names.insert(entry.path().stem().string());
            }
        }
    }
    return {names.begin(), names.end()};
}

} // namespace tft
