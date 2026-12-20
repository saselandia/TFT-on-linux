#include "vision/shop_reader.hpp"

#include "log.hpp"

#include <cctype>
#include <cmath>

namespace tft {

namespace {

constexpr double kSampleIntervalSec = 0.12;
constexpr double kStatsIntervalSec = 0.5;
constexpr double kStableDistance = 3.0;  // strip stopped animating
constexpr double kChangedDistance = 7.0; // strip differs from last OCR'd content
constexpr int kLearnSightings = 2;       // clean reads before an unknown name becomes a champion
constexpr const char* kDigits = "0123456789/-";

int to_int(const std::string& s) {
    try {
        return std::stoi(s);
    } catch (...) {
        return -1;
    }
}

} // namespace

NameMatcher build_champion_matcher(const SetData& set) {
    NameMatcher m;
    for (size_t i = 0; i < set.champions.size(); ++i) {
        m.add(static_cast<int>(i), set.champions[i].name);
        if (!set.champions[i].name_en.empty()) m.add(static_cast<int>(i), set.champions[i].name_en);
    }
    return m;
}

bool plausible_champion_name(const std::string& raw, int confidence) {
    if (confidence < 88 || raw.empty()) return false;
    if (!std::isupper(static_cast<unsigned char>(raw[0]))) return false;
    int words = 1;
    for (size_t i = 0; i < raw.size(); ++i) {
        unsigned char c = static_cast<unsigned char>(raw[i]);
        if (c >= 0x80) continue; // accented letters (UTF-8 continuation/lead bytes)
        if (std::isalpha(c) || c == '\'' || c == '.') continue;
        if (c == ' ') {
            if (i + 1 >= raw.size() || raw[i + 1] == ' ') return false;
            ++words;
            continue;
        }
        return false; // digits, punctuation, OCR garbage
    }
    std::string n = normalize_for_match(raw);
    return words <= 3 && n.size() >= 3 && n.size() <= 16;
}

bool is_blank_banner(const GrayImage& crop) {
    if (crop.empty()) return false;
    double sum = 0, sq = 0;
    for (uint8_t v : crop.px) {
        sum += v;
        sq += static_cast<double>(v) * v;
    }
    double n = static_cast<double>(crop.px.size());
    double mean = sum / n;
    double sd = std::sqrt(std::max(0.0, sq / n - mean * mean));
    return mean < 28.0 && sd < 16.0;
}

int parse_counter(const std::string& text, int& a, int& b) {
    a = b = -1;
    std::string cur;
    int found = 0;
    auto flush = [&] {
        if (cur.empty() || found >= 2) return;
        int v = to_int(cur);
        if (v >= 0) (found == 0 ? a : b) = v, ++found;
        cur.clear();
    };
    for (char c : text) {
        if (std::isdigit(static_cast<unsigned char>(c))) cur += c;
        else flush();
    }
    flush();
    return found;
}

ShopSlotReading read_shop_slot(OcrEngine& ocr, const NameMatcher& matcher, const GrayImage& crop,
                               GrayImage* prepared_out) {
    ShopSlotReading r;
    r.blank = is_blank_banner(crop);
    if (r.blank) return r;
    GrayImage prep = prepare_for_ocr(crop);
    r.raw = ocr.read_line(prep, &r.confidence);
    NameMatch m = matcher.match(r.raw);
    r.champion = m.index;
    r.score = m.score;
    if (prepared_out) *prepared_out = std::move(prep);
    return r;
}

int read_cost(OcrEngine& digits, const GrayImage& crop) {
    if (crop.empty() || is_blank_banner(crop)) return 0;
    int conf = 0;
    std::string t = digits.read_line(prepare_for_ocr(crop, 64, 180), &conf);
    int a, b;
    if (conf < 45 || parse_counter(t, a, b) != 1) return 0;
    return (a >= 1 && a <= 7) ? a : 0;
}

bool read_stat_region(OcrEngine& digits, const std::string& id, const GrayImage& crop, HudStats& st,
                      std::string* raw_out) {
    if (crop.empty()) return false;
    int conf = 0;
    int fixed_thr = (id == "gold" || id == "xp") ? 165 : -1;
    std::string t = digits.read_line(prepare_for_ocr(crop, 64, fixed_thr), &conf);
    if (raw_out) *raw_out = t;
    int min_conf = (id == "gold" || id == "level" || id == "streak") ? 15 : 55;
    if (conf < min_conf) return false;
    int a, b;
    int n = parse_counter(t, a, b);
    if (id == "gold" && n == 1 && a <= 999) {
        st.gold = a;
    } else if (id == "level" && n == 1 && a >= 1 && a <= 10) {
        st.level = a;
    } else if (id == "xp" && n == 2 && b > 0 && b <= 200 && a <= b) {
        st.xp = a;
        st.xp_max = b;
    } else if (id == "round" && n == 2 && a >= 1 && a <= 9 && b >= 1 && b <= 7) {
        st.stage = a;
        st.round = b;
    } else if (id == "streak" && n == 1 && a <= 30) {
        st.streak = a;
    } else {
        return false;
    }
    return true;
}

namespace {

// Decodes one UTF-8 code point at s[i]; returns its byte length (1 on invalid input)
size_t utf8_next(const std::string& s, size_t i, uint32_t& cp) {
    unsigned char c = static_cast<unsigned char>(s[i]);
    size_t len = c < 0x80 ? 1 : (c >> 5) == 0x6 ? 2 : (c >> 4) == 0xE ? 3 : (c >> 3) == 0x1E ? 4 : 1;
    if (i + len > s.size()) len = 1;
    cp = len == 1 ? c : c & (0xFF >> (len + 1));
    for (size_t k = 1; k < len; ++k) cp = (cp << 6) | (static_cast<unsigned char>(s[i + k]) & 0x3F);
    return len;
}

bool is_word_cp(uint32_t cp) {
    return (cp < 0x80 && std::isalnum(static_cast<int>(cp))) || (cp >= 0xC0 && cp <= 0x24F && cp != 0xD7 && cp != 0xF7);
}

// Drops leading/trailing punctuation glued to a word by OCR: "Spark»" -> "Spark", "player." -> "player"
std::string trim_token(const std::string& tok) {
    std::vector<std::pair<size_t, size_t>> cps; // (offset, len)
    for (size_t k = 0; k < tok.size();) {
        uint32_t cp;
        size_t len = utf8_next(tok, k, cp);
        cps.emplace_back(k, len);
        k += len;
    }
    size_t b = 0, e = cps.size();
    auto word_at = [&](size_t idx) {
        uint32_t cp;
        utf8_next(tok, cps[idx].first, cp);
        return is_word_cp(cp);
    };
    while (b < e && !word_at(b)) ++b;
    while (e > b && !word_at(e - 1)) --e;
    if (b >= e) return {};
    return tok.substr(cps[b].first, cps[e - 1].first + cps[e - 1].second - cps[b].first);
}

} // namespace

std::string clean_trait_line(const std::string& raw, int confidence) {
    if (confidence < 25) return {};
    // Split on spaces; keep leading tokens that are real words, stop at the first garbage token
    std::vector<std::string> kept;
    size_t i = 0;
    while (i < raw.size()) {
        while (i < raw.size() && raw[i] == ' ') ++i;
        size_t j = raw.find(' ', i);
        if (j == std::string::npos) j = raw.size();
        std::string tok = trim_token(raw.substr(i, j - i));
        i = j;
        if (tok.empty()) continue;
        int letters = 0;
        bool bad = false;
        for (size_t k = 0; k < tok.size();) {
            uint32_t cp = 0;
            size_t len = utf8_next(tok, k, cp);
            if (cp < 0x80 && std::isalpha(static_cast<int>(cp))) ++letters;
            else if (cp >= 0xC0 && cp <= 0x24F && cp != 0xD7 && cp != 0xF7) ++letters; // Latin letters (á, ñ...)
            else if (cp != '/' && cp != '-' && cp != '\'') bad = true;
            k += len;
        }
        if (bad || letters < 2 || (!kept.empty() && letters < 3)) break;
        kept.push_back(tok);
    }
    if (kept.empty()) return {};
    std::string out;
    for (const auto& k : kept) out += (out.empty() ? "" : " ") + k;
    // "K/DA": the slash is often read as I / l / 1 / |
    if (out.size() == 4 && std::isupper(static_cast<unsigned char>(out[0])) && std::isupper(static_cast<unsigned char>(out[2])) &&
        (out[1] == 'I' || out[1] == 'l' || out[1] == '1' || out[1] == '|')) {
        out[1] = '/';
    }
    if (out[0] == 'l' && out.size() > 1 && std::islower(static_cast<unsigned char>(out[1]))) out[0] = 'I'; // l/I
    if (!std::isupper(static_cast<unsigned char>(out[0]))) return {};
    std::string n = normalize_for_match(out);
    return (n.size() >= 3 && n.size() <= 20) ? out : std::string{};
}

std::vector<std::string> read_card_traits(OcrEngine& ocr, const std::array<GrayImage, 3>& lines) {
    std::vector<std::string> out;
    for (const auto& crop : lines) {
        if (crop.empty()) continue;
        int conf = 0;
        // Low-res streams (720p): upscaling blurs the white strokes, so binarize a bit lower
        int thr = crop.h < 32 ? 160 : 200;
        std::string raw = ocr.read_line(prepare_for_ocr(crop, 64, thr), &conf);
        std::string t = clean_trait_line(raw, conf);
        LOGD("vision", "trait line '%s' (conf %d) -> '%s'", raw.c_str(), conf, t.c_str());
        if (!t.empty()) out.push_back(t);
    }
    return out;
}

std::vector<AugmentHit> find_augments(OcrEngine& ocr, const NameMatcher& matcher,
                                      const std::vector<AugmentTier>& tiers, const GrayImage& band,
                                      const NormRect& br) {
    std::vector<AugmentHit> hits;
    if (band.empty() || matcher.empty()) return hits;
    // Binarize bright white augment titles on dark cards to crisp black-on-white
    // while keeping exact band.w x band.h dimensions so bounding boxes map 1:1.
    GrayImage bin;
    bin.w = band.w;
    bin.h = band.h;
    bin.px.resize(band.px.size());
    for (size_t i = 0; i < band.px.size(); ++i) {
        bin.px[i] = (band.px[i] > 180) ? 0 : 255;
    }
    auto lines = ocr.read_sparse_lines(bin);
    auto to_hit = [&](int idx, int x, int y, int w, int h) {
        AugmentHit a;
        a.name = tiers[static_cast<size_t>(idx)].display();
        a.tier = tiers[static_cast<size_t>(idx)].tier;
        a.x = br.x + br.w * x / band.w;
        a.y = br.y + br.h * y / band.h;
        a.w = br.w * w / band.w;
        a.h = br.h * h / band.h;
        return a;
    };
    std::vector<bool> used(lines.size(), false);
    for (size_t i = 0; i < lines.size(); ++i) {
        if (used[i] || normalize_for_match(lines[i].text).size() < 4) continue;
        // Skip description sentences below the card title band or containing sentence breaks
        if (lines[i].y > static_cast<int>(band.h * 0.54)) continue;
        if (!lines[i].text.empty() && lines[i].text.back() == '.') continue;
        if (lines[i].text.size() > 14 && lines[i].text.find(". ") != std::string::npos) continue;
        NameMatch best = matcher.match(lines[i].text, 0.80);
        int bx = lines[i].x, by = lines[i].y, bw = lines[i].w, bh = lines[i].h;
        // Wrapped names: join with the next line just below that overlaps horizontally
        for (size_t j = 0; j < lines.size(); ++j) {
            if (j == i || used[j]) continue;
            const auto& a = lines[i];
            const auto& b = lines[j];
            bool below = b.y > a.y && b.y - (a.y + a.h) < a.h;
            bool overlap = b.x < a.x + a.w && a.x < b.x + b.w;
            if (!below || !overlap) continue;
            NameMatch m2 = matcher.match(a.text + " " + b.text, 0.80);
            if (m2.score > best.score) {
                best = m2;
                bx = std::min(a.x, b.x);
                bw = std::max(a.x + a.w, b.x + b.w) - bx;
                bh = b.y + b.h - a.y;
                used[j] = true;
            }
        }
        if (best.index < 0) continue;
        bool dup = false;
        for (const auto& h : hits) dup |= h.name == tiers[static_cast<size_t>(best.index)].display();
        if (!dup) hits.push_back(to_hit(best.index, bx, by, bw, bh));
    }
    return hits;
}

ShopReader::~ShopReader() {
    stop();
}

void ShopReader::start(const SetData& set, const std::string& langs, bool learn) {
    stop();
    matcher_ = build_champion_matcher(set);
    augment_matcher_ = build_augment_matcher(augment_tiers_);
    base_champions_ = set.champions.size();
    learn_ = learn;
    sightings_.clear();
    trait_reads_.clear();
    stop_.store(false);
    {
        std::lock_guard<std::mutex> lk(mu_);
        snap_ = ShopSnapshot{};
        snap_.status = OcrEngine::compiled_in() ? "Iniciando OCR..." : "OCR no compilado (falta tesseract)";
        pending_.clear();
    }
    for (auto& s : prev_sig_) s.clear();
    for (auto& s : ocr_sig_) s.clear();
    for (auto& s : stat_prev_sig_) s.clear();
    for (auto& s : stat_ocr_sig_) s.clear();
    if (!OcrEngine::compiled_in()) return;
    worker_ = std::thread(&ShopReader::worker_loop, this, langs);
}

void ShopReader::stop() {
    stop_.store(true);
    cv_.notify_all();
    if (worker_.joinable()) worker_.join();
}

void ShopReader::request_rescan(double delay_sec) {
    rescan_requested_ = true;
    rescan_at_ = std::chrono::steady_clock::now() +
                 std::chrono::duration_cast<std::chrono::steady_clock::duration>(std::chrono::duration<double>(delay_sec));
}

void ShopReader::feed(const DecodedFrame& frame, const TftProfile& profile) {
    if (!running() || frame.format == FramePixelFormat::None) return;
    auto now = std::chrono::steady_clock::now();
    if (std::chrono::duration<double>(now - last_sample_).count() < kSampleIntervalSec) return;
    last_sample_ = now;

    bool forced = rescan_requested_ && now >= rescan_at_;
    std::vector<Job> jobs;
    for (int i = 0; i < kShopSlots; ++i) {
        GrayImage crop = extract_gray(frame, shop_name_rect(profile, i));
        if (crop.empty()) continue;
        auto sig = region_signature(crop);
        bool stable = !prev_sig_[i].empty() && signature_distance(sig, prev_sig_[i]) < kStableDistance;
        bool changed = ocr_sig_[i].empty() || signature_distance(sig, ocr_sig_[i]) > kChangedDistance;
        prev_sig_[i] = sig;
        if (stable && (changed || forced)) {
            ocr_sig_[i] = std::move(sig);
            Job j;
            j.slot = i;
            j.crop = std::move(crop);
            j.cost_crop = extract_gray(frame, shop_cost_rect(profile, i));
            for (int l = 0; l < 3; ++l) j.trait_crops[static_cast<size_t>(l)] = extract_gray(frame, shop_trait_rect(profile, i, l));
            jobs.push_back(std::move(j));
        }
    }
    if (forced) rescan_requested_ = false;

    if (std::chrono::duration<double>(now - last_stats_sample_).count() >= kStatsIntervalSec) {
        last_stats_sample_ = now;
        for (size_t k = 0; k < kStatRegions.size(); ++k) {
            const char* id = kStatRegions[k];
            NormRect r = profile_region(profile, id);
            if (!r.valid()) continue;
            GrayImage crop = extract_gray(frame, r);
            if (crop.empty()) continue;
            auto sig = region_signature(crop);
            bool stable = !stat_prev_sig_[k].empty() && signature_distance(sig, stat_prev_sig_[k]) < kStableDistance;
            bool changed = stat_ocr_sig_[k].empty() || signature_distance(sig, stat_ocr_sig_[k]) > 4.0;
            stat_prev_sig_[k] = sig;
            if (stable && changed) {
                stat_ocr_sig_[k] = std::move(sig);
                Job j;
                j.slot = 100 + static_cast<int>(k);
                j.crop = std::move(crop);
                if (std::string(id) == "round") {
                    NormRect ro = profile_region(profile, "round_open");
                    if (ro.valid()) j.cost_crop = extract_gray(frame, ro);
                }
                jobs.push_back(std::move(j));
            }
        }
    }

    // Augment rounds (2-1, 3-2, 4-2): sparse OCR of the cards area every 2 s
    bool augment_round = false;
    {
        std::lock_guard<std::mutex> lk(mu_);
        augment_round = phase_from_round(snap_.stats.stage, snap_.stats.round) == GamePhase::Augment;
        if (!augment_round && !snap_.augments.empty()) {
            snap_.augments.clear();
            snap_.version++;
        }
    }
    if (augment_round && !augment_tiers_.empty() &&
        std::chrono::duration<double>(now - last_augment_sample_).count() >= 2.0) {
        last_augment_sample_ = now;
        Job j;
        j.slot = 400;
        j.crop = extract_gray(frame, kAugmentBand);
        jobs.push_back(std::move(j));
    }

    if (std::chrono::duration<double>(now - last_orb_sample_).count() >= 1.0) {
        last_orb_sample_ = now;
        Job j;
        j.slot = 300;
        j.rgb = downsample_rgb(frame, 480); // ~0.5 MB copy once per second; detection runs on the worker
        jobs.push_back(std::move(j));
    }

    if (jobs.empty()) return;
    {
        std::lock_guard<std::mutex> lk(mu_);
        for (auto& j : jobs) pending_[j.slot] = std::move(j);
    }
    cv_.notify_one();
}

ShopSnapshot ShopReader::snapshot() const {
    std::lock_guard<std::mutex> lk(mu_);
    return snap_;
}

void ShopReader::learn_name(ShopSlotReading& r) {
    // A real shop card always shows its gold cost: menus/banners read in the same strip do not
    if (!learn_ || r.champion >= 0 || r.cost <= 0 || !plausible_champion_name(r.raw, r.confidence)) return;
    std::string key = normalize_for_match(r.raw);
    if (++sightings_[key] < kLearnSightings) return;
    std::lock_guard<std::mutex> lk(mu_);
    int idx = static_cast<int>(base_champions_ + snap_.learned.size());
    snap_.learned.push_back({r.raw, r.cost});
    matcher_.add(idx, r.raw);
    r.champion = idx;
    r.score = 1.0;
    sightings_.erase(key);
    LOGI("vision", "Learned new champion name '%s' (cost %d)", r.raw.c_str(), r.cost);
}

void ShopReader::worker_loop(std::string langs) {
    OcrEngine ocr;
    OcrEngine digits;
    std::string err;
    bool ok = ocr.init(langs, {}, &err);
    bool digits_ok = ok && digits.init("eng", {}, nullptr);
    if (digits_ok) digits.set_whitelist(kDigits);
    {
        std::lock_guard<std::mutex> lk(mu_);
        snap_.ocr_ready = ok;
        snap_.status = ok ? "OCR " + langs + " listo" : err;
        snap_.version++;
    }
    if (!ok) {
        LOGW("vision", "%s", err.c_str());
        return;
    }
    LOGI("vision", "Shop reader ready (Tesseract %s)", langs.c_str());

    while (!stop_.load()) {
        Job job;
        {
            std::unique_lock<std::mutex> lk(mu_);
            cv_.wait(lk, [&] { return stop_.load() || !pending_.empty(); });
            if (stop_.load()) break;
            auto it = pending_.begin();
            job = std::move(it->second);
            pending_.erase(it);
        }

        if (job.slot == 400) {
            auto hits = find_augments(ocr, augment_matcher_, augment_tiers_, job.crop, kAugmentBand);
            std::lock_guard<std::mutex> lk(mu_);
            snap_.augments = std::move(hits);
            snap_.version++;
            continue;
        }
        if (job.slot == 300) {
            auto orbs = detect_orbs(job.rgb);
            std::lock_guard<std::mutex> lk(mu_);
            if (orbs.size() != snap_.orbs.size()) snap_.version++;
            snap_.orbs = std::move(orbs);
            continue;
        }
        if (job.slot >= 100) {
            if (!digits_ok) continue;
            const std::string id = kStatRegions[static_cast<size_t>(job.slot - 100)];
            HudStats st;
            {
                std::lock_guard<std::mutex> lk(mu_);
                st = snap_.stats;
            }
            std::string raw;
            bool got = read_stat_region(digits, id, job.crop, st, &raw);
            if (!got && id == "round" && !job.cost_crop.empty()) {
                got = read_stat_region(digits, id, job.cost_crop, st, &raw);
            }
            LOGD("vision", "stat %s: '%s' %s", id.c_str(), raw.c_str(), got ? "ok" : "rejected");
            if (!got) continue;
            std::lock_guard<std::mutex> lk(mu_);
            snap_.stats = st;
            snap_.ocr_runs++;
            snap_.version++;
            continue;
        }

        ShopSlotReading r;
        {
            // matcher_ is also extended by learn_name(); only this thread touches it after start()
            r = read_shop_slot(ocr, matcher_, job.crop);
        }
        if (!r.blank && digits_ok) r.cost = read_cost(digits, job.cost_crop);
        learn_name(r);
        // Card traits: read each champion's traits twice (merging) so the panel can estimate synergies
        if (r.champion >= 0 && trait_reads_[r.champion] < 2) {
            trait_reads_[r.champion]++;
            auto traits = read_card_traits(ocr, job.trait_crops);
            if (!traits.empty()) {
                std::lock_guard<std::mutex> lk(mu_);
                auto& dst = snap_.card_traits[r.champion];
                for (auto& t : traits) {
                    bool dup = false;
                    for (const auto& d : dst) dup |= normalize_for_match(d) == normalize_for_match(t);
                    if (!dup && dst.size() < 3) dst.push_back(t);
                }
                snap_.version++;
            }
        }
        LOGD("vision", "shop_%d: '%s' -> %d (%.2f, conf %d, cost %d%s)", job.slot + 1, r.raw.c_str(),
             r.champion, r.score, r.confidence, r.cost, r.blank ? ", blank" : "");
        std::lock_guard<std::mutex> lk(mu_);
        auto& cur = snap_.slots[static_cast<size_t>(job.slot)];
        bool differs = cur.champion != r.champion || cur.raw != r.raw || cur.blank != r.blank;
        cur = std::move(r);
        snap_.ocr_runs++;
        if (differs) snap_.version++;
    }
}

} // namespace tft
