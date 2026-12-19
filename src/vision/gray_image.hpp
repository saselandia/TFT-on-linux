#pragma once

#include "profile.hpp"
#include "video_decoder.hpp"

#include <cstdint>
#include <string>
#include <vector>

namespace tft {

struct GrayImage {
    int w = 0;
    int h = 0;
    std::vector<uint8_t> px; // row-major, stride == w

    bool empty() const { return w <= 0 || h <= 0; }
    uint8_t at(int x, int y) const { return px[static_cast<size_t>(y) * w + x]; }
};

// Luma crop of a normalized rect. IYUV/NV12 read the Y plane directly (zero conversion);
// BGRA frames (demo arena / PNG captures) are converted with BT.601 weights.
GrayImage extract_gray(const DecodedFrame& frame, const NormRect& r);

// Bilinear upscale + optional inversion (light-on-dark text -> dark-on-light for Tesseract)
// fixed_threshold >= 0: pixels brighter than it are text (white glyphs over busy splash art,
// where Otsu would split the artwork instead of the text)
GrayImage prepare_for_ocr(const GrayImage& src, int target_height = 64, int fixed_threshold = -1);

// Cheap 16x4 block-mean signature used to detect shop changes without running OCR
std::vector<uint8_t> region_signature(const GrayImage& g);
double signature_distance(const std::vector<uint8_t>& a, const std::vector<uint8_t>& b);

// PNG helpers (Cairo): load a capture (e.g. `grim -o DP-3 cap.png`) as a BGRA frame,
// write a decoded frame / gray crop for calibration & debugging.
bool load_png_as_frame(const std::string& path, DecodedFrame& out, std::string* err = nullptr);
bool save_frame_png(const DecodedFrame& frame, const std::string& path);
bool save_gray_png(const GrayImage& g, const std::string& path);

} // namespace tft
