#include "meta/augments.hpp"

#include "meta/comps.hpp"

#include <nlohmann/json.hpp>

#include <filesystem>
#include <fstream>
#include <set>
#include <sstream>

namespace fs = std::filesystem;

namespace tft {

std::vector<std::string> augment_search_dirs() {
    std::vector<std::string> dirs;
    for (const auto& d : comp_search_dirs()) {
        fs::path p(d);
        if (p.filename() == "comps") dirs.push_back((p.parent_path() / "augments").string());
    }
    return dirs;
}

bool parse_augments_json(const std::string& text, std::vector<AugmentTier>& out, std::string* err) {
    try {
        nlohmann::json j = nlohmann::json::parse(text);
        const nlohmann::json* arr = j.is_object() && j.contains("augments") ? &j["augments"] : &j;
        if (!arr->is_array()) {
            if (err) *err = "expected an \"augments\" array";
            return false;
        }
        for (const auto& a : *arr) {
            if (!a.is_object() || !a.contains("tier") || !a["tier"].is_string()) continue;
            AugmentTier t;
            if (a.contains("en") && a["en"].is_string()) t.en = a["en"].get<std::string>();
            if (a.contains("es") && a["es"].is_string()) t.es = a["es"].get<std::string>();
            t.tier = a["tier"].get<std::string>();
            if (!t.en.empty() || !t.es.empty()) out.push_back(std::move(t));
        }
        return true;
    } catch (const std::exception& e) {
        if (err) *err = e.what();
        return false;
    }
}

std::vector<AugmentTier> load_augment_tiers() {
    std::vector<AugmentTier> all;
    std::set<std::string> seen_files;
    std::error_code ec;
    for (const auto& dir : augment_search_dirs()) {
        if (!fs::is_directory(dir, ec)) continue;
        for (const auto& e : fs::directory_iterator(dir, ec)) {
            if (!e.is_regular_file(ec) || e.path().extension() != ".json") continue;
            if (!seen_files.insert(e.path().filename().string()).second) continue;
            std::ifstream in(e.path());
            std::stringstream ss;
            ss << in.rdbuf();
            parse_augments_json(ss.str(), all);
        }
    }
    return all;
}

NameMatcher build_augment_matcher(const std::vector<AugmentTier>& tiers) {
    NameMatcher m;
    for (size_t i = 0; i < tiers.size(); ++i) {
        if (!tiers[i].es.empty()) m.add(static_cast<int>(i), tiers[i].es);
        if (!tiers[i].en.empty()) m.add(static_cast<int>(i), tiers[i].en);
    }
    return m;
}

} // namespace tft
