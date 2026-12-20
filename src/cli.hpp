#pragma once

#include <cstdint>
#include <string>

namespace tft {

enum class Command {
    Play,
    Demo,
    Setup,
    Doctor,
    Wireless,
    Profiles,
    Data,
    Vision,
    Help,
    Version,
};

struct AppConfig {
    Command command = Command::Play;

    // Connection / ADB
    std::string serial;
    bool prefer_wireless = false;
    uint16_t wireless_port = 5555;
    std::string pair_address; // optional ip:port for `adb pair`
    std::string pair_code;

    // Display mode
    bool virtual_display = true;
    std::string virtual_spec = "1280x720/160"; // WIDTHxHEIGHT/DPI (720p: the phone renders less, runs cooler)
    int virtual_dpi = 0; // --dpi: overrides the density in virtual_spec (lower = smaller TFT UI)
    bool flex_display = false;
    bool auto_launch_tft = true;
    std::string package_name = "com.riotgames.league.teamfighttactics";
    bool use_pbe = false;

    // Video tuning
    std::string video_codec = "h264"; // h264, h265, av1
    uint32_t video_bitrate = 12'000'000;
    uint16_t max_size = 1920; // used in mirror mode
    uint16_t max_fps = 60;
    bool low_latency_tune = true;
    std::string hwdec = "auto"; // auto, cuda, vaapi, vulkan, off

    // Audio
    bool audio = true;
    std::string audio_codec = "opus";
    std::string audio_source = "output"; // output, playback
    bool audio_dup = false;

    // Device behavior
    bool screen_off = false;
    bool stay_awake = true;

    // Window / UI / Profile
    bool fullscreen = false;
    bool show_hud = true;
    bool show_status_bar = true;
    std::string profile_name; // auto-selected from mode if empty
    std::string adb_path;
    std::string server_path;

    // Setup flags
    bool setup_include_adb = false;
    bool setup_force = false;

    // Diagnostics / logging
    // Overlay data / vision
    std::string data_action = "status"; // data: status | update
    std::string set_mutator;            // data update: force e.g. TFTSet17 (default auto-detect)
    std::string data_lang = "es_es";    // CommunityDragon locale
    bool data_no_icons = false;
    std::string vision_image;           // vision: PNG capture to analyze
    std::string vision_dump;            // vision: dir for crops + annotated.png
    std::string ocr_langs = "spa+eng";  // Tesseract languages
    bool overlay = true;                // live shop reader + meta overlay in play/demo

    bool verbose = false;
    bool demo_headless_verify = false; // render test frames and exit cleanly
};

struct CliParseResult {
    bool ok = true;
    AppConfig config;
    std::string error;
};

CliParseResult parse_cli(int argc, char** argv);
void print_usage(const char* prog);
uint32_t parse_bitrate_string(const std::string& s, bool* ok = nullptr);

} // namespace tft
