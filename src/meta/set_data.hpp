#pragma once

#include <string>
#include <vector>

namespace tft {

// Compact, locally cached view of the live TFT set built from CommunityDragon
// (raw.communitydragon.org/latest/cdragon/tft/<lang>.json). Icons are downloaded
// once by `tft-linux data update` into data_dir()/icons/...

struct SetChampion {
    std::string api;     // e.g. "TFT17_Jinx"
    std::string name;    // localized (es_es by default), e.g. "Jinx"
    std::string name_en; // English name, used as an extra OCR match candidate
    int cost = 1;
    std::vector<std::string> traits; // localized trait names
    std::string icon_url;
    std::string icon_file; // relative to data_dir()
};

struct SetTrait {
    std::string api;
    std::string name;
    std::string name_en;
    std::vector<int> breakpoints; // minUnits per tier
    std::string icon_url;
    std::string icon_file;
};

struct SetItem {
    std::string api;
    std::string name;
    std::string name_en;
    std::string icon_url;
    std::string icon_file;
    std::vector<int> components; // indices into SetData::components (empty in old set.json files)
};

struct SetData {
    std::string set_mutator; // e.g. "TFTSet17"
    int set_number = 0;
    std::string lang = "es_es";
    std::vector<SetChampion> champions;
    std::vector<SetTrait> traits;
    std::vector<SetItem> items;
    std::vector<SetItem> components; // basic items (sword, bow...) that completed items are made of

    bool empty() const { return champions.empty(); }

    // Accepts api name, localized or English name (accent/case-insensitive)
    int find_champion(const std::string& any_name) const;
    int find_trait(const std::string& any_name) const;
    int find_item(const std::string& any_name) const;
};

// $XDG_DATA_HOME/tft-linux/data (default ~/.local/share/tft-linux/data)
std::string meta_data_dir();
// $XDG_CACHE_HOME/tft-linux/cdragon (default ~/.cache/tft-linux/cdragon)
std::string meta_cache_dir();

// "assets/characters/x/hud/x_square.tex" -> https://raw.communitydragon.org/latest/game/assets/.../x_square.png
std::string cdragon_asset_url(const std::string& game_path);

// Builds a SetData from the raw CommunityDragon TFT JSON. `json_en` (optional) adds English names.
// When `set_mutator` is empty the live set is auto-detected: the highest "TFTSet<N>" entry whose
// champions mostly use the "TFT<N>_" api prefix (skips revival sets such as Set 10 remix).
bool build_set_from_cdragon(const std::string& json_primary, const std::string* json_en,
                            const std::string& set_mutator, const std::string& lang,
                            SetData& out, std::string* err = nullptr);

std::string serialize_set_json(const SetData& data);
bool parse_set_json(const std::string& text, SetData& out, std::string* err = nullptr);

// Loads meta_data_dir()/set.json
bool load_set_data(SetData& out, std::string* loaded_from = nullptr, std::string* err = nullptr);

// Champion names learned live by the shop OCR (sets CommunityDragon does not publish yet, such as
// TFT Mobile ones). Stored in meta_data_dir()/learned.json as [{"name": "Yunara", "cost": 1}, ...].
std::string learned_champions_path();
// Appends learned names missing from `set` (api "learned:<name>"); returns how many were added
size_t append_learned_champions(SetData& set, const std::string& path = learned_champions_path());
// traits (optional): as printed on the card; they override CommunityDragon traits for that champion
bool save_learned_champion(const std::string& name, int cost, const std::string& path = learned_champions_path(),
                           const std::vector<std::string>* traits = nullptr);

} // namespace tft
