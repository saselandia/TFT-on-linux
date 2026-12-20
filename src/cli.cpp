#include "cli.hpp"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <iostream>

namespace tft {

uint32_t parse_bitrate_string(const std::string& raw, bool* ok) {
    if (ok) *ok = false;
    if (raw.empty()) return 0;

    std::string s = raw;
    double mult = 1.0;
    char last = static_cast<char>(std::toupper(static_cast<unsigned char>(s.back())));
    if (last == 'M') {
        mult = 1'000'000.0;
        s.pop_back();
    } else if (last == 'K') {
        mult = 1'000.0;
        s.pop_back();
    }
    if (s.empty()) return 0;

    char* end = nullptr;
    double val = std::strtod(s.c_str(), &end);
    if (!end || *end != '\0' || val <= 0.0) {
        return 0;
    }
    double scaled = val * mult;
    if (scaled < 100'000.0 || scaled > 200'000'000.0) {
        return 0;
    }
    if (ok) *ok = true;
    return static_cast<uint32_t>(scaled);
}

void print_usage(const char* prog) {
    std::printf(
        "TFTLinux v1.0.0 — Native Wayland/Hyprland Teamfight Tactics client via scrcpy v5.1\n\n"
        "Usage:\n"
        "  %s [command] [options]\n\n"
        "Commands:\n"
        "  play        Launch TFT session on connected Android device (default)\n"
        "  demo        Launch interactive offline 16:9 TFT Arena simulator & calibrator\n"
        "  setup       Download official scrcpy-server v5.1 (and optionally adb) with SHA-256 check\n"
        "  doctor      Run full environment, Wayland/PipeWire, GPU, ADB & phone diagnostics\n"
        "  wireless    Enable wireless ADB (USB->TCP/IP or Android 11+ pairing)\n"
        "  profiles    List available calibration profiles and config paths\n"
        "  data        Overlay data: 'data update' fetches the live set + icons from CommunityDragon,\n"
        "              'data comps' downloads the latest comps JSON (TFT_LINUX_COMPS_URL to override),\n"
        "              'data status' shows the cached set and loaded comps\n"
        "  vision      Test the shop OCR on a capture: vision --image cap.png [--dump DIR]\n\n"
        "Display & Launch Options:\n"
        "  --virtual SPEC      Virtual display WxH/DPI (default: 1280x720/160)\n"
        "  --720p              Shortcut for --virtual 1280x720/160 (default: phone runs cooler,\n"
        "                      the PC scales it up to the window)\n"
        "  --1440p             Shortcut for --virtual 2560x1440/320\n"
        "  --1080p             Shortcut for --virtual 1920x1080/240\n"
        "  --compact           TFT Mobile compact UI: 1280x724 virtual display (not exact 16:9,\n"
        "                      so TFT uses its smaller shop) + profile tft-mobile-compact\n"
        "  --dpi N             Virtual display density (lower = smaller TFT UI/shop),\n"
        "                      e.g. --1440p --dpi 240 (default 320 for 1440p)\n"
        "  --flex              Enable resizable virtual display (scrcpy flex_display)\n"
        "  --mirror            Mirror physical phone screen instead of virtual display\n"
        "  --pbe               Launch TFT PBE package instead of live TFT\n"
        "  --package PKG       Custom Android package name to auto-launch\n"
        "  --no-launch         Do not auto-launch TFT app on connect\n"
        "  --fullscreen, -f    Start in fullscreen mode\n\n"
        "Performance & Media Options:\n"
        "  --codec CODEC       Video codec: h264 (default), h265, av1\n"
        "  --bitrate RATE      Video bitrate, e.g. 12M, 20M, 8000K (default: 12M)\n"
        "  --fps N             Max capture FPS (default: 60)\n"
        "  --size N            Max dimension in --mirror mode (default: 1920)\n"
        "  --hwdec MODE        GPU video decode: auto (default), cuda, vaapi, vulkan, off\n"
        "  --no-tune           Disable low-latency Android MediaFormat encoder hints\n"
        "  --audio             Forward device audio to PC via PipeWire/SDL (default: on)\n"
        "  --no-audio          Disable audio forwarding\n"
        "  --audio-dup         Keep audio playing on phone too (Android 13+ playback dup)\n"
        "  --screen-off        Turn off physical phone display while playing (F5 toggles)\n"
        "  --screen-on         Keep physical phone display turned on (default)\n\n"
        "Device & Profile Options:\n"
        "  --serial SERIAL     Target specific ADB serial (USB or IP:port)\n"
        "  --wireless          Prefer TCP/IP wireless ADB device\n"
        "  --profile NAME      Calibration profile name or JSON path\n"
        "  --no-hud            Hide keybind HUD badges on startup (F1 toggles)\n"
        "  --adb PATH          Override path to adb executable\n"
        "  --server PATH       Override path to scrcpy-server jar\n\n"
        "Setup / Wireless Options:\n"
        "  --with-adb          (setup) Also install official adb from scrcpy v5.1 Linux bundle\n"
        "  --force             (setup) Re-download runtime files even if already present\n"
        "  --port PORT         (wireless) TCP port for adb tcpip (default: 5555)\n"
        "  --pair IP:PORT      (wireless) Pair using Android 11+ Wireless Debugging\n"
        "  --code CODE         (wireless) 6-digit pairing code for --pair\n\n"
        "Overlay Options:\n"
        "  --no-overlay        Disable live shop reader and meta overlay (F3 panel)\n"
        "  --ocr-langs L       Tesseract languages (default: spa+eng)\n"
        "  --set MUTATOR       (data update) Force a set, e.g. TFTSet17 (default: auto)\n"
        "  --lang LOCALE       (data update) CommunityDragon locale (default: es_es)\n"
        "  --no-icons          (data update) Skip icon downloads\n"
        "  --image PNG         (vision) Capture to analyze\n"
        "  --dump DIR          (vision) Write crops and annotated.png\n\n"
        "Misc:\n"
        "  -v, --verbose       Verbose debug logging\n"
        "  -h, --help          Show this help\n"
        "  -V, --version       Show version\n",
        prog
    );
}

CliParseResult parse_cli(int argc, char** argv) {
    CliParseResult res;
    auto& cfg = res.config;

    if (const char* env_serial = std::getenv("ADB_SERIAL")) {
        if (*env_serial) cfg.serial = env_serial;
    }

    int i = 1;
    if (i < argc && argv[i][0] != '-') {
        std::string cmd = argv[i];
        if (cmd == "play") {
            cfg.command = Command::Play;
            i++;
        } else if (cmd == "demo") {
            cfg.command = Command::Demo;
            i++;
        } else if (cmd == "setup") {
            cfg.command = Command::Setup;
            i++;
        } else if (cmd == "doctor") {
            cfg.command = Command::Doctor;
            i++;
        } else if (cmd == "wireless") {
            cfg.command = Command::Wireless;
            i++;
        } else if (cmd == "profiles") {
            cfg.command = Command::Profiles;
            i++;
        } else if (cmd == "data") {
            cfg.command = Command::Data;
            i++;
            if (i < argc && argv[i][0] != '-') {
                cfg.data_action = argv[i++];
                if (cfg.data_action != "update" && cfg.data_action != "status" && cfg.data_action != "comps") {
                    res.ok = false;
                    res.error = "Unknown data action (use update, comps or status): " + cfg.data_action;
                    return res;
                }
            }
        } else if (cmd == "vision") {
            cfg.command = Command::Vision;
            i++;
        } else if (cmd == "help") {
            cfg.command = Command::Help;
            return res;
        } else {
            res.ok = false;
            res.error = "Unknown command: " + cmd;
            return res;
        }
    }

    auto need_arg = [&](const std::string& flag) -> std::string {
        if (i + 1 >= argc) {
            res.ok = false;
            res.error = "Missing value for option: " + flag;
            return {};
        }
        return argv[++i];
    };

    for (; i < argc && res.ok; ++i) {
        std::string arg = argv[i];
        if (arg == "-h" || arg == "--help") {
            cfg.command = Command::Help;
            return res;
        } else if (arg == "-V" || arg == "--version") {
            cfg.command = Command::Version;
            return res;
        } else if (arg == "-v" || arg == "--verbose") {
            cfg.verbose = true;
        } else if (arg == "--virtual") {
            cfg.virtual_display = true;
            cfg.virtual_spec = need_arg(arg);
        } else if (arg == "--1440p") {
            cfg.virtual_display = true;
            cfg.virtual_spec = "2560x1440/320";
        } else if (arg == "--720p") {
            cfg.virtual_display = true;
            cfg.virtual_spec = "1280x720/160";
        } else if (arg == "--1080p") {
            cfg.virtual_display = true;
            cfg.virtual_spec = "1920x1080/240";
        } else if (arg == "--compact") {
            cfg.virtual_display = true;
            cfg.virtual_spec = "1280x724/160";
            if (cfg.profile_name.empty()) cfg.profile_name = "tft-mobile-compact";
        } else if (arg == "--dpi") {
            std::string v = need_arg(arg);
            if (!res.ok) break;
            int d = std::atoi(v.c_str());
            if (d < 120 || d > 640) {
                res.ok = false;
                res.error = "Invalid --dpi (120..640): " + v;
            } else {
                cfg.virtual_dpi = d;
            }
        } else if (arg == "--flex") {
            cfg.virtual_display = true;
            cfg.flex_display = true;
        } else if (arg == "--mirror") {
            cfg.virtual_display = false;
            cfg.flex_display = false;
        } else if (arg == "--pbe") {
            cfg.use_pbe = true;
            cfg.package_name = "com.riotgames.league.teamfighttactics.pbe";
        } else if (arg == "--package") {
            cfg.package_name = need_arg(arg);
        } else if (arg == "--no-launch") {
            cfg.auto_launch_tft = false;
        } else if (arg == "-f" || arg == "--fullscreen") {
            cfg.fullscreen = true;
        } else if (arg == "--codec") {
            cfg.video_codec = need_arg(arg);
            if (cfg.video_codec != "h264" && cfg.video_codec != "h265" && cfg.video_codec != "av1") {
                res.ok = false;
                res.error = "Unsupported video codec (use h264, h265, or av1): " + cfg.video_codec;
            }
        } else if (arg == "--bitrate") {
            std::string v = need_arg(arg);
            if (!res.ok) break;
            bool parsed_ok = false;
            uint32_t br = parse_bitrate_string(v, &parsed_ok);
            if (!parsed_ok) {
                res.ok = false;
                res.error = "Invalid bitrate: " + v + " (example: 12M or 8000K)";
            } else {
                cfg.video_bitrate = br;
            }
        } else if (arg == "--fps") {
            std::string v = need_arg(arg);
            if (!res.ok) break;
            int fps = std::atoi(v.c_str());
            if (fps < 15 || fps > 240) {
                res.ok = false;
                res.error = "Invalid --fps value (15..240): " + v;
            } else {
                cfg.max_fps = static_cast<uint16_t>(fps);
            }
        } else if (arg == "--size") {
            std::string v = need_arg(arg);
            if (!res.ok) break;
            int sz = std::atoi(v.c_str());
            if (sz < 480 || sz > 4096) {
                res.ok = false;
                res.error = "Invalid --size value (480..4096): " + v;
            } else {
                cfg.max_size = static_cast<uint16_t>(sz);
            }
        } else if (arg == "--hwdec") {
            cfg.hwdec = need_arg(arg);
            if (cfg.hwdec != "auto" && cfg.hwdec != "cuda" && cfg.hwdec != "vaapi" &&
                cfg.hwdec != "vulkan" && cfg.hwdec != "off") {
                res.ok = false;
                res.error = "Invalid --hwdec mode (auto|cuda|vaapi|vulkan|off): " + cfg.hwdec;
            }
        } else if (arg == "--no-tune") {
            cfg.low_latency_tune = false;
        } else if (arg == "--audio") {
            cfg.audio = true;
        } else if (arg == "--no-audio") {
            cfg.audio = false;
        } else if (arg == "--audio-dup") {
            cfg.audio = true;
            cfg.audio_source = "playback";
            cfg.audio_dup = true;
        } else if (arg == "--screen-off") {
            cfg.screen_off = true;
        } else if (arg == "--screen-on") {
            cfg.screen_off = false;
        } else if (arg == "--serial") {
            cfg.serial = need_arg(arg);
        } else if (arg == "--wireless") {
            cfg.prefer_wireless = true;
        } else if (arg == "--profile") {
            cfg.profile_name = need_arg(arg);
        } else if (arg == "--no-hud") {
            cfg.show_hud = false;
        } else if (arg == "--adb") {
            cfg.adb_path = need_arg(arg);
        } else if (arg == "--server") {
            cfg.server_path = need_arg(arg);
        } else if (arg == "--with-adb") {
            cfg.setup_include_adb = true;
        } else if (arg == "--force") {
            cfg.setup_force = true;
        } else if (arg == "--port") {
            std::string v = need_arg(arg);
            if (!res.ok) break;
            int p = std::atoi(v.c_str());
            if (p < 1024 || p > 65535) {
                res.ok = false;
                res.error = "Invalid --port (1024..65535): " + v;
            } else {
                cfg.wireless_port = static_cast<uint16_t>(p);
            }
        } else if (arg == "--pair") {
            cfg.pair_address = need_arg(arg);
        } else if (arg == "--code") {
            cfg.pair_code = need_arg(arg);
        } else if (arg == "--no-overlay") {
            cfg.overlay = false;
        } else if (arg == "--ocr-langs") {
            cfg.ocr_langs = need_arg(arg);
        } else if (arg == "--set") {
            cfg.set_mutator = need_arg(arg);
        } else if (arg == "--lang") {
            cfg.data_lang = need_arg(arg);
        } else if (arg == "--no-icons") {
            cfg.data_no_icons = true;
        } else if (arg == "--image") {
            cfg.vision_image = need_arg(arg);
        } else if (arg == "--dump") {
            cfg.vision_dump = need_arg(arg);
        } else if (arg == "--headless-verify") {
            cfg.demo_headless_verify = true;
        } else {
            res.ok = false;
            res.error = "Unknown option: " + arg;
        }
    }

    if (res.ok && cfg.virtual_dpi > 0) {
        std::string size = cfg.virtual_spec.substr(0, cfg.virtual_spec.find('/'));
        cfg.virtual_spec = size + "/" + std::to_string(cfg.virtual_dpi);
    }
    return res;
}

} // namespace tft
