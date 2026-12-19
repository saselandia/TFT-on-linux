#pragma once

#include "vision/fuzzy.hpp"

#include <string>
#include <vector>

namespace tft {

// Augment tier list (S/A/B/C) from data/augments/*.json:
// { "augments": [ { "en": "Portable Forge", "es": "Forja Portátil", "tier": "S" }, ... ] }
struct AugmentTier {
    std::string en;
    std::string es;
    std::string tier;
    const std::string& display() const { return es.empty() ? en : es; }
};

std::vector<std::string> augment_search_dirs();
bool parse_augments_json(const std::string& text, std::vector<AugmentTier>& out, std::string* err = nullptr);
std::vector<AugmentTier> load_augment_tiers();
// Candidate index = position in `tiers`; both Spanish and English spellings are added
NameMatcher build_augment_matcher(const std::vector<AugmentTier>& tiers);

} // namespace tft
