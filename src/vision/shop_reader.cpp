#include "vision/shop_reader.hpp"

#include "log.hpp"

namespace tft {

namespace {

constexpr double kSampleIntervalSec = 0.12;
constexpr double kStableDistance = 3.0;  // strip stopped animating
constexpr double kChangedDistance = 7.0; // strip differs from last OCR'd content

} // namespace

NameMatcher build_champion_matcher(const SetData& set) {
    NameMatcher m;
    for (size_t i = 0; i < set.champions.size(); ++i) {
        m.add(static_cast<int>(i), set.champions[i].name);
        m.add(static_cast<int>(i), set.champions[i].name_en);
    }
    return m;
}

ShopSlotReading read_shop_slot(OcrEngine& ocr, const NameMatcher& matcher, const GrayImage& crop,
                               GrayImage* prepared_out) {
    ShopSlotReading r;
    GrayImage prep = prepare_for_ocr(crop);
    r.raw = ocr.read_line(prep, &r.confidence);
    NameMatch m = matcher.match(r.raw);
    r.champion = m.index;
    r.score = m.score;
    if (prepared_out) *prepared_out = std::move(prep);
    return r;
}

ShopReader::~ShopReader() {
    stop();
}

void ShopReader::start(const SetData& set, const std::string& langs) {
    stop();
    matcher_ = build_champion_matcher(set);
    stop_.store(false);
    {
        std::lock_guard<std::mutex> lk(mu_);
        snap_ = ShopSnapshot{};
        snap_.status = OcrEngine::compiled_in() ? "Iniciando OCR..." : "OCR no compilado (falta tesseract)";
        pending_.clear();
    }
    for (auto& s : prev_sig_) s.clear();
    for (auto& s : ocr_sig_) s.clear();
    if (!OcrEngine::compiled_in() || matcher_.empty()) {
        if (matcher_.empty()) {
            std::lock_guard<std::mutex> lk(mu_);
            snap_.status = "Sin datos del set (tft-linux data update)";
        }
        return;
    }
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
            ocr_sig_[i] = sig;
            jobs.push_back({i, std::move(crop), std::move(sig)});
        }
    }
    if (forced) rescan_requested_ = false;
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

void ShopReader::worker_loop(std::string langs) {
    OcrEngine ocr;
    std::string err;
    bool ok = ocr.init(langs, {}, &err);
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
        ShopSlotReading r = read_shop_slot(ocr, matcher_, job.crop);
        LOGD("vision", "shop_%d: '%s' -> %d (%.2f, conf %d)", job.slot + 1, r.raw.c_str(),
             r.champion, r.score, r.confidence);
        std::lock_guard<std::mutex> lk(mu_);
        auto& cur = snap_.slots[static_cast<size_t>(job.slot)];
        bool differs = cur.champion != r.champion || cur.raw != r.raw;
        cur = std::move(r);
        snap_.ocr_runs++;
        if (differs) snap_.version++;
    }
}

} // namespace tft
