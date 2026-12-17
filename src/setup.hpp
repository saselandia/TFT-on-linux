#pragma once

#include "cli.hpp"

namespace tft {

int run_setup(const AppConfig& cfg);
int run_doctor(const AppConfig& cfg);
int run_wireless(const AppConfig& cfg);
int run_profiles_cmd(const AppConfig& cfg);

} // namespace tft
