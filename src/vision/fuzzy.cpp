#include "vision/fuzzy.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace tft {

namespace {

// Maps a Latin-1 Supplement code point (U+00C0..U+00FF) to its base ASCII letter.
char fold_latin1(uint32_t cp) {
    static const char* kMap =
        "aaaaaaaceeeeiiii"  // C0..CF  ÀÁÂÃÄÅÆÇÈÉÊËÌÍÎÏ
        "dnooooo*ouuuuyts"  // D0..DF  ÐÑÒÓÔÕÖ×ØÙÚÛÜÝÞß
        "aaaaaaaceeeeiiii"  // E0..EF
        "dnooooo/ouuuuyty"; // F0..FF
    if (cp < 0xC0 || cp > 0xFF) return 0;
    char c = kMap[cp - 0xC0];
    return (c == '*' || c == '/') ? 0 : c;
}

} // namespace

std::string normalize_for_match(const std::string& s) {
    std::string out;
    out.reserve(s.size());
    for (size_t i = 0; i < s.size();) {
        unsigned char c = static_cast<unsigned char>(s[i]);
        if (c < 0x80) {
            if (c >= 'A' && c <= 'Z') out.push_back(static_cast<char>(c - 'A' + 'a'));
            else if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9')) out.push_back(static_cast<char>(c));
            ++i;
            continue;
        }
        // Decode a UTF-8 sequence
        uint32_t cp = 0;
        size_t len = 1;
        if ((c & 0xE0) == 0xC0) { cp = c & 0x1F; len = 2; }
        else if ((c & 0xF0) == 0xE0) { cp = c & 0x0F; len = 3; }
        else if ((c & 0xF8) == 0xF0) { cp = c & 0x07; len = 4; }
        else { ++i; continue; }
        if (i + len > s.size()) break;
        for (size_t k = 1; k < len; ++k) cp = (cp << 6) | (static_cast<unsigned char>(s[i + k]) & 0x3F);
        if (char f = fold_latin1(cp)) out.push_back(f);
        i += len;
    }
    return out;
}

size_t levenshtein(const std::string& a, const std::string& b) {
    std::vector<size_t> prev(b.size() + 1), cur(b.size() + 1);
    for (size_t j = 0; j <= b.size(); ++j) prev[j] = j;
    for (size_t i = 1; i <= a.size(); ++i) {
        cur[0] = i;
        for (size_t j = 1; j <= b.size(); ++j) {
            size_t sub = prev[j - 1] + (a[i - 1] == b[j - 1] ? 0 : 1);
            cur[j] = std::min({prev[j] + 1, cur[j - 1] + 1, sub});
        }
        std::swap(prev, cur);
    }
    return prev[b.size()];
}

void NameMatcher::add(int index, const std::string& spelling) {
    std::string n = normalize_for_match(spelling);
    if (n.empty()) return;
    for (const auto& e : entries_) {
        if (e.index == index && e.norm == n) return;
    }
    entries_.push_back({index, std::move(n)});
}

NameMatch NameMatcher::match(const std::string& ocr_text, double min_score) const {
    NameMatch best;
    std::string t = normalize_for_match(ocr_text);
    if (t.size() < 2) return best;

    size_t best_len = 0;
    for (const auto& e : entries_) {
        const size_t n = e.norm.size();
        double score = 0.0;
        // Slide windows of length n-1..n+1 over the OCR text (whole text if shorter)
        size_t lo = (n > 1) ? n - 1 : n;
        size_t hi = n + 1;
        if (t.size() <= lo) {
            score = 1.0 - static_cast<double>(levenshtein(t, e.norm)) / static_cast<double>(std::max(n, t.size()));
        } else {
            for (size_t w = lo; w <= hi && w <= t.size(); ++w) {
                for (size_t start = 0; start + w <= t.size(); ++start) {
                    size_t d = levenshtein(t.substr(start, w), e.norm);
                    double s = 1.0 - static_cast<double>(d) / static_cast<double>(n);
                    score = std::max(score, s);
                }
            }
        }
        // Very short names (Zed, Jax, Vex, Zoe) need an exact hit to avoid matching noise
        if (n <= 3 && score < 0.999) continue;
        if (n <= 5 && score < 0.79) continue;
        // Prefer higher score; on ties prefer the longer (more specific) name
        if (score > best.score + 1e-9 || (std::abs(score - best.score) < 1e-9 && n > best_len)) {
            best.score = score;
            best.index = e.index;
            best_len = n;
        }
    }
    if (best.score < min_score) return NameMatch{};
    return best;
}

} // namespace tft
