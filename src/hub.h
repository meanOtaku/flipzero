#pragma once
#include <WebServer.h>

// Hub network: flipzero runs its own Wi-Fi network ("flipzero-hub") that the
// LiteWing drone, the gesture controller, a laptop and a phone all join, so
// they can talk to each other directly.
//
// - Subnet 192.168.43.0/24, flipzero at .1. The drone keeps its usual
//   192.168.43.42 (static), so LiteWing apps and cflib scripts work unchanged.
// - DHCP hands out .100-.110. With "share internet" on (default) flipzero is
//   the gateway: traffic goes out through the Wi-Fi flipzero is connected to
//   (NAT), and devices get that network's DNS server. With it off, no gateway
//   or DNS is offered and devices keep mobile data / another network.
// - Runs next to the home Wi-Fi connection. With home Wi-Fi up the hub uses its
//   channel; otherwise the channel set here.
// - While devices are on the hub and home Wi-Fi is down, flipzero stops
//   searching for home Wi-Fi: searching hops channels and would make the drone
//   link stutter.
//
//   GET  /api/hub                       settings, clients
//   POST /api/hub/config?on=&ssid=&pass=&ch=&share=   (restarts flipzero)
//   POST /api/hub/ping?ip=              round-trip time from flipzero

constexpr uint8_t HUB_DRONE_IP_LAST = 42;

void hubBegin(WebServer &server);  // registers routes, loads settings
bool hubEnabled();                 // the "hub on" setting
bool hubActive();                  // hub network running (on, or as fallback)
bool hubFallback();                // running only because home Wi-Fi is unreachable
void hubStartAp();                 // after WiFi.mode(WIFI_AP_STA); only if enabled
// Fallback: home Wi-Fi unreachable, start the hub even if it's switched off so
// the web UI stays reachable at 192.168.43.1. Stopped when home Wi-Fi is back.
void hubStartFallback();
void hubStopFallback();
void hubUpdate();                  // from loop()
int hubClientCount();
int hubDroneRssi();                // dBm, 0 if not connected
bool hubHasDrone();                // something answers at 192.168.43.42
String hubSsid();
String hubPassword();
String hubIp();                    // "192.168.43.1"
bool hubHomePaused();              // home Wi-Fi search paused for the drone
bool hubSharing();                 // NAT running on the hub
// The NAT table takes ~18 KB; Bluetooth needs it back while the BLE scanner runs
void hubPauseSharing(bool pause);
void hubSetUpstreamDns(uint32_t dns);  // from net when the upstream Wi-Fi gets an IP
// Called by net when home Wi-Fi search may resume/should pause
void hubSetHomeCallbacks(void (*pause)(), void (*resume)());
