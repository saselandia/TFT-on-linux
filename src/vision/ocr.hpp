#pragma once

#include "vision/gray_image.hpp"

#include <memory>
#include <string>
#include <vector>

namespace tft {

// Thin RAII wrapper around tesseract::TessBaseAPI configured for single-line
// champion names (PSM 7, LSTM engine). Not thread-safe: use one instance per thread.
class OcrEngine {
public:
    OcrEngine();
    ~OcrEngine();
    OcrEngine(const OcrEngine&) = delete;
    OcrEngine& operator=(const OcrEngine&) = delete;

    static bool compiled_in();

    // langs: "spa+eng" by default (TFT client in es_ES). datapath empty = TESSDATA_PREFIX / system default.
    bool init(const std::string& langs = "spa+eng", const std::string& datapath = {}, std::string* err = nullptr);
    bool ready() const;

    // Expects an image already passed through prepare_for_ocr(). Returns trimmed UTF-8 text.
    std::string read_line(const GrayImage& img, int* confidence = nullptr);

    // Sparse text (PSM 11): every text line found anywhere in the image, with its box in pixels
    struct Line {
        std::string text;
        int confidence = 0;
        int x = 0, y = 0, w = 0, h = 0;
    };
    std::vector<Line> read_sparse_lines(const GrayImage& img);

    // Restricts recognized glyphs (e.g. "0123456789/-" for gold, level, XP and round counters)
    void set_whitelist(const std::string& chars);

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace tft
