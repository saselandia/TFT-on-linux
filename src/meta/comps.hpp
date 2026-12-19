#pragma once

#include "meta/set_data.hpp"

#include <string>
#include <vector>

namespace tft {

// Team composition loaded from local JSON (no scraping): ~/.config/tft-linux/comps/*.json,
// ./data/comps, ~/.local/share/tft-linux/comps, /usr/{local/,}share/tft-linux/comps.
//
// {
//   "name": "Estrella oscura + Francotiradores", "tier": "A", "set": "TFTSet17",
//   "notes": "Texto libre", "early": ["Lissandra", "Cho'Gath"],
//   "units": [ { "name": "Jhin", "carry": true, "items": ["Filo infinito"], "position": "Esquina trasera" } ],
//   "traits": [ { "name": "Estrella oscura", "count": 6 } ]
// }
// A file may hold one comp object or { "comps": [ ... ] }. Names may be localized,
// English or apiName; they are resolved against SetData (accent/case-insensitive).

struct CompUnit {
    std::string name;
    int champion = -1; // resolved index into SetData::champions
    bool carry = false;
    std::vector<std::string> items;
    std::vector<int> item_ids; // resolved (-1 when unknown, text is still shown)
    std::string position;
};

struct CompTrait {
    std::string name;
    int trait = -1;
    int count = 0;
};

struct Comp {
    std::string name;
    std::string tier;
    std::string set;
    std::string notes;
    std::string source_file;
    std::vector<CompUnit> units;
    std::vector<CompTrait> traits;
    std::vector<std::string> early;
    std::vector<int> early_ids;

    // True when champion index `c` is part of this comp (core, carry or early)
    bool wants(int champion) const;
    bool is_carry(int champion) const;
};

std::vector<std::string> comp_search_dirs();
bool parse_comps_json(const std::string& text, std::vector<Comp>& out, std::string* err = nullptr);
void resolve_comps(std::vector<Comp>& comps, const SetData& set);

// Loads all comps; comps tagged with another "set" than `set.set_mutator` are skipped.
std::vector<Comp> load_comps(const SetData& set, std::vector<std::string>* warnings = nullptr);

// Correct spellings of the live set's traits: every comp file's optional top-level
// "known_traits": [...] plus the trait names used inside comps. Used to fix OCR'd card traits.
std::vector<std::string> load_known_traits();

} // namespace tft
