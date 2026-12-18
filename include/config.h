#pragma once
#include <stdint.h>

// Shown in the web UI; bump when you release a build
constexpr const char *FW_VERSION = "0.10.0";

// Web UI login. Leave the password empty for no login (anyone on your
// network can then upload files and firmware). User name is "admin".
constexpr const char *WEB_USER = "admin";
constexpr const char *WEB_PASSWORD = "";

// RGB LED brightness, 0-255 (255 = full). Raise or lower to taste.
constexpr uint8_t LED_BRIGHTNESS = 20;

// Device name: Wi-Fi hostname and http://flipzero.local
constexpr const char *DEVICE_NAME = "flipzero";

// Setup hotspot, used when no Wi-Fi is saved or the saved one can't be reached.
// The SSID gets the last 4 hex digits of the MAC appended, e.g. flipzero-69B8
constexpr const char *AP_SSID_PREFIX = "flipzero-";
constexpr const char *AP_PASSWORD = "flipzero";   // min 8 chars for WPA2

// How long to try the saved Wi-Fi at boot before opening the setup hotspot
constexpr uint32_t WIFI_CONNECT_TIMEOUT_MS = 20000;
