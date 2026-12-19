#include "app.hpp"
#include "cli.hpp"
#include "log.hpp"
#include "meta/data_cmd.hpp"
#include "setup.hpp"

#include <cstdio>

int main(int argc, char** argv) {
    auto parsed = tft::parse_cli(argc, argv);
    if (!parsed.ok) {
        std::fprintf(stderr, "Error: %s\n\n", parsed.error.c_str());
        tft::print_usage(argv[0]);
        return 2;
    }

    const auto& cfg = parsed.config;
    if (cfg.verbose) {
        tft::Logger::instance().set_level(tft::LogLevel::Debug);
    }

    switch (cfg.command) {
        case tft::Command::Help:
            tft::print_usage(argv[0]);
            return 0;
        case tft::Command::Version:
            std::printf("tft-linux 1.0.0 (scrcpy v5.1 native protocol client)\n");
            return 0;
        case tft::Command::Setup:
            return tft::run_setup(cfg);
        case tft::Command::Doctor:
            return tft::run_doctor(cfg);
        case tft::Command::Wireless:
            return tft::run_wireless(cfg);
        case tft::Command::Profiles:
            return tft::run_profiles_cmd(cfg);
        case tft::Command::Data:
            return tft::run_data_cmd(cfg);
        case tft::Command::Vision:
            return tft::run_vision_cmd(cfg);
        case tft::Command::Demo:
            return tft::run_demo_session(cfg);
        case tft::Command::Play:
            return tft::run_play_session(cfg);
    }
    return 0;
}
