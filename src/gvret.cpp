// GVRET binary protocol (as implemented by GVRET / ESP32RET and SavvyCAN).
//
// Host -> device: 0xE7 enters binary mode; commands are 0xF1 <cmd> [args].
// Device -> host frame: F1 00 <time u32 LE, us> <id u32 LE, bit31 = ext>
//                       <len | bus<<4> <data...> <checksum 0>

#include "gvret.h"
#include <WiFi.h>
#include <WiFiUdp.h>
#include "can_bus.h"

namespace {

enum Cmd : uint8_t {
  BUILD_CAN_FRAME = 0x00,
  TIME_SYNC = 0x01,
  GET_DIG_INPUTS = 0x02,
  GET_ANALOG_INPUTS = 0x03,
  SET_DIG_OUTPUTS = 0x04,
  SETUP_CANBUS = 0x05,
  GET_CANBUS_PARAMS = 0x06,
  GET_DEVICE_INFO = 0x07,
  SET_SINGLEWIRE_MODE = 0x08,
  KEEP_ALIVE = 0x09,
  SET_SYSTEM_TYPE = 0x0A,
  ECHO_CAN_FRAME = 0x0B,
  GET_NUM_BUSES = 0x0C,
  GET_EXT_BUSES = 0x0D,
  SET_EXT_BUSES = 0x0E,
};

constexpr uint16_t PORT = 23;
constexpr uint16_t DISCOVERY_PORT = 17222;
constexpr uint16_t BUILD_NUM = 618;  // reported firmware build (SavvyCAN only displays it)

WiFiServer server(PORT);
WiFiClient client;
WiFiUDP udp;

// parser state
enum class St { Idle, Command, Frame, Setup, Skip };
St st = St::Idle;
uint8_t cmd = 0;
uint8_t buf[24];
int step = 0, skipLeft = 0;

// stats (read from the web server task; plain words are fine)
volatile bool connected = false;
char clientIp[16] = "";
volatile uint32_t toHost = 0, fromHost = 0, fromHostDropped = 0, lostFrames = 0;
uint32_t lastReportedRate = 0;
uint32_t fwdSeq = 0;
bool binary = false;

uint8_t out[1460];
size_t outLen = 0;

void flush() {
  if (outLen && client.connected()) client.write(out, outLen);
  outLen = 0;
}

void put(uint8_t b) {
  if (outLen >= sizeof(out)) flush();
  out[outLen++] = b;
}

void put32(uint32_t v) {
  for (int i = 0; i < 4; i++) put(v >> (8 * i));
}

void putFrame(uint32_t us, uint32_t id, bool ext, uint8_t dlc, const uint8_t *data) {
  if (outLen + 20 > sizeof(out)) flush();
  put(0xF1);
  put(BUILD_CAN_FRAME);
  put32(us);
  put32(id | (ext ? 0x80000000u : 0));
  put(dlc & 0x0F);  // bus 0
  for (int i = 0; i < dlc; i++) put(data[i]);
  put(0);
}

uint32_t reportedRate() {
  CanSummary s = canSummary();
  uint32_t r = s.bitrate ? s.bitrate : canFixedRate();
  return r ? r : 500000;
}

void sendFrameFromHost(bool echo) {
  uint32_t id = buf[0] | buf[1] << 8 | buf[2] << 16 | (uint32_t)buf[3] << 24;
  bool ext = id & 0x80000000u;
  id &= 0x1FFFFFFF;
  uint8_t bus = buf[4] & 3;
  uint8_t len = min<uint8_t>(buf[5] & 0x0F, 8);
  if (echo) {  // pretend it was received (used by SavvyCAN for testing)
    putFrame((uint32_t)esp_timer_get_time(), id, ext, len, &buf[6]);
    return;
  }
  if (bus != 0) {
    fromHostDropped++;
    return;
  }
  twai_message_t m;
  memset(&m, 0, sizeof(m));
  m.identifier = id;
  m.extd = ext || id > 0x7FF;
  m.data_length_code = len;
  memcpy(m.data, &buf[6], len);
  // On a real bus, like GVRET hardware, frames from SavvyCAN aren't echoed
  // back (SavvyCAN already lists them). On the demo bus they are, so they
  // show up in flipzero's own CAN tab too.
  m.self = canSummary().state == CanState::Demo;
  fromHost++;
  if (!canQueueFrame(m)) fromHostDropped++;
}

void applySetup() {
  // can0 speed: bit31 = flags valid, bit30 = enabled, bit29 = listen-only, low 20 bits = bps
  uint32_t v = buf[0] | buf[1] << 8 | buf[2] << 16 | (uint32_t)buf[3] << 24;
  if (!v) return;
  bool enabled = (v & 0x80000000u) ? (v & 0x40000000u) : true;
  uint32_t bps = v & 0xFFFFF;
  if (!enabled || !bps) return;
  // SavvyCAN may send back what we reported; only a real change counts
  if (bps == lastReportedRate) return;
  if (canSetFixedRate(bps)) {
    lastReportedRate = bps;
    Serial.printf("GVRET: SavvyCAN set bitrate %u\n", bps);
  } else {
    Serial.printf("GVRET: unsupported bitrate %u ignored\n", bps);
  }
}

void command(uint8_t c) {
  cmd = c;
  switch (c) {
    case BUILD_CAN_FRAME:
    case ECHO_CAN_FRAME:
      st = St::Frame;
      step = 0;
      return;
    case TIME_SYNC:
      put(0xF1); put(TIME_SYNC); put32((uint32_t)esp_timer_get_time());
      break;
    case GET_DIG_INPUTS:
      put(0xF1); put(GET_DIG_INPUTS); put(0); put(0);
      break;
    case GET_ANALOG_INPUTS:
      put(0xF1); put(GET_ANALOG_INPUTS);
      for (int i = 0; i < 9; i++) put(0);  // 4 channels x 2 bytes + checksum
      break;
    case SET_DIG_OUTPUTS:
    case SET_SINGLEWIRE_MODE:
    case SET_SYSTEM_TYPE:
      st = St::Skip;
      skipLeft = 1;
      return;
    case SET_EXT_BUSES:
      st = St::Skip;
      skipLeft = 12;
      return;
    case SETUP_CANBUS:
      st = St::Setup;
      step = 0;
      return;
    case GET_CANBUS_PARAMS: {
      lastReportedRate = reportedRate();
      bool listenOnly = !canTxPossible();
      put(0xF1); put(GET_CANBUS_PARAMS);
      put(1 | (listenOnly ? 0x10 : 0)); put32(lastReportedRate);
      put(0); put32(0);  // no second bus
      break;
    }
    case GET_DEVICE_INFO:
      put(0xF1); put(GET_DEVICE_INFO);
      put(BUILD_NUM & 0xFF); put(BUILD_NUM >> 8);
      put(0x20); put(0); put(0); put(0);  // eeprom ver, file type, auto log, single wire
      break;
    case KEEP_ALIVE:
      put(0xF1); put(KEEP_ALIVE); put(0xDE); put(0xAD);
      break;
    case GET_NUM_BUSES:
      put(0xF1); put(GET_NUM_BUSES); put(1);
      break;
    case GET_EXT_BUSES:
      put(0xF1); put(GET_EXT_BUSES);
      for (int i = 0; i < 15; i++) put(0);
      break;
    default:
      break;  // unknown: ignore
  }
  st = St::Idle;
}

void feed(uint8_t b) {
  switch (st) {
    case St::Idle:
      if (b == 0xF1) {
        st = St::Command;
        binary = true;
      } else if (b == 0xE7) {
        binary = true;
      }
      break;
    case St::Command:
      command(b);
      break;
    case St::Frame:
      buf[step++] = b;
      // id(4) bus(1) len(1) data(len) checksum(1)
      if (step >= 6 && step >= 7 + min<int>(buf[5] & 0x0F, 8)) {
        sendFrameFromHost(cmd == ECHO_CAN_FRAME);
        st = St::Idle;
      }
      break;
    case St::Setup:
      buf[step++] = b;
      if (step >= 8) {
        applySetup();
        st = St::Idle;
      }
      break;
    case St::Skip:
      if (--skipLeft <= 0) st = St::Idle;
      break;
  }
}

bool networkUp() {
  wifi_mode_t m = WiFi.getMode();
  if (m == WIFI_MODE_AP || m == WIFI_MODE_APSTA) return true;
  return m == WIFI_MODE_STA && WiFi.status() == WL_CONNECTED;
}

void dropClient(const char *why) {
  if (client) client.stop();
  if (connected) Serial.printf("GVRET: %s disconnected (%s)\n", clientIp, why);
  connected = false;
  clientIp[0] = 0;
}

void gvretTask(void *) {
  while (!networkUp()) vTaskDelay(pdMS_TO_TICKS(500));
  vTaskDelay(pdMS_TO_TICKS(500));
  server.begin();
  server.setNoDelay(true);
  udp.begin(DISCOVERY_PORT + 1);
  Serial.printf("GVRET: listening on port %u\n", PORT);
  uint32_t lastBeacon = 0;
  CanFrame frames[24];

  for (;;) {
    bool busy = false;
    // A new connection replaces the current one (SavvyCAN reconnects often)
    WiFiClient incoming = server.available();
    if (incoming) {
      dropClient("replaced");
      client = incoming;
      client.setNoDelay(true);
      connected = true;
      binary = false;
      st = St::Idle;
      outLen = 0;
      fwdSeq = canLatestSeq();
      toHost = fromHost = fromHostDropped = lostFrames = 0;
      strlcpy(clientIp, client.remoteIP().toString().c_str(), sizeof(clientIp));
      Serial.printf("GVRET: SavvyCAN connected from %s\n", clientIp);
    }
    if (connected && !client.connected()) dropClient("closed");

    if (connected) {
      int avail = client.available();
      while (avail-- > 0) {
        int b = client.read();
        if (b < 0) break;
        feed((uint8_t)b);
        busy = true;
      }
      if (binary) {
        uint32_t lost = 0;
        int n = canFramesSince(fwdSeq, frames, 24, &lost);
        lostFrames += lost;
        for (int i = 0; i < n; i++) {
          const CanFrame &f = frames[i];
          putFrame((uint32_t)f.us, f.id, f.ext, f.dlc, f.data);
        }
        toHost += n;
        busy |= n > 0;
      } else {
        fwdSeq = canLatestSeq();  // nothing queued up before SavvyCAN asked
      }
      flush();
    }

    // Discovery beacon: SavvyCAN lists devices that broadcast this
    // (home Wi-Fi subnet, and the hub's 192.168.43.x when it runs)
    if (millis() - lastBeacon > 1000) {
      lastBeacon = millis();
      static const uint8_t beacon[4] = {0x1C, 0xEF, 0xAC, 0xED};
      if (WiFi.status() == WL_CONNECTED) {
        IPAddress bc = WiFi.localIP();
        IPAddress mask = WiFi.subnetMask();
        for (int i = 0; i < 4; i++) bc[i] = bc[i] | ~mask[i];
        udp.beginPacket(bc, DISCOVERY_PORT);
        udp.write(beacon, 4);
        udp.endPacket();
      }
      if (WiFi.getMode() & WIFI_MODE_AP) {
        udp.beginPacket(IPAddress(192, 168, 43, 255), DISCOVERY_PORT);
        udp.write(beacon, 4);
        udp.endPacket();
      }
    }
    vTaskDelay(busy ? 1 : pdMS_TO_TICKS(5));
  }
}

}  // namespace

void gvretBegin() { xTaskCreate(gvretTask, "gvret", 6144, nullptr, 3, nullptr); }

bool gvretConnected() { return connected; }

String gvretStatusJson() {
  String j = "{\"port\":" + String(PORT) + ",\"client\":\"" + String(connected ? clientIp : "") + "\"";
  j += ",\"to_host\":" + String(toHost) + ",\"from_host\":" + String(fromHost);
  j += ",\"from_host_dropped\":" + String(fromHostDropped) + ",\"lost\":" + String(lostFrames) + "}";
  return j;
}
