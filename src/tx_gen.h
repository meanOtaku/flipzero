#pragma once
#include <WebServer.h>
#include "driver/twai.h"

// Signal generator: sends CAN messages periodically, built from DBC signals
// (constant values, waveforms, counters, checksums) or from raw bytes.
// Jobs are saved to /tx_jobs.json (by message/signal name) and restored at
// boot, so an emulation setup starts by itself.
//
// Frames go out on the demo bus, or on the real bus when transmit mode is on.
//
//   GET  /api/tx              transmit state and all jobs
//   POST /api/tx/job          add or update a job (JSON body, see tx_gen.cpp)
//   POST /api/tx/delete?slot=
//   POST /api/tx/stop         disable every job
//   POST /api/tx/mode?on=1|0  transmit mode on a real bus (saved)

void txGenBegin(WebServer &server);
void txGenLoadSaved();     // after the DBC is loaded at boot
void txGenUpdate();        // from loop(): saves changes
void txGenFlush();         // save now if there are unsaved changes
void txGenReloadSaved();   // after the DBC changes: re-link jobs by name

// For the CAN task: frames due at nowMs (at most max). Advances schedules.
int txGenDue(uint32_t nowMs, twai_message_t *out, int max);
bool txGenSends(uint32_t id, bool ext);  // an enabled job sends this ID
int txGenActiveCount();
void txGenStopAll();
void txGenClearDbcJobs();
