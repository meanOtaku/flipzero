// flipzero - ESP32-C3 CAN tool
// Status LED, Wi-Fi + setup portal, web UI, Wi-Fi and BLE scanners, CAN sniffer.

#include <Arduino.h>
#include "status_led.h"
#include "screen.h"
#include "net.h"
#include "wifi_scan.h"
#include "ble_scan.h"
#include "can_bus.h"
#include "tx_gen.h"

void setup() {
  ledBegin();  // first, so the LED is off from the start
  Serial.begin(115200);
  delay(1500);  // give the USB serial port time to open
  Serial.println("\n=== flipzero ===");
  Serial.printf("Chip: %s rev %d, %d MHz, flash %u KB\n", ESP.getChipModel(),
                ESP.getChipRevision(), ESP.getCpuFreqMHz(), ESP.getFlashChipSize() / 1024);

  screenBegin();
  netBegin();
}

void loop() {
  netUpdate();
  wifiScanUpdate();
  bleScanUpdate();
  canUpdate();
  txGenUpdate();

  BleTrackInfo track = bleTrackInfo();
  CanSummary can = canSummary();
  if (can.recording) {
    ledSetMode(LedMode::Recording);
  } else if (track.active) {
    ledSetMode(LedMode::Finder);
    ledSetLevel(track.level);
  } else {
    switch (netState()) {
      case NetState::Connecting:  ledSetMode(LedMode::Connecting); break;
      case NetState::Connected:
        ledSetMode(can.fps > 0 ? LedMode::CanTraffic : LedMode::Connected);
        break;
      case NetState::AccessPoint: ledSetMode(LedMode::AccessPoint); break;
      case NetState::HubOnly: ledSetMode(LedMode::Connected); break;
    }
  }
  ledUpdate();
  screenUpdate();
  delay(2);
}
