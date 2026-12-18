// Job JSON (POST /api/tx/job, and each entry of /tx_jobs.json):
// {
//   "slot": 0,               optional (API): update this slot, else use a free one
//   "on": true,
//   "msg": 3 | "Engine",     DBC message by index (API) or name (file), or
//   "id": 291, "ext": false, "dlc": 8,   for a raw frame
//   "period": 100,           ms
//   "raw": "00 11 22 ...",   starting bytes; DBC signals are written on top
//   "sigs": [ {"n": "EngineRPM", "w": "sine", "a": 800, "b": 3000, "p": 5} ]
// }
// Waves:
//   const (a) | sine, ramp, square between a and b, period p seconds |
//   counter a..b then wraps | random between a and b |
//   checksums over the frame's other bytes: xor, sum, crc8_sae (J1850),
//   crc8_autosar. Checksums are written last, after every other signal.

#include "tx_gen.h"
#include <ArduinoJson.h>
#include <LittleFS.h>
#include "dbc.h"
#include "can_bus.h"
#include "webui.h"

namespace {

enum Wave : uint8_t { W_CONST, W_SINE, W_RAMP, W_SQUARE, W_COUNTER, W_RANDOM,
                      W_XOR, W_SUM, W_CRC8_SAE, W_CRC8_AUTOSAR };
const char *WAVE_NAMES[] = {"const", "sine", "ramp", "square", "counter", "random",
                            "xor", "sum", "crc8_sae", "crc8_autosar"};
constexpr int NUM_WAVES = sizeof(WAVE_NAMES) / sizeof(WAVE_NAMES[0]);
bool isChecksum(uint8_t w) { return w >= W_XOR; }

constexpr int MAX_JOBS = 16;
constexpr int MAX_SIGS = 24;
const char *JOBS_FILE = "/tx_jobs.json";

struct TxSig {
  int16_t sig;  // index within the DBC message
  uint8_t wave;
  float a, b, p;
  float counter;
};

struct Job {
  bool used, on;
  int16_t msg;  // DBC message index, -1 = raw frame
  uint32_t id;
  bool ext;
  uint8_t dlc;
  uint16_t period;
  uint8_t raw[8];
  TxSig sigs[MAX_SIGS];
  uint8_t nsigs;
  uint32_t next, startMs, sent;
};

Job jobs[MAX_JOBS];
SemaphoreHandle_t lock;
WebServer *srv = nullptr;
bool dirty = false;
uint32_t dirtyAt = 0;

void markDirty() {
  dirty = true;
  dirtyAt = millis();
}

uint8_t waveFromName(const char *s) {
  for (uint8_t i = 0; i < NUM_WAVES; i++)
    if (s && !strcmp(s, WAVE_NAMES[i])) return i;
  return W_CONST;
}

double waveValue(TxSig &s, float t) {
  float p = s.p > 0.01f ? s.p : 1;
  float phase = fmodf(t / p, 1.0f);
  switch (s.wave) {
    case W_SINE: return s.a + (s.b - s.a) * (0.5f + 0.5f * sinf(2 * PI * phase));
    case W_RAMP: return s.a + (s.b - s.a) * phase;
    case W_SQUARE: return phase < 0.5f ? s.a : s.b;
    case W_RANDOM: return s.a + (s.b - s.a) * (esp_random() / 4294967295.0);
    case W_COUNTER: {
      double v = s.counter;
      s.counter = s.counter + 1 > s.b ? s.a : s.counter + 1;
      return v;
    }
    default: return s.a;
  }
}

uint8_t crc8(const uint8_t *d, int n, uint8_t poly) {
  uint8_t crc = 0xFF;
  for (int i = 0; i < n; i++) {
    crc ^= d[i];
    for (int b = 0; b < 8; b++) crc = crc & 0x80 ? (crc << 1) ^ poly : crc << 1;
  }
  return crc ^ 0xFF;
}

// Checksum over the frame's bytes except the ones the checksum signal uses
uint64_t checksum(uint8_t wave, const uint8_t *data, int dlc, uint8_t skipMask) {
  uint8_t bytes[8];
  int n = 0;
  for (int b = 0; b < dlc; b++)
    if (!(skipMask & (1 << b))) bytes[n++] = data[b];
  switch (wave) {
    case W_XOR: {
      uint8_t x = 0;
      for (int i = 0; i < n; i++) x ^= bytes[i];
      return x;
    }
    case W_SUM: {
      uint32_t sum = 0;
      for (int i = 0; i < n; i++) sum += bytes[i];
      return sum;  // dbcEncodeRaw keeps the low bits that fit the signal
    }
    case W_CRC8_SAE: return crc8(bytes, n, 0x1D);
    case W_CRC8_AUTOSAR: return crc8(bytes, n, 0x2F);
  }
  return 0;
}

void hexToBytes(const char *hex, uint8_t *out) {
  memset(out, 0, 8);
  int n = 0;
  while (hex && *hex && n < 8) {
    while (*hex == ' ') hex++;
    if (!isxdigit((unsigned char)hex[0]) || !isxdigit((unsigned char)hex[1])) break;
    char b[3] = {hex[0], hex[1], 0};
    out[n++] = strtoul(b, nullptr, 16);
    hex += 2;
  }
}

String bytesToHex(const uint8_t *d, int n) {
  String s;
  char b[4];
  for (int i = 0; i < n; i++) {
    snprintf(b, sizeof(b), i ? " %02X" : "%02X", d[i]);
    s += b;
  }
  return s;
}

// Builds a job from JSON. msg may be an index or a name. Caller holds the DBC lock.
bool jobFromJson(JsonObjectConst o, Job &jb, String &err) {
  memset(&jb, 0, sizeof(jb));
  jb.used = true;
  jb.on = o["on"] | true;
  jb.period = constrain((int)(o["period"] | 100), 1, 60000);
  jb.msg = -1;
  hexToBytes(o["raw"] | "", jb.raw);

  JsonVariantConst msgV = o["msg"];
  if (!msgV.isNull()) {
    int m = msgV.is<const char *>() ? dbcFindMessageByName(msgV.as<const char *>()) : msgV.as<int>();
    if (m < 0 || m >= dbcMessageCount()) {
      err = "No such DBC message";
      return false;
    }
    jb.msg = m;
    jb.id = dbcMessageId(m);
    jb.ext = dbcMessageExt(m);
    jb.dlc = min<int>(8, dbcMessageDlc(m));
    for (JsonObjectConst s : o["sigs"].as<JsonArrayConst>()) {
      if (jb.nsigs >= MAX_SIGS) break;
      int si = dbcFindSignal(m, s["n"] | "");
      if (si < 0) continue;
      TxSig &ts = jb.sigs[jb.nsigs++];
      ts.sig = si;
      ts.wave = waveFromName(s["w"] | "const");
      ts.a = s["a"] | 0.0f;
      ts.b = s["b"] | ts.a;
      ts.p = s["p"] | 1.0f;
      ts.counter = ts.a;
    }
  } else {
    jb.id = o["id"] | 0u;
    jb.ext = o["ext"] | false;
    jb.dlc = constrain((int)(o["dlc"] | 8), 0, 8);
    if (jb.id > (jb.ext ? 0x1FFFFFFFu : 0x7FFu)) {
      err = "ID out of range";
      return false;
    }
  }
  return true;
}

// Caller holds the DBC lock and the job lock.
void jobToJson(const Job &jb, JsonObject o, bool forFile) {
  o["on"] = jb.on;
  if (jb.msg >= 0) {
    if (forFile) o["msg"] = dbcMessageName(jb.msg);
    else {
      o["msg"] = jb.msg;
      o["name"] = dbcMessageName(jb.msg);
    }
  } else {
    o["msg"] = nullptr;
  }
  o["id"] = jb.id;
  o["ext"] = jb.ext;
  o["dlc"] = jb.dlc;
  o["period"] = jb.period;
  o["raw"] = bytesToHex(jb.raw, jb.dlc);
  JsonArray sa = o["sigs"].to<JsonArray>();
  for (int s = 0; s < jb.nsigs; s++) {
    JsonObject so = sa.add<JsonObject>();
    so["n"] = dbcSignalName(jb.msg, jb.sigs[s].sig);
    so["w"] = WAVE_NAMES[jb.sigs[s].wave];
    so["a"] = jb.sigs[s].a;
    so["b"] = jb.sigs[s].b;
    so["p"] = jb.sigs[s].p;
  }
}

void saveNow() {
  if (!webuiFsMounted()) return;
  JsonDocument doc;
  JsonArray arr = doc["jobs"].to<JsonArray>();
  dbcLock();
  xSemaphoreTake(lock, portMAX_DELAY);
  for (const Job &jb : jobs)
    if (jb.used) jobToJson(jb, arr.add<JsonObject>(), true);
  dirty = false;
  xSemaphoreGive(lock);
  dbcUnlock();
  File f = LittleFS.open(JOBS_FILE, FILE_WRITE);
  if (!f) return;
  serializeJson(doc, f);
  f.close();
}

void loadFromFile() {
  if (!webuiFsMounted() || !LittleFS.exists(JOBS_FILE)) return;
  File f = LittleFS.open(JOBS_FILE, FILE_READ);
  JsonDocument doc;
  DeserializationError e = deserializeJson(doc, f);
  f.close();
  if (e) {
    Serial.printf("TX: %s unreadable: %s\n", JOBS_FILE, e.c_str());
    return;
  }
  int loaded = 0, skipped = 0;
  dbcLock();
  xSemaphoreTake(lock, portMAX_DELAY);
  for (Job &jb : jobs) jb.used = false;
  int slot = 0;
  uint32_t now = millis();
  for (JsonObjectConst o : doc["jobs"].as<JsonArrayConst>()) {
    if (slot >= MAX_JOBS) break;
    String err;
    Job jb;
    if (!jobFromJson(o, jb, err)) {
      skipped++;
      continue;
    }
    jb.startMs = jb.next = now;
    jobs[slot++] = jb;
    loaded++;
  }
  xSemaphoreGive(lock);
  dbcUnlock();
  Serial.printf("TX: restored %d generator message(s)%s\n", loaded,
                skipped ? " (some need a DBC that isn't loaded)" : "");
}

void sendError(int code, const String &msg) {
  srv->send(code, "application/json", "{\"ok\":false,\"error\":\"" + jsonEscape(msg) + "\"}");
}

// ---------- API ----------

void handleList() {
  if (!webuiCheckAuth()) return;
  CanSummary cs = canSummary();
  JsonDocument doc;
  doc["mode"] = canTxMode();
  doc["possible"] = canTxPossible();
  doc["demo"] = cs.state == CanState::Demo;
  doc["error"] = canTxError();
  JsonArray waves = doc["waves"].to<JsonArray>();
  for (const char *w : WAVE_NAMES) waves.add(w);
  JsonArray arr = doc["jobs"].to<JsonArray>();
  dbcLock();
  xSemaphoreTake(lock, portMAX_DELAY);
  for (int i = 0; i < MAX_JOBS; i++) {
    if (!jobs[i].used) continue;
    JsonObject o = arr.add<JsonObject>();
    o["slot"] = i;
    o["sent"] = jobs[i].sent;
    jobToJson(jobs[i], o, false);
  }
  xSemaphoreGive(lock);
  dbcUnlock();
  String out;
  serializeJson(doc, out);
  srv->send(200, "application/json", out);
}

void handleJob() {
  if (!webuiCheckAuth()) return;
  JsonDocument doc;
  if (deserializeJson(doc, srv->arg("plain"))) return sendError(400, "Bad JSON");
  Job jb;
  String err;
  dbcLock();
  bool ok = jobFromJson(doc.as<JsonObjectConst>(), jb, err);
  dbcUnlock();
  if (!ok) return sendError(400, err);

  int slot = doc["slot"].isNull() ? -1 : (int)doc["slot"];
  xSemaphoreTake(lock, portMAX_DELAY);
  if (slot < 0 || slot >= MAX_JOBS) {
    slot = -1;
    for (int i = 0; i < MAX_JOBS; i++)
      if (!jobs[i].used) { slot = i; break; }
  }
  if (slot < 0) {
    xSemaphoreGive(lock);
    return sendError(400, "All 16 generator slots are in use");
  }
  // Keep the schedule, waveform phase and counters when updating a job
  Job &old = jobs[slot];
  jb.startMs = old.used ? old.startMs : millis();
  jb.next = old.used ? old.next : millis();
  jb.sent = old.used ? old.sent : 0;
  for (int s = 0; s < jb.nsigs; s++)
    for (int o = 0; old.used && o < old.nsigs; o++)
      if (old.sigs[o].sig == jb.sigs[s].sig && old.sigs[o].wave == W_COUNTER && jb.sigs[s].wave == W_COUNTER)
        jb.sigs[s].counter = constrain(old.sigs[o].counter, jb.sigs[s].a, jb.sigs[s].b);
  jobs[slot] = jb;
  markDirty();
  xSemaphoreGive(lock);
  srv->send(200, "application/json", "{\"ok\":true,\"slot\":" + String(slot) + "}");
}

void handleDelete() {
  if (!webuiCheckAuth()) return;
  int slot = srv->arg("slot").toInt();
  if (slot < 0 || slot >= MAX_JOBS) return sendError(400, "Bad slot");
  xSemaphoreTake(lock, portMAX_DELAY);
  jobs[slot].used = false;
  markDirty();
  xSemaphoreGive(lock);
  srv->send(200, "application/json", "{\"ok\":true}");
}

void handleStop() {
  if (!webuiCheckAuth()) return;
  txGenStopAll();
  srv->send(200, "application/json", "{\"ok\":true}");
}

void handleMode() {
  if (!webuiCheckAuth()) return;
  String why;
  if (!canSetTxMode(srv->arg("on") == "1", why)) return sendError(400, why);
  srv->send(200, "application/json", "{\"ok\":true}");
}

}  // namespace

void txGenBegin(WebServer &server) {
  srv = &server;
  lock = xSemaphoreCreateMutex();
  server.on("/api/tx", HTTP_GET, handleList);
  server.on("/api/tx/job", HTTP_POST, handleJob);
  server.on("/api/tx/delete", HTTP_POST, handleDelete);
  server.on("/api/tx/stop", HTTP_POST, handleStop);
  server.on("/api/tx/mode", HTTP_POST, handleMode);
}

void txGenLoadSaved() { loadFromFile(); }

void txGenReloadSaved() { loadFromFile(); }

void txGenUpdate() {
  if (dirty && millis() - dirtyAt > 1000) saveNow();
}

void txGenFlush() {
  if (dirty) saveNow();
}

int txGenDue(uint32_t now, twai_message_t *out, int max) {
  int n = 0;
  // Lock order everywhere: DBC first, then jobs
  dbcLock();
  xSemaphoreTake(lock, portMAX_DELAY);
  for (int i = 0; i < MAX_JOBS && n < max; i++) {
    Job &jb = jobs[i];
    if (!jb.used || !jb.on || (int32_t)(now - jb.next) < 0) continue;
    jb.next += jb.period;
    if ((int32_t)(now - jb.next) > 1000) jb.next = now + jb.period;  // fell far behind

    twai_message_t &m = out[n++];
    memset(&m, 0, sizeof(m));
    m.identifier = jb.id;
    m.extd = jb.ext;
    m.self = 1;  // also show our own frames in the sniffer
    m.data_length_code = jb.dlc;
    memcpy(m.data, jb.raw, 8);
    if (jb.msg >= 0 && jb.msg < dbcMessageCount()) {
      float t = (now - jb.startMs) / 1000.0f;
      for (int s = 0; s < jb.nsigs; s++)
        if (!isChecksum(jb.sigs[s].wave)) dbcEncode(jb.msg, jb.sigs[s].sig, waveValue(jb.sigs[s], t), m.data);
      for (int s = 0; s < jb.nsigs; s++) {
        if (!isChecksum(jb.sigs[s].wave)) continue;
        int sig = jb.sigs[s].sig;
        dbcEncodeRaw(jb.msg, sig, 0, m.data);
        dbcEncodeRaw(jb.msg, sig, checksum(jb.sigs[s].wave, m.data, jb.dlc, dbcSignalByteMask(jb.msg, sig)), m.data);
      }
    }
    jb.sent++;
  }
  xSemaphoreGive(lock);
  dbcUnlock();
  return n;
}

bool txGenSends(uint32_t id, bool ext) {
  bool found = false;
  xSemaphoreTake(lock, portMAX_DELAY);
  for (const Job &jb : jobs)
    if (jb.used && jb.on && jb.id == id && jb.ext == ext) found = true;
  xSemaphoreGive(lock);
  return found;
}

int txGenActiveCount() {
  int n = 0;
  xSemaphoreTake(lock, portMAX_DELAY);
  for (const Job &jb : jobs) n += jb.used && jb.on;
  xSemaphoreGive(lock);
  return n;
}

void txGenStopAll() {
  xSemaphoreTake(lock, portMAX_DELAY);
  for (Job &jb : jobs) jb.on = false;
  markDirty();
  xSemaphoreGive(lock);
}

void txGenClearDbcJobs() {
  xSemaphoreTake(lock, portMAX_DELAY);
  for (Job &jb : jobs)
    if (jb.msg >= 0) jb.used = false;
  markDirty();
  xSemaphoreGive(lock);
}
