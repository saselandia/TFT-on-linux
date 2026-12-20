// `tft-linux data update|status`: fetches the live TFT set from CommunityDragon and caches a
// compact set.json + champion/trait/item icons locally. Riot assets are never committed to git.

#include "meta/data_cmd.hpp"

#include "adb.hpp"
#include "log.hpp"
#include "meta/comps.hpp"
#include "meta/comps_update.hpp"

#include <cstdlib>
#include "meta/set_data.hpp"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <sstream>

namespace fs = std::filesystem;

namespace tft {

namespace {

constexpr const char* kCdragonTftBase = "https://raw.communitydragon.org/latest/cdragon/tft/";

bool read_file(const fs::path& p, std::string& out) {
    std::ifstream f(p, std::ios::binary);
    if (!f) return false;
    std::stringstream ss;
    ss << f.rdbuf();
    out = ss.str();
    return true;
}

bool fetch_json(const std::string& lang, bool force, fs::path& out_path) {
    out_path = fs::path(meta_cache_dir()) / (lang + ".json");
    std::error_code ec;
    if (!force && fs::is_regular_file(out_path, ec)) {
        auto age = fs::file_time_type::clock::now() - fs::last_write_time(out_path, ec);
        if (!ec && age < std::chrono::hours(12)) {
            LOGI("data", "Using cached %s (< 12h old)", out_path.c_str());
            return true;
        }
    }
    fs::path tmp = out_path;
    tmp += ".part";
    std::string url = std::string(kCdragonTftBase) + lang + ".json";
    LOGI("data", "Downloading %s ...", url.c_str());
    auto r = run_process({"curl", "-fsSL", "--retry", "3", "--connect-timeout", "15",
                          "--compressed", "-o", tmp.string(), url});
    if (r.exit_code != 0) {
        LOGE("data", "Download failed: %s", r.stderr_str.c_str());
        fs::remove(tmp, ec);
        return false;
    }
    fs::rename(tmp, out_path, ec);
    return !ec;
}

// Downloads every missing icon in one curl process using --parallel
size_t fetch_icons(const SetData& set, bool force, size_t& missing_after) {
    fs::path base = meta_data_dir();
    std::vector<std::string> args = {"curl", "-sSL", "--retry", "2", "--connect-timeout", "15",
                                     "--parallel", "--parallel-max", "8", "--create-dirs", "-f"};
    size_t queued = 0;
    std::error_code ec;
    auto queue = [&](const std::string& url, const std::string& rel) {
        if (url.empty() || rel.empty()) return;
        fs::path dst = base / rel;
        if (!force && fs::is_regular_file(dst, ec) && fs::file_size(dst, ec) > 0) return;
        args.push_back("-o");
        args.push_back(dst.string());
        args.push_back(url);
        ++queued;
    };
    for (const auto& c : set.champions) queue(c.icon_url, c.icon_file);
    for (const auto& t : set.traits) queue(t.icon_url, t.icon_file);
    for (const auto& i : set.items) queue(i.icon_url, i.icon_file);
    for (const auto& i : set.components) queue(i.icon_url, i.icon_file);

    if (queued > 0) {
        LOGI("data", "Downloading %zu icons from CommunityDragon...", queued);
        auto r = run_process(args);
        if (r.exit_code != 0) LOGW("data", "Some icons failed to download (curl exit %d)", r.exit_code);
    }
    missing_after = 0;
    auto check = [&](const std::string& rel) {
        if (!rel.empty() && !fs::is_regular_file(base / rel, ec)) ++missing_after;
    };
    for (const auto& c : set.champions) check(c.icon_file);
    for (const auto& t : set.traits) check(t.icon_file);
    for (const auto& i : set.items) check(i.icon_file);
    return queued;
}

int data_status() {
    SetData set;
    std::string from, err;
    if (!load_set_data(set, &from, &err)) {
        std::printf("Set data: not installed\n  %s\n", err.c_str());
        return 1;
    }
    std::printf("Set data: %s (lang %s)\n  file: %s\n  champions: %zu  traits: %zu  items: %zu\n",
                set.set_mutator.c_str(), set.lang.c_str(), from.c_str(),
                set.champions.size(), set.traits.size(), set.items.size());
    std::vector<std::string> warnings;
    auto comps = load_comps(set, &warnings);
    std::printf("Comps: %zu loaded\n", comps.size());
    for (const auto& c : comps) {
        std::printf("  [%s] %s  (%zu units) <- %s\n", c.tier.empty() ? "-" : c.tier.c_str(),
                    c.name.c_str(), c.units.size(), c.source_file.c_str());
    }
    for (const auto& w : warnings) std::printf("  warning: %s\n", w.c_str());
    std::printf("Comp search dirs:\n");
    for (const auto& d : comp_search_dirs()) std::printf("  %s\n", d.c_str());
    return 0;
}

int data_update(const AppConfig& cfg) {
    std::error_code ec;
    fs::create_directories(meta_cache_dir(), ec);
    fs::create_directories(meta_data_dir(), ec);

    const std::string lang = cfg.data_lang.empty() ? "es_es" : cfg.data_lang;
    fs::path primary_path, en_path;
    if (!fetch_json(lang, cfg.setup_force, primary_path)) return 1;
    bool have_en = (lang == "en_us") || fetch_json("en_us", cfg.setup_force, en_path);

    std::string primary, en;
    if (!read_file(primary_path, primary)) {
        LOGE("data", "Cannot read %s", primary_path.c_str());
        return 1;
    }
    if (have_en && lang != "en_us") read_file(en_path, en);

    SetData set;
    std::string err;
    if (!build_set_from_cdragon(primary, en.empty() ? nullptr : &en, cfg.set_mutator, lang, set, &err)) {
        LOGE("data", "%s", err.c_str());
        return 1;
    }
    fs::path out = fs::path(meta_data_dir()) / "set.json";
    {
        std::ofstream f(out);
        f << serialize_set_json(set);
    }
    LOGI("data", "Saved %s: %s, %zu champions, %zu traits, %zu items",
         out.c_str(), set.set_mutator.c_str(), set.champions.size(), set.traits.size(), set.items.size());

    if (!cfg.data_no_icons) {
        size_t missing = 0;
        size_t queued = fetch_icons(set, cfg.setup_force, missing);
        LOGI("data", "Icons: %zu downloaded, %zu missing", queued - std::min(queued, missing), missing);
    }
    std::printf("OK: %s listo en %s\n", set.set_mutator.c_str(), meta_data_dir().c_str());
    return 0;
}

} // namespace

int run_data_cmd(const AppConfig& cfg) {
    if (cfg.data_action == "comps" || cfg.data_action == "update") {
        const char* env = std::getenv("TFT_LINUX_COMPS_URL");
        std::string url = (env && *env) ? env : kDefaultCompsUrl;
        std::string msg;
        bool ok = update_comps_from_url(url, &msg);
        std::printf("%s\n", msg.c_str());
        if (cfg.data_action == "comps") return ok ? 0 : 1;
    }
    if (cfg.data_action == "update") return data_update(cfg);
    return data_status();
}

} // namespace tft
