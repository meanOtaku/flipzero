#pragma once
#include <WebServer.h>
#include "driver/twai.h"

// CAN sniffer on the ESP32-C3's built-in controller (TWAI) + SN65HVD230.
//
// - Detects the transceiver by itself (checked every second).
// - Finds the bitrate by itself: listens at each common rate until valid
//   frames arrive. The last working rate is tried first next time.
// - Listen-only by default: never sends anything, not even ACKs, so it can't
//   disturb a car. "ACK mode" (only with a fixed bitrate) is for a bench bus
//   where flipzero is the only other node.
// - Demo mode simulates a car through the controller itself, for testing
//   without any CAN hardware, and writes a matching demo.dbc.
// - Recording writes candump-format logs (SavvyCAN, cantools, can-utils).
//
//   GET  /api/can/status
//   GET  /api/can/ids                    one row per CAN ID (like cansniffer)
//   GET  /api/can/frames?since=SEQ       raw frames after SEQ (max 200)
//   POST /api/can/config?bitrate=auto|500000&ack=0|1
//   POST /api/can/demo?on=1|0
//   POST /api/can/record?on=1|0
//   POST /api/can/clear                  reset the ID table

enum class CanState {
  NoHardware,  // transceiver not detected
  Detecting,   // trying bitrates
  Listening,   // receiving at a known bitrate
  Demo,        // simulated bus
};

void canBegin(WebServer &server);
void canUpdate();  // call from loop(): writes the recording

struct CanSummary {
  CanState state;
  uint32_t bitrate;       // current or being tried
  uint32_t fps;           // frames in the last second
  int ids;                // distinct IDs seen
  bool quiet;             // listening but nothing heard for 2 s
  bool recording;
  uint32_t recFrames;
};
CanSummary canSummary();

struct CanLine {
  uint32_t id;
  bool ext;
  uint8_t dlc;
  uint8_t data[8];
};
// The IDs whose data changed most recently, newest first.
int canRecentIds(CanLine *out, int max);
// Every ID seen, in table order.
int canAllIds(CanLine *out, int max);

// Transmit mode (generator, replay, one-shot, SavvyCAN). Saved across
// restarts. With auto bitrate it transmits at the detected rate, or drives a
// silent bus at the saved transmit bitrate.
bool canSetTxMode(bool on, String &why);
bool canTxMode();
bool canTxPossible();      // demo bus, or real bus with transmit mode on
String canTxError();       // e.g. bus-off, last reason transmit stopped

String canRateLabel(uint32_t bps);  // 500000 -> "500k"

// ---- raw frame access (GVRET / SavvyCAN bridge) ----
struct CanFrame {
  uint32_t seq;
  int64_t us;  // esp_timer time of reception
  uint32_t id;
  bool ext, rtr;
  uint8_t dlc;
  uint8_t data[8];
};
uint32_t canLatestSeq();
// Frames after seq (updates seq). *lost gets how many fell out of the buffer.
int canFramesSince(uint32_t &seq, CanFrame *out, int max, uint32_t *lost);
// Queues a frame to send. false if transmit is off or the queue is full.
bool canQueueFrame(const twai_message_t &m);
uint32_t canFixedRate();             // 0 = auto
bool canSetFixedRate(uint32_t bps);  // 0 = auto; saved. false if unsupported
