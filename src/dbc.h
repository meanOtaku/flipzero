#pragma once
#include <WebServer.h>

// DBC database: loads a .dbc file from storage and decodes/encodes signals.
//
// Supports: standard and extended IDs, Intel (@1) and Motorola (@0) byte
// order, signed signals, factor/offset, units, min/max, multiplexed signals
// (M / mN), value tables (VAL_) and GenMsgCycleTime. Comments are skipped.
//
// If the whole file doesn't fit in memory, only the messages already seen on
// the bus are loaded ("partial"); reload later to pick up more.
//
//   GET  /api/dbc                 active file, counts, list of .dbc files
//   POST /api/dbc/load?name=      load a file (remembered across reboots)
//   POST /api/dbc/unload
//   GET  /api/dbc/messages        all messages with their signal definitions
//   GET  /api/dbc/decoded         live decoded values for IDs seen on the bus

void dbcBegin(WebServer &server);  // also reloads the last used file

bool dbcLoaded();

// All accessors below need the lock held (the CAN task uses them too).
void dbcLock();
void dbcUnlock();

int dbcFindMessage(uint32_t id, bool ext);  // message index or -1
int dbcFindMessageByName(const char *name);
int dbcMessageCount();
const char *dbcMessageName(int m);
uint32_t dbcMessageId(int m);
bool dbcMessageExt(int m);
uint8_t dbcMessageDlc(int m);
uint16_t dbcMessageCycle(int m);  // ms, 0 if not in the file

int dbcSignalCount(int m);
int dbcFindSignal(int m, const char *name);  // signal index within message, or -1
const char *dbcSignalName(int m, int s);
const char *dbcSignalUnit(int m, int s);
float dbcSignalMin(int m, int s);
float dbcSignalMax(int m, int s);
int dbcSignalDecimals(int m, int s);  // sensible display precision

// false if the signal is multiplexed and the frame's multiplexer doesn't match.
// rawOut (optional) gets the unscaled value, sign-extended.
bool dbcDecode(int m, int s, const uint8_t *data, double &value, int64_t *rawOut = nullptr);
// Value-table text for a raw value ("Park", "On" ...), or nullptr.
const char *dbcValueText(int m, int s, int64_t raw);
// Bytes the signal occupies (bit 0 = byte 0), e.g. to exclude from a checksum.
uint8_t dbcSignalByteMask(int m, int s);
// Writes an unscaled value (used for checksums and counters).
void dbcEncodeRaw(int m, int s, uint64_t raw, uint8_t *data);
// Writes the signal's bits into data (other bits untouched); clamps to range.
void dbcEncode(int m, int s, double value, uint8_t *data);
