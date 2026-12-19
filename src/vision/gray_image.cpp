#include "vision/gray_image.hpp"

#include <cairo/cairo.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>

namespace tft {

namespace {

struct PixelRect {
    int x0, y0, x1, y1;
};

PixelRect to_pixels(const DecodedFrame& f, const NormRect& r) {
    PixelRect p;
    p.x0 = std::clamp(static_cast<int>(std::floor(r.x * f.width)), 0, f.width);
    p.y0 = std::clamp(static_cast<int>(std::floor(r.y * f.height)), 0, f.height);
    p.x1 = std::clamp(static_cast<int>(std::ceil((r.x + r.w) * f.width)), 0, f.width);
    p.y1 = std::clamp(static_cast<int>(std::ceil((r.y + r.h) * f.height)), 0, f.height);
    return p;
}

inline uint8_t clamp_u8(int v) {
    return static_cast<uint8_t>(std::clamp(v, 0, 255));
}

uint8_t otsu_threshold(const GrayImage& g) {
    std::array<uint32_t, 256> hist{};
    for (uint8_t v : g.px) hist[v]++;
    const double total = static_cast<double>(g.px.size());
    double sum_all = 0.0;
    for (int i = 0; i < 256; ++i) sum_all += i * static_cast<double>(hist[i]);
    double sum_b = 0.0, w_b = 0.0, best = -1.0;
    int thr = 128;
    for (int t = 0; t < 256; ++t) {
        w_b += hist[t];
        if (w_b == 0) continue;
        double w_f = total - w_b;
        if (w_f == 0) break;
        sum_b += t * static_cast<double>(hist[t]);
        double m_b = sum_b / w_b;
        double m_f = (sum_all - sum_b) / w_f;
        double between = w_b * w_f * (m_b - m_f) * (m_b - m_f);
        if (between > best) {
            best = between;
            thr = t;
        }
    }
    return static_cast<uint8_t>(thr);
}

} // namespace

GrayImage extract_gray(const DecodedFrame& f, const NormRect& r) {
    GrayImage g;
    if (f.format == FramePixelFormat::None || f.width <= 0 || f.height <= 0 || !r.valid()) return g;
    PixelRect p = to_pixels(f, r);
    g.w = p.x1 - p.x0;
    g.h = p.y1 - p.y0;
    if (g.w <= 0 || g.h <= 0) return GrayImage{};
    g.px.resize(static_cast<size_t>(g.w) * g.h);

    if (f.format == FramePixelFormat::IYUV || f.format == FramePixelFormat::NV12) {
        for (int y = 0; y < g.h; ++y) {
            const uint8_t* src = f.plane0.data() + static_cast<size_t>(p.y0 + y) * f.stride0 + p.x0;
            std::memcpy(g.px.data() + static_cast<size_t>(y) * g.w, src, static_cast<size_t>(g.w));
        }
    } else { // BGRA (little-endian ARGB32: B, G, R, A in memory)
        for (int y = 0; y < g.h; ++y) {
            const uint8_t* src = f.plane0.data() + static_cast<size_t>(p.y0 + y) * f.stride0 + p.x0 * 4;
            uint8_t* dst = g.px.data() + static_cast<size_t>(y) * g.w;
            for (int x = 0; x < g.w; ++x) {
                int b = src[x * 4 + 0], gr = src[x * 4 + 1], rr = src[x * 4 + 2];
                dst[x] = static_cast<uint8_t>((77 * rr + 150 * gr + 29 * b) >> 8);
            }
        }
    }
    return g;
}

GrayImage prepare_for_ocr(const GrayImage& src, int target_height, int fixed_threshold) {
    if (src.empty()) return {};
    double scale = std::max(1.0, static_cast<double>(target_height) / src.h);
    GrayImage up;
    up.w = std::max(1, static_cast<int>(std::lround(src.w * scale)));
    up.h = std::max(1, static_cast<int>(std::lround(src.h * scale)));
    up.px.resize(static_cast<size_t>(up.w) * up.h);
    for (int y = 0; y < up.h; ++y) {
        double sy = std::clamp((y + 0.5) / scale - 0.5, 0.0, src.h - 1.0);
        int y0 = static_cast<int>(sy);
        int y1 = std::min(y0 + 1, src.h - 1);
        double fy = sy - y0;
        for (int x = 0; x < up.w; ++x) {
            double sx = std::clamp((x + 0.5) / scale - 0.5, 0.0, src.w - 1.0);
            int x0 = static_cast<int>(sx);
            int x1 = std::min(x0 + 1, src.w - 1);
            double fx = sx - x0;
            double top = src.at(x0, y0) * (1 - fx) + src.at(x1, y0) * fx;
            double bot = src.at(x0, y1) * (1 - fx) + src.at(x1, y1) * fx;
            up.px[static_cast<size_t>(y) * up.w + x] = clamp_u8(static_cast<int>(std::lround(top * (1 - fy) + bot * fy)));
        }
    }

    // Binarize with Otsu; TFT shop names are bright glyphs on a darker banner, so the
    // minority (text) class becomes black on white, which is what Tesseract expects.
    uint8_t thr = fixed_threshold >= 0 ? static_cast<uint8_t>(std::min(fixed_threshold, 255)) : otsu_threshold(up);
    size_t bright = 0;
    for (uint8_t v : up.px) bright += (v > thr);
    bool text_is_bright = fixed_threshold >= 0 || bright * 2 < up.px.size();

    const int pad = std::max(8, up.h / 4);
    GrayImage out;
    out.w = up.w + pad * 2;
    out.h = up.h + pad * 2;
    out.px.assign(static_cast<size_t>(out.w) * out.h, 255);
    for (int y = 0; y < up.h; ++y) {
        for (int x = 0; x < up.w; ++x) {
            bool is_text = text_is_bright ? (up.at(x, y) > thr) : (up.at(x, y) <= thr);
            out.px[static_cast<size_t>(y + pad) * out.w + (x + pad)] = is_text ? 0 : 255;
        }
    }
    return out;
}

std::vector<uint8_t> region_signature(const GrayImage& g) {
    constexpr int kBx = 16, kBy = 4;
    std::vector<uint8_t> sig(kBx * kBy, 0);
    if (g.empty()) return sig;
    for (int by = 0; by < kBy; ++by) {
        int y0 = g.h * by / kBy, y1 = std::max(y0 + 1, g.h * (by + 1) / kBy);
        for (int bx = 0; bx < kBx; ++bx) {
            int x0 = g.w * bx / kBx, x1 = std::max(x0 + 1, g.w * (bx + 1) / kBx);
            uint32_t sum = 0, n = 0;
            for (int y = y0; y < y1 && y < g.h; y += 2) {
                for (int x = x0; x < x1 && x < g.w; x += 2) {
                    sum += g.at(x, y);
                    ++n;
                }
            }
            sig[by * kBx + bx] = static_cast<uint8_t>(n ? sum / n : 0);
        }
    }
    return sig;
}

double signature_distance(const std::vector<uint8_t>& a, const std::vector<uint8_t>& b) {
    if (a.size() != b.size() || a.empty()) return 255.0;
    double acc = 0.0;
    for (size_t i = 0; i < a.size(); ++i) acc += std::abs(static_cast<int>(a[i]) - static_cast<int>(b[i]));
    return acc / static_cast<double>(a.size());
}

bool load_png_as_frame(const std::string& path, DecodedFrame& out, std::string* err) {
    cairo_surface_t* png = cairo_image_surface_create_from_png(path.c_str());
    if (cairo_surface_status(png) != CAIRO_STATUS_SUCCESS) {
        if (err) *err = std::string("Cannot load PNG: ") + cairo_status_to_string(cairo_surface_status(png));
        cairo_surface_destroy(png);
        return false;
    }
    int w = cairo_image_surface_get_width(png);
    int h = cairo_image_surface_get_height(png);
    // Normalize any PNG format to ARGB32
    cairo_surface_t* argb = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, w, h);
    cairo_t* cr = cairo_create(argb);
    cairo_set_source_surface(cr, png, 0, 0);
    cairo_paint(cr);
    cairo_destroy(cr);
    cairo_surface_flush(argb);

    out = DecodedFrame{};
    out.format = FramePixelFormat::BGRA;
    out.width = w;
    out.height = h;
    out.stride0 = cairo_image_surface_get_stride(argb);
    const uint8_t* data = cairo_image_surface_get_data(argb);
    out.plane0.assign(data, data + static_cast<size_t>(out.stride0) * h);
    cairo_surface_destroy(argb);
    cairo_surface_destroy(png);
    return true;
}

bool save_frame_png(const DecodedFrame& f, const std::string& path) {
    if (f.format == FramePixelFormat::None || f.width <= 0 || f.height <= 0) return false;
    cairo_surface_t* s = cairo_image_surface_create(CAIRO_FORMAT_RGB24, f.width, f.height);
    cairo_surface_flush(s);
    uint8_t* dst = cairo_image_surface_get_data(s);
    int dst_stride = cairo_image_surface_get_stride(s);

    for (int y = 0; y < f.height; ++y) {
        uint32_t* row = reinterpret_cast<uint32_t*>(dst + static_cast<size_t>(y) * dst_stride);
        if (f.format == FramePixelFormat::BGRA) {
            std::memcpy(row, f.plane0.data() + static_cast<size_t>(y) * f.stride0, static_cast<size_t>(f.width) * 4);
            continue;
        }
        const uint8_t* yp = f.plane0.data() + static_cast<size_t>(y) * f.stride0;
        for (int x = 0; x < f.width; ++x) {
            int u, v;
            if (f.format == FramePixelFormat::IYUV) {
                u = f.plane1[static_cast<size_t>(y / 2) * f.stride1 + x / 2];
                v = f.plane2[static_cast<size_t>(y / 2) * f.stride2 + x / 2];
            } else { // NV12
                const uint8_t* uv = f.plane1.data() + static_cast<size_t>(y / 2) * f.stride1 + (x / 2) * 2;
                u = uv[0];
                v = uv[1];
            }
            // BT.601 limited range -> RGB
            int c = std::max(0, yp[x] - 16) * 298;
            int d = u - 128, e = v - 128;
            int r = clamp_u8((c + 409 * e + 128) >> 8);
            int g = clamp_u8((c - 100 * d - 208 * e + 128) >> 8);
            int b = clamp_u8((c + 516 * d + 128) >> 8);
            row[x] = (static_cast<uint32_t>(r) << 16) | (static_cast<uint32_t>(g) << 8) | static_cast<uint32_t>(b);
        }
    }
    cairo_surface_mark_dirty(s);
    bool ok = cairo_surface_write_to_png(s, path.c_str()) == CAIRO_STATUS_SUCCESS;
    cairo_surface_destroy(s);
    return ok;
}

bool save_gray_png(const GrayImage& g, const std::string& path) {
    if (g.empty()) return false;
    cairo_surface_t* s = cairo_image_surface_create(CAIRO_FORMAT_RGB24, g.w, g.h);
    cairo_surface_flush(s);
    uint8_t* dst = cairo_image_surface_get_data(s);
    int stride = cairo_image_surface_get_stride(s);
    for (int y = 0; y < g.h; ++y) {
        uint32_t* row = reinterpret_cast<uint32_t*>(dst + static_cast<size_t>(y) * stride);
        for (int x = 0; x < g.w; ++x) {
            uint32_t v = g.at(x, y);
            row[x] = (v << 16) | (v << 8) | v;
        }
    }
    cairo_surface_mark_dirty(s);
    bool ok = cairo_surface_write_to_png(s, path.c_str()) == CAIRO_STATUS_SUCCESS;
    cairo_surface_destroy(s);
    return ok;
}

} // namespace tft
