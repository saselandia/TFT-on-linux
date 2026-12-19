#pragma once

#include <string>

namespace tft {

// Meta auto-update (Phase 3): comp files are plain JSON in the public repository, refreshed with
// each patch. They are downloaded (never scraped from tier-list sites) into
// ~/.local/share/tft-linux/comps/, validated with parse_comps_json and only then replace the copy.
constexpr const char* kDefaultCompsUrl =
    "https://raw.githubusercontent.com/saselandia/TFT-on-linux/main/data/comps/set19-meta.json";

std::string user_comps_dir(); // $XDG_DATA_HOME/tft-linux/comps

// Downloads `url` and installs it as user_comps_dir()/<file name>. Returns false (and keeps the
// existing file) on network or JSON errors. `msg` gets a one-line summary.
bool update_comps_from_url(const std::string& url, std::string* msg = nullptr);

// True when the installed copy of `url` is missing or older than `max_age_hours`
bool comps_update_due(const std::string& url, double max_age_hours = 24.0);

// Fire-and-forget background refresh used at startup (new comps apply on the next launch)
void maybe_update_comps_in_background(const std::string& url = kDefaultCompsUrl);

} // namespace tft
