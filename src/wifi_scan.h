#pragma once
#include <WebServer.h>

// Wi-Fi network scanner. Scans run in the background (the radio briefly
// leaves the connected network's channel, so the web UI may pause ~2 s).
//
//   POST /api/wifi/scan       start a scan
//   GET  /api/wifi/networks   last results + whether a scan is running

void wifiScanBegin(WebServer &server);
void wifiScanUpdate();  // call from loop()

struct WifiScanSummary {
  bool scanning;
  int count;             // networks in the last result, -1 if none yet
  uint32_t ageMs;        // since the last result
  String top[3];         // strongest networks, "SSID -45"
};
WifiScanSummary wifiScanSummary();
