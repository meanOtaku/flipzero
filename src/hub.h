#pragma once
#include <WebServer.h>

// Hub network: flipzero runs its own Wi-Fi network ("flipzero-hub") that the
// LiteWing drone, the gesture controller, a laptop and a phone all join, so
// they can talk to each other directly.
//
// - Subnet 192.168.43.0/24, flipzero at .1. The drone keeps its usual
//   192.168.43.42 (static), so LiteWing apps and cflib scripts work unchanged.
// - DHCP hands out .100-.110 and offers no gateway/DNS: phones and laptops
//   treat the hub as local-only and keep mobile data or another network for
//   the internet.
// - Runs next to the home Wi-Fi connection. With home Wi-Fi up the hub uses its
//   channel; otherwise the channel set here.
// - While devices are on the hub and home Wi-Fi is down, flipzero stops
//   searching for home Wi-Fi: searching hops channels and would make the drone
//   link stutter.
//
//   GET  /api/hub                       settings, clients
//   POST /api/hub/config?on=&ssid=&pass=&ch=   (restarts flipzero)
//   POST /api/hub/ping?ip=              round-trip time from flipzero

constexpr uint8_t HUB_DRONE_IP_LAST = 42;

void hubBegin(WebServer &server);  // registers routes, loads settings
bool hubEnabled();
void hubStartAp();                 // after WiFi.mode(WIFI_AP_STA)
void hubUpdate();                  // from loop()
int hubClientCount();
bool hubHasDrone();                // something answers at 192.168.43.42
String hubSsid();
String hubPassword();
String hubIp();                    // "192.168.43.1"
bool hubHomePaused();              // home Wi-Fi search paused for the drone
// Called by net when home Wi-Fi search may resume/should pause
void hubSetHomeCallbacks(void (*pause)(), void (*resume)());
