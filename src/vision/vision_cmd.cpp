// `tft-linux vision --image cap.png`: offline calibration helper for the shop reader.
// Runs the exact live pipeline (crop -> binarize -> Tesseract -> fuzzy match) on a capture
// (in-game F10 frame dump, or `grim -o DP-3 cap.png` with the game fullscreen and F1 HUD off)
// and optionally dumps every crop plus an annotated PNG with the calibrated rectangles.

#include "log.hpp"
#include "meta/data_cmd.hpp"
#include "meta/augments.hpp"
#include "meta/set_data.hpp"
#include "profile.hpp"
#include "vision/game_phase.hpp"
#include "vision/gray_image.hpp"
#include "vision/ocr.hpp"
#include "vision/shop_reader.hpp"

#include <cairo/cairo.h>

#include <array>
#include <cstdio>
#include <filesystem>

namespace fs = std::filesystem;

namespace tft {

namespace {

void write_annotated(const DecodedFrame& frame, const TftProfile& profile, const std::string& path) {
    fs::path tmp = fs::path(path).parent_path() / "frame.png";
    if (!save_frame_png(frame, tmp.string())) return;
    cairo_surface_t* s = cairo_image_surface_create_from_png(tmp.c_str());
    cairo_t* cr = cairo_create(s);
    cairo_set_line_width(cr, 2.0);
    for (int i = 0; i < kShopSlots; ++i) {
        NormRect card = shop_card_rect(profile, i);
        NormRect name = shop_name_rect(profile, i);
        cairo_set_source_rgba(cr, 0.96, 0.77, 0.26, 0.9);
        cairo_rectangle(cr, card.x * frame.width, card.y * frame.height, card.w * frame.width, card.h * frame.height);
        cairo_stroke(cr);
        cairo_set_source_rgba(cr, 0.22, 0.74, 0.97, 0.95);
        cairo_rectangle(cr, name.x * frame.width, name.y * frame.height, name.w * frame.width, name.h * frame.height);
        cairo_stroke(cr);
    }
    cairo_destroy(cr);
    cairo_surface_write_to_png(s, path.c_str());
    cairo_surface_destroy(s);
}

} // namespace

int run_vision_cmd(const AppConfig& cfg) {
    if (cfg.vision_image.empty()) {
        std::fprintf(stderr, "Usage: tft-linux vision --image capture.png [--profile NAME] [--dump DIR]\n");
        return 2;
    }
    DecodedFrame frame;
    std::string err;
    if (!load_png_as_frame(cfg.vision_image, frame, &err)) {
        std::fprintf(stderr, "%s\n", err.c_str());
        return 1;
    }
    TftProfile profile = load_profile(cfg.profile_name.empty() ? "tft-16x9-virtual" : cfg.profile_name);

    SetData set;
    if (!load_set_data(set, nullptr, &err)) {
        std::fprintf(stderr, "Warning: %s\n", err.c_str());
    }
    size_t learned = append_learned_champions(set);
    NameMatcher matcher = build_champion_matcher(set);

    OcrEngine ocr;
    if (!ocr.init(cfg.ocr_langs, {}, &err)) {
        std::fprintf(stderr, "%s\n", err.c_str());
        return 1;
    }

    OcrEngine digits;
    bool digits_ok = digits.init("eng", {}, nullptr);
    if (digits_ok) digits.set_whitelist("0123456789/-");

    if (!cfg.vision_dump.empty()) {
        std::error_code ec;
        fs::create_directories(cfg.vision_dump, ec);
    }

    std::printf("Image %dx%d, profile %s, set %s (+%zu learned names)\n", frame.width, frame.height,
                profile.name.c_str(), set.set_mutator.empty() ? "(none)" : set.set_mutator.c_str(), learned);
    int matched = 0;
    for (int i = 0; i < kShopSlots; ++i) {
        NormRect r = shop_name_rect(profile, i);
        GrayImage crop = extract_gray(frame, r);
        GrayImage prepared;
        ShopSlotReading rd = read_shop_slot(ocr, matcher, crop, &prepared);
        if (digits_ok && !rd.blank) rd.cost = read_cost(digits, extract_gray(frame, shop_cost_rect(profile, i)));
        const char* champ = rd.champion >= 0 ? set.champions[static_cast<size_t>(rd.champion)].name.c_str()
                          : rd.blank ? "(vacío)"
                          : plausible_champion_name(rd.raw, rd.confidence) ? "(nuevo, se aprendería)" : "?";
        std::printf("  shop_%d  rect(%.3f,%.3f %.3fx%.3f)  ocr=\"%s\" conf=%d cost=%d  -> %s (%.2f)\n",
                    i + 1, r.x, r.y, r.w, r.h, rd.raw.c_str(), rd.confidence, rd.cost, champ, rd.score);
        if (rd.champion >= 0) ++matched;
        if (!rd.blank) {
            std::array<GrayImage, 3> lines;
            for (int l = 0; l < 3; ++l) lines[static_cast<size_t>(l)] = extract_gray(frame, shop_trait_rect(profile, i, l));
            std::string tl;
            for (const auto& t : read_card_traits(ocr, lines)) tl += (tl.empty() ? "" : ", ") + t;
            std::printf("          rasgos: %s\n", tl.empty() ? "-" : tl.c_str());
        }
        if (!cfg.vision_dump.empty()) {
            fs::path d = cfg.vision_dump;
            save_gray_png(crop, (d / ("shop_" + std::to_string(i + 1) + "_crop.png")).string());
            save_gray_png(prepared, (d / ("shop_" + std::to_string(i + 1) + "_ocr.png")).string());
        }
    }
    if (digits_ok) {
        HudStats st;
        for (const char* id : kStatRegions) {
            NormRect r = profile_region(profile, id);
            if (!r.valid()) continue;
            GrayImage crop = extract_gray(frame, r);
            std::string raw;
            bool ok = read_stat_region(digits, id, crop, st, &raw);
            if (!ok && std::string(id) == "round") {
                NormRect ro = profile_region(profile, "round_open");
                if (ro.valid()) ok = read_stat_region(digits, id, extract_gray(frame, ro), st, &raw);
            }
            std::printf("  %-7s rect(%.3f,%.3f %.3fx%.3f)  ocr=\"%s\"%s\n", id, r.x, r.y, r.w, r.h, raw.c_str(),
                        ok ? "" : "  (rechazado)");
            if (!cfg.vision_dump.empty()) {
                save_gray_png(prepare_for_ocr(crop), (fs::path(cfg.vision_dump) / (std::string(id) + "_ocr.png")).string());
            }
        }
        std::printf("Stats: oro=%d nivel=%d xp=%d/%d ronda=%d-%d racha=%d\n", st.gold, st.level, st.xp, st.xp_max,
                    st.stage, st.round, st.streak);
        std::printf("Fase: %s\n", phase_label(phase_from_round(st.stage, st.round)));
    }
    {
        auto tiers = load_augment_tiers();
        for (const auto& a : find_augments(ocr, build_augment_matcher(tiers), tiers, extract_gray(frame, kAugmentBand),
                                           kAugmentBand)) {
            std::printf("  aumento \"%s\" tier %s en (%.3f, %.3f)\n", a.name.c_str(), a.tier.c_str(), a.x, a.y);
        }
    }
    for (const auto& o : detect_orbs(downsample_rgb(frame, 480))) {
        std::printf("  orbe azul en (%.3f, %.3f) d=%.3f\n", o.x, o.y, o.diameter);
    }
    if (!cfg.vision_dump.empty()) {
        write_annotated(frame, profile, (fs::path(cfg.vision_dump) / "annotated.png").string());
        std::printf("Crops + annotated.png written to %s\n", cfg.vision_dump.c_str());
    }
    std::printf("%d/%d slots recognized\n", matched, kShopSlots);
    return 0;
}

} // namespace tft
