#pragma once
#include <WebServer.h>

// Bluetooth LE scanner and signal finder.
// Scanning only runs while something uses it (the BLE page polls, or the
// finder is tracking a device), because BLE and Wi-Fi share one radio.
//
//   POST /api/ble/start            start scanning
//   POST /api/ble/stop             stop scanning and tracking
//   GET  /api/ble/devices          devices seen in the last 60 s
//   POST /api/ble/track?addr=      track one device (empty addr = stop)

void bleScanBegin(WebServer &server);
void bleScanUpdate();  // call from loop()

bool bleScanning();
int bleDeviceCount();

struct BleTrackInfo {
  bool active;
  String label;      // name, maker or address
  int rssi;          // smoothed, dBm
  uint32_t ageMs;    // since last heard
  int level;         // 0 (far) - 100 (very close)
};
BleTrackInfo bleTrackInfo();
