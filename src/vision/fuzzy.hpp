#pragma once

#include <string>
#include <vector>

namespace tft {

// Lowercase, strip Latin accents (á->a, ñ->n, ç->c...), keep [a-z0-9], drop everything else.
// "Nunu y Willump" -> "nunuywillump", "Kai'Sa" -> "kaisa".
std::string normalize_for_match(const std::string& utf8);

size_t levenshtein(const std::string& a, const std::string& b);

struct NameMatch {
    int index = -1;      // index into the candidate list passed to NameMatcher
    double score = 0.0;  // 0..1 (1 = exact)
};

// Fuzzy matcher for noisy single-line OCR output against a fixed name list.
// Each candidate may have several spellings (localized + English).
class NameMatcher {
public:
    void clear() { entries_.clear(); }
    void add(int index, const std::string& spelling);
    bool empty() const { return entries_.empty(); }

    // Compares every spelling against the best-aligned window of the OCR text, so stray
    // glyphs (gold coin read as "@", cost digit, borders) around the name do not hurt.
    NameMatch match(const std::string& ocr_text, double min_score = 0.72) const;

private:
    struct Entry {
        int index;
        std::string norm;
    };
    std::vector<Entry> entries_;
};

} // namespace tft
