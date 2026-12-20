#include "meta/set_data.hpp"

#include "vision/fuzzy.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <filesystem>
#include <functional>
#include <fstream>
#include <map>
#include <regex>
#include <set>
#include <sstream>

namespace fs = std::filesystem;
using nlohmann::json;

namespace tft {

namespace {

std::string env_or_home(const char* env, const char* home_suffix) {
    if (const char* v = std::getenv(env); v && *v) return v;
    const char* home = std::getenv("HOME");
    return std::string(home ? home : ".") + home_suffix;
}

std::string lower(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return s;
}

std::string jstr(const json& j, const char* key) {
    if (j.is_object()) {
        auto it = j.find(key);
        if (it != j.end() && it->is_string()) return it->get<std::string>();
    }
    return {};
}

int jint(const json& j, const char* key, int def = 0) {
    if (j.is_object()) {
        auto it = j.find(key);
        if (it != j.end() && it->is_number()) return static_cast<int>(it->get<double>());
    }
    return def;
}

int find_by_name(const std::string& query, size_t n,
                 const std::function<const std::string&(size_t)>& api,
                 const std::function<const std::string&(size_t)>& name,
                 const std::function<const std::string&(size_t)>& name_en) {
    std::string q = normalize_for_match(query);
    if (q.empty()) return -1;
    std::string q_api = lower(query);
    for (size_t i = 0; i < n; ++i) {
        if (lower(api(i)) == q_api) return static_cast<int>(i);
    }
    for (size_t i = 0; i < n; ++i) {
        if (normalize_for_match(name(i)) == q || normalize_for_match(name_en(i)) == q) {
            return static_cast<int>(i);
        }
    }
    return -1;
}

const json* pick_set_entry(const json& root, const std::string& wanted, std::string* err) {
    if (!root.contains("setData") || !root["setData"].is_array()) {
        if (err) *err = "CommunityDragon JSON has no 'setData' array";
        return nullptr;
    }
    const json* best = nullptr;
    int best_num = -1;
    static const std::regex kLiveSet(R"(TFTSet(\d+))");
    for (const auto& s : root["setData"]) {
        std::string mut = jstr(s, "mutator");
        if (!wanted.empty()) {
            if (mut == wanted) return &s;
            continue;
        }
        std::smatch m;
        if (!std::regex_match(mut, m, kLiveSet)) continue;
        int num = std::stoi(m[1].str());
        if (!s.contains("champions") || !s["champions"].is_array() || s["champions"].empty()) continue;
        // Revival / remix sets reuse older champion apiNames (e.g. TFTSet18 == Set 10 remix)
        std::string prefix = "TFT" + std::to_string(num) + "_";
        size_t total = 0, own = 0;
        for (const auto& c : s["champions"]) {
            ++total;
            if (jstr(c, "apiName").rfind(prefix, 0) == 0) ++own;
        }
        if (total == 0 || own * 2 < total) continue;
        if (num > best_num) {
            best_num = num;
            best = &s;
        }
    }
    if (!best && err) {
        *err = wanted.empty() ? "Could not auto-detect live TFT set" : "Set not found: " + wanted;
    }
    return best;
}

std::string icon_file_for(const char* kind, const std::string& api) {
    return std::string("icons/") + kind + "/" + lower(api) + ".png";
}

} // namespace

std::string meta_data_dir() {
    return (fs::path(env_or_home("XDG_DATA_HOME", "/.local/share")) / "tft-linux" / "data").string();
}

std::string meta_cache_dir() {
    return (fs::path(env_or_home("XDG_CACHE_HOME", "/.cache")) / "tft-linux" / "cdragon").string();
}

std::string cdragon_asset_url(const std::string& game_path) {
    if (game_path.empty()) return {};
    std::string p = lower(game_path);
    if (p.size() > 4 && (p.compare(p.size() - 4, 4, ".tex") == 0 || p.compare(p.size() - 4, 4, ".dds") == 0)) {
        p.replace(p.size() - 4, 4, ".png");
    }
    return "https://raw.communitydragon.org/latest/game/" + p;
}

int SetData::find_champion(const std::string& q) const {
    return find_by_name(q, champions.size(),
                        [&](size_t i) -> const std::string& { return champions[i].api; },
                        [&](size_t i) -> const std::string& { return champions[i].name; },
                        [&](size_t i) -> const std::string& { return champions[i].name_en; });
}

int SetData::find_trait(const std::string& q) const {
    return find_by_name(q, traits.size(),
                        [&](size_t i) -> const std::string& { return traits[i].api; },
                        [&](size_t i) -> const std::string& { return traits[i].name; },
                        [&](size_t i) -> const std::string& { return traits[i].name_en; });
}

int SetData::find_item(const std::string& q) const {
    return find_by_name(q, items.size(),
                        [&](size_t i) -> const std::string& { return items[i].api; },
                        [&](size_t i) -> const std::string& { return items[i].name; },
                        [&](size_t i) -> const std::string& { return items[i].name_en; });
}

bool build_set_from_cdragon(const std::string& json_primary, const std::string* json_en,
                            const std::string& set_mutator, const std::string& lang,
                            SetData& out, std::string* err) {
    json root = json::parse(json_primary, nullptr, false);
    if (root.is_discarded()) {
        if (err) *err = "Invalid CommunityDragon JSON (" + lang + ")";
        return false;
    }
    json root_en;
    if (json_en) {
        root_en = json::parse(*json_en, nullptr, false);
        if (root_en.is_discarded()) root_en = json();
    }

    const json* set = pick_set_entry(root, set_mutator, err);
    if (!set) return false;

    out = SetData{};
    out.lang = lang;
    out.set_mutator = jstr(*set, "mutator");
    out.set_number = jint(*set, "number");

    // English name lookup tables by apiName
    std::map<std::string, std::string> en_names;
    if (root_en.is_object()) {
        if (const json* en_set = pick_set_entry(root_en, out.set_mutator, nullptr)) {
            for (const char* arr : {"champions", "traits"}) {
                if (en_set->contains(arr) && (*en_set)[arr].is_array()) {
                    for (const auto& e : (*en_set)[arr]) en_names[jstr(e, "apiName")] = jstr(e, "name");
                }
            }
        }
        if (root_en.contains("items") && root_en["items"].is_array()) {
            for (const auto& e : root_en["items"]) en_names[jstr(e, "apiName")] = jstr(e, "name");
        }
    }
    auto en = [&](const std::string& api, const std::string& fallback) {
        auto it = en_names.find(api);
        return (it != en_names.end() && !it->second.empty()) ? it->second : fallback;
    };

    // Champions: shop units only (have traits, cost 1..7). Same display name may appear as
    // variants (e.g. TFT17_MissFortune + TFT17_MissFortune_Xyz): keep the shortest apiName.
    std::map<std::string, size_t> by_name;
    if (set->contains("champions") && (*set)["champions"].is_array()) {
        for (const auto& c : (*set)["champions"]) {
            if (!c.contains("traits") || !c["traits"].is_array() || c["traits"].empty()) continue;
            int cost = jint(c, "cost");
            if (cost < 1 || cost > 7) continue;
            SetChampion ch;
            ch.api = jstr(c, "apiName");
            ch.name = jstr(c, "name");
            if (ch.api.empty() || ch.name.empty()) continue;
            ch.name_en = en(ch.api, ch.name);
            ch.cost = cost;
            for (const auto& t : c["traits"]) {
                if (t.is_string()) ch.traits.push_back(t.get<std::string>());
            }
            std::string tex = jstr(c, "tileIcon");
            if (tex.empty()) tex = jstr(c, "squareIcon");
            ch.icon_url = cdragon_asset_url(tex);
            ch.icon_file = icon_file_for("champions", ch.api);

            std::string key = normalize_for_match(ch.name);
            if (auto it = by_name.find(key); it != by_name.end()) {
                if (ch.api.size() < out.champions[it->second].api.size()) {
                    out.champions[it->second] = std::move(ch);
                }
                continue;
            }
            by_name[key] = out.champions.size();
            out.champions.push_back(std::move(ch));
        }
    }
    std::sort(out.champions.begin(), out.champions.end(), [](const SetChampion& a, const SetChampion& b) {
        return a.cost != b.cost ? a.cost < b.cost : a.name < b.name;
    });

    if (set->contains("traits") && (*set)["traits"].is_array()) {
        for (const auto& t : (*set)["traits"]) {
            SetTrait tr;
            tr.api = jstr(t, "apiName");
            tr.name = jstr(t, "name");
            if (tr.api.empty() || tr.name.empty()) continue;
            tr.name_en = en(tr.api, tr.name);
            if (t.contains("effects") && t["effects"].is_array()) {
                std::set<int> bps;
                for (const auto& e : t["effects"]) {
                    int mn = jint(e, "minUnits");
                    if (mn > 0 && mn < 100) bps.insert(mn);
                }
                tr.breakpoints.assign(bps.begin(), bps.end());
            }
            tr.icon_url = cdragon_asset_url(jstr(t, "icon"));
            tr.icon_file = icon_file_for("traits", tr.api);
            out.traits.push_back(std::move(tr));
        }
    }

    // Completed craftable items (two components), deduplicated by display name
    std::set<std::string> seen_items;
    std::map<std::string, const json*> by_api;
    if (root.contains("items") && root["items"].is_array()) {
        for (const auto& it : root["items"]) by_api[jstr(it, "apiName")] = &it;
    }
    std::map<std::string, int> component_index;
    auto component = [&](const std::string& api) -> int {
        if (auto f = component_index.find(api); f != component_index.end()) return f->second;
        auto e = by_api.find(api);
        if (e == by_api.end()) return -1;
        SetItem c;
        c.api = api;
        c.name = jstr(*e->second, "name");
        if (c.name.empty() || c.name.rfind("tft_item_name", 0) == 0) return -1;
        c.name_en = en(api, c.name);
        c.icon_url = cdragon_asset_url(jstr(*e->second, "icon"));
        c.icon_file = icon_file_for("items", api);
        int idx = static_cast<int>(out.components.size());
        out.components.push_back(std::move(c));
        component_index[api] = idx;
        return idx;
    };
    if (root.contains("items") && root["items"].is_array()) {
        for (const auto& it : root["items"]) {
            std::string api = jstr(it, "apiName");
            if (api.rfind("TFT_Item_", 0) != 0) continue;
            if (!it.contains("composition") || !it["composition"].is_array() || it["composition"].size() != 2) continue;
            SetItem item;
            item.api = api;
            item.name = jstr(it, "name");
            if (item.name.empty() || item.name.rfind("tft_item_name", 0) == 0) continue;
            if (!seen_items.insert(normalize_for_match(item.name)).second) continue;
            item.name_en = en(api, item.name);
            item.icon_url = cdragon_asset_url(jstr(it, "icon"));
            item.icon_file = icon_file_for("items", api);
            for (const auto& part : it["composition"]) {
                if (!part.is_string()) continue;
                int ci = component(part.get<std::string>());
                if (ci >= 0) item.components.push_back(ci);
            }
            if (item.components.size() != 2) item.components.clear();
            out.items.push_back(std::move(item));
        }
    }

    if (out.champions.empty()) {
        if (err) *err = "No shop champions found in " + out.set_mutator;
        return false;
    }
    return true;
}

std::string serialize_set_json(const SetData& d) {
    json j;
    j["set_mutator"] = d.set_mutator;
    j["set_number"] = d.set_number;
    j["lang"] = d.lang;
    j["source"] = "https://raw.communitydragon.org/latest/cdragon/tft/";
    j["champions"] = json::array();
    for (const auto& c : d.champions) {
        j["champions"].push_back({{"api", c.api}, {"name", c.name}, {"name_en", c.name_en},
                                  {"cost", c.cost}, {"traits", c.traits},
                                  {"icon_url", c.icon_url}, {"icon_file", c.icon_file}});
    }
    j["traits"] = json::array();
    for (const auto& t : d.traits) {
        j["traits"].push_back({{"api", t.api}, {"name", t.name}, {"name_en", t.name_en},
                               {"breakpoints", t.breakpoints},
                               {"icon_url", t.icon_url}, {"icon_file", t.icon_file}});
    }
    j["items"] = json::array();
    for (const auto& i : d.items) {
        j["items"].push_back({{"api", i.api}, {"name", i.name}, {"name_en", i.name_en},
                              {"icon_url", i.icon_url}, {"icon_file", i.icon_file}, {"components", i.components}});
    }
    j["components"] = json::array();
    for (const auto& i : d.components) {
        j["components"].push_back({{"api", i.api}, {"name", i.name}, {"name_en", i.name_en},
                                   {"icon_url", i.icon_url}, {"icon_file", i.icon_file}});
    }
    return j.dump(1);
}

bool parse_set_json(const std::string& text, SetData& out, std::string* err) {
    json j = json::parse(text, nullptr, false);
    if (j.is_discarded() || !j.is_object()) {
        if (err) *err = "Invalid set.json";
        return false;
    }
    out = SetData{};
    out.set_mutator = jstr(j, "set_mutator");
    out.set_number = jint(j, "set_number");
    out.lang = j.value("lang", std::string("es_es"));
    for (const auto& c : j.value("champions", json::array())) {
        SetChampion ch;
        ch.api = jstr(c, "api");
        ch.name = jstr(c, "name");
        ch.name_en = jstr(c, "name_en");
        ch.cost = jint(c, "cost", 1);
        if (c.contains("traits") && c["traits"].is_array()) {
            for (const auto& t : c["traits"]) if (t.is_string()) ch.traits.push_back(t.get<std::string>());
        }
        ch.icon_url = jstr(c, "icon_url");
        ch.icon_file = jstr(c, "icon_file");
        if (!ch.api.empty() && !ch.name.empty()) out.champions.push_back(std::move(ch));
    }
    for (const auto& t : j.value("traits", json::array())) {
        SetTrait tr;
        tr.api = jstr(t, "api");
        tr.name = jstr(t, "name");
        tr.name_en = jstr(t, "name_en");
        if (t.contains("breakpoints") && t["breakpoints"].is_array()) {
            for (const auto& b : t["breakpoints"]) if (b.is_number_integer()) tr.breakpoints.push_back(b.get<int>());
        }
        tr.icon_url = jstr(t, "icon_url");
        tr.icon_file = jstr(t, "icon_file");
        out.traits.push_back(std::move(tr));
    }
    for (const auto& i : j.value("items", json::array())) {
        SetItem it;
        it.api = jstr(i, "api");
        it.name = jstr(i, "name");
        it.name_en = jstr(i, "name_en");
        it.icon_url = jstr(i, "icon_url");
        it.icon_file = jstr(i, "icon_file");
        if (i.contains("components") && i["components"].is_array()) {
            for (const auto& c : i["components"]) if (c.is_number_integer()) it.components.push_back(c.get<int>());
        }
        out.items.push_back(std::move(it));
    }
    for (const auto& i : j.value("components", json::array())) {
        SetItem it;
        it.api = jstr(i, "api");
        it.name = jstr(i, "name");
        it.name_en = jstr(i, "name_en");
        it.icon_url = jstr(i, "icon_url");
        it.icon_file = jstr(i, "icon_file");
        out.components.push_back(std::move(it));
    }
    for (auto& it : out.items) {
        for (int c : it.components) {
            if (c < 0 || c >= static_cast<int>(out.components.size())) {
                it.components.clear();
                break;
            }
        }
    }
    if (out.champions.empty()) {
        if (err) *err = "set.json has no champions";
        return false;
    }
    return true;
}

bool load_set_data(SetData& out, std::string* loaded_from, std::string* err) {
    fs::path p = fs::path(meta_data_dir()) / "set.json";
    std::ifstream f(p);
    if (!f) {
        if (err) *err = "No set data at " + p.string() + " (run: tft-linux data update)";
        return false;
    }
    std::stringstream ss;
    ss << f.rdbuf();
    if (!parse_set_json(ss.str(), out, err)) return false;
    if (loaded_from) *loaded_from = p.string();
    return true;
}

std::string learned_champions_path() {
    return (fs::path(meta_data_dir()) / "learned.json").string();
}

namespace {

json read_learned(const std::string& path) {
    std::ifstream in(path);
    if (!in) return json::array();
    try {
        json j = json::parse(in);
        return j.is_array() ? j : json::array();
    } catch (...) {
        return json::array();
    }
}

} // namespace

size_t append_learned_champions(SetData& set, const std::string& path) {
    size_t added = 0;
    for (const auto& e : read_learned(path)) {
        if (!e.is_object() || !e.contains("name") || !e["name"].is_string()) continue;
        std::string name = e["name"].get<std::string>();
        if (name.empty()) continue;
        std::vector<std::string> traits;
        if (e.contains("traits") && e["traits"].is_array()) {
            for (const auto& t : e["traits"]) if (t.is_string()) traits.push_back(t.get<std::string>());
        }
        int cost = (e.contains("cost") && e["cost"].is_number_integer()) ? e["cost"].get<int>() : 0;
        if (int idx = set.find_champion(name); idx >= 0) {
            auto& ch = set.champions[static_cast<size_t>(idx)];
            if (!traits.empty()) ch.traits = traits; // card traits win (TFT Mobile set differs from CDragon)
            if (ch.cost <= 0 && cost > 0) ch.cost = cost;
            continue;
        }
        SetChampion ch;
        ch.api = "learned:" + name;
        ch.name = name;
        ch.cost = cost;
        ch.traits = std::move(traits);
        set.champions.push_back(std::move(ch));
        ++added;
    }
    return added;
}

bool save_learned_champion(const std::string& name, int cost, const std::string& path,
                           const std::vector<std::string>* traits) {
    json arr = read_learned(path);
    std::string key = normalize_for_match(name);
    bool updated = false;
    for (auto& e : arr) {
        if (e.is_object() && e.contains("name") && e["name"].is_string() &&
            normalize_for_match(e["name"].get<std::string>()) == key) {
            if (cost > 0) e["cost"] = cost;
            if (traits && !traits->empty()) e["traits"] = *traits;
            updated = true;
        }
    }
    if (!updated) {
        json e = {{"name", name}, {"cost", cost}};
        if (traits && !traits->empty()) e["traits"] = *traits;
        arr.push_back(std::move(e));
    }
    std::error_code ec;
    fs::create_directories(fs::path(path).parent_path(), ec);
    std::ofstream out(path, std::ios::trunc);
    if (!out) return false;
    out << arr.dump(2) << "\n";
    return static_cast<bool>(out);
}

} // namespace tft
