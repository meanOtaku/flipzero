#pragma once
// Force-included into every source file (see platformio.ini).
//
// Memory budget. Wi-Fi (home + hub), internet sharing (NAT), the web UI and
// Bluetooth all share ~300 KB of RAM. The Arduino 3.x core's sdkconfig sizes
// some buffers for bigger jobs; this file shrinks them for flipzero.
// sdkconfig.h is #pragma once: loaded here first, later includes are no-ops,
// so the values below are what the libraries compiled with flipzero see.
#include "sdkconfig.h"

// ---- Bluetooth: scan only, no connections (was ~40 KB of host buffers) ----

#undef CONFIG_BT_NIMBLE_MSYS1_BLOCK_COUNT
#define CONFIG_BT_NIMBLE_MSYS1_BLOCK_COUNT 12
#undef CONFIG_BT_NIMBLE_MSYS_1_BLOCK_COUNT
#define CONFIG_BT_NIMBLE_MSYS_1_BLOCK_COUNT 12
#undef CONFIG_BT_NIMBLE_MSYS_1_BLOCK_SIZE
#define CONFIG_BT_NIMBLE_MSYS_1_BLOCK_SIZE 256
#undef CONFIG_BT_NIMBLE_MSYS_2_BLOCK_COUNT
#define CONFIG_BT_NIMBLE_MSYS_2_BLOCK_COUNT 0
#undef CONFIG_BT_NIMBLE_TRANSPORT_ACL_FROM_LL_COUNT
#define CONFIG_BT_NIMBLE_TRANSPORT_ACL_FROM_LL_COUNT 4
#undef CONFIG_BT_NIMBLE_TRANSPORT_EVT_COUNT
#define CONFIG_BT_NIMBLE_TRANSPORT_EVT_COUNT 16
#undef CONFIG_BT_NIMBLE_TRANSPORT_EVT_DISCARD_COUNT
#define CONFIG_BT_NIMBLE_TRANSPORT_EVT_DISCARD_COUNT 4
#undef CONFIG_BT_NIMBLE_MAX_CONNECTIONS
#define CONFIG_BT_NIMBLE_MAX_CONNECTIONS 1
#undef CONFIG_NIMBLE_MAX_CONNECTIONS
#define CONFIG_NIMBLE_MAX_CONNECTIONS 1
#undef CONFIG_BT_NIMBLE_MAX_BONDS
#define CONFIG_BT_NIMBLE_MAX_BONDS 1
#undef CONFIG_BT_NIMBLE_MAX_CCCDS
#define CONFIG_BT_NIMBLE_MAX_CCCDS 1

// ---- Wi-Fi buffers (used with WiFi.useStaticBuffers(true), see net.cpp) ----
// Arduino's default mode allows 32 receive buffers (~51 KB in a burst of
// traffic), enough to starve everything else. Forwarded packets wait in both
// the receive and the send buffers, so keep both small. The numbers are in
// platformio.ini: changing a flag recompiles the Wi-Fi library, while editing
// this file does not (after editing it, run "pio run -t clean").
#undef CONFIG_ESP_WIFI_STATIC_RX_BUFFER_NUM
#define CONFIG_ESP_WIFI_STATIC_RX_BUFFER_NUM FZ_WIFI_RX_FIXED
#undef CONFIG_ESP_WIFI_DYNAMIC_RX_BUFFER_NUM
#define CONFIG_ESP_WIFI_DYNAMIC_RX_BUFFER_NUM FZ_WIFI_RX
#undef CONFIG_ESP_WIFI_DYNAMIC_TX_BUFFER_NUM
#define CONFIG_ESP_WIFI_DYNAMIC_TX_BUFFER_NUM FZ_WIFI_TX
