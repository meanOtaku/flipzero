#include "ble_scan.h"
#include <NimBLEDevice.h>
#include "webui.h"

namespace {

constexpr int MAX_DEVICES = 80;
constexpr uint32_t FORGET_MS = 60000;        // drop devices not heard for this long
constexpr uint32_t IDLE_STOP_MS = 20000;     // stop scanning when nobody polls
constexpr uint32_t TRACK_IDLE_MS = 600000;   // finder keeps going 10 min without polls
constexpr float RSSI_SMOOTHING = 0.3f;

struct Device {
  char addr[18];
  char name[32];
  char kind[24];      // e.g. "iPhone/Mac", "Find My", "Eddystone"
  uint16_t company;   // Bluetooth SIG company ID, 0xFFFF if none
  int8_t rssi;
  float avg;
  int8_t tx;          // advertised TX power, 127 if none
  bool connectable;
  uint32_t firstSeen, lastSeen, packets;
};

WebServer *srv = nullptr;
Device devices[MAX_DEVICES];
int deviceCount = 0;
SemaphoreHandle_t lock = nullptr;

bool bleReady = false;
bool wantScan = false;
uint32_t lastPoll = 0;
String trackAddr;

// ---------- identification ----------

const char *companyName(uint16_t id) {
  switch (id) {
    case 0x004C: return "Apple";
    case 0x0006: return "Microsoft";
    case 0x0075: return "Samsung";
    case 0x00E0: return "Google";
    case 0x0087: return "Garmin";
    case 0x0059: return "Nordic";
    case 0x02E5: return "Espressif";
    case 0x038F: return "Xiaomi";
    case 0x0157: return "Huami";
    case 0x0171: return "Amazon";
    case 0x0499: return "Ruuvi";
    case 0x0002: return "Intel";
    case 0x000F: return "Broadcom";
    case 0x012D: return "Sony";
    case 0x009E: return "Bose";
    case 0x00C4: return "LG";
    default: return nullptr;
  }
}

const char *appleKind(uint8_t type) {
  switch (type) {
    case 0x02: return "iBeacon";
    case 0x07: return "AirPods";
    case 0x09: return "AirPlay";
    case 0x0C: return "Handoff";
    case 0x10: return "iPhone/Mac";
    case 0x12: return "Find My";  // AirTags, and Apple devices in offline-finding mode
    default: return "Apple device";
  }
}

const char *serviceKind(uint16_t uuid) {
  switch (uuid) {
    case 0xFEAA: return "Eddystone";
    case 0xFD6F: return "Exposure Notif.";
    case 0xFE2C: return "Fast Pair";
    case 0xFEED:
    case 0xFEEC: return "Tile";
    case 0x180D: return "Heart rate";
    case 0x181A: return "Env. sensor";
    case 0x1812: return "Keyboard/Mouse";
    default: return nullptr;
  }
}

const char *kindFromUuid(const NimBLEUUID &u) {
  if (u.bitSize() != 16) return nullptr;
  return serviceKind(u.getNative()->u16.value);
}

// ---------- scan callback (runs in the NimBLE task) ----------

class ScanCallbacks : public NimBLEAdvertisedDeviceCallbacks {
  void onResult(NimBLEAdvertisedDevice *d) override {
    std::string addr = d->getAddress().toString();
    uint32_t now = millis();

    xSemaphoreTake(lock, portMAX_DELAY);
    Device *dev = nullptr;
    for (int i = 0; i < deviceCount; i++) {
      if (strcmp(devices[i].addr, addr.c_str()) == 0) { dev = &devices[i]; break; }
    }
    if (!dev) {
      if (deviceCount < MAX_DEVICES) {
        dev = &devices[deviceCount++];
      } else {
        // Full: reuse the slot heard from least recently
        dev = &devices[0];
        for (int i = 1; i < MAX_DEVICES; i++)
          if (devices[i].lastSeen < dev->lastSeen) dev = &devices[i];
      }
      memset(dev, 0, sizeof(*dev));
      strlcpy(dev->addr, addr.c_str(), sizeof(dev->addr));
      dev->company = 0xFFFF;
      dev->tx = 127;
      dev->firstSeen = now;
      dev->avg = d->getRSSI();
    }

    dev->rssi = d->getRSSI();
    dev->avg += RSSI_SMOOTHING * (dev->rssi - dev->avg);
    dev->lastSeen = now;
    dev->packets++;
    dev->connectable = d->isConnectable();
    if (d->haveTXPower()) dev->tx = d->getTXPower();
    if (d->haveName() && !d->getName().empty())
      strlcpy(dev->name, d->getName().c_str(), sizeof(dev->name));

    const char *kind = nullptr;
    if (d->haveManufacturerData()) {
      std::string m = d->getManufacturerData();
      if (m.size() >= 2) {
        dev->company = (uint8_t)m[0] | ((uint8_t)m[1] << 8);
        if (dev->company == 0x004C && m.size() >= 3) kind = appleKind((uint8_t)m[2]);
        if (dev->company == 0x0006) kind = "Windows/Swift Pair";
      }
    }
    for (size_t i = 0; !kind && i < d->getServiceDataCount(); i++)
      kind = kindFromUuid(d->getServiceDataUUID(i));
    for (size_t i = 0; !kind && i < d->getServiceUUIDCount(); i++)
      kind = kindFromUuid(d->getServiceUUID(i));
    if (kind) strlcpy(dev->kind, kind, sizeof(dev->kind));
    xSemaphoreGive(lock);
  }
};

ScanCallbacks scanCallbacks;

// ---------- scan control ----------

void ensureBle() {
  if (bleReady) return;
  NimBLEDevice::init("");
  NimBLEScan *scan = NimBLEDevice::getScan();
  scan->setAdvertisedDeviceCallbacks(&scanCallbacks, true);  // want duplicates for live RSSI
  scan->setActiveScan(true);   // ask for scan responses, which carry most names
  scan->setInterval(100);      // ms; listen 50% of the time to leave room for Wi-Fi
  scan->setWindow(50);
  scan->setMaxResults(0);      // we keep our own table
  bleReady = true;
  Serial.println("BLE ready");
}

void startScan() {
  ensureBle();
  wantScan = true;
  lastPoll = millis();
  NimBLEScan *scan = NimBLEDevice::getScan();
  if (!scan->isScanning()) {
    scan->start(0, nullptr, false);  // 0 = until stopped
    Serial.println("BLE scan started");
  }
}

void stopScan() {
  wantScan = false;
  trackAddr = "";
  if (bleReady && NimBLEDevice::getScan()->isScanning()) {
    NimBLEDevice::getScan()->stop();
    Serial.println("BLE scan stopped");
  }
}

void pruneOld() {
  uint32_t now = millis();
  xSemaphoreTake(lock, portMAX_DELAY);
  for (int i = 0; i < deviceCount;) {
    if (now - devices[i].lastSeen > FORGET_MS) devices[i] = devices[--deviceCount];
    else i++;
  }
  xSemaphoreGive(lock);
}

String label(const Device &d) {
  if (d.name[0]) return d.name;
  if (d.kind[0]) return d.kind;
  const char *c = companyName(d.company);
  return c ? String(c) : String(d.addr);
}

int levelFor(float rssi) {
  // -95 dBm or weaker = 0, -45 dBm or stronger = 100
  int l = (int)((rssi + 95.0f) * 2.0f);
  return l < 0 ? 0 : l > 100 ? 100 : l;
}

// ---------- API ----------

void handleStart() {
  if (!webuiCheckAuth()) return;
  startScan();
  srv->send(200, "application/json", "{\"ok\":true}");
}

void handleStop() {
  if (!webuiCheckAuth()) return;
  stopScan();
  srv->send(200, "application/json", "{\"ok\":true}");
}

void handleTrack() {
  if (!webuiCheckAuth()) return;
  trackAddr = srv->arg("addr");
  trackAddr.toLowerCase();
  if (!trackAddr.isEmpty()) {
    startScan();
    Serial.printf("Tracking %s\n", trackAddr.c_str());
  }
  srv->send(200, "application/json", "{\"ok\":true}");
}

void handleDevices() {
  if (!webuiCheckAuth()) return;
  lastPoll = millis();
  pruneOld();
  uint32_t now = millis();
  String j;
  j.reserve(4096);
  j = "{\"scanning\":" + String(bleScanning() ? "true" : "false");
  j += ",\"track\":\"" + trackAddr + "\",\"devices\":[";
  xSemaphoreTake(lock, portMAX_DELAY);
  for (int i = 0; i < deviceCount; i++) {
    const Device &d = devices[i];
    const char *c = companyName(d.company);
    if (i) j += ",";
    j += "{\"addr\":\"" + String(d.addr) + "\"";
    j += ",\"name\":\"" + jsonEscape(d.name) + "\"";
    j += ",\"kind\":\"" + String(d.kind) + "\"";
    j += ",\"maker\":\"" + String(c ? c : "") + "\"";
    if (d.company != 0xFFFF) j += ",\"company\":" + String(d.company);
    j += ",\"rssi\":" + String(d.rssi) + ",\"avg\":" + String((int)roundf(d.avg));
    if (d.tx != 127) j += ",\"tx\":" + String(d.tx);
    j += ",\"conn\":" + String(d.connectable ? "true" : "false");
    j += ",\"age\":" + String(now - d.lastSeen) + ",\"n\":" + String(d.packets) + "}";
  }
  xSemaphoreGive(lock);
  j += "]}";
  srv->send(200, "application/json", j);
}

}  // namespace

void bleScanBegin(WebServer &server) {
  srv = &server;
  lock = xSemaphoreCreateMutex();
  server.on("/api/ble/start", HTTP_POST, handleStart);
  server.on("/api/ble/stop", HTTP_POST, handleStop);
  server.on("/api/ble/devices", HTTP_GET, handleDevices);
  server.on("/api/ble/track", HTTP_POST, handleTrack);
}

void bleScanUpdate() {
  if (!wantScan) return;
  uint32_t idle = millis() - lastPoll;
  if (idle > (trackAddr.isEmpty() ? IDLE_STOP_MS : TRACK_IDLE_MS)) {
    Serial.println("BLE: nobody watching, stopping");
    stopScan();
    return;
  }
  // The scan can end on its own (e.g. radio busy); restart it
  NimBLEScan *scan = NimBLEDevice::getScan();
  if (!scan->isScanning()) scan->start(0, nullptr, false);
}

bool bleScanning() { return bleReady && wantScan && NimBLEDevice::getScan()->isScanning(); }

int bleDeviceCount() { return deviceCount; }

BleTrackInfo bleTrackInfo() {
  BleTrackInfo t{false, "", -127, 0, 0};
  if (trackAddr.isEmpty() || !lock) return t;
  t.active = true;
  xSemaphoreTake(lock, portMAX_DELAY);
  for (int i = 0; i < deviceCount; i++) {
    if (trackAddr == devices[i].addr) {
      t.label = label(devices[i]);
      t.rssi = (int)roundf(devices[i].avg);
      t.ageMs = millis() - devices[i].lastSeen;
      t.level = t.ageMs > 5000 ? 0 : levelFor(devices[i].avg);
      break;
    }
  }
  xSemaphoreGive(lock);
  if (t.label.isEmpty()) {
    t.label = trackAddr;
    t.ageMs = UINT32_MAX;
  }
  return t;
}
