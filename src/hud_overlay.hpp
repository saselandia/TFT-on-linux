#pragma once

#include "overlay/meta_overlay.hpp"
#include "profile.hpp"
#include "tft_input.hpp"
#include "video_decoder.hpp"

#include <SDL2/SDL.h>
#include <chrono>
#include <string>

namespace tft {

struct HudRenderState {
    bool show_hud = true;
    bool show_status_bar = true;
    bool audio_active = false;
    bool is_demo = false;
    bool screen_off = true;
    std::string device_label;
    VideoStats video;
    const MetaOverlayModel* meta = nullptr; // OP.GG-style layer (shop borders + F3 panel)
};

class HudOverlay {
public:
    HudOverlay() = default;
    ~HudOverlay();

    HudOverlay(const HudOverlay&) = delete;
    HudOverlay& operator=(const HudOverlay&) = delete;

    // Renders translucent HUD, ripples, calibration handles, and status bar onto SDL renderer
    void render(
        SDL_Renderer* renderer,
        const ViewportTransform& vp,
        const TftProfile& profile,
        const TftInputEngine& input,
        const HudRenderState& state
    );

    void destroy();

private:
    bool ensure_surface(SDL_Renderer* renderer, int w, int h);

    SDL_Texture* tex_ = nullptr;
    int tex_w_ = 0;
    int tex_h_ = 0;
    std::vector<uint8_t> pixels_;
    IconCache icons_;
    // Static HUD (badges, status bar, meta panel) is re-rasterized at most ~30 Hz; the cached
    // texture is still composited every frame. Ripples/toasts/calibration force full rate.
    std::chrono::steady_clock::time_point last_raster_{};
    bool has_content_ = false;
};

} // namespace tft
