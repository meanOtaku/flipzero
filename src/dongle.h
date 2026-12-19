#pragma once
#include <Arduino.h>

// USB dongle: a program on the computer talks to the drone through flipzero's
// USB port instead of joining the hub (see dongle/flipzero_link.py, a cflib
// link driver). CRTP packets go USB <-> UDP 192.168.43.42:2390.
//
// No setting: the bridge is active while the computer sends valid frames.
//
// Frames, both directions: 0x00 COBS(type, payload, crc16) 0x00
// Log text shares the port; it never contains 0x00, so the computer can tell
// the two apart.
//   computer -> flipzero   0x01 hello + 4-byte token (every 0.5 s)
//                          0x02 CRTP packet, no checksum
//   flipzero -> computer   0x81 token, flags, drone RSSI, counters
//                          0x82 CRTP packet, no checksum
// The checksum byte LiteWing's UDP link expects is added and checked here.

void dongleSetupSerial();  // before Serial.begin()
void dongleBegin();        // after the network stack is up
bool dongleActive();       // a program is using the dongle
