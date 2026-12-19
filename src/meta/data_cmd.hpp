#pragma once

#include "cli.hpp"

namespace tft {

// tft-linux data [status|update] [--set TFTSetN] [--lang es_es] [--no-icons] [--force]
int run_data_cmd(const AppConfig& cfg);

// tft-linux vision --image capture.png [--profile NAME] [--dump DIR]
int run_vision_cmd(const AppConfig& cfg);

} // namespace tft
