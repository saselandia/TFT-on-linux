#include "vision/ocr.hpp"

#include "log.hpp"

#ifdef TFT_HAVE_TESSERACT
#include <leptonica/allheaders.h>
#include <tesseract/baseapi.h>
#include <tesseract/resultiterator.h>

#include <memory>
#endif

namespace tft {

#ifdef TFT_HAVE_TESSERACT

struct OcrEngine::Impl {
    tesseract::TessBaseAPI api;
    bool ok = false;
};

OcrEngine::OcrEngine() : impl_(std::make_unique<Impl>()) {}

OcrEngine::~OcrEngine() {
    if (impl_ && impl_->ok) impl_->api.End();
}

bool OcrEngine::compiled_in() { return true; }

bool OcrEngine::init(const std::string& langs, const std::string& datapath, std::string* err) {
    if (impl_->ok) return true;
    setMsgSeverity(L_SEVERITY_NONE); // silence leptonica's TIFF/bitmap-font noise on stderr
    const char* dp = datapath.empty() ? nullptr : datapath.c_str();
    if (impl_->api.Init(dp, langs.c_str(), tesseract::OEM_LSTM_ONLY) != 0) {
        if (err) *err = "Tesseract init failed for '" + langs + "' (install tessdata for spa/eng)";
        return false;
    }
    impl_->api.SetPageSegMode(tesseract::PSM_SINGLE_LINE);
    impl_->api.SetVariable("user_defined_dpi", "300");
    impl_->api.SetVariable("debug_file", "/dev/null");
    // Champion names are proper nouns: dictionaries bias them towards real words
    impl_->api.SetVariable("load_system_dawg", "0");
    impl_->api.SetVariable("load_freq_dawg", "0");
    impl_->ok = true;
    return true;
}

bool OcrEngine::ready() const { return impl_ && impl_->ok; }

std::string OcrEngine::read_line(const GrayImage& img, int* confidence) {
    if (!ready() || img.empty()) return {};
    impl_->api.SetImage(img.px.data(), img.w, img.h, 1, img.w);
    char* txt = impl_->api.GetUTF8Text();
    std::string out = txt ? txt : "";
    delete[] txt;
    if (confidence) *confidence = impl_->api.MeanTextConf();
    impl_->api.Clear();
    while (!out.empty() && (out.back() == '\n' || out.back() == ' ' || out.back() == '\r')) out.pop_back();
    size_t first = out.find_first_not_of(" \n");
    return first == std::string::npos ? std::string{} : out.substr(first);
}

std::vector<OcrEngine::Line> OcrEngine::read_sparse_lines(const GrayImage& img) {
    std::vector<Line> out;
    if (!ready() || img.empty()) return out;
    auto& api = impl_->api;
    api.SetPageSegMode(tesseract::PSM_SPARSE_TEXT);
    api.SetImage(img.px.data(), img.w, img.h, 1, img.w);
    if (api.Recognize(nullptr) == 0) {
        std::unique_ptr<tesseract::ResultIterator> it(api.GetIterator());
        if (it) {
            do {
                char* txt = it->GetUTF8Text(tesseract::RIL_TEXTLINE);
                if (!txt) continue;
                Line l;
                l.text = txt;
                delete[] txt;
                while (!l.text.empty() && (l.text.back() == '\n' || l.text.back() == ' ')) l.text.pop_back();
                l.confidence = static_cast<int>(it->Confidence(tesseract::RIL_TEXTLINE));
                int x0, y0, x1, y1;
                if (it->BoundingBox(tesseract::RIL_TEXTLINE, &x0, &y0, &x1, &y1)) {
                    l.x = x0;
                    l.y = y0;
                    l.w = x1 - x0;
                    l.h = y1 - y0;
                }
                if (!l.text.empty()) out.push_back(std::move(l));
            } while (it->Next(tesseract::RIL_TEXTLINE));
        }
    }
    api.Clear();
    api.SetPageSegMode(tesseract::PSM_SINGLE_LINE);
    return out;
}

void OcrEngine::set_whitelist(const std::string& chars) {
    if (ready()) impl_->api.SetVariable("tessedit_char_whitelist", chars.c_str());
}

#else // !TFT_HAVE_TESSERACT

void OcrEngine::set_whitelist(const std::string&) {}

std::vector<OcrEngine::Line> OcrEngine::read_sparse_lines(const GrayImage&) { return {}; }

struct OcrEngine::Impl {};

OcrEngine::OcrEngine() : impl_(std::make_unique<Impl>()) {}
OcrEngine::~OcrEngine() = default;
bool OcrEngine::compiled_in() { return false; }

bool OcrEngine::init(const std::string&, const std::string&, std::string* err) {
    if (err) *err = "Built without Tesseract (reconfigure with -Docr=enabled)";
    return false;
}

bool OcrEngine::ready() const { return false; }

std::string OcrEngine::read_line(const GrayImage&, int* confidence) {
    if (confidence) *confidence = 0;
    return {};
}

#endif

} // namespace tft
