#include "dongle.h"
#include "hub.h"
#include "lwip/sockets.h"
#include <fcntl.h>

namespace {

constexpr uint16_t DRONE_PORT = 2390;
constexpr size_t CRTP_MAX = 31;          // header + 30 bytes
constexpr size_t RAW_MAX = 1 + CRTP_MAX + 2;
constexpr uint32_t ACTIVE_MS = 2000;

enum : uint8_t { HELLO = 0x01, TO_DRONE = 0x02, STATUS = 0x81, FROM_DRONE = 0x82 };

volatile uint32_t lastHost = 0;
volatile bool everActive = false;
uint32_t toDrone = 0, fromDrone = 0, dropped = 0;
int sock = -1;
sockaddr_in drone = {};

uint16_t crc16(const uint8_t *d, size_t n) {  // CCITT, start 0xFFFF
  uint16_t c = 0xFFFF;
  while (n--) {
    c ^= (uint16_t)*d++ << 8;
    for (int i = 0; i < 8; i++) c = c & 0x8000 ? (c << 1) ^ 0x1021 : c << 1;
  }
  return c;
}

uint8_t checksum(const uint8_t *d, size_t n) {
  uint8_t s = 0;
  while (n--) s += *d++;
  return s;
}

void sendFrame(uint8_t type, const uint8_t *data, size_t n) {
  uint8_t raw[RAW_MAX], out[RAW_MAX + 4];
  raw[0] = type;
  memcpy(raw + 1, data, n);
  uint16_t c = crc16(raw, n + 1);
  raw[n + 1] = c;
  raw[n + 2] = c >> 8;
  size_t len = n + 3, o = 1, code = 1;
  out[0] = 0;
  out[o++] = 0;  // filled with the distance to the next zero
  for (size_t i = 0; i < len; i++) {
    if (raw[i]) {
      out[o++] = raw[i];
    } else {
      out[code] = o - code;
      code = o;
      out[o++] = 0;
    }
  }
  out[code] = o - code;
  out[o++] = 0;
  // Never wait for the computer: an old packet is worth less than the next one.
  // One write() per frame keeps log lines from landing inside it.
  if (Serial.availableForWrite() < (int)o || Serial.write(out, o) != o) dropped++;
}

void sendStatus(const uint8_t *token) {
  uint8_t p[18];
  memcpy(p, token, 4);
  p[4] = (hubActive() ? 1 : 0) | (hubHasDrone() ? 2 : 0);
  p[5] = (uint8_t)hubDroneRssi();
  memcpy(p + 6, &toDrone, 4);
  memcpy(p + 10, &fromDrone, 4);
  memcpy(p + 14, &dropped, 4);
  sendFrame(STATUS, p, sizeof(p));
}

void handleFrame(uint8_t *f, size_t n) {
  // Undo COBS in place
  size_t i = 0, o = 0;
  while (i < n) {
    uint8_t code = f[i++];
    if (!code || i + code - 1 > n) return;
    for (uint8_t k = 1; k < code; k++) f[o++] = f[i++];
    if (i < n) f[o++] = 0;
  }
  if (o < 3 || crc16(f, o - 2) != (f[o - 2] | f[o - 1] << 8)) return;
  size_t len = o - 3;
  lastHost = millis();
  everActive = true;
  if (f[0] == HELLO && len == 4) {
    sendStatus(f + 1);
  } else if (f[0] == TO_DRONE && len >= 1 && len <= CRTP_MAX) {
    uint8_t p[CRTP_MAX + 1];
    memcpy(p, f + 1, len);
    p[len] = checksum(p, len);
    if (hubActive() && sendto(sock, p, len + 1, 0, (sockaddr *)&drone, sizeof(drone)) == (int)len + 1) toDrone++;
    else dropped++;
  }
}

void dongleTask(void *) {
  uint8_t frame[64], chunk[64], pkt[64];
  size_t n = 0;
  bool overflow = false;
  for (;;) {
    int got;
    while ((got = Serial.available()) > 0) {
      got = Serial.read(chunk, min<size_t>(got, sizeof(chunk)));
      for (int i = 0; i < got; i++) {
        if (chunk[i] == 0) {
          if (n && !overflow) handleFrame(frame, n);
          n = 0;
          overflow = false;
        } else if (n < sizeof(frame)) {
          frame[n++] = chunk[i];
        } else {
          overflow = true;
        }
      }
      if (got <= 0) break;
    }
    sockaddr_in from;
    socklen_t fl = sizeof(from);
    for (int k = 0; k < 16; k++) {
      int r = recvfrom(sock, pkt, sizeof(pkt), MSG_DONTWAIT, (sockaddr *)&from, &fl);
      if (r <= 0) break;
      if (from.sin_addr.s_addr != drone.sin_addr.s_addr || r < 2 || r > (int)CRTP_MAX + 1) continue;
      if (checksum(pkt, r - 1) != pkt[r - 1]) continue;
      fromDrone++;
      if (dongleActive()) sendFrame(FROM_DRONE, pkt, r - 1);
    }
    vTaskDelay(1);  // 1 ms
  }
}

}  // namespace

void dongleSetupSerial() {
  Serial.setRxBufferSize(2048);
  Serial.setTxBufferSize(4096);
}

void dongleBegin() {
  sock = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
  if (sock < 0) {
    Serial.println("Dongle: no socket");
    return;
  }
  drone.sin_family = AF_INET;
  drone.sin_port = htons(DRONE_PORT);
  drone.sin_addr.s_addr = (uint32_t)IPAddress(192, 168, 43, HUB_DRONE_IP_LAST);
  xTaskCreate(dongleTask, "dongle", 3072, nullptr, 10, nullptr);
}

bool dongleActive() { return everActive && millis() - lastHost < ACTIVE_MS; }
