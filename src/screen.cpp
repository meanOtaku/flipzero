#include <Arduino.h>
#include <Wire.h>
#include <U8g2lib.h>
#include "screen.h"
#include "net.h"
#include "webui.h"
#include "wifi_scan.h"
#include "ble_scan.h"
#include "can_bus.h"
#include "hub.h"
#include "gvret.h"
#include "dbc.h"
#include "tx_gen.h"
#include "pins.h"
#include "config.h"

namespace {

U8G2_SSD1306_128X64_NONAME_F_HW_I2C oled(U8G2_R0, U8X8_PIN_NONE);
bool present = false;
uint32_t lastDraw = 0;

uint8_t findOled() {
  for (uint8_t addr : {0x3C, 0x3D}) {
    Wire.beginTransmission(addr);
    if (Wire.endTransmission() == 0) return addr;
  }
  return 0;
}

void header(const char *right) {
  oled.setFont(u8g2_font_6x12_tr);
  oled.drawStr(0, 10, DEVICE_NAME);
  oled.drawStr(128 - oled.getStrWidth(right), 10, right);
  oled.drawHLine(0, 13, 128);
}

// IP in a larger font, centred
void bigLine(int y, const String &text) {
  oled.setFont(u8g2_font_7x14B_tr);
  int w = oled.getStrWidth(text.c_str());
  oled.drawStr(w < 128 ? (128 - w) / 2 : 0, y, text.c_str());
}

void smallLine(int y, const String &text) {
  oled.setFont(u8g2_font_6x12_tr);
  oled.drawStr(0, y, text.c_str());
}

// CAN screen: header with bitrate and rate, then the most recently changed IDs
void drawCan(const CanSummary &c) {
  String left = c.state == CanState::Demo ? "CAN demo" : "CAN " + canRateLabel(c.bitrate);
  int tx = txGenActiveCount();
  String right = c.recording ? "REC" : String(c.fps) + "/s";
  if (tx && canTxPossible()) right = "TX" + String(tx) + " " + right;
  oled.setFont(u8g2_font_6x12_tr);
  oled.drawStr(0, 10, left.c_str());
  oled.drawStr(128 - oled.getStrWidth(right.c_str()), 10, right.c_str());
  oled.drawHLine(0, 13, 128);

  if (c.state == CanState::Detecting) {
    smallLine(30, "Transceiver found");
    smallLine(44, "Finding bitrate...");
    smallLine(58, "trying " + canRateLabel(c.bitrate));
    return;
  }
  if (c.quiet) {
    smallLine(32, "No traffic");
    smallLine(46, "Ignition on? Wiring?");
    smallLine(62, netIp());
    return;
  }
  CanLine lines[6];
  int n = canRecentIds(lines, 6);
  oled.setFont(u8g2_font_4x6_tr);
  if (dbcLoaded()) {
    // Decoded: "SignalName value unit", from the most recently changed messages
    int row = 0;
    dbcLock();
    for (int i = 0; i < n && row < 6; i++) {
      int m = dbcFindMessage(lines[i].id, lines[i].ext);
      if (m < 0) continue;
      for (int s = 0; s < dbcSignalCount(m) && row < 6; s++) {
        double v;
        int64_t raw;
        if (!dbcDecode(m, s, lines[i].data, v, &raw)) continue;
        char buf[40];
        const char *txt = dbcValueText(m, s, raw);
        if (txt) snprintf(buf, sizeof(buf), "%.18s %.13s", dbcSignalName(m, s), txt);
        else snprintf(buf, sizeof(buf), "%.18s %.*f %.6s", dbcSignalName(m, s), dbcSignalDecimals(m, s), v,
                      dbcSignalUnit(m, s));
        oled.drawStr(0, 21 + row++ * 7, buf);
      }
    }
    dbcUnlock();
    if (row > 0) n = 0;  // decoded lines drawn; skip the raw ones
  }
  for (int i = 0; i < n; i++) {
    char buf[40];
    int len = snprintf(buf, sizeof(buf), lines[i].ext ? "%08X" : "%03X", lines[i].id);
    for (int b = 0; b < lines[i].dlc && len < 36; b++)
      len += snprintf(buf + len, sizeof(buf) - len, " %02X", lines[i].data[b]);
    oled.drawStr(0, 21 + i * 7, buf);
  }
  oled.setFont(u8g2_font_4x6_tr);
  String foot = c.recording ? "REC " + String(c.recFrames) + " frames"
                : gvretConnected() ? String(c.ids) + " IDs  SavvyCAN"
                                   : String(c.ids) + " IDs  " + netIp();
  oled.drawStr(0, 63, foot.c_str());
}

}  // namespace

bool screenBegin() {
  Wire.begin(PIN_OLED_SDA, PIN_OLED_SCL);
  uint8_t addr = findOled();
  if (!addr) {
    Serial.println("OLED not found (SDA=GPIO8, SCK=GPIO9)");
    return false;
  }
  oled.setI2CAddress(addr << 1);  // U8g2 wants the 8-bit address
  oled.begin();
  present = true;
  Serial.printf("OLED at 0x%02X\n", addr);
  return true;
}

void screenUpdate() {
  if (!present || millis() - lastDraw < 500) return;
  lastDraw = millis();

  oled.clearBuffer();
  int ota = webuiOtaProgress();
  if (ota >= 0) {
    header("UPDATE");
    smallLine(30, "Updating firmware");
    oled.drawFrame(0, 38, 128, 10);
    oled.drawBox(2, 40, 124 * ota / 100, 6);
    bigLine(63, String(ota) + "%");
    oled.sendBuffer();
    return;
  }
  BleTrackInfo track = bleTrackInfo();
  if (track.active) {
    header("FIND");
    smallLine(26, track.label.substring(0, 21));
    if (track.ageMs > 5000) {
      bigLine(46, "searching");
      smallLine(62, track.ageMs == UINT32_MAX ? "not heard yet" : "lost signal");
    } else {
      bigLine(44, String(track.rssi) + " dBm");
      oled.drawFrame(0, 52, 128, 12);
      oled.drawBox(2, 54, 124 * track.level / 100, 8);
    }
    oled.sendBuffer();
    return;
  }
  WifiScanSummary ws = wifiScanSummary();
  if (ws.scanning || (ws.count >= 0 && ws.ageMs < 10000)) {
    header(ws.scanning ? "scanning" : "WiFi scan");
    if (ws.scanning) {
      bigLine(44, "Scanning...");
    } else {
      smallLine(26, String(ws.count) + " networks:");
      for (int i = 0; i < 3; i++) smallLine(38 + i * 12, ws.top[i]);
    }
    oled.sendBuffer();
    return;
  }
  CanSummary can = canSummary();
  if (can.state != CanState::NoHardware) {
    drawCan(can);
    oled.sendBuffer();
    return;
  }
  // Hub on and home Wi-Fi not connected: show how to join the hub
  if (hubActive() && netState() != NetState::Connected) {
    int n = hubClientCount();
    header(hubFallback() ? "NO WIFI: HUB" : "HUB");
    smallLine(25, hubSsid());
    smallLine(37, hubPassword().length() ? "pass: " + hubPassword() : String("open network"));
    smallLine(49, hubIp() + (hubHasDrone() ? "  drone" : ""));
    if (hubHomePaused())
      smallLine(62, String(hubHasDrone() ? "drone OK" : "hub OK") + ", home WiFi off");
    else
      smallLine(62, String(n) + (n == 1 ? " device" : " devices") +
                        (netState() == NetState::Connecting ? "  home..." : ""));
    oled.sendBuffer();
    return;
  }
  switch (netState()) {
    case NetState::HubOnly:
      break;  // drawn above
    case NetState::Connecting: {
      header("WiFi...");
      smallLine(30, "Connecting to:");
      smallLine(44, netSsid());
      String dots(".");
      for (uint32_t i = 0; i < (millis() / 500) % 4; i++) dots += ".";
      smallLine(60, String(netConnectingMs() / 1000) + "s " + dots);
      break;
    }
    case NetState::Connected: {
      char sig[12];
      snprintf(sig, sizeof(sig), "%ddBm", netRssi());
      header(sig);
      smallLine(26, netSsid());
      bigLine(46, netIp());
      if (hubActive())
        smallLine(62, "HUB " + String(hubClientCount()) + " dev" + (hubHasDrone() ? " +drone" : "") + " .43.1");
      else
        smallLine(62, bleScanning() ? "BLE scan: " + String(bleDeviceCount()) + " devices"
                                    : String(DEVICE_NAME) + ".local");
      break;
    }
    case NetState::AccessPoint: {
      header("SETUP");
      smallLine(25, "Join WiFi:");
      smallLine(37, netSsid());
      smallLine(49, String("pass: ") + AP_PASSWORD);
      smallLine(62, "open " + netIp());
      break;
    }
  }
  oled.sendBuffer();
}
