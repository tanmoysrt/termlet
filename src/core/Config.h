#pragma once
#include <Arduino.h>

namespace Config {

constexpr const char *HOSTNAME = "termlet";
constexpr const char *HOTSPOT_SSID = "termlet-1.0";
constexpr const char *NVS_NAMESPACE = "termlet";

constexpr uint32_t CPU_FREQUENCY_MHZ = 160;
constexpr int LED_PIN = 2;
constexpr int RESET_PIN = 0;

constexpr unsigned long TARGET_BAUD_RATE = 115200;
constexpr uint16_t HTTP_PORT = 80;
constexpr uint16_t TERMINAL_WS_PORT = 81;

constexpr const char *PROTOCOL_MARKER = "\x1b_termlet;";
constexpr size_t PROTOCOL_MARKER_LENGTH = 11;
constexpr const char *PROTOCOL_END = "\x1b\\";

}  // namespace Config
