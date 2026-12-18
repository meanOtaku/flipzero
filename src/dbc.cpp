#include "dbc.h"
#include <LittleFS.h>
#include <Preferences.h>
#include <vector>
#include <math.h>
#include "webui.h"
#include "can_bus.h"
#include "tx_gen.h"

namespace {

constexpr uint8_t S_INTEL = 1, S_SIGNED = 2, S_MUXER = 4, S_MUXED = 8;
constexpr uint32_t PSEUDO_MSG_ID = 0xC0000000;  // VECTOR__INDEPENDENT_SIG_MSG
constexpr size_t HEAP_RESERVE = 48 * 1024;      // keep this much free after loading

struct Msg {
  uint32_t id;  // without the extended flag
  uint16_t nameOff, firstSig, sigCount, cycleMs;
  uint8_t dlc, ext;
};

struct Sig {
  float factor, offset, min, max;
  uint16_t nameOff, unitOff, start;
  uint8_t len, flags, muxVal;
  uint16_t valFirst, valCount;  // value table entries in vals[]
};

struct ValEntry {
  int64_t raw;       // raw (unscaled) value, as written in VAL_
  uint32_t textOff;  // into valPool
};

constexpr size_t MAX_VAL_BYTES = 48 * 1024;  // cap on value-table memory

std::vector<Msg> msgs;
std::vector<Sig> sigs;
std::vector<char> pool;  // names and units, 0-terminated
std::vector<ValEntry> vals;
std::vector<char> valPool;  // value-table texts
int valSkipped = 0;
String activeFile;
String loadError;
bool partial = false;
int fileMsgCount = 0;  // messages in the file (more than loaded if partial)

SemaphoreHandle_t lock;
Preferences prefs;
WebServer *srv = nullptr;

// ---------- line reader ----------

class LineReader {
 public:
  explicit LineReader(File &f) : f_(f) {}
  // Returns false at end of file. Long lines are cut (we only need their start).
  bool next(char *line, size_t cap) {
    size_t n = 0;
    bool any = false;
    for (;;) {
      if (pos_ >= len_) {
        len_ = f_.read((uint8_t *)buf_, sizeof(buf_));
        pos_ = 0;
        if (len_ == 0) break;
      }
      char c = buf_[pos_++];
      any = true;
      if (c == '\n') break;
      if (c != '\r' && n + 1 < cap) line[n++] = c;
    }
    line[n] = 0;
    return any;
  }

 private:
  File &f_;
  char buf_[512];
  size_t pos_ = 0, len_ = 0;
};

// ---------- parsing helpers ----------

const char *skipWs(const char *p) {
  while (*p == ' ' || *p == '\t') p++;
  return p;
}

// Copies an identifier-ish token; returns pointer after it.
const char *token(const char *p, char *out, size_t cap, const char *stops = " \t:") {
  p = skipWs(p);
  size_t n = 0;
  while (*p && !strchr(stops, *p)) {
    if (n + 1 < cap) out[n++] = *p;
    p++;
  }
  out[n] = 0;
  return p;
}

bool startsWith(const char *p, const char *prefix) { return strncmp(p, prefix, strlen(prefix)) == 0; }

uint16_t addString(std::vector<char> &p, const char *s) {
  size_t off = p.size();
  if (off + strlen(s) + 1 > 65535) return 0;  // pool full: share the empty string at 0
  p.insert(p.end(), s, s + strlen(s) + 1);
  return off;
}

struct ParsedSig {
  char name[64];
  char unit[24];
  Sig s;
};

// " SG_ Name [M|mN] : start|len@order sign (factor,offset) [min|max] "unit" receivers"
bool parseSignal(const char *p, ParsedSig &out) {
  memset(&out, 0, sizeof(out));
  p = skipWs(p) + 3;  // "SG_"
  p = token(p, out.name, sizeof(out.name));
  p = skipWs(p);
  if (*p != ':') {  // multiplexer spec
    char mux[12];
    p = token(p, mux, sizeof(mux));
    if (mux[0] == 'M') out.s.flags |= S_MUXER;
    else if (mux[0] == 'm') {
      out.s.flags |= S_MUXED;
      out.s.muxVal = atoi(mux + 1);
      if (strchr(mux + 1, 'M')) out.s.flags |= S_MUXER;  // extended mux; treat as both
    }
    p = skipWs(p);
  }
  if (*p != ':') return false;
  p++;
  char *end;
  long start = strtol(p, &end, 10);
  if (*end != '|') return false;
  long len = strtol(end + 1, &end, 10);
  if (*end != '@') return false;
  char order = end[1], sign = end[2];
  p = strchr(end, '(');
  if (!p) return false;
  out.s.factor = strtod(p + 1, &end);
  if (*end != ',') return false;
  out.s.offset = strtod(end + 1, &end);
  p = strchr(end, '[');
  if (p) {
    out.s.min = strtod(p + 1, &end);
    if (*end == '|') out.s.max = strtod(end + 1, &end);
    p = strchr(end, '"');
    if (p) {
      const char *q = strchr(p + 1, '"');
      size_t n = q ? (size_t)(q - p - 1) : 0;
      if (n >= sizeof(out.unit)) n = sizeof(out.unit) - 1;
      memcpy(out.unit, p + 1, n);
      out.unit[n] = 0;
    }
  }
  if (len < 1 || len > 64 || start < 0 || start > 511) return false;
  out.s.start = start;
  out.s.len = len;
  if (order == '1') out.s.flags |= S_INTEL;
  if (sign == '-') out.s.flags |= S_SIGNED;
  if (out.s.factor == 0) out.s.factor = 1;
  return true;
}

// ---------- load ----------

bool idSeen(const std::vector<uint32_t> &seen, uint32_t key) {
  for (uint32_t k : seen) if (k == key) return true;
  return false;
}

uint32_t keyOf(uint32_t id, bool ext) { return ext ? (id | 0x80000000u) : id; }

// Parses into fresh buffers and swaps them in under the lock only on success.
// The caller must NOT hold the lock.
bool load(const String &name) {
  String path = "/" + name;
  File f = LittleFS.open(path, FILE_READ);
  if (!f) {
    loadError = "Cannot open " + name;
    return false;
  }
  static char line[1024];  // VAL_ lines can be long

  // Pass 1: count, to check it fits in memory
  size_t nMsgs = 0, nSigs = 0, nBytes = 1;
  {
    LineReader r(f);
    bool inPseudo = false;
    while (r.next(line, sizeof(line))) {
      const char *p = skipWs(line);
      if (startsWith(p, "BO_ ")) {
        inPseudo = strtoul(p + 4, nullptr, 10) == PSEUDO_MSG_ID;
        if (!inPseudo) {
          nMsgs++;
          nBytes += 33;
        }
      } else if (startsWith(p, "SG_ ") && !inPseudo) {
        nSigs++;
        nBytes += 40;
      } else if (startsWith(p, "VAL_ ")) {
        nBytes += min<size_t>(strlen(p), 1024);  // rough: texts plus entries
      } else if (!*p) {
        inPseudo = false;
      }
    }
  }
  if (!nMsgs) {
    loadError = "No messages found (is this a DBC file?)";
    f.close();
    return false;
  }

  // Too big for memory? Then load only messages already seen on the bus.
  size_t need = nMsgs * sizeof(Msg) + nSigs * sizeof(Sig) + nBytes;
  size_t freeHeap = ESP.getFreeHeap();
  std::vector<uint32_t> seen;
  bool filter = need + HEAP_RESERVE > freeHeap || nBytes > 65000;
  if (filter) {
    static CanLine lines[160];
    int n = canAllIds(lines, 160);
    if (n == 0) {
      loadError = "DBC too large for memory (" + String(need / 1024) + " KB, " +
                  String((freeHeap - min(freeHeap, HEAP_RESERVE)) / 1024) +
                  " KB available). Capture some CAN traffic first, then load it again to "
                  "load only the messages on your bus.";
      f.close();
      return false;
    }
    for (int i = 0; i < n; i++) seen.push_back(keyOf(lines[i].id, lines[i].ext));
  }

  // Pass 2: parse into fresh buffers
  std::vector<Msg> newMsgs;
  std::vector<Sig> newSigs;
  std::vector<char> newPool;
  std::vector<ValEntry> newVals;
  std::vector<char> newValPool;
  int skippedVals = 0;
  newMsgs.reserve(filter ? seen.size() : nMsgs);
  if (!filter) newSigs.reserve(nSigs);
  newPool.reserve(filter ? 4096 : nBytes);
  newPool.push_back(0);

  f.seek(0);
  LineReader r(f);
  bool inMsg = false;
  int bad = 0;
  while (r.next(line, sizeof(line))) {
    const char *p = skipWs(line);
    if (startsWith(p, "BO_ ")) {
      inMsg = false;
      char *end;
      uint32_t raw = strtoul(p + 4, &end, 10);
      if (raw == PSEUDO_MSG_ID) continue;
      bool ext = raw & 0x80000000u;
      uint32_t id = raw & 0x1FFFFFFFu;
      if (filter && !idSeen(seen, keyOf(id, ext))) continue;
      char name[64];
      const char *q = token(end, name, sizeof(name));
      q = skipWs(q);
      if (*q == ':') q++;
      Msg m{};
      m.id = id;
      m.ext = ext;
      m.dlc = (uint8_t)min(64L, strtol(q, nullptr, 10));
      m.nameOff = addString(newPool, name);
      m.firstSig = newSigs.size();
      newMsgs.push_back(m);
      inMsg = true;
    } else if (startsWith(p, "SG_ ") && inMsg) {
      ParsedSig ps;
      if (!parseSignal(p, ps) || newSigs.size() >= 65535) {
        bad++;
        continue;
      }
      ps.s.nameOff = addString(newPool, ps.name);
      ps.s.unitOff = ps.unit[0] ? addString(newPool, ps.unit) : 0;
      newSigs.push_back(ps.s);
      newMsgs.back().sigCount++;
    } else if (startsWith(p, "BA_ \"GenMsgCycleTime\" BO_ ")) {
      char *end;
      uint32_t raw = strtoul(p + 26, &end, 10);
      long cycle = strtol(end, nullptr, 10);
      bool ext = raw & 0x80000000u;
      uint32_t id = raw & 0x1FFFFFFFu;
      for (auto &m : newMsgs)
        if (m.id == id && m.ext == ext) m.cycleMs = (uint16_t)constrain(cycle, 0L, 65535L);
    } else if (startsWith(p, "VAL_ ")) {
      // VAL_ <msg id> <signal> <raw> "<text>" <raw> "<text>" ... ;
      char *end;
      const char *q = skipWs(p + 5);
      if (!isdigit((unsigned char)*q)) continue;  // environment-variable table
      uint32_t raw = strtoul(q, &end, 10);
      bool ext = raw & 0x80000000u;
      uint32_t id = raw & 0x1FFFFFFFu;
      char sname[64];
      q = token(end, sname, sizeof(sname));
      Sig *sig = nullptr;
      for (auto &m : newMsgs) {
        if (m.id != id || (bool)m.ext != ext) continue;
        for (int k = 0; k < m.sigCount; k++)
          if (!strcmp(&newPool[newSigs[m.firstSig + k].nameOff], sname)) sig = &newSigs[m.firstSig + k];
      }
      if (!sig) continue;
      sig->valFirst = newVals.size();
      sig->valCount = 0;
      for (;;) {
        q = skipWs(q);
        if (!*q || *q == ';') break;
        long long key = strtoll(q, &end, 10);
        if (end == q) break;
        const char *t1 = strchr(end, '"');
        const char *t2 = t1 ? strchr(t1 + 1, '"') : nullptr;
        if (!t2) break;  // cut-off line
        size_t tl = t2 - t1 - 1;
        if (newValPool.size() + tl + 1 + newVals.size() * sizeof(ValEntry) > MAX_VAL_BYTES ||
            newVals.size() >= 65535) {
          skippedVals++;
          break;
        }
        newVals.push_back({key, (uint32_t)newValPool.size()});
        newValPool.insert(newValPool.end(), t1 + 1, t2);
        newValPool.push_back(0);
        sig->valCount++;
        q = t2 + 1;
      }
    } else if (!*p) {
      inMsg = false;
    }
  }
  f.close();
  newVals.shrink_to_fit();
  newValPool.shrink_to_fit();
  newMsgs.shrink_to_fit();
  newSigs.shrink_to_fit();
  newPool.shrink_to_fit();
  size_t kb = (newMsgs.size() * sizeof(Msg) + newSigs.size() * sizeof(Sig) + newPool.size()) / 1024;

  xSemaphoreTake(lock, portMAX_DELAY);
  msgs.swap(newMsgs);
  sigs.swap(newSigs);
  pool.swap(newPool);
  vals.swap(newVals);
  valPool.swap(newValPool);
  valSkipped = skippedVals;
  partial = filter;
  fileMsgCount = nMsgs;
  activeFile = name;
  xSemaphoreGive(lock);
  loadError = bad ? String(bad) + " signal lines could not be parsed" : "";
  if (skippedVals) loadError += String(loadError.isEmpty() ? "" : "; ") + "some value tables skipped (memory)";
  Serial.printf("DBC: %s, %u messages, %u signals%s, %u KB\n", name.c_str(), msgs.size(),
                sigs.size(), partial ? " (partial)" : "", kb);
  return true;  // the old database is freed when new* go out of scope
}

void unload() {  // caller holds the lock
  std::vector<Msg>().swap(msgs);
  std::vector<Sig>().swap(sigs);
  std::vector<char>().swap(pool);
  std::vector<ValEntry>().swap(vals);
  std::vector<char>().swap(valPool);
  activeFile = "";
  partial = false;
  fileMsgCount = 0;
}

// ---------- bit access ----------

uint64_t extract(const Sig &s, const uint8_t *d, int bytes) {
  uint64_t raw = 0;
  if (s.flags & S_INTEL) {
    for (int i = s.len - 1; i >= 0; i--) {
      int bit = s.start + i;
      if (bit / 8 >= bytes) continue;
      raw = (raw << 1) | ((d[bit / 8] >> (bit % 8)) & 1);
    }
  } else {
    // Motorola: start is the MSB, numbered in the DBC "sawtooth" order
    int bit = s.start;
    for (int i = 0; i < s.len; i++) {
      int byte = bit / 8, b = bit % 8;
      raw = (raw << 1) | (byte < bytes ? ((d[byte] >> b) & 1) : 0);
      bit = b == 0 ? (byte + 1) * 8 + 7 : bit - 1;
    }
  }
  return raw;
}

void insert(const Sig &s, uint64_t raw, uint8_t *d, int bytes) {
  if (s.flags & S_INTEL) {
    for (int i = 0; i < s.len; i++) {
      int bit = s.start + i;
      if (bit / 8 >= bytes) break;
      uint8_t mask = 1 << (bit % 8);
      d[bit / 8] = (raw >> i) & 1 ? d[bit / 8] | mask : d[bit / 8] & ~mask;
    }
  } else {
    int bit = s.start;
    for (int i = s.len - 1; i >= 0; i--) {
      int byte = bit / 8, b = bit % 8;
      if (byte < bytes) {
        uint8_t mask = 1 << b;
        d[byte] = (raw >> i) & 1 ? d[byte] | mask : d[byte] & ~mask;
      }
      bit = b == 0 ? (byte + 1) * 8 + 7 : bit - 1;
    }
  }
}

int64_t toSigned(const Sig &s, uint64_t raw) {
  if ((s.flags & S_SIGNED) && s.len < 64 && (raw >> (s.len - 1)) & 1) return (int64_t)(raw | (~0ULL << s.len));
  return (int64_t)raw;
}

const char *valueText(const Sig &s, int64_t raw) {
  for (int i = 0; i < s.valCount; i++)
    if (vals[s.valFirst + i].raw == raw) return &valPool[vals[s.valFirst + i].textOff];
  return nullptr;
}

double toPhys(const Sig &s, uint64_t raw) {
  double v;
  if ((s.flags & S_SIGNED) && s.len < 64 && (raw >> (s.len - 1)) & 1) {
    v = (double)(int64_t)(raw | (~0ULL << s.len));
  } else if (s.flags & S_SIGNED) {
    v = (double)(int64_t)raw;
  } else {
    v = (double)raw;
  }
  return v * s.factor + s.offset;
}

const Msg &msgAt(int m) { return msgs[m]; }
const Sig &sigAt(int m, int s) { return sigs[msgs[m].firstSig + s]; }

int muxerOf(int m) {
  for (int s = 0; s < msgs[m].sigCount; s++)
    if (sigAt(m, s).flags & S_MUXER) return s;
  return -1;
}

// ---------- API ----------

void sendError(int code, const String &msg) {
  srv->send(code, "application/json", "{\"ok\":false,\"error\":\"" + jsonEscape(msg) + "\"}");
}

void handleInfo() {
  if (!webuiCheckAuth()) return;
  String j = "{\"file\":\"" + jsonEscape(activeFile) + "\"";
  dbcLock();
  j += ",\"messages\":" + String(msgs.size()) + ",\"signals\":" + String(sigs.size());
  j += ",\"value_tables\":" + String(vals.size());
  dbcUnlock();
  j += ",\"partial\":" + String(partial ? "true" : "false");
  j += ",\"file_messages\":" + String(fileMsgCount);
  j += ",\"error\":\"" + jsonEscape(loadError) + "\",\"files\":[";
  bool first = true;
  if (webuiFsMounted()) {
    File root = LittleFS.open("/");
    for (File f = root.openNextFile(); f; f = root.openNextFile()) {
      String n = f.name();
      if (!n.endsWith(".dbc") && !n.endsWith(".DBC")) continue;
      j += (first ? "\"" : ",\"") + jsonEscape(n) + "\"";
      first = false;
    }
  }
  j += "]}";
  srv->send(200, "application/json", j);
}

void handleLoad() {
  if (!webuiCheckAuth()) return;
  String name = srv->arg("name");
  if (name.isEmpty() || name.indexOf('/') >= 0) return sendError(400, "Bad file name");
  // The old database stays active if the new one fails to load.
  // Generator jobs are saved by name and re-linked to the new DBC.
  txGenFlush();
  if (!load(name)) return sendError(400, loadError);
  txGenReloadSaved();
  prefs.putString("file", name);
  srv->send(200, "application/json", "{\"ok\":true}");
}

void handleUnload() {
  if (!webuiCheckAuth()) return;
  dbcLock();
  unload();
  loadError = "";
  dbcUnlock();
  txGenFlush();
  txGenClearDbcJobs();
  prefs.remove("file");
  srv->send(200, "application/json", "{\"ok\":true}");
}

void fmtNum(String &j, double v, int decimals) {
  if (isnan(v) || isinf(v)) {
    j += "null";
    return;
  }
  j += String(v, decimals);
}

void handleMessages() {
  if (!webuiCheckAuth()) return;
  srv->setContentLength(CONTENT_LENGTH_UNKNOWN);
  srv->send(200, "application/json", "");
  String j = "{\"messages\":[";
  dbcLock();
  for (size_t m = 0; m < msgs.size(); m++) {
    const Msg &msg = msgs[m];
    if (m) j += ',';
    j += "{\"i\":" + String(m) + ",\"id\":" + String(msg.id) + ",\"ext\":" + String(msg.ext);
    j += ",\"name\":\"" + jsonEscape(&pool[msg.nameOff]) + "\",\"dlc\":" + String(msg.dlc);
    j += ",\"cycle\":" + String(msg.cycleMs) + ",\"sigs\":[";
    for (int s = 0; s < msg.sigCount; s++) {
      const Sig &sg = sigAt(m, s);
      if (s) j += ',';
      j += "{\"n\":\"" + jsonEscape(&pool[sg.nameOff]) + "\",\"u\":\"" + jsonEscape(&pool[sg.unitOff]) + "\"";
      j += ",\"min\":";
      fmtNum(j, sg.min, 4);
      j += ",\"max\":";
      fmtNum(j, sg.max, 4);
      j += ",\"len\":" + String(sg.len) + ",\"d\":" + String(dbcSignalDecimals(m, s));
      j += ",\"f\":" + String(sg.factor, 8) + ",\"o\":" + String(sg.offset, 6);
      if (sg.flags & S_SIGNED) j += ",\"sg\":1";
      if (sg.valCount) {
        j += ",\"vt\":[";
        for (int v = 0; v < sg.valCount; v++) {
          const ValEntry &e = vals[sg.valFirst + v];
          if (v) j += ',';
          j += "[" + String((long long)e.raw) + ",\"" + jsonEscape(&valPool[e.textOff]) + "\"]";
        }
        j += "]";
      }
      if (sg.flags & S_MUXER) j += ",\"muxer\":1";
      if (sg.flags & S_MUXED) j += ",\"mux\":" + String(sg.muxVal);
      j += "}";
    }
    j += "]}";
    if (j.length() > 2048) {
      srv->sendContent(j);
      j = "";
    }
  }
  dbcUnlock();
  j += "]}";
  srv->sendContent(j);
  srv->sendContent("");
}

void handleDecoded() {
  if (!webuiCheckAuth()) return;
  static CanLine lines[160];
  int n = canAllIds(lines, 160);
  srv->setContentLength(CONTENT_LENGTH_UNKNOWN);
  srv->send(200, "application/json", "");
  String j = "{\"messages\":[";
  bool first = true;
  dbcLock();
  for (int i = 0; i < n; i++) {
    int m = dbcFindMessage(lines[i].id, lines[i].ext);
    if (m < 0) continue;
    if (!first) j += ',';
    first = false;
    j += "{\"id\":" + String(lines[i].id) + ",\"ext\":" + String(lines[i].ext ? 1 : 0);
    j += ",\"name\":\"" + jsonEscape(&pool[msgs[m].nameOff]) + "\",\"sigs\":[";
    bool firstSig = true;
    for (int s = 0; s < msgs[m].sigCount; s++) {
      double v;
      int64_t raw;
      if (!dbcDecode(m, s, lines[i].data, v, &raw)) continue;
      if (!firstSig) j += ',';
      firstSig = false;
      j += "[\"" + jsonEscape(&pool[sigAt(m, s).nameOff]) + "\",";
      fmtNum(j, v, dbcSignalDecimals(m, s));
      j += ",\"" + jsonEscape(&pool[sigAt(m, s).unitOff]) + "\"";
      const char *txt = valueText(sigAt(m, s), raw);
      if (txt) j += ",\"" + jsonEscape(txt) + "\"";
      j += "]";
    }
    j += "]}";
    if (j.length() > 2048) {
      srv->sendContent(j);
      j = "";
    }
  }
  dbcUnlock();
  j += "]}";
  srv->sendContent(j);
  srv->sendContent("");
}

}  // namespace

// ---------- public ----------

void dbcBegin(WebServer &server) {
  srv = &server;
  lock = xSemaphoreCreateMutex();
  prefs.begin("dbc", false);
  server.on("/api/dbc", HTTP_GET, handleInfo);
  server.on("/api/dbc/load", HTTP_POST, handleLoad);
  server.on("/api/dbc/unload", HTTP_POST, handleUnload);
  server.on("/api/dbc/messages", HTTP_GET, handleMessages);
  server.on("/api/dbc/decoded", HTTP_GET, handleDecoded);

  String last = prefs.isKey("file") ? prefs.getString("file", "") : "";
  if (!last.isEmpty() && webuiFsMounted() && LittleFS.exists("/" + last)) {
    if (!load(last)) Serial.printf("DBC: could not reload %s: %s\n", last.c_str(), loadError.c_str());
  }
}

bool dbcLoaded() { return !msgs.empty(); }
void dbcLock() { xSemaphoreTake(lock, portMAX_DELAY); }
void dbcUnlock() { xSemaphoreGive(lock); }

int dbcFindMessage(uint32_t id, bool ext) {
  for (size_t m = 0; m < msgs.size(); m++)
    if (msgs[m].id == id && (bool)msgs[m].ext == ext) return m;
  return -1;
}
int dbcFindMessageByName(const char *name) {
  for (size_t m = 0; m < msgs.size(); m++)
    if (!strcmp(&pool[msgs[m].nameOff], name)) return m;
  return -1;
}
int dbcMessageCount() { return msgs.size(); }
const char *dbcMessageName(int m) { return &pool[msgs[m].nameOff]; }
uint32_t dbcMessageId(int m) { return msgs[m].id; }
bool dbcMessageExt(int m) { return msgs[m].ext; }
uint8_t dbcMessageDlc(int m) { return msgs[m].dlc; }
uint16_t dbcMessageCycle(int m) { return msgs[m].cycleMs; }

int dbcSignalCount(int m) { return msgs[m].sigCount; }
int dbcFindSignal(int m, const char *name) {
  for (int s = 0; s < msgs[m].sigCount; s++)
    if (strcmp(&pool[sigAt(m, s).nameOff], name) == 0) return s;
  return -1;
}
const char *dbcSignalName(int m, int s) { return &pool[sigAt(m, s).nameOff]; }
const char *dbcSignalUnit(int m, int s) { return &pool[sigAt(m, s).unitOff]; }
float dbcSignalMin(int m, int s) { return sigAt(m, s).min; }
float dbcSignalMax(int m, int s) { return sigAt(m, s).max; }

int dbcSignalDecimals(int m, int s) {
  const Sig &sg = sigAt(m, s);
  double f = fabs(sg.factor);
  if (f >= 1 && f == floor(f) && sg.offset == floor(sg.offset)) return 0;
  int d = (int)ceil(-log10(f) - 1e-9);
  return constrain(d, 1, 4);
}

bool dbcDecode(int m, int s, const uint8_t *data, double &value, int64_t *rawOut) {
  const Sig &sg = sigAt(m, s);
  if (sg.flags & S_MUXED) {
    int mx = muxerOf(m);
    if (mx >= 0 && extract(sigAt(m, mx), data, 8) != sg.muxVal) return false;
  }
  uint64_t raw = extract(sg, data, 8);
  value = toPhys(sg, raw);
  if (rawOut) *rawOut = toSigned(sg, raw);
  return true;
}

const char *dbcValueText(int m, int s, int64_t raw) { return valueText(sigAt(m, s), raw); }

uint8_t dbcSignalByteMask(int m, int s) {
  const Sig &sg = sigAt(m, s);
  uint8_t mask = 0;
  uint8_t ones[8];
  memset(ones, 0, 8);
  insert(sg, ~0ULL, ones, 8);
  for (int b = 0; b < 8; b++)
    if (ones[b]) mask |= 1 << b;
  return mask;
}

void dbcEncodeRaw(int m, int s, uint64_t raw, uint8_t *data) {
  const Sig &sg = sigAt(m, s);
  if (sg.len < 64) raw &= (1ULL << sg.len) - 1;
  insert(sg, raw, data, 8);
}

void dbcEncode(int m, int s, double value, uint8_t *data) {
  const Sig &sg = sigAt(m, s);
  if (sg.flags & S_MUXED) {  // select this signal's page in the multiplexer
    int mx = muxerOf(m);
    if (mx >= 0) insert(sigAt(m, mx), sg.muxVal, data, 8);
  }
  double raw = round((value - sg.offset) / sg.factor);
  double lo, hi;
  if (sg.flags & S_SIGNED) {
    lo = -ldexp(1.0, sg.len - 1);
    hi = ldexp(1.0, sg.len - 1) - 1;
  } else {
    lo = 0;
    hi = ldexp(1.0, sg.len) - 1;
  }
  raw = raw < lo ? lo : raw > hi ? hi : raw;
  uint64_t bits = (uint64_t)(int64_t)raw;
  if (sg.len < 64) bits &= (1ULL << sg.len) - 1;
  insert(sg, bits, data, 8);
}
