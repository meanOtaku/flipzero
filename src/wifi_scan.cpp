#include "wifi_scan.h"
#include <WiFi.h>
#include <vector>
#include <algorithm>
#include "webui.h"

namespace {

struct ScanNet {
  String ssid;
  String bssid;
  int32_t rssi;
  int32_t channel;
  wifi_auth_mode_t auth;
};

WebServer *srv = nullptr;
std::vector<ScanNet> networks;
bool scanning = false;
bool haveResult = false;
uint32_t resultAt = 0;
uint32_t scanStart = 0;
constexpr uint32_t SCAN_TIMEOUT_MS = 20000;

const char *authName(wifi_auth_mode_t a) {
  switch (a) {
    case WIFI_AUTH_OPEN: return "Open";
    case WIFI_AUTH_WEP: return "WEP";
    case WIFI_AUTH_WPA_PSK: return "WPA";
    case WIFI_AUTH_WPA2_PSK: return "WPA2";
    case WIFI_AUTH_WPA_WPA2_PSK: return "WPA/WPA2";
    case WIFI_AUTH_WPA2_ENTERPRISE: return "WPA2-Enterprise";
    case WIFI_AUTH_WPA3_PSK: return "WPA3";
    case WIFI_AUTH_WPA2_WPA3_PSK: return "WPA2/WPA3";
    case WIFI_AUTH_WAPI_PSK: return "WAPI";
    default: return "?";
  }
}

bool startScan() {
  if (scanning) return true;
  // async = true, show_hidden = true
  int r = WiFi.scanNetworks(true, true);
  scanning = (r == WIFI_SCAN_RUNNING);
  scanStart = millis();
  if (scanning) Serial.println("Wi-Fi scan started");
  return scanning;
}

void handleScan() {
  if (!webuiCheckAuth()) return;
  bool ok = startScan();
  srv->send(ok ? 200 : 500, "application/json",
            ok ? "{\"ok\":true}" : "{\"ok\":false,\"error\":\"Scan could not start\"}");
}

void handleNetworks() {
  if (!webuiCheckAuth()) return;
  String j = "{\"scanning\":" + String(scanning ? "true" : "false");
  j += ",\"age\":" + String(haveResult ? millis() - resultAt : 0);
  j += ",\"networks\":[";
  for (size_t i = 0; i < networks.size(); i++) {
    const ScanNet &n = networks[i];
    if (i) j += ",";
    j += "{\"ssid\":\"" + jsonEscape(n.ssid) + "\",\"bssid\":\"" + n.bssid + "\",\"rssi\":" +
         String(n.rssi) + ",\"ch\":" + String(n.channel) + ",\"auth\":\"" + authName(n.auth) + "\"}";
  }
  j += "]}";
  srv->send(200, "application/json", j);
}

}  // namespace

void wifiScanBegin(WebServer &server) {
  srv = &server;
  server.on("/api/wifi/scan", HTTP_POST, handleScan);
  server.on("/api/wifi/networks", HTTP_GET, handleNetworks);
}

void wifiScanUpdate() {
  if (!scanning) return;
  // Don't poll WiFi.scanComplete() while the scan runs: Arduino core 2.0.x gives
  // async scans only 6 s, and a scan while connected takes longer (the radio
  // keeps returning to the home channel). Wait for the driver's "done" bit.
  bool done = WiFiGenericClass::getStatusBits() & WIFI_SCAN_DONE_BIT;
  if (!done) {
    if (millis() - scanStart < SCAN_TIMEOUT_MS) return;
    scanning = false;
    Serial.println("Wi-Fi scan timed out");
    return;
  }
  scanning = false;
  int n = WiFi.scanComplete();  // the core clears its timer when done, so this is the count
  if (n < 0) {
    Serial.printf("Wi-Fi scan failed (%d)\n", n);
    return;
  }
  networks.clear();
  networks.reserve(n);
  for (int i = 0; i < n; i++) {
    networks.push_back({WiFi.SSID(i), WiFi.BSSIDstr(i), WiFi.RSSI(i), WiFi.channel(i),
                        WiFi.encryptionType(i)});
  }
  WiFi.scanDelete();
  std::sort(networks.begin(), networks.end(),
            [](const ScanNet &a, const ScanNet &b) { return a.rssi > b.rssi; });
  haveResult = true;
  resultAt = millis();
  Serial.printf("Wi-Fi scan: %d networks\n", n);
}

WifiScanSummary wifiScanSummary() {
  WifiScanSummary s{scanning, haveResult ? (int)networks.size() : -1,
                    haveResult ? millis() - resultAt : 0, {}};
  for (size_t i = 0; i < 3 && i < networks.size(); i++) {
    String name = networks[i].ssid.isEmpty() ? String("(hidden)") : networks[i].ssid;
    if (name.length() > 14) name = name.substring(0, 14);
    s.top[i] = name + " " + networks[i].rssi;
  }
  return s;
}
