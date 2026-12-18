#pragma once
#include <Arduino.h>

// GVRET bridge for SavvyCAN over Wi-Fi.
//
// GVRET is the binary protocol of the open-source GVRET / ESP32RET CAN tools.
// SavvyCAN (free desktop CAN analyzer) speaks it: in SavvyCAN choose
// Connection > Add device > Network connection (GVRET), IP of flipzero.
//
// - TCP port 23, one client at a time (a new connection replaces the old).
// - Every frame flipzero receives (and the generator/replay frames it sends)
//   is forwarded with a microsecond timestamp.
// - Frames sent from SavvyCAN go out when transmit is on (or on the demo bus).
// - SavvyCAN can read and set the bitrate.
// - Broadcasts on UDP 17222 so SavvyCAN finds flipzero by itself.

void gvretBegin();          // starts the bridge task
String gvretStatusJson();   // {"client":"ip"|"","rx":..,"tx":..,...}
bool gvretConnected();
