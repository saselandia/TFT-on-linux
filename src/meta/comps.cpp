#include "meta/comps.hpp"

#include "adb.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <set>
#include <sstream>

namespace fs = std::filesystem;
using nlohmann::json;

namespace tft {

namespace {

std::string jstr(const json& j, const char* k) {
    auto it = j.find(k);
    return (it != j.end() && it->is_string()) ? it->get<std::string>() : std::string{};
}

std::vector<std::string> jstr_list(const json& j, const char* k) {
    std::vector<std::string> out;
    auto it = j.find(k);
    if (it == j.end() || !it->is_array()) return out;
    for (const auto& v : *it) if (v.is_string()) out.push_back(v.get<std::string>());
    return out;
}

bool parse_one(const json& j, Comp& c) {
    if (!j.is_object()) return false;
    c.name = jstr(j, "name");
    if (c.name.empty()) return false;
    c.tier = jstr(j, "tier");
    c.set = jstr(j, "set");
    c.notes = jstr(j, "notes");
    c.early = jstr_list(j, "early");
    if (auto it = j.find("units"); it != j.end() && it->is_array()) {
        for (const auto& u : *it) {
            CompUnit cu;
            if (u.is_string()) {
                cu.name = u.get<std::string>();
            } else if (u.is_object()) {
                cu.name = jstr(u, "name");
                if (auto c = u.find("carry"); c != u.end() && c->is_boolean()) cu.carry = c->get<bool>();
                cu.items = jstr_list(u, "items");
                cu.position = jstr(u, "position");
            }
            if (!cu.name.empty()) c.units.push_back(std::move(cu));
        }
    }
    if (auto it = j.find("traits"); it != j.end() && it->is_array()) {
        for (const auto& t : *it) {
            CompTrait ct;
            if (t.is_string()) {
                ct.name = t.get<std::string>();
            } else if (t.is_object()) {
                ct.name = jstr(t, "name");
                if (auto n = t.find("count"); n != t.end() && n->is_number()) ct.count = static_cast<int>(n->get<double>());
            }
            if (!ct.name.empty()) c.traits.push_back(std::move(ct));
        }
    }
    return !c.units.empty();
}

} // namespace

bool Comp::wants(int champion) const {
    if (champion < 0) return false;
    for (const auto& u : units) if (u.champion == champion) return true;
    return std::find(early_ids.begin(), early_ids.end(), champion) != early_ids.end();
}

bool Comp::is_carry(int champion) const {
    if (champion < 0) return false;
    for (const auto& u : units) if (u.champion == champion && u.carry) return true;
    return false;
}

std::vector<std::string> comp_search_dirs() {
    return {
        (fs::path(xdg_config_dir()) / "comps").string(),
        "data/comps",
        (fs::path(xdg_data_dir()) / "comps").string(),
        (fs::path(system_data_dir()) / "tft-linux" / "comps").string(),
        "/usr/local/share/tft-linux/comps",
        "/usr/share/tft-linux/comps",
    };
}

bool parse_comps_json(const std::string& text, std::vector<Comp>& out, std::string* err) {
    json j = json::parse(text, nullptr, false);
    if (j.is_discarded()) {
        if (err) *err = "invalid JSON";
        return false;
    }
    size_t before = out.size();
    if (j.is_object() && j.contains("comps") && j["comps"].is_array()) {
        for (const auto& e : j["comps"]) {
            Comp c;
            if (parse_one(e, c)) out.push_back(std::move(c));
        }
    } else if (j.is_array()) {
        for (const auto& e : j) {
            Comp c;
            if (parse_one(e, c)) out.push_back(std::move(c));
        }
    } else {
        Comp c;
        if (parse_one(j, c)) out.push_back(std::move(c));
    }
    if (out.size() == before) {
        if (err) *err = "no valid comps (each needs \"name\" and \"units\")";
        return false;
    }
    return true;
}

void resolve_comps(std::vector<Comp>& comps, const SetData& set) {
    for (auto& c : comps) {
        for (auto& u : c.units) {
            u.champion = set.find_champion(u.name);
            u.item_ids.clear();
            for (const auto& it : u.items) u.item_ids.push_back(set.find_item(it));
        }
        for (auto& t : c.traits) t.trait = set.find_trait(t.name);
        c.early_ids.clear();
        for (const auto& e : c.early) c.early_ids.push_back(set.find_champion(e));
    }
}

std::vector<Comp> load_comps(const SetData& set, std::vector<std::string>* warnings) {
    std::vector<Comp> all;
    std::set<std::string> seen_files; // a user file overrides a shipped one with the same name
    std::error_code ec;
    for (const auto& dir : comp_search_dirs()) {
        if (!fs::is_directory(dir, ec)) continue;
        std::vector<fs::path> files;
        for (const auto& e : fs::directory_iterator(dir, ec)) {
            if (e.is_regular_file(ec) && e.path().extension() == ".json") files.push_back(e.path());
        }
        std::sort(files.begin(), files.end());
        for (const auto& f : files) {
            if (!seen_files.insert(f.filename().string()).second) continue;
            std::ifstream in(f);
            std::stringstream ss;
            ss << in.rdbuf();
            std::vector<Comp> parsed;
            std::string err;
            if (!parse_comps_json(ss.str(), parsed, &err)) {
                if (warnings) warnings->push_back(f.string() + ": " + err);
                continue;
            }
            for (auto& c : parsed) {
                if (!c.set.empty() && !set.set_mutator.empty() && c.set != set.set_mutator) continue;
                c.source_file = f.string();
                all.push_back(std::move(c));
            }
        }
    }
    resolve_comps(all, set);
    if (warnings) {
        for (const auto& c : all) {
            for (const auto& u : c.units) {
                if (u.champion < 0) warnings->push_back(c.name + ": unidad desconocida '" + u.name + "'");
            }
        }
    }
    return all;
}

std::vector<std::string> load_known_traits() {
    std::vector<std::string> out;
    std::set<std::string> seen;
    auto add = [&](const std::string& n) {
        if (!n.empty() && seen.insert(n).second) out.push_back(n);
    };
    std::error_code ec;
    for (const auto& dir : comp_search_dirs()) {
        if (!fs::is_directory(dir, ec)) continue;
        for (const auto& e : fs::directory_iterator(dir, ec)) {
            if (!e.is_regular_file(ec) || e.path().extension() != ".json") continue;
            std::ifstream in(e.path());
            try {
                nlohmann::json j = nlohmann::json::parse(in);
                if (j.is_object() && j.contains("known_traits") && j["known_traits"].is_array()) {
                    for (const auto& t : j["known_traits"]) if (t.is_string()) add(t.get<std::string>());
                }
                const nlohmann::json* arr = j.is_object() && j.contains("comps") ? &j["comps"] : &j;
                if (arr->is_array()) {
                    for (const auto& c : *arr) {
                        if (!c.is_object() || !c.contains("traits") || !c["traits"].is_array()) continue;
                        for (const auto& t : c["traits"]) {
                            if (t.is_object() && t.contains("name") && t["name"].is_string()) add(t["name"].get<std::string>());
                        }
                    }
                }
            } catch (...) {
            }
        }
    }
    return out;
}

} // namespace tft
