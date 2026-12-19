#include "can_bus.h"
#include <Preferences.h>
#include <LittleFS.h>
#include "driver/twai.h"
#include "driver/gpio.h"
#include "esp_timer.h"
#include "esp_rom_gpio.h"
#include "gvret.h"
#include "soc/gpio_sig_map.h"
#include "pins.h"
#include "webui.h"
#include "tx_gen.h"

namespace {

// ---------- bitrates ----------

// Tried in this order when detecting (most common in cars first)
const uint32_t RATES[] = {500000, 250000, 125000, 1000000, 100000, 83333, 50000, 33333, 800000};

twai_timing_config_t timingFor(uint32_t bps) {
  switch (bps) {
    case 1000000: return TWAI_TIMING_CONFIG_1MBITS();
    case 800000:  return TWAI_TIMING_CONFIG_800KBITS();
    case 250000:  return TWAI_TIMING_CONFIG_250KBITS();
    case 125000:  return TWAI_TIMING_CONFIG_125KBITS();
    case 100000:  return TWAI_TIMING_CONFIG_100KBITS();
    case 50000:   return TWAI_TIMING_CONFIG_50KBITS();
    // 80 MHz / brp / 20 time quanta
    case 83333:   return {.brp = 48, .tseg_1 = 15, .tseg_2 = 4, .sjw = 3, .triple_sampling = false};
    case 33333:   return {.brp = 120, .tseg_1 = 15, .tseg_2 = 4, .sjw = 3, .triple_sampling = false};
    default:      return TWAI_TIMING_CONFIG_500KBITS();
  }
}

bool validRate(uint32_t bps) {
  for (uint32_t r : RATES) if (r == bps) return true;
  return false;
}

// ---------- shared data (CAN task writes, loop/web read) ----------

constexpr uint8_t F_EXT = 1, F_RTR = 2;

struct Frame {
  uint32_t seq;
  int64_t us;
  uint32_t id;
  uint8_t flags;
  uint8_t dlc;
  uint8_t data[8];
};
constexpr uint32_t RING = 256;  // ~1 s at a busy 500 kbit/s bus; the readers poll faster
Frame ring[RING];
uint32_t nextSeq = 1;  // seq the next frame gets

struct IdStat {
  uint32_t id;
  uint8_t flags, dlc;
  uint8_t data[8];
  uint32_t byteChangedAt[8];
  uint32_t count;
  uint32_t lastMs, lastChangeMs;
  float periodMs;
};
constexpr int MAX_IDS = 160;
IdStat ids[MAX_IDS];
int idCount = 0;

SemaphoreHandle_t lock;

volatile CanState state = CanState::NoHardware;
volatile uint32_t curRate = 0;
volatile uint32_t fps = 0;
volatile uint32_t lastFrameMs = 0;
volatile uint32_t totalFrames = 0;
volatile uint32_t rxErrors = 0, busErrors = 0, rxMissed = 0;
volatile bool noTraffic = false;  // auto-detect went through every rate without frames

// Settings (web -> task)
volatile uint32_t fixedRate = 0;  // 0 = auto
volatile bool ackMode = false;
volatile bool demoWanted = false;
volatile bool txMode = false;       // generator/replay may transmit on the real bus (saved)
volatile uint32_t txDefaultRate = 500000;  // used to drive a silent bus (saved)
volatile bool masterMode = false;   // transmitting at txDefaultRate because nobody else talks
volatile bool busOff = false;
volatile uint32_t busOffCount = 0;
volatile uint32_t txErrCounter = 0;
volatile uint32_t busLoad = 0;      // % of bitrate used, last second
uint32_t loadBits = 0;
char txErr[96] = "";
QueueHandle_t oneShotQ;             // single frames from the web UI

// ---------- replay of candump logs (runs in the CAN task) ----------
struct Replay {
  File f;
  bool on = false, loop = false;
  float speed = 1;
  int64_t firstUs = 0;
  uint32_t startMs = 0, frames = 0, loops = 0;
  size_t size = 0, pos = 0;
  bool havePending = false;
  twai_message_t pending;
  int64_t pendingUs = 0;
  char name[48] = "";
  char buf[512];
  size_t bufLen = 0, bufPos = 0;
} rp;
// web -> task request
volatile int replayCmd = 0;  // 1 start, 2 stop
char replayReqName[48];
volatile bool replayReqLoop = false;
volatile float replayReqSpeed = 1;
char replayErr[64] = "";
volatile bool reconfig = false;
uint32_t lastGoodRate = 500000;

Preferences prefs;
WebServer *srv = nullptr;

// ---------- frame processing ----------

uint32_t fpsCount = 0, fpsStart = 0;

void tickFps() {
  uint32_t now = millis();
  if (now - fpsStart >= 1000) {
    fps = fpsCount;
    busLoad = curRate ? (uint32_t)((uint64_t)loadBits * 100 / curRate) : 0;
    fpsCount = 0;
    loadBits = 0;
    fpsStart = now;
  }
}

void processFrame(const twai_message_t &m) {
  uint32_t now = millis();
  uint8_t flags = (m.extd ? F_EXT : 0) | (m.rtr ? F_RTR : 0);
  uint8_t dlc = m.data_length_code > 8 ? 8 : m.data_length_code;

  xSemaphoreTake(lock, portMAX_DELAY);
  Frame &f = ring[nextSeq % RING];
  f.seq = nextSeq++;
  f.us = esp_timer_get_time();
  f.id = m.identifier;
  f.flags = flags;
  f.dlc = dlc;
  memcpy(f.data, m.data, 8);

  IdStat *s = nullptr;
  for (int i = 0; i < idCount; i++) {
    if (ids[i].id == m.identifier && (ids[i].flags & F_EXT) == (flags & F_EXT)) { s = &ids[i]; break; }
  }
  if (!s && idCount < MAX_IDS) {
    s = &ids[idCount++];
    memset(s, 0, sizeof(*s));
    s->id = m.identifier;
    s->flags = flags;
    s->lastMs = now;
    for (int b = 0; b < 8; b++) s->byteChangedAt[b] = now;
    s->lastChangeMs = now;
  } else if (s) {
    uint32_t gap = now - s->lastMs;
    s->periodMs = s->count < 2 ? gap : s->periodMs + 0.2f * (gap - s->periodMs);
    for (int b = 0; b < dlc; b++) {
      if (s->data[b] != m.data[b]) {
        s->byteChangedAt[b] = now;
        s->lastChangeMs = now;
      }
    }
  }
  if (s) {
    s->dlc = dlc;
    memcpy(s->data, m.data, 8);
    s->count++;
    s->lastMs = now;
  }
  xSemaphoreGive(lock);

  totalFrames++;
  fpsCount++;
  // Approximate bits on the wire, incl. ~10% bit stuffing
  loadBits += ((m.extd ? 67 : 47) + 8 * dlc) * 11 / 10;
  lastFrameMs = now;
}

// ---------- driver control (CAN task only) ----------

bool installed = false;
int installedRx = -1;

void idlePins() {
  // TX driven recessive (high) so a connected transceiver never sends
  gpio_reset_pin((gpio_num_t)PIN_CAN_TX);
  gpio_set_direction((gpio_num_t)PIN_CAN_TX, GPIO_MODE_OUTPUT);
  gpio_set_level((gpio_num_t)PIN_CAN_TX, 1);
  // RX with pull-down: reads HIGH only if a transceiver drives it
  gpio_reset_pin((gpio_num_t)PIN_CAN_RX);
  gpio_set_direction((gpio_num_t)PIN_CAN_RX, GPIO_MODE_INPUT);
  gpio_pulldown_en((gpio_num_t)PIN_CAN_RX);
  gpio_pullup_dis((gpio_num_t)PIN_CAN_RX);
}

bool probeHardware() {
  vTaskDelay(pdMS_TO_TICKS(2));
  // A few samples, since a busy bus pulls RX low during dominant bits
  int high = 0;
  for (int i = 0; i < 20; i++) {
    high += gpio_get_level((gpio_num_t)PIN_CAN_RX);
    vTaskDelay(1);
  }
  return high >= 3;
}

bool install(uint32_t bps, twai_mode_t mode, int tx, int rx, bool canTransmit) {
  twai_general_config_t g = TWAI_GENERAL_CONFIG_DEFAULT((gpio_num_t)tx, (gpio_num_t)rx, mode);
  g.rx_queue_len = 128;
  g.tx_queue_len = canTransmit ? 16 : 0;
  twai_timing_config_t t = timingFor(bps);
  twai_filter_config_t f = TWAI_FILTER_CONFIG_ACCEPT_ALL();
  if (twai_driver_install(&g, &t, &f) != ESP_OK) {
    Serial.println("CAN: driver install failed");
    return false;
  }
  if (twai_start() != ESP_OK) {
    twai_driver_uninstall();
    Serial.println("CAN: start failed");
    return false;
  }
  installed = true;
  installedRx = rx;
  if (rx == PIN_CAN_RX) gpio_pulldown_en((gpio_num_t)PIN_CAN_RX);
  curRate = bps;
  return true;
}

void uninstall() {
  if (!installed) return;
  twai_stop();
  twai_driver_uninstall();
  installed = false;
  if (installedRx == PIN_CAN_DEMO) gpio_reset_pin((gpio_num_t)PIN_CAN_DEMO);
  idlePins();
}

void readStatus() {
  twai_status_info_t st;
  if (twai_get_status_info(&st) == ESP_OK) {
    rxErrors = st.rx_error_counter;
    busErrors = st.bus_error_count;
    rxMissed = st.rx_missed_count + st.rx_overrun_count;
    busOff = st.state == TWAI_STATE_BUS_OFF;
    txErrCounter = st.tx_error_counter;
  }
}

bool interrupted() { return reconfig || demoWanted; }

// Listen at each rate in turn; returns the rate with the driver left running,
// or 0 if nothing was heard (driver stopped).
uint32_t autoDetect() {
  state = CanState::Detecting;
  uint32_t order[sizeof(RATES) / sizeof(RATES[0]) + 1];
  int n = 0;
  order[n++] = lastGoodRate;
  for (uint32_t r : RATES) if (r != lastGoodRate) order[n++] = r;

  for (int i = 0; i < n; i++) {
    Serial.printf("CAN: trying %s\n", canRateLabel(order[i]).c_str());
    if (!install(order[i], TWAI_MODE_LISTEN_ONLY, PIN_CAN_TX, PIN_CAN_RX, false)) return 0;
    int got = 0;
    uint32_t start = millis();
    while (millis() - start < 1200) {
      if (interrupted()) { uninstall(); return 0; }
      twai_message_t m;
      if (twai_receive(&m, pdMS_TO_TICKS(50)) == ESP_OK) {
        processFrame(m);
        if (++got >= 3) {
          noTraffic = false;
          return order[i];
        }
      }
      tickFps();
    }
    uninstall();
    if (!probeHardware()) return 0;  // transceiver unplugged mid-search
  }
  noTraffic = true;
  Serial.println("CAN: no traffic at any bitrate");
  return 0;
}

// Parses one candump line "(sec.usec) iface ID#DATA" / "ID#R"
bool parseCandump(const char *line, twai_message_t &m, int64_t &us) {
  const char *p = strchr(line, '(');
  if (!p) return false;
  char *end;
  long long sec = strtoll(p + 1, &end, 10);
  long long usec = *end == '.' ? strtoll(end + 1, &end, 10) : 0;
  us = sec * 1000000LL + usec;
  p = strchr(end, ')');
  if (!p) return false;
  p = strchr(p + 2, ' ');  // skip interface name
  if (!p) return false;
  while (*p == ' ') p++;
  const char *hash = strchr(p, '#');
  if (!hash) return false;
  memset(&m, 0, sizeof(m));
  m.identifier = strtoul(p, nullptr, 16);
  m.extd = (hash - p) > 3 || m.identifier > 0x7FF;
  const char *d = hash + 1;
  if (*d == 'R') {
    m.rtr = 1;
    return true;
  }
  int n = 0;
  while (n < 8 && isxdigit((unsigned char)d[0]) && isxdigit((unsigned char)d[1])) {
    char b[3] = {d[0], d[1], 0};
    m.data[n++] = strtoul(b, nullptr, 16);
    d += 2;
    if (*d == '.') d++;
  }
  m.data_length_code = n;
  return true;
}

bool replayReadLine(char *line, size_t cap) {
  size_t n = 0;
  bool any = false;
  for (;;) {
    if (rp.bufPos >= rp.bufLen) {
      rp.bufLen = rp.f.read((uint8_t *)rp.buf, sizeof(rp.buf));
      rp.bufPos = 0;
      if (!rp.bufLen) break;
    }
    char c = rp.buf[rp.bufPos++];
    rp.pos++;
    any = true;
    if (c == '\n') break;
    if (c != '\r' && n + 1 < cap) line[n++] = c;
  }
  line[n] = 0;
  return any;
}

void replayStop(const char *why) {
  if (!rp.on) return;
  rp.f.close();
  rp.on = false;
  Serial.printf("CAN: replay stopped (%s), %u frames\n", why, rp.frames);
}

void replayRewind() {
  rp.f.seek(0);
  rp.pos = rp.bufLen = rp.bufPos = 0;
  rp.havePending = false;
  rp.firstUs = -1;
  rp.startMs = millis();
}

void replayHandleCmd() {
  int cmd = replayCmd;
  if (!cmd) return;
  replayCmd = 0;
  replayStop("restart");
  if (cmd != 1) return;
  replayErr[0] = 0;
  rp.f = LittleFS.open(String("/") + replayReqName, FILE_READ);
  if (!rp.f) {
    strlcpy(replayErr, "Cannot open file", sizeof(replayErr));
    return;
  }
  strlcpy(rp.name, replayReqName, sizeof(rp.name));
  rp.size = rp.f.size();
  rp.loop = replayReqLoop;
  rp.speed = replayReqSpeed > 0.01f ? replayReqSpeed : 1;
  rp.frames = rp.loops = 0;
  replayRewind();
  rp.on = true;
  Serial.printf("CAN: replaying %s (x%.2f%s)\n", rp.name, rp.speed, rp.loop ? ", loop" : "");
}

void replayService() {
  replayHandleCmd();
  if (!rp.on) return;
  static char line[128];
  for (int burst = 0; burst < 32; burst++) {
    if (!rp.havePending) {
      if (!replayReadLine(line, sizeof(line))) {
        if (rp.loop && rp.frames) {
          rp.loops++;
          replayRewind();
          continue;
        }
        replayStop("end of file");
        return;
      }
      if (!parseCandump(line, rp.pending, rp.pendingUs)) continue;
      rp.pending.self = 1;
      if (rp.firstUs < 0) rp.firstUs = rp.pendingUs;
      rp.havePending = true;
    }
    uint32_t dueMs = (uint32_t)((rp.pendingUs - rp.firstUs) / 1000 / rp.speed);
    if (millis() - rp.startMs < dueMs) return;  // not yet
    if (twai_transmit(&rp.pending, 0) != ESP_OK) return;  // queue full: retry next tick
    rp.havePending = false;
    rp.frames++;
  }
}

// Sends everything due: generator messages, one-shot frames, replay.
void sendDue() {
  twai_message_t out[8];
  int n = txGenDue(millis(), out, 8);
  for (int i = 0; i < n; i++) twai_transmit(&out[i], 0);  // drop if the queue is full
  twai_message_t m;
  while (xQueueReceive(oneShotQ, &m, 0) == pdTRUE) twai_transmit(&m, pdMS_TO_TICKS(5));
  replayService();
}

// When transmit is off, still honour stop requests and drop queued frames
void idleTxRequests() {
  twai_message_t m;
  while (xQueueReceive(oneShotQ, &m, 0) == pdTRUE) {}
  if (replayCmd) replayCmd = 0;
  replayStop("transmit off");
}

// Runs until something changes. transmitting: driver is in normal mode and
// the generator/replay/one-shot frames go out. master: we chose the bitrate
// ourselves because the bus was silent.
void listen(uint32_t bps, bool transmitting, bool master) {
  state = CanState::Listening;
  masterMode = master;
  if (fixedRate == 0 && !master && bps != lastGoodRate) {
    lastGoodRate = bps;
    prefs.putUInt("last", bps);
  }
  Serial.printf("CAN: %s at %s (%s)\n", master ? "driving silent bus" : "listening", canRateLabel(bps).c_str(),
                transmitting ? "transmit" : ackMode && fixedRate ? "ACK mode" : "listen-only");
  uint32_t lowSamples = 0, lastStatus = 0;
  uint32_t silentSince = millis();
  uint32_t errorsAtSilence = 0;
  uint32_t errWindowStart = millis(), errAtWindow = busErrors;

  while (!interrupted()) {
    twai_message_t m;
    // Short waits while transmitting so the generator keeps its timing
    if (twai_receive(&m, transmitting ? 1 : pdMS_TO_TICKS(50)) == ESP_OK) {
      processFrame(m);
      lowSamples = 0;
      silentSince = millis();
      errorsAtSilence = busErrors;
    } else if (millis() - lastFrameMs > 500) {
      // No frames: is the transceiver still there? (RX stuck low = unplugged)
      lowSamples = gpio_get_level((gpio_num_t)PIN_CAN_RX) ? 0 : lowSamples + 1;
      if (lowSamples >= (transmitting ? 500u : 10u)) {
        Serial.println("CAN: transceiver disconnected");
        break;
      }
    }
    if (transmitting) sendDue();
    else idleTxRequests();
    tickFps();
    if (millis() - lastStatus > (transmitting ? 100u : 500u)) {
      readStatus();
      lastStatus = millis();
      if (busOff) {
        busOffCount++;
        snprintf(txErr, sizeof(txErr), "Bus-off %u time(s), recovered automatically. Check bitrate and wiring.",
                 busOffCount);
        Serial.println("CAN: bus-off, restarting the controller");
        break;  // the CAN task reinstalls the driver, which recovers
      }
    }
    // Auto mode: silence plus a pile of errors means the bitrate changed
    if (fixedRate == 0 && !master && millis() - silentSince > 3000 && busErrors - errorsAtSilence > 50) {
      Serial.println("CAN: errors but no frames, re-detecting bitrate");
      break;
    }
    // Driving a silent bus but errors appear: someone else is talking, find their bitrate
    if (master && millis() - errWindowStart > 2000) {
      if (busErrors - errAtWindow > 100) {
        Serial.println("CAN: other traffic appeared, re-detecting bitrate");
        break;
      }
      errWindowStart = millis();
      errAtWindow = busErrors;
    }
    // Transmit switched on/off: reinstall in the other mode
    if (transmitting != (bool)txMode) break;
  }
  masterMode = false;
  uninstall();
  if (busOff) vTaskDelay(pdMS_TO_TICKS(200));
}

// ---------- demo bus ----------

const char DEMO_DBC[] = R"dbc(VERSION ""

NS_ :

BS_:

BU_: DEMO

BO_ 201 Engine: 8 DEMO
 SG_ Counter : 0|8@1+ (1,0) [0|255] "" Vector__XXX
 SG_ EngineRPM : 8|16@1+ (0.25,0) [0|16383.75] "rpm" Vector__XXX
 SG_ ThrottlePos : 24|8@1+ (0.4,0) [0|100] "%" Vector__XXX

BO_ 416 Vehicle: 8 DEMO
 SG_ VehicleSpeed : 0|16@1+ (0.01,0) [0|655.35] "km/h" Vector__XXX
 SG_ Gear : 16|8@1+ (1,0) [0|8] "" Vector__XXX

BO_ 752 Engine2: 8 DEMO
 SG_ CoolantTemp : 0|8@1+ (1,-40) [-40|215] "degC" Vector__XXX
 SG_ FuelLevel : 8|8@1+ (0.4,0) [0|100] "%" Vector__XXX

BO_ 1000 Steering: 8 DEMO
 SG_ SteeringAngle : 0|16@1- (0.1,0) [-3276.8|3276.7] "deg" Vector__XXX

BO_ 1056 Body: 8 DEMO
 SG_ DoorFL : 0|1@1+ (1,0) [0|1] "" Vector__XXX
 SG_ DoorFR : 1|1@1+ (1,0) [0|1] "" Vector__XXX
 SG_ DoorRL : 2|1@1+ (1,0) [0|1] "" Vector__XXX
 SG_ DoorRR : 3|1@1+ (1,0) [0|1] "" Vector__XXX

BO_ 2566844672 CCVS: 8 DEMO
 SG_ WheelSpeed : 8|16@1+ (0.00390625,0) [0|250.996] "km/h" Vector__XXX

BA_ "GenMsgCycleTime" BO_ 201 10;
BA_ "GenMsgCycleTime" BO_ 416 20;
BA_ "GenMsgCycleTime" BO_ 752 100;
BA_ "GenMsgCycleTime" BO_ 1000 50;
BA_ "GenMsgCycleTime" BO_ 1056 500;
BA_ "GenMsgCycleTime" BO_ 2566844672 100;

VAL_ 416 Gear 0 "Neutral" 1 "1st" 2 "2nd" 3 "3rd" 4 "4th" 5 "5th" 6 "6th" ;
VAL_ 1056 DoorFL 0 "Closed" 1 "Open" ;
VAL_ 1056 DoorFR 0 "Closed" 1 "Open" ;
VAL_ 1056 DoorRL 0 "Closed" 1 "Open" ;
VAL_ 1056 DoorRR 0 "Closed" 1 "Open" ;
)dbc";

struct DemoMsg {
  uint32_t id;
  bool ext;
  uint32_t periodMs;
  uint32_t next;
};
DemoMsg demoMsgs[] = {
    {0x0C9, false, 10, 0},  {0x1A0, false, 20, 0},  {0x2F0, false, 100, 0},
    {0x3E8, false, 50, 0},  {0x420, false, 500, 0}, {0x18FEF100, true, 100, 0},
};

void put16(uint8_t *d, int at, uint16_t v) {
  d[at] = v & 0xFF;
  d[at + 1] = v >> 8;
}

void fillDemo(const DemoMsg &dm, twai_message_t &m) {
  float t = millis() / 1000.0f;
  static uint8_t counter = 0;
  memset(&m, 0, sizeof(m));
  m.identifier = dm.id;
  m.extd = dm.ext;
  m.self = 1;  // receive our own frame through the loopback pin
  m.data_length_code = 8;
  float speed = 60 + 50 * sinf(t * 0.2f);
  switch (dm.id) {
    case 0x0C9: {
      float rpm = 800 + 1200 * (1 + sinf(t * 0.5f));
      m.data[0] = counter++;
      put16(m.data, 1, (uint16_t)(rpm / 0.25f));
      m.data[3] = (uint8_t)((50 + 50 * sinf(t * 0.9f)) / 0.4f);
      break;
    }
    case 0x1A0:
      put16(m.data, 0, (uint16_t)(speed * 100));
      m.data[2] = 1 + (uint8_t)(speed / 25);
      break;
    case 0x2F0:
      m.data[0] = (uint8_t)(90 + 5 * sinf(t * 0.05f) + 40);
      m.data[1] = (uint8_t)((75 - fmodf(t / 60, 50)) / 0.4f);
      break;
    case 0x3E8:
      put16(m.data, 0, (uint16_t)(int16_t)(90 * sinf(t * 0.7f) / 0.1f));
      break;
    case 0x420:
      m.data[0] = ((uint32_t)t / 4) % 16;  // doors open and close
      break;
    case 0x18FEF100:
      m.data[0] = 0xFF;
      put16(m.data, 1, (uint16_t)(speed * 256));
      break;
  }
}

void runDemo() {
  state = CanState::Demo;
  Serial.printf("CAN: demo bus on GPIO%d\n", PIN_CAN_DEMO);
  if (webuiFsMounted()) {  // rewrite so it matches this firmware's demo car
    File f = LittleFS.open("/demo.dbc", FILE_WRITE);
    if (f) {
      f.print(DEMO_DBC);
      f.close();
    }
  }
  if (!install(500000, TWAI_MODE_NO_ACK, PIN_CAN_DEMO, PIN_CAN_DEMO, true)) {
    demoWanted = false;
    return;
  }
  // The driver leaves the shared pin input-only. Enable its output too, then
  // re-route the controller's TX signal to it (enabling output reset it to GPIO).
  gpio_set_direction((gpio_num_t)PIN_CAN_DEMO, GPIO_MODE_INPUT_OUTPUT);
  esp_rom_gpio_connect_out_signal(PIN_CAN_DEMO, TWAI_TX_IDX, false, false);

  uint32_t now = millis();
  for (auto &dm : demoMsgs) dm.next = now;
  uint32_t lastStatus = 0;
  while (demoWanted && !reconfig) {
    now = millis();
    for (auto &dm : demoMsgs) {
      if ((int32_t)(now - dm.next) >= 0) {
        // A replay or a generator message with the same ID replaces the demo car
        if (rp.on || txGenSends(dm.id, dm.ext)) {
          dm.next += dm.periodMs;
          continue;
        }
        twai_message_t m;
        fillDemo(dm, m);
        twai_transmit(&m, 0);
        dm.next += dm.periodMs;
        if ((int32_t)(now - dm.next) > 1000) dm.next = now;  // fell behind, resync
      }
    }
    sendDue();
    twai_message_t m;
    while (twai_receive(&m, 0) == ESP_OK) processFrame(m);
    tickFps();
    if (now - lastStatus > 500) {
      readStatus();
      lastStatus = now;
    }
    vTaskDelay(1);
  }
  uninstall();
  Serial.println("CAN: demo stopped");
}

// ---------- the CAN task ----------

void canTask(void *) {
  idlePins();
  for (;;) {
    reconfig = false;
    if (demoWanted) {
      runDemo();
      continue;
    }
    if (!probeHardware()) {
      if (state != CanState::NoHardware) Serial.println("CAN: no transceiver");
      idleTxRequests();
      state = CanState::NoHardware;
      fps = 0;
      for (int i = 0; i < 10 && !interrupted(); i++) vTaskDelay(pdMS_TO_TICKS(100));
      continue;
    }
    if (state == CanState::NoHardware) Serial.println("CAN: transceiver detected");

    bool tx = txMode;
    uint32_t rate = fixedRate;
    bool master = false;
    if (rate) {
      twai_mode_t mode = (tx || ackMode) ? TWAI_MODE_NORMAL : TWAI_MODE_LISTEN_ONLY;
      if (!install(rate, mode, PIN_CAN_TX, PIN_CAN_RX, tx)) {
        vTaskDelay(pdMS_TO_TICKS(1000));
        continue;
      }
    } else {
      rate = autoDetect();  // listen-only
      if (rate && tx) {
        // Found the bus's bitrate: switch to normal mode to transmit at it
        uninstall();
        if (!install(rate, TWAI_MODE_NORMAL, PIN_CAN_TX, PIN_CAN_RX, true)) continue;
      } else if (!rate && tx && noTraffic && !interrupted() && probeHardware()) {
        // Nobody else on the bus (e.g. emulating an ECU for a dashboard): drive it
        rate = txDefaultRate;
        master = true;
        if (!install(rate, TWAI_MODE_NORMAL, PIN_CAN_TX, PIN_CAN_RX, true)) continue;
      } else if (!rate) {
        idleTxRequests();
        vTaskDelay(pdMS_TO_TICKS(100));
        continue;
      }
    }
    listen(rate, tx, master);
  }
}

// ---------- recording (loop context) ----------

File recFile;
String recName;
bool recording = false;
uint32_t recSeq = 0;  // last seq written
uint32_t recFrames = 0, recDropped = 0, recBytes = 0, recLastFlush = 0;
String recError;
constexpr size_t REC_MIN_FREE = 24 * 1024;

size_t fsFree() {
  size_t t = LittleFS.totalBytes(), u = LittleFS.usedBytes();
  return u < t ? t - u : 0;
}

bool recStart() {
  if (recording) return true;
  recError = "";
  if (!webuiFsMounted()) { recError = "Storage not mounted"; return false; }
  if (fsFree() < REC_MIN_FREE * 2) { recError = "Storage full"; return false; }
  for (int i = 1; i < 1000; i++) {
    char name[24];
    snprintf(name, sizeof(name), "/can_%03d.log", i);
    if (!LittleFS.exists(name)) { recName = name; break; }
  }
  recFile = LittleFS.open(recName, FILE_WRITE);
  if (!recFile) { recError = "Could not create file"; return false; }
  xSemaphoreTake(lock, portMAX_DELAY);
  recSeq = nextSeq - 1;
  xSemaphoreGive(lock);
  recFrames = recDropped = recBytes = 0;
  recLastFlush = millis();
  recording = true;
  Serial.printf("CAN: recording to %s\n", recName.c_str());
  return true;
}

void recStop(const char *why) {
  if (!recording) return;
  recFile.close();
  recording = false;
  Serial.printf("CAN: recording stopped (%s): %u frames, %u dropped\n", why, recFrames, recDropped);
  if (strcmp(why, "stopped")) recError = why;
}

void recWrite() {
  Frame chunk[32];
  for (;;) {
    int n = 0;
    xSemaphoreTake(lock, portMAX_DELAY);
    uint32_t newest = nextSeq - 1;
    if (newest - recSeq > RING) {  // the ring overwrote frames we hadn't written
      recDropped += newest - recSeq - RING;
      recSeq = newest - RING;
    }
    while (n < 32 && recSeq < newest) chunk[n++] = ring[(++recSeq) % RING];
    xSemaphoreGive(lock);
    if (!n) break;

    char buf[32 * 64];
    size_t len = 0;
    for (int i = 0; i < n; i++) {
      const Frame &f = chunk[i];
      len += snprintf(buf + len, sizeof(buf) - len, "(%lld.%06lld) can0 ",
                      f.us / 1000000, f.us % 1000000);
      len += snprintf(buf + len, sizeof(buf) - len, (f.flags & F_EXT) ? "%08X#" : "%03X#", f.id);
      if (f.flags & F_RTR) {
        buf[len++] = 'R';
      } else {
        for (int b = 0; b < f.dlc; b++) len += snprintf(buf + len, sizeof(buf) - len, "%02X", f.data[b]);
      }
      buf[len++] = '\n';
    }
    if (fsFree() < REC_MIN_FREE || recFile.write((uint8_t *)buf, len) != len) {
      recStop("storage full");
      return;
    }
    recFrames += n;
    recBytes += len;
  }
  if (millis() - recLastFlush > 1000) {
    recFile.flush();
    recLastFlush = millis();
  }
}

// ---------- API ----------

const char *stateName(CanState s) {
  switch (s) {
    case CanState::NoHardware: return "no_hardware";
    case CanState::Detecting: return "detecting";
    case CanState::Listening: return "listening";
    case CanState::Demo: return "demo";
  }
  return "?";
}

void sendOk() { srv->send(200, "application/json", "{\"ok\":true}"); }

void handleStatus() {
  if (!webuiCheckAuth()) return;
  CanSummary s = canSummary();
  String j = "{\"state\":\"" + String(stateName(s.state)) + "\"";
  j += ",\"bitrate\":" + String(s.bitrate);
  j += ",\"fixed\":" + String(fixedRate);
  j += ",\"ack\":" + String(ackMode ? "true" : "false");
  j += ",\"fps\":" + String(s.fps) + ",\"total\":" + String(totalFrames);
  j += ",\"ids\":" + String(s.ids);
  j += ",\"quiet\":" + String(s.quiet ? "true" : "false");
  j += ",\"no_traffic\":" + String(noTraffic ? "true" : "false");
  j += ",\"rx_err\":" + String(rxErrors) + ",\"bus_err\":" + String(busErrors);
  j += ",\"missed\":" + String(rxMissed);
  j += ",\"tx_mode\":" + String(txMode ? "true" : "false") + ",\"tx_jobs\":" + String(txGenActiveCount());
  j += ",\"gvret\":" + gvretStatusJson();
  j += ",\"tx_rate\":" + String(txDefaultRate) + ",\"master\":" + String(masterMode ? "true" : "false");
  j += ",\"tx_err\":" + String(txErrCounter) + ",\"bus_off\":" + String(busOffCount);
  j += ",\"load\":" + String(s.state == CanState::NoHardware ? 0 : busLoad);
  j += ",\"replay\":{\"on\":" + String(rp.on ? "true" : "false") + ",\"file\":\"" + jsonEscape(rp.name) + "\"";
  j += ",\"frames\":" + String(rp.frames) + ",\"loops\":" + String(rp.loops);
  j += ",\"pct\":" + String(rp.size ? (int)(rp.pos * 100 / rp.size) : 0);
  j += ",\"error\":\"" + jsonEscape(replayErr) + "\"}";
  j += ",\"rec\":{\"on\":" + String(recording ? "true" : "false");
  j += ",\"file\":\"" + jsonEscape(recName.substring(1)) + "\"";
  j += ",\"frames\":" + String(recFrames) + ",\"bytes\":" + String(recBytes);
  j += ",\"dropped\":" + String(recDropped) + ",\"error\":\"" + jsonEscape(recError) + "\"}";
  j += ",\"rates\":[";
  for (size_t i = 0; i < sizeof(RATES) / sizeof(RATES[0]); i++) j += (i ? "," : "") + String(RATES[i]);
  j += "]}";
  srv->send(200, "application/json", j);
}

void hex(String &j, const uint8_t *d, int n) {
  static const char *H = "0123456789ABCDEF";
  for (int b = 0; b < n; b++) {
    if (b) j += ' ';
    j += H[d[b] >> 4];
    j += H[d[b] & 15];
  }
}

void handleIds() {
  if (!webuiCheckAuth()) return;
  uint32_t now = millis();
  String j;
  j.reserve(idCount * 110 + 32);
  j = "{\"ids\":[";
  xSemaphoreTake(lock, portMAX_DELAY);
  for (int i = 0; i < idCount; i++) {
    const IdStat &s = ids[i];
    uint8_t changed = 0;
    for (int b = 0; b < s.dlc; b++)
      if (now - s.byteChangedAt[b] < 1000) changed |= 1 << b;
    if (i) j += ',';
    j += "{\"id\":" + String(s.id) + ",\"ext\":" + String((s.flags & F_EXT) ? 1 : 0);
    j += ",\"dlc\":" + String(s.dlc) + ",\"data\":\"";
    hex(j, s.data, s.dlc);
    j += "\",\"chg\":" + String(changed) + ",\"n\":" + String(s.count);
    j += ",\"period\":" + String((int)roundf(s.periodMs)) + ",\"age\":" + String(now - s.lastMs) + "}";
  }
  xSemaphoreGive(lock);
  j += "]}";
  srv->send(200, "application/json", j);
}

void handleFrames() {
  if (!webuiCheckAuth()) return;
  uint32_t since = srv->arg("since").toInt();
  String j;
  j.reserve(200 * 70);
  xSemaphoreTake(lock, portMAX_DELAY);
  uint32_t newest = nextSeq - 1;
  if (newest - since > RING || since > newest) since = newest > RING ? newest - RING : 0;
  if (newest - since > 200) since = newest - 200;
  j = "{\"next\":" + String(newest) + ",\"frames\":[";
  for (uint32_t s = since + 1; s <= newest; s++) {
    const Frame &f = ring[s % RING];
    if (s > since + 1) j += ',';
    j += "{\"s\":" + String(f.seq) + ",\"t\":" + String((double)f.us / 1000.0, 1);
    j += ",\"id\":" + String(f.id) + ",\"ext\":" + String((f.flags & F_EXT) ? 1 : 0);
    j += ",\"rtr\":" + String((f.flags & F_RTR) ? 1 : 0) + ",\"data\":\"";
    hex(j, f.data, f.dlc);
    j += "\"}";
  }
  xSemaphoreGive(lock);
  j += "]}";
  srv->send(200, "application/json", j);
}

void handleConfig() {
  if (!webuiCheckAuth()) return;
  String b = srv->arg("bitrate");
  uint32_t rate = (b == "auto" || b.isEmpty()) ? 0 : (uint32_t)b.toInt();
  if (rate && !validRate(rate)) {
    srv->send(400, "application/json", "{\"ok\":false,\"error\":\"Unsupported bitrate\"}");
    return;
  }
  // ACK mode sends ACK bits; only allowed with a fixed bitrate (never while guessing)
  bool ack = rate && srv->arg("ack") == "1";
  if (srv->hasArg("txrate")) {
    uint32_t tr = srv->arg("txrate").toInt();
    if (!validRate(tr)) {
      srv->send(400, "application/json", "{\"ok\":false,\"error\":\"Unsupported transmit bitrate\"}");
      return;
    }
    txDefaultRate = tr;
    prefs.putUInt("txrate", tr);
  }
  fixedRate = rate;
  ackMode = ack;
  prefs.putUInt("fixed", rate);
  prefs.putBool("ack", ack);
  reconfig = true;
  Serial.printf("CAN: bitrate %s%s\n", rate ? canRateLabel(rate).c_str() : "auto",
                ack ? ", ACK mode" : "");
  sendOk();
}

void handleDemo() {
  if (!webuiCheckAuth()) return;
  demoWanted = srv->arg("on") == "1";
  reconfig = true;
  sendOk();
}

void handleRecord() {
  if (!webuiCheckAuth()) return;
  if (srv->arg("on") == "1") {
    if (!recStart()) {
      srv->send(400, "application/json", "{\"ok\":false,\"error\":\"" + jsonEscape(recError) + "\"}");
      return;
    }
  } else {
    recStop("stopped");
  }
  sendOk();
}

void handleReplay() {
  if (!webuiCheckAuth()) return;
  if (srv->arg("on") != "1") {
    replayCmd = 2;
    sendOk();
    return;
  }
  String name = srv->arg("name");
  if (name.isEmpty() || name.indexOf('/') >= 0 || !LittleFS.exists("/" + name)) {
    srv->send(400, "application/json", "{\"ok\":false,\"error\":\"No such log file\"}");
    return;
  }
  if (!canTxPossible()) {
    srv->send(400, "application/json",
              "{\"ok\":false,\"error\":\"Transmit is off: enable it on the TX tab, or start the demo bus\"}");
    return;
  }
  strlcpy(replayReqName, name.c_str(), sizeof(replayReqName));
  replayReqLoop = srv->arg("loop") == "1";
  replayReqSpeed = srv->hasArg("speed") ? srv->arg("speed").toFloat() : 1.0f;
  replayCmd = 1;
  sendOk();
}

void handleSend() {
  if (!webuiCheckAuth()) return;
  if (!canTxPossible()) {
    srv->send(400, "application/json",
              "{\"ok\":false,\"error\":\"Transmit is off: enable it on the TX tab, or start the demo bus\"}");
    return;
  }
  twai_message_t m;
  memset(&m, 0, sizeof(m));
  m.identifier = strtoul(srv->arg("id").c_str(), nullptr, 16);
  m.extd = srv->arg("ext") == "1" || m.identifier > 0x7FF;
  m.rtr = srv->arg("rtr") == "1";
  m.self = 1;
  String d = srv->arg("data");
  int n = 0;
  for (size_t i = 0; i + 1 < d.length() && n < 8;) {
    if (!isxdigit((unsigned char)d[i])) { i++; continue; }
    char b[3] = {d[i], d[i + 1], 0};
    m.data[n++] = strtoul(b, nullptr, 16);
    i += 2;
  }
  m.data_length_code = n;
  if (m.identifier > 0x1FFFFFFF) {
    srv->send(400, "application/json", "{\"ok\":false,\"error\":\"ID out of range\"}");
    return;
  }
  if (xQueueSend(oneShotQ, &m, 0) != pdTRUE) {
    srv->send(400, "application/json", "{\"ok\":false,\"error\":\"Send queue full\"}");
    return;
  }
  sendOk();
}

void handleClear() {
  if (!webuiCheckAuth()) return;
  xSemaphoreTake(lock, portMAX_DELAY);
  idCount = 0;
  xSemaphoreGive(lock);
  sendOk();
}

}  // namespace

String canRateLabel(uint32_t bps) {
  if (bps == 83333) return "83.3k";
  if (bps == 33333) return "33.3k";
  if (bps >= 1000000) return String(bps / 1000000) + "M";
  return String(bps / 1000) + "k";
}

void canBegin(WebServer &server) {
  srv = &server;
  lock = xSemaphoreCreateMutex();
  prefs.begin("can", false);
  fixedRate = prefs.getUInt("fixed", 0);
  ackMode = prefs.getBool("ack", false);
  lastGoodRate = prefs.getUInt("last", 500000);
  txMode = prefs.getBool("tx", false);
  txDefaultRate = prefs.getUInt("txrate", 500000);
  if (!validRate(txDefaultRate)) txDefaultRate = 500000;
  oneShotQ = xQueueCreate(16, sizeof(twai_message_t));
  if (!validRate(lastGoodRate)) lastGoodRate = 500000;
  if (fixedRate && !validRate(fixedRate)) fixedRate = 0;

  server.on("/api/can/status", HTTP_GET, handleStatus);
  server.on("/api/can/ids", HTTP_GET, handleIds);
  server.on("/api/can/frames", HTTP_GET, handleFrames);
  server.on("/api/can/config", HTTP_POST, handleConfig);
  server.on("/api/can/demo", HTTP_POST, handleDemo);
  server.on("/api/can/record", HTTP_POST, handleRecord);
  server.on("/api/can/clear", HTTP_POST, handleClear);
  server.on("/api/can/replay", HTTP_POST, handleReplay);
  server.on("/api/can/send", HTTP_POST, handleSend);

  xTaskCreate(canTask, "can", 4096, nullptr, 5, nullptr);
}

void canUpdate() {
  if (recording) recWrite();
}

CanSummary canSummary() {
  CanState s = state;
  bool live = s == CanState::Listening || s == CanState::Demo;
  return {s,
          s == CanState::NoHardware ? 0u : (uint32_t)curRate,
          live ? (uint32_t)fps : 0u,
          idCount,
          live && millis() - lastFrameMs > 2000,
          recording,
          recFrames};
}

int canAllIds(CanLine *out, int max) {
  if (!lock) return 0;  // called before canBegin()
  xSemaphoreTake(lock, portMAX_DELAY);
  int n = min(max, idCount);
  for (int i = 0; i < n; i++) {
    out[i].id = ids[i].id;
    out[i].ext = ids[i].flags & F_EXT;
    out[i].dlc = ids[i].dlc;
    memcpy(out[i].data, ids[i].data, 8);
  }
  xSemaphoreGive(lock);
  return n;
}

bool canSetTxMode(bool on, String &why) {
  if (on != txMode) {
    txMode = on;
    txErr[0] = 0;
    busOffCount = 0;
    prefs.putBool("tx", on);
    if (!on) replayCmd = 2;
    // the listen loop notices and reinstalls the driver in the other mode;
    // while detecting, restart so a silent bus is driven right away
    if (state == CanState::Detecting) reconfig = true;
    Serial.printf("CAN: transmit %s\n", on ? "ON" : "off");
  }
  return true;
}

bool canTxMode() { return txMode; }

uint32_t canLatestSeq() {
  xSemaphoreTake(lock, portMAX_DELAY);
  uint32_t s = nextSeq - 1;
  xSemaphoreGive(lock);
  return s;
}

int canFramesSince(uint32_t &seq, CanFrame *out, int max, uint32_t *lost) {
  int n = 0;
  if (lost) *lost = 0;
  xSemaphoreTake(lock, portMAX_DELAY);
  uint32_t newest = nextSeq - 1;
  if (seq > newest) seq = newest;  // counter reset
  if (newest - seq > RING - 16) {  // too far behind: skip what was overwritten
    uint32_t skipTo = newest - (RING - 16);
    if (lost) *lost = skipTo - seq;
    seq = skipTo;
  }
  while (seq < newest && n < max) {
    const Frame &f = ring[++seq % RING];
    CanFrame &o = out[n++];
    o.seq = f.seq;
    o.us = f.us;
    o.id = f.id;
    o.ext = f.flags & F_EXT;
    o.rtr = f.flags & F_RTR;
    o.dlc = f.dlc;
    memcpy(o.data, f.data, 8);
  }
  xSemaphoreGive(lock);
  return n;
}

bool canQueueFrame(const twai_message_t &m) {
  if (!canTxPossible()) return false;
  return xQueueSend(oneShotQ, &m, 0) == pdTRUE;
}

uint32_t canFixedRate() { return fixedRate; }

bool canSetFixedRate(uint32_t rate) {
  if (rate && !validRate(rate)) return false;
  if (rate == fixedRate) return true;
  fixedRate = rate;
  if (!rate) ackMode = false;
  prefs.putUInt("fixed", rate);
  prefs.putBool("ack", ackMode);
  reconfig = true;
  Serial.printf("CAN: bitrate %s (set by SavvyCAN)\n", rate ? canRateLabel(rate).c_str() : "auto");
  return true;
}

bool canTxPossible() {
  return state == CanState::Demo || (state == CanState::Listening && txMode);
}

String canTxError() { return txErr; }

int canRecentIds(CanLine *out, int max) {
  if (!lock) return 0;
  int n = 0;
  xSemaphoreTake(lock, portMAX_DELAY);
  bool used[MAX_IDS] = {};
  while (n < max) {
    int best = -1;
    for (int i = 0; i < idCount; i++)
      if (!used[i] && (best < 0 || ids[i].lastChangeMs > ids[best].lastChangeMs)) best = i;
    if (best < 0) break;
    used[best] = true;
    out[n].id = ids[best].id;
    out[n].ext = ids[best].flags & F_EXT;
    out[n].dlc = ids[best].dlc;
    memcpy(out[n].data, ids[best].data, 8);
    n++;
  }
  xSemaphoreGive(lock);
  return n;
}
