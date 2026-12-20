#include "app.hpp"

#include "adb.hpp"
#include "audio_player.hpp"
#include "demo_scene.hpp"
#include "gesture_runner.hpp"
#include "hud_overlay.hpp"
#include "log.hpp"
#include "overlay/meta_overlay.hpp"
#include "profile.hpp"
#include "server.hpp"
#include "tft_input.hpp"
#include "video_decoder.hpp"

#include <SDL2/SDL.h>

#include <chrono>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <thread>

namespace fs = std::filesystem;

namespace tft {

namespace {

void configure_linux_sdl_env(bool headless) {
    if (headless) {
        ::setenv("SDL_VIDEODRIVER", "dummy", 1);
        ::setenv("SDL_AUDIODRIVER", "dummy", 1);
        return;
    }

    // Prefer native Wayland on Hyprland/Sway/GNOME/KDE Wayland sessions
    if (!std::getenv("SDL_VIDEODRIVER")) {
        if (const char* wl = std::getenv("WAYLAND_DISPLAY"); wl && *wl) {
            ::setenv("SDL_VIDEODRIVER", "wayland", 0);
        }
    }

    // Fix known Gentoo/Linux SDL2 + PipeWire startup stall by preferring native pipewire driver
    if (!std::getenv("SDL_AUDIODRIVER")) {
        if (const char* xdg_rt = std::getenv("XDG_RUNTIME_DIR"); xdg_rt && *xdg_rt) {
            std::error_code ec;
            if (fs::exists(fs::path(xdg_rt) / "pipewire-0", ec)) {
                ::setenv("SDL_AUDIODRIVER", "pipewire", 0);
            }
        }
    }
}

bool upload_frame_to_texture(
    SDL_Renderer* renderer,
    SDL_Texture*& tex,
    FramePixelFormat& tex_fmt,
    int& tex_w,
    int& tex_h,
    const DecodedFrame& frame
) {
    if (frame.format == FramePixelFormat::None || frame.width <= 0 || frame.height <= 0) {
        return false;
    }

    uint32_t sdl_fmt = SDL_PIXELFORMAT_IYUV;
    if (frame.format == FramePixelFormat::NV12) sdl_fmt = SDL_PIXELFORMAT_NV12;
    else if (frame.format == FramePixelFormat::BGRA) sdl_fmt = SDL_PIXELFORMAT_ARGB8888;

    if (!tex || tex_fmt != frame.format || tex_w != frame.width || tex_h != frame.height) {
        if (tex) SDL_DestroyTexture(tex);
        tex = SDL_CreateTexture(renderer, sdl_fmt, SDL_TEXTUREACCESS_STREAMING, frame.width, frame.height);
        if (!tex) {
            LOGE("render", "SDL_CreateTexture failed: %s", SDL_GetError());
            return false;
        }
        tex_fmt = frame.format;
        tex_w = frame.width;
        tex_h = frame.height;
    }

    if (frame.format == FramePixelFormat::IYUV) {
        SDL_UpdateYUVTexture(tex, nullptr,
                             frame.plane0.data(), frame.stride0,
                             frame.plane1.data(), frame.stride1,
                             frame.plane2.data(), frame.stride2);
    } else if (frame.format == FramePixelFormat::NV12) {
        void* pixels = nullptr;
        int pitch = 0;
        if (SDL_LockTexture(tex, nullptr, &pixels, &pitch) == 0) {
            auto* dst = static_cast<uint8_t*>(pixels);
            for (int y = 0; y < frame.height; ++y) {
                std::memcpy(dst + static_cast<size_t>(y) * pitch,
                            frame.plane0.data() + static_cast<size_t>(y) * frame.stride0,
                            static_cast<size_t>(frame.width));
            }
            uint8_t* uv_dst = dst + static_cast<size_t>(pitch) * frame.height;
            int ch = (frame.height + 1) / 2;
            int uv_row = ((frame.width + 1) / 2) * 2;
            for (int y = 0; y < ch; ++y) {
                std::memcpy(uv_dst + static_cast<size_t>(y) * pitch,
                            frame.plane1.data() + static_cast<size_t>(y) * frame.stride1,
                            static_cast<size_t>(uv_row));
            }
            SDL_UnlockTexture(tex);
        }
    } else if (frame.format == FramePixelFormat::BGRA) {
        SDL_UpdateTexture(tex, nullptr, frame.plane0.data(), frame.stride0);
    }
    return true;
}

} // namespace

int run_demo_session(const AppConfig& cfg) {
    configure_linux_sdl_env(cfg.demo_headless_verify);

    SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, "2");
    SDL_SetHint(SDL_HINT_VIDEO_WAYLAND_ALLOW_LIBDECOR, "1");

    if (SDL_Init(SDL_INIT_VIDEO) != 0) {
        LOGE("app", "SDL_Init failed: %s", SDL_GetError());
        return 1;
    }

    std::string prof_name = cfg.profile_name.empty() ? "tft-16x9-virtual" : cfg.profile_name;
    std::string loaded_from;
    TftProfile profile = load_profile(prof_name, &loaded_from);

    uint32_t win_flags = SDL_WINDOW_RESIZABLE | SDL_WINDOW_ALLOW_HIGHDPI;
    if (cfg.fullscreen && !cfg.demo_headless_verify) {
        win_flags |= SDL_WINDOW_FULLSCREEN_DESKTOP;
    }

    SDL_Window* win = SDL_CreateWindow(
        "TFTLinux — Interactive Demo Arena (F1 HUD · F9 Calibrate · F12 Chat)",
        SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED,
        1440, 810, win_flags
    );
    if (!win) {
        LOGE("app", "SDL_CreateWindow failed: %s", SDL_GetError());
        SDL_Quit();
        return 1;
    }

    SDL_Renderer* renderer = SDL_CreateRenderer(
        win, -1,
        cfg.demo_headless_verify ? SDL_RENDERER_SOFTWARE : (SDL_RENDERER_ACCELERATED | SDL_RENDERER_PRESENTVSYNC)
    );
    if (!renderer) {
        renderer = SDL_CreateRenderer(win, -1, SDL_RENDERER_SOFTWARE);
    }
    if (!renderer) {
        LOGE("app", "SDL_CreateRenderer failed: %s", SDL_GetError());
        SDL_DestroyWindow(win);
        SDL_Quit();
        return 1;
    }

    DemoTftArena arena(profile, 1920, 1080);
    GestureRunner gestures(arena, !cfg.demo_headless_verify);
    TftInputEngine input(arena, gestures, profile);
    HudOverlay hud;

    MetaOverlayController meta;
    std::string meta_msg = meta.init(cfg.overlay && !cfg.demo_headless_verify, cfg.ocr_langs);
    if (!meta.set().empty()) {
        std::vector<std::pair<std::string, int>> pool;
        for (const auto& c : meta.set().champions) pool.emplace_back(c.name, c.cost);
        arena.set_champion_pool(pool);
    }
    if (!meta_msg.empty()) input.push_toast(meta_msg, 0xF5C542FFu, 4.0);

    HudRenderState hud_state;
    hud_state.show_hud = cfg.show_hud;
    hud_state.show_status_bar = cfg.show_status_bar;
    hud_state.audio_active = false;
    hud_state.is_demo = true;
    hud_state.device_label = "Demo Arena";
    hud_state.video.fps = 60.0;

    SDL_Texture* video_tex = nullptr;
    FramePixelFormat tex_fmt = FramePixelFormat::None;
    int tex_w = 0, tex_h = 0;

    ViewportTransform vp;
    DecodedFrame frame;
    bool running = true;
    bool panel_click_held = false; // left button went down on the F3 panel
    bool fullscreen = cfg.fullscreen;
    auto prev_time = std::chrono::steady_clock::now();
    int verify_frames = 0;

    if (cfg.demo_headless_verify) {
        int ow = 0, oh = 0;
        SDL_GetRendererOutputSize(renderer, &ow, &oh);
        vp.recompute(ow, oh, 1920, 1080);
        // Exercise real hotkeys & gestures in headless verification mode
        input.on_key(SDLK_d, 0, true, false, vp);
        input.on_key(SDLK_f, 0, true, false, vp);
        input.on_key(SDLK_1, 0, true, false, vp);
        input.on_mouse_motion(vp.dst_x + 0.44 * vp.dst_w, vp.dst_y + 0.44 * vp.dst_h, vp);
        input.on_key(SDLK_e, 0, true, false, vp);
        input.on_key(SDLK_r, 0, true, false, vp);
        input.on_key(SDLK_h, 0, true, false, vp);
        input.set_mode(InputMode::Calibrating);
    }

    while (running) {
        int out_w = 0, out_h = 0;
        SDL_GetRendererOutputSize(renderer, &out_w, &out_h);
        int win_w = 0, win_h = 0;
        SDL_GetWindowSize(win, &win_w, &win_h);
        double dpi_sx = (win_w > 0) ? static_cast<double>(out_w) / win_w : 1.0;
        double dpi_sy = (win_h > 0) ? static_cast<double>(out_h) / win_h : 1.0;
        vp.recompute(out_w, out_h, 1920, 1080);

        SDL_Event ev;
        while (SDL_PollEvent(&ev)) {
            switch (ev.type) {
                case SDL_QUIT:
                    running = false;
                    break;
                case SDL_MOUSEMOTION:
                    meta.set_mouse(ev.motion.x * dpi_sx, ev.motion.y * dpi_sy);
                    input.on_mouse_motion(ev.motion.x * dpi_sx, ev.motion.y * dpi_sy, vp);
                    break;
                case SDL_MOUSEBUTTONDOWN:
                case SDL_MOUSEBUTTONUP:
                    // Left clicks on the F3 panel (comp tabs/rows) stay on the PC; the release goes with them
                    if (ev.button.button == SDL_BUTTON_LEFT) {
                        if (ev.type == SDL_MOUSEBUTTONDOWN && input.mode() == InputMode::Game &&
                            meta.click(ev.button.x * dpi_sx, ev.button.y * dpi_sy, input)) {
                            panel_click_held = true;
                            break;
                        }
                        if (ev.type == SDL_MOUSEBUTTONUP && panel_click_held) {
                            panel_click_held = false;
                            break;
                        }
                    }
                    input.on_mouse_button(ev.button.button, ev.type == SDL_MOUSEBUTTONDOWN,
                                          static_cast<uint16_t>(SDL_GetModState()),
                                          ev.button.x * dpi_sx, ev.button.y * dpi_sy, vp);
                    break;
                case SDL_MOUSEWHEEL:
                    input.on_mouse_wheel(static_cast<float>(ev.wheel.x), static_cast<float>(ev.wheel.y), vp);
                    break;
                case SDL_TEXTINPUT:
                    input.on_text_input(ev.text.text);
                    break;
                case SDL_KEYDOWN:
                case SDL_KEYUP: {
                    auto cmd = input.on_key(ev.key.keysym.sym, ev.key.keysym.mod,
                                            ev.type == SDL_KEYDOWN, ev.key.repeat != 0, vp);
                    if (cmd.quit) running = false;
                    if (cmd.toggle_hud) hud_state.show_hud = !hud_state.show_hud;
                    if (cmd.toggle_status_bar) hud_state.show_status_bar = !hud_state.show_status_bar;
                    if (cmd.toggle_fullscreen) {
                        fullscreen = !fullscreen;
                        SDL_SetWindowFullscreen(win, fullscreen ? SDL_WINDOW_FULLSCREEN_DESKTOP : 0);
                    }
                    if (cmd.save_profile && input.profile_dirty()) {
                        std::string saved;
                        if (save_profile(profile, &saved)) {
                            input.clear_profile_dirty();
                            input.push_toast("Saved calibration -> " + saved, 0x34D399FFu);
                        }
                    }
                    if (cmd.reload_profile) {
                        profile = load_profile(prof_name);
                        arena.update_profile_ref(profile);
                        input.push_toast("Reloaded profile: " + profile.name, 0x38BDF8FFu);
                    }
                    meta.handle(cmd, frame, input);
                    if (input.mode() == InputMode::Typing) SDL_StartTextInput();
                    else SDL_StopTextInput();
                    break;
                }
                default: break;
            }
        }
        input.flush_pending_motion();

        auto now = std::chrono::steady_clock::now();
        double dt = std::chrono::duration<double>(now - prev_time).count();
        prev_time = now;

        arena.update_profile_ref(profile);
        arena.render_frame(frame, dt);
        meta.feed(frame, profile);
        upload_frame_to_texture(renderer, video_tex, tex_fmt, tex_w, tex_h, frame);

        input.prune_expired_effects();

        SDL_SetRenderDrawColor(renderer, 7, 12, 22, 255);
        SDL_RenderClear(renderer);
        if (video_tex) {
            SDL_Rect dst{vp.dst_x, vp.dst_y, vp.dst_w, vp.dst_h};
            SDL_RenderCopy(renderer, video_tex, nullptr, &dst);
        }
        hud_state.meta = &meta.model();
        hud.render(renderer, vp, profile, input, hud_state);
        SDL_RenderPresent(renderer);

        if (cfg.demo_headless_verify) {
            if (++verify_frames >= 3) {
                LOGI("demo", "Headless verification passed: %d frames, gold=%d, lvl=%d, units=%d",
                     verify_frames, arena.gold(), arena.level(), arena.units_count());
                running = false;
            }
        } else {
            SDL_Delay(12);
        }
    }

    meta.shutdown();
    gestures.stop();
    hud.destroy();
    if (video_tex) SDL_DestroyTexture(video_tex);
    SDL_DestroyRenderer(renderer);
    SDL_DestroyWindow(win);
    SDL_Quit();
    return 0;
}

int run_play_session(const AppConfig& cfg) {
    std::string adb_bin = find_adb_executable(cfg.adb_path);
    if (adb_bin.empty()) {
        LOGE("app", "ADB executable not found! Run 'tft-linux setup --with-adb' or install dev-util/android-tools.");
        return 1;
    }
    std::string server_jar = find_scrcpy_server(cfg.server_path);
    if (server_jar.empty()) {
        LOGE("app", "scrcpy-server not found! Run 'tft-linux setup' to fetch official scrcpy-server v5.1.");
        return 1;
    }

    AdbClient adb(adb_bin);
    adb.start_server();

    auto dev_opt = adb.pick_device(cfg.serial, cfg.prefer_wireless);
    if (!dev_opt) {
        LOGE("app", "No authorized Android device found.");
        auto all = adb.list_devices();
        for (const auto& d : all) {
            LOGW("app", "  Detected %s -> state: %s (%s)",
                 d.serial.c_str(), d.state.c_str(), d.model.c_str());
        }
        LOGI("app", "Tip: Enable USB Debugging, plug in phone (File Transfer mode), accept RSA prompt, or run 'tft-linux doctor'.");
        LOGI("app", "Tip: Try 'tft-linux demo' to test controls & calibration offline right now!");
        return 1;
    }

    const AdbDevice dev = *dev_opt;
    int sdk = adb.get_sdk_version(dev.serial);
    std::string server_ver = detect_server_version(server_jar);
    LOGI("app", "Device: %s (%s, Android SDK %d, %s)",
         dev.serial.c_str(), dev.model.empty() ? "Android" : dev.model.c_str(),
         sdk, dev.is_wireless ? "Wi-Fi" : "USB");

    ServerLaunchOptions launch{};
    launch.serial = dev.serial;
    launch.server_jar_path = server_jar;
    launch.server_version = server_ver;
    launch.virtual_display = cfg.virtual_display && (sdk == 0 || sdk >= 29);
    launch.virtual_spec = cfg.virtual_spec;
    launch.flex_display = cfg.flex_display && launch.virtual_display;
    launch.video_codec = cfg.video_codec;
    launch.video_bitrate = cfg.video_bitrate;
    launch.max_size = cfg.max_size;
    launch.max_fps = cfg.max_fps;
    launch.low_latency_tune = cfg.low_latency_tune;
    launch.audio = cfg.audio && (sdk == 0 || sdk >= 30);
    launch.audio_codec = cfg.audio_codec;
    launch.audio_source = cfg.audio_source;
    launch.audio_dup = cfg.audio_dup;
    launch.stay_awake = cfg.stay_awake;
    launch.screen_off = cfg.screen_off;

    if (cfg.virtual_display && sdk > 0 && sdk < 29) {
        LOGW("app", "Android SDK %d < 29 (Android 10): automatically using mirror mode instead of virtual display", sdk);
    }
    if (cfg.audio && sdk > 0 && sdk < 30) {
        LOGW("app", "Android SDK %d < 30 (Android 11): audio forwarding unsupported, disabling audio", sdk);
    }

    ScrcpyServerSession session(adb);
    std::string err;
    bool started = session.start(launch, &err);

    // Fallback 1: retry without low-latency encoder hints / H.264 plain
    if (!started && (launch.low_latency_tune || launch.video_codec != "h264")) {
        LOGW("app", "Initial start failed (%s). Retrying with plain H.264...", err.c_str());
        launch.low_latency_tune = false;
        launch.video_codec = "h264";
        started = session.start(launch, &err);
    }
    // Fallback 2: if OEM blocks virtual display, fall back gracefully to physical mirror
    if (!started && launch.virtual_display) {
        LOGW("app", "Virtual display start failed (%s). Retrying in physical mirror mode...", err.c_str());
        launch.virtual_display = false;
        launch.flex_display = false;
        started = session.start(launch, &err);
    }
    if (!started) {
        LOGE("app", "Unable to start scrcpy session: %s", err.c_str());
        return 1;
    }

    // Apply initial device commands
    bool screen_is_off = false;
    if (cfg.screen_off) {
        session.send_set_display_power(false);
        screen_is_off = true;
    }

    // Initialize native Wayland + PipeWire SDL2
    configure_linux_sdl_env(false);
    SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, "2");
    SDL_SetHint(SDL_HINT_VIDEO_WAYLAND_ALLOW_LIBDECOR, "1");

    uint32_t sdl_subs = SDL_INIT_VIDEO | (launch.audio ? SDL_INIT_AUDIO : 0u);
    if (SDL_Init(sdl_subs) != 0) {
        LOGE("app", "SDL_Init failed: %s", SDL_GetError());
        session.stop();
        return 1;
    }

    uint32_t new_frame_event = SDL_RegisterEvents(1);

    VideoDecoder video;
    video.start(session.video_fd(), cfg.hwdec, [new_frame_event]() {
        if (new_frame_event != static_cast<uint32_t>(-1)) {
            SDL_Event ev{};
            ev.type = new_frame_event;
            SDL_PushEvent(&ev);
        }
    });

    AudioPlayer audio;
    if (launch.audio && session.audio_fd() >= 0) {
        audio.start(session.audio_fd());
    }

    std::atomic<bool> cancel_launch{false};
    std::thread launch_thread;
    if (cfg.auto_launch_tft && !cfg.package_name.empty()) {
        std::string pkg = cfg.package_name;
        std::string serial = dev.serial;
        bool is_virtual = launch.virtual_display;
        launch_thread = std::thread([&adb, &session, &cancel_launch, pkg, serial, is_virtual]() {
            int cur_user = adb.get_current_user(serial);
            if (cur_user > 0) {
                // Secondary Android/GrapheneOS profile: scrcpy START_APP only queries user 0,
                // so launch directly via `am start --user <cur_user> --display <vd_id>`.
                int target_disp = 0;
                if (is_virtual) {
                    for (int attempt = 0; attempt < 20 && !cancel_launch.load(); ++attempt) {
                        int vd_id = adb.find_display_id_by_name(serial, "TFT-Linux");
                        if (vd_id > 0) {
                            target_disp = vd_id;
                            break;
                        }
                        std::this_thread::sleep_for(std::chrono::milliseconds(80));
                    }
                }
                if (cancel_launch.load()) return;
                // Right after a client restart the previous "TFT-Linux" display may still be
                // tearing down and be found first: retry, re-resolving the display each time.
                bool launched = false;
                for (int attempt = 0; attempt < 6 && !cancel_launch.load(); ++attempt) {
                    LOGI("app", "Launching %s for user %d on display %d...",
                         pkg.c_str(), cur_user, target_disp);
                    if (adb.launch_app_for_user(serial, pkg, cur_user, target_disp)) {
                        launched = true;
                        break;
                    }
                    std::this_thread::sleep_for(std::chrono::milliseconds(700));
                    if (is_virtual) {
                        int vd_id = adb.find_display_id_by_name(serial, "TFT-Linux");
                        if (vd_id > 0) target_disp = vd_id;
                    }
                }
                if (!launched && !cancel_launch.load()) {
                    LOGW("app", "am start failed for user %d; falling back to scrcpy START_APP", cur_user);
                    if (session.is_running()) session.send_start_app(pkg);
                }
            } else {
                LOGI("app", "Launching %s on device...", pkg.c_str());
                if (session.is_running()) session.send_start_app(pkg);
            }
        });
    }

    // Auto-select matching profile if user did not pass --profile
    std::string prof_name = cfg.profile_name;
    if (prof_name.empty()) {
        prof_name = launch.virtual_display ? "tft-16x9-virtual" : "tft-20x9-phone";
    }
    TftProfile profile = load_profile(prof_name);

    uint32_t win_flags = SDL_WINDOW_RESIZABLE | SDL_WINDOW_ALLOW_HIGHDPI;
    if (cfg.fullscreen) win_flags |= SDL_WINDOW_FULLSCREEN_DESKTOP;

    std::string title = "TFTLinux — " + session.device_name() +
                        (launch.virtual_display ? " [Virtual Display]" : " [Mirror]");
    SDL_Window* win = SDL_CreateWindow(title.c_str(),
                                       SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED,
                                       1600, 900, win_flags);
    if (!win) {
        LOGE("app", "SDL_CreateWindow failed: %s", SDL_GetError());
        audio.stop();
        video.stop();
        session.stop();
        SDL_Quit();
        return 1;
    }

    SDL_Renderer* renderer = SDL_CreateRenderer(win, -1, SDL_RENDERER_ACCELERATED);
    if (!renderer) renderer = SDL_CreateRenderer(win, -1, SDL_RENDERER_SOFTWARE);

    GestureRunner gestures(session, true);
    TftInputEngine input(session, gestures, profile);
    HudOverlay hud;

    HudRenderState hud_state;
    hud_state.show_hud = cfg.show_hud;
    hud_state.show_status_bar = cfg.show_status_bar;
    hud_state.is_demo = false;
    hud_state.screen_off = screen_is_off;
    hud_state.device_label = session.device_name();

    MetaOverlayController meta;
    std::string meta_msg = meta.init(cfg.overlay, cfg.ocr_langs);

    SDL_Texture* video_tex = nullptr;
    FramePixelFormat tex_fmt = FramePixelFormat::None;
    int tex_w = 0, tex_h = 0;

    DecodedFrame cur_frame;
    uint64_t last_seq = 0;
    ViewportTransform vp;
    bool running = true;
    bool panel_click_held = false; // left button went down on the F3 panel
    bool fullscreen = cfg.fullscreen;
    auto last_flex_resize = std::chrono::steady_clock::now();

    input.push_toast("Connected to " + session.device_name() + " — Press F9 to calibrate buttons!", 0x34D399FFu, 3.5);
    if (!meta_msg.empty()) input.push_toast(meta_msg, 0xF5C542FFu, 4.0);

    while (running) {
        if (video.has_ended()) {
            LOGW("app", "Video stream ended (device disconnected or server stopped).");
            break;
        }

        int out_w = 0, out_h = 0;
        SDL_GetRendererOutputSize(renderer, &out_w, &out_h);
        int win_w = 0, win_h = 0;
        SDL_GetWindowSize(win, &win_w, &win_h);
        double dpi_sx = (win_w > 0) ? static_cast<double>(out_w) / win_w : 1.0;
        double dpi_sy = (win_h > 0) ? static_cast<double>(out_h) / win_h : 1.0;

        VideoStats vstats = video.stats();
        int fw = (cur_frame.width > 0) ? cur_frame.width : (vstats.width > 0 ? vstats.width : 1920);
        int fh = (cur_frame.height > 0) ? cur_frame.height : (vstats.height > 0 ? vstats.height : 1080);
        vp.recompute(out_w, out_h, fw, fh);

        SDL_Event ev;
        // Wait up to 16ms for either a new decoded frame event or an input event (ultra-low CPU idle!)
        bool got_ev = (SDL_WaitEventTimeout(&ev, 16) != 0);
        while (got_ev) {
            switch (ev.type) {
                case SDL_QUIT:
                    running = false;
                    break;
                case SDL_WINDOWEVENT:
                    if (ev.window.event == SDL_WINDOWEVENT_SIZE_CHANGED && launch.flex_display) {
                        auto now = std::chrono::steady_clock::now();
                        if (std::chrono::duration<double>(now - last_flex_resize).count() > 0.25) {
                            uint16_t rw = static_cast<uint16_t>(std::clamp(ev.window.data1 & ~7, 640, 3840));
                            uint16_t rh = static_cast<uint16_t>(std::clamp(ev.window.data2 & ~7, 360, 2160));
                            session.send_resize_display(rw, rh);
                            last_flex_resize = now;
                        }
                    }
                    break;
                case SDL_MOUSEMOTION:
                    meta.set_mouse(ev.motion.x * dpi_sx, ev.motion.y * dpi_sy);
                    input.on_mouse_motion(ev.motion.x * dpi_sx, ev.motion.y * dpi_sy, vp);
                    break;
                case SDL_MOUSEBUTTONDOWN:
                case SDL_MOUSEBUTTONUP:
                    // Left clicks on the F3 panel (comp tabs/rows) stay on the PC; the release goes with them
                    if (ev.button.button == SDL_BUTTON_LEFT) {
                        if (ev.type == SDL_MOUSEBUTTONDOWN && input.mode() == InputMode::Game &&
                            meta.click(ev.button.x * dpi_sx, ev.button.y * dpi_sy, input)) {
                            panel_click_held = true;
                            break;
                        }
                        if (ev.type == SDL_MOUSEBUTTONUP && panel_click_held) {
                            panel_click_held = false;
                            break;
                        }
                    }
                    input.on_mouse_button(ev.button.button, ev.type == SDL_MOUSEBUTTONDOWN,
                                          static_cast<uint16_t>(SDL_GetModState()),
                                          ev.button.x * dpi_sx, ev.button.y * dpi_sy, vp);
                    break;
                case SDL_MOUSEWHEEL:
                    input.on_mouse_wheel(static_cast<float>(ev.wheel.x), static_cast<float>(ev.wheel.y), vp);
                    break;
                case SDL_TEXTINPUT:
                    input.on_text_input(ev.text.text);
                    break;
                case SDL_KEYDOWN:
                case SDL_KEYUP: {
                    auto cmd = input.on_key(ev.key.keysym.sym, ev.key.keysym.mod,
                                            ev.type == SDL_KEYDOWN, ev.key.repeat != 0, vp);
                    if (cmd.quit) running = false;
                    if (cmd.toggle_hud) hud_state.show_hud = !hud_state.show_hud;
                    if (cmd.toggle_status_bar) hud_state.show_status_bar = !hud_state.show_status_bar;
                    if (cmd.toggle_fullscreen) {
                        fullscreen = !fullscreen;
                        SDL_SetWindowFullscreen(win, fullscreen ? SDL_WINDOW_FULLSCREEN_DESKTOP : 0);
                    }
                    if (cmd.toggle_screen_power) {
                        screen_is_off = !screen_is_off;
                        session.send_set_display_power(!screen_is_off);
                        hud_state.screen_off = screen_is_off;
                        input.push_toast(screen_is_off ? "Phone screen OFF [F5]" : "Phone screen ON [F5]");
                    }
                    if (cmd.save_profile && input.profile_dirty()) {
                        std::string saved;
                        if (save_profile(profile, &saved)) {
                            input.clear_profile_dirty();
                            input.push_toast("Saved calibration -> " + saved, 0x34D399FFu);
                        }
                    }
                    if (cmd.reload_profile) {
                        profile = load_profile(prof_name);
                        input.push_toast("Reloaded profile: " + profile.name, 0x38BDF8FFu);
                    }
                    meta.handle(cmd, cur_frame, input);
                    if (input.mode() == InputMode::Typing) SDL_StartTextInput();
                    else SDL_StopTextInput();
                    break;
                }
                default: break;
            }
            got_ev = (SDL_PollEvent(&ev) != 0);
        }
        input.flush_pending_motion();

        if (video.consume_latest_frame(last_seq, cur_frame)) {
            last_seq = cur_frame.sequence;
            upload_frame_to_texture(renderer, video_tex, tex_fmt, tex_w, tex_h, cur_frame);
            meta.feed(cur_frame, profile);
            vp.recompute(out_w, out_h, cur_frame.width, cur_frame.height);
        }

        input.prune_expired_effects();
        hud_state.video = video.stats();
        hud_state.audio_active = audio.is_active();

        SDL_SetRenderDrawColor(renderer, 7, 12, 22, 255);
        SDL_RenderClear(renderer);
        if (video_tex) {
            SDL_Rect dst{vp.dst_x, vp.dst_y, vp.dst_w, vp.dst_h};
            SDL_RenderCopy(renderer, video_tex, nullptr, &dst);
        }
        hud_state.meta = &meta.model();
        hud.render(renderer, vp, profile, input, hud_state);
        SDL_RenderPresent(renderer);
    }

    // Restore phone screen power cleanly on exit
    cancel_launch.store(true);
    if (launch_thread.joinable()) {
        launch_thread.join();
    }
    if (screen_is_off) {
        session.send_set_display_power(true);
    }

    meta.shutdown();
    gestures.stop();
    hud.destroy();
    if (video_tex) SDL_DestroyTexture(video_tex);
    SDL_DestroyRenderer(renderer);
    SDL_DestroyWindow(win);
    audio.stop();
    video.stop();
    session.stop();
    SDL_Quit();
    return 0;
}

} // namespace tft
