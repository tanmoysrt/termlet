#pragma once
#include <Arduino.h>

namespace Config {

constexpr const char *HOSTNAME = "termlet";
constexpr const char *HOTSPOT_SSID = "termlet-1.0";

#if defined(ESP8266)
// NodeMCU / Wemos D1 Mini (ESP-12E/F): GPIO2 built-in LED (active LOW), GPIO0 FLASH button.
constexpr int LED_PIN = 2;
constexpr bool LED_ACTIVE_LOW = true;
constexpr int RESET_PIN = 0;
constexpr const char *RESET_BUTTON_LABEL = "FLASH";
constexpr size_t SERIAL_HISTORY_BYTES = 2048;
constexpr size_t SERIAL_RX_BUFFER_BYTES = 5120;
constexpr size_t SERIAL_RX_SETUP_BYTES = 512;
#elif defined(ESP32)
// Standard ESP32 DevKit: GPIO2 built-in LED (active HIGH), GPIO0 BOOT button.
constexpr int LED_PIN = 2;
constexpr bool LED_ACTIVE_LOW = false;
constexpr int RESET_PIN = 0;
constexpr const char *RESET_BUTTON_LABEL = "BOOT";
constexpr size_t SERIAL_HISTORY_BYTES = 8192;
constexpr size_t SERIAL_RX_BUFFER_BYTES = 8192;
constexpr size_t SERIAL_RX_SETUP_BYTES = 1024;
#else
#error "Unsupported board: termlet targets ESP8266 and ESP32."
#endif

constexpr unsigned long TARGET_BAUD_RATE = 115200;
constexpr uint16_t HTTP_PORT = 80;
constexpr uint16_t TERMINAL_WS_PORT = 81;

constexpr char PROTOCOL_MARKER[] = "\x1b_termlet;";
constexpr size_t PROTOCOL_MARKER_LENGTH = sizeof(PROTOCOL_MARKER) - 1;
constexpr char PROTOCOL_END[] = "\x1b\\";

}  // namespace Config
