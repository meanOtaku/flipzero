#include "net.h"
#include <WiFi.h>
#include "ping/ping_sock.h"
#include "esp_wifi.h"
#include "dongle.h"  // no reconnects while flying: they hop channels
#include <WebServer.h>
#include <DNSServer.h>
#include <ESPmDNS.h>
#include <Preferences.h>
#include "config.h"
#include "webui.h"
#include "wifi_scan.h"
#include "ble_scan.h"
#include "can_bus.h"
#include "gvret.h"
#include "dbc.h"
#include "tx_gen.h"
#include "hub.h"

namespace {

WebServer server(80);
DNSServer dns;
Preferences prefs;

NetState state = NetState::Connecting;
String savedSsid, savedPass, apSsid;
String scanOptions;  // cached <option> list of nearby networks
uint32_t connectStart = 0;
bool everConnected = false;
bool mdnsStarted = false;
bool serverStarted = false;
uint32_t blockHomeUntil = 0;  // test: pretend home Wi-Fi is unreachable until then
uint32_t lastBegin = 0;       // last connection attempt to home Wi-Fi
constexpr uint32_t RETRY_MS = 15000;

// ---------- Wi-Fi event log (GET /api/wifi/log) ----------
constexpr int LOG_LINES = 40;
char logLines[LOG_LINES][72];
uint32_t logTimes[LOG_LINES];
int logHead = 0, logCount = 0;
portMUX_TYPE logMux = portMUX_INITIALIZER_UNLOCKED;

void netLog(const char *fmt, ...) {
  char line[72];
  va_list ap;
  va_start(ap, fmt);
  vsnprintf(line, sizeof(line), fmt, ap);
  va_end(ap);
  portENTER_CRITICAL(&logMux);
  strlcpy(logLines[logHead], line, sizeof(line));
  logTimes[logHead] = millis();
  logHead = (logHead + 1) % LOG_LINES;
  if (logCount < LOG_LINES) logCount++;
  portEXIT_CRITICAL(&logMux);
  Serial.println(line);
}

void beginHome() {
  WiFi.begin(savedSsid.c_str(), savedPass.c_str());
  lastBegin = millis();
}

// ---------- quiet reconnect ----------
// With devices on the hub, a normal search would hop channels and interrupt
// them. But if the hub is already on the router's channel, listen there only,
// and connect only if the router is heard: WiFi.begin() with a channel would
// still go on to the other channels when the router is missing.
constexpr uint32_t QUIET_RETRY_MS = 15000;
int homeChannel = 0;             // remembered in prefs
bool quietScan = false, quietTried = false;
uint32_t lastQuiet = 0;

void rememberHomeChannel() {
  int ch = WiFi.channel();
  if (ch < 1 || ch == homeChannel) return;
  homeChannel = ch;
  prefs.putInt("homech", ch);
}

void quietReconnect() {
  if (quietScan) {
    int n = WiFi.scanComplete();
    if (n == WIFI_SCAN_RUNNING && millis() - lastQuiet < 5000) return;
    quietScan = false;
    int best = -1;
    for (int i = 0; i < n; i++)
      if (WiFi.SSID(i) == savedSsid && WiFi.channel(i) == homeChannel &&
          (best < 0 || WiFi.RSSI(i) > WiFi.RSSI(best)))
        best = i;
    if (best >= 0 && !dongleActive()) {
      uint8_t bssid[6];
      memcpy(bssid, WiFi.BSSID(best), 6);
      netLog("home Wi-Fi heard on ch %d, reconnecting", homeChannel);
      WiFi.begin(savedSsid.c_str(), savedPass.c_str(), homeChannel, bssid);
      lastBegin = millis();
    }
    WiFi.scanDelete();
    return;
  }
  // The first attempt comes soon (the drone may just have joined before home
  // Wi-Fi was up), later ones every 15 s. None while a program is flying, and
  // none in fallback, where reconnecting would switch the hub off.
  if (millis() - lastQuiet < (quietTried ? QUIET_RETRY_MS : 3000)) return;
  uint8_t ch = 0;
  wifi_second_chan_t second;
  if (dongleActive() || hubFallback() || !homeChannel || wifiScanSummary().scanning ||
      esp_wifi_get_channel(&ch, &second) != ESP_OK || ch != homeChannel)
    return;
  lastQuiet = millis();
  quietTried = true;
  quietScan = WiFi.scanNetworks(true, false, false, 120, homeChannel, savedSsid.c_str()) == WIFI_SCAN_RUNNING;
}

// The web server needs the network stack, which exists only after WiFi.mode()
// ---------- link check ----------
// Wi-Fi can report "connected" while nothing gets through. Ping the router;
// if it goes silent, reconnect. Some routers never answer pings, so act only
// on networks whose router has answered before (remembered in prefs).
constexpr uint32_t LINK_CHECK_MS = 5000;
constexpr int LINK_FAILS = 4;
volatile int pingResult = -1;    // -1 waiting, 0 no answer, 1 answered
volatile bool pingBusy = false;
volatile bool testDead = false;  // test: treat the router as silent until reconnected
bool linkOk = true;
bool gwAnswers = false;
int linkFails = 0;
uint32_t lastLinkCheck = 0, lastReconnect = 0;
uint32_t reconnectGap = 0;       // grows, so a dead router doesn't disturb the hub

void startLinkPing() {
  esp_ping_config_t cfg = ESP_PING_DEFAULT_CONFIG();
  cfg.target_addr.type = IPADDR_TYPE_V4;
  cfg.target_addr.u_addr.ip4.addr = (uint32_t)WiFi.gatewayIP();
  cfg.count = 1;
  cfg.timeout_ms = 2000;
  esp_ping_callbacks_t cb = {};
  cb.on_ping_end = [](esp_ping_handle_t h, void *) {
    uint32_t got = 0;
    esp_ping_get_profile(h, ESP_PING_PROF_REPLY, &got, sizeof(got));
    esp_ping_delete_session(h);
    pingResult = got && !testDead ? 1 : 0;
    pingBusy = false;
  };
  esp_ping_handle_t h;
  if (esp_ping_new_session(&cfg, &cb, &h) != ESP_OK) return;  // low memory: try later
  pingResult = -1;
  pingBusy = true;
  esp_ping_start(h);
}

void linkReset() {  // on every new connection
  linkFails = 0;
  linkOk = true;
  testDead = false;
  pingResult = -1;
  lastLinkCheck = millis();
  gwAnswers = prefs.isKey("gwping") && prefs.getString("gwping", "") == savedSsid;
}

// true when the link is dead and it's time to reconnect
bool linkDead() {
  if (pingBusy) return false;
  if (pingResult == 1) {
    if (!gwAnswers) {
      gwAnswers = true;
      prefs.putString("gwping", savedSsid);
    }
    if (!linkOk) netLog("router answers again");
    linkOk = true;
    linkFails = 0;
    reconnectGap = 0;
  } else if (pingResult == 0 && gwAnswers && ++linkFails == LINK_FAILS) {
    linkOk = false;
    netLog("connected, but the router is silent");
  }
  pingResult = -1;
  if (!linkOk && millis() - lastReconnect >= reconnectGap) {
    lastReconnect = millis();
    reconnectGap = reconnectGap ? min<uint32_t>(reconnectGap * 2, 300000) : 30000;
    return true;
  }
  if (millis() - lastLinkCheck >= LINK_CHECK_MS) {
    lastLinkCheck = millis();
    startLinkPing();
  }
  return false;
}

void startServer() {
  if (serverStarted) return;
  server.begin();
  serverStarted = true;
}

// ---------- helpers ----------

String htmlEscape(const String &s) {
  String out;
  out.reserve(s.length());
  for (char c : s) {
    switch (c) {
      case '&': out += F("&amp;"); break;
      case '<': out += F("&lt;"); break;
      case '>': out += F("&gt;"); break;
      case '"': out += F("&quot;"); break;
      case '\'': out += F("&#39;"); break;
      default: out += c;
    }
  }
  return out;
}

const char PAGE_HEAD[] PROGMEM = R"html(<!DOCTYPE html><html><head>
<meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1">
<title>flipzero</title><style>
body{font-family:system-ui,sans-serif;background:#111;color:#eee;max-width:420px;margin:24px auto;padding:0 16px}
h1{font-size:1.4em;color:#f80}label{display:block;margin-top:12px}
input,select,button{width:100%;padding:10px;margin-top:4px;border-radius:6px;border:1px solid #444;background:#222;color:#eee;font-size:1em;box-sizing:border-box}
button{background:#f80;color:#111;border:none;font-weight:bold;margin-top:16px}
.muted{color:#999;font-size:.9em}table{width:100%;margin-top:8px}td{padding:4px 0}a{color:#f80}
</style></head><body><h1>flipzero</h1>)html";

void sendPage(const String &body) {
  String html = FPSTR(PAGE_HEAD);
  html += body;
  html += F("</body></html>");
  server.send(200, "text/html", html);
}

void scanNetworks() {
  Serial.println("Scanning for Wi-Fi networks...");
  int n = WiFi.scanNetworks();
  scanOptions = "";
  for (int i = 0; i < n; i++) {
    String ssid = WiFi.SSID(i);
    if (ssid.isEmpty()) continue;
    String esc = htmlEscape(ssid);
    scanOptions += "<option value=\"" + esc + "\">" + esc + " (" + WiFi.RSSI(i) + " dBm)</option>";
  }
  WiFi.scanDelete();
  Serial.printf("  found %d networks\n", n);
}

// ---------- pages ----------

void handleSetupPage() {
  String body = F("<p>Connect flipzero to your Wi-Fi.</p><form method='POST' action='/save'>"
                  "<label>Network<select name='ssid' onchange=\"document.getElementById('o').value=''\">");
  body += scanOptions;
  body += F("</select></label><label>Or type a network name<input id='o' name='other' "
            "autocomplete='off'></label><label>Password<input name='pass' type='password'></label>"
            "<button>Save and connect</button></form>"
            "<p class='muted'><a href='/rescan'>Scan again</a></p>");
  sendPage(body);
}

void handleRoot() {
  if (state == NetState::AccessPoint) handleSetupPage();
  else webuiServeApp();
}

void handleSave() {
  String ssid = server.arg("other");
  if (ssid.isEmpty()) ssid = server.arg("ssid");
  String pass = server.arg("pass");
  if (ssid.isEmpty()) {
    sendPage(F("<p>No network chosen. <a href='/'>Back</a></p>"));
    return;
  }
  prefs.putString("ssid", ssid);
  prefs.putString("pass", pass);
  Serial.printf("Saved Wi-Fi '%s', restarting\n", ssid.c_str());
  sendPage("<p>Saved <b>" + htmlEscape(ssid) + "</b>. flipzero is restarting and will show "
           "its new IP on the display.</p>");
  delay(1500);
  ESP.restart();
}

void handleForget() {
  if (!webuiCheckAuth()) return;
  prefs.remove("ssid");
  prefs.remove("pass");
  Serial.println("Wi-Fi forgotten, restarting into setup hotspot");
  server.send(200, "application/json", "{\"ok\":true}");
  delay(1000);
  ESP.restart();
}

void handleRescan() {
  scanNetworks();
  server.sendHeader("Location", "/");
  server.send(302);
}

void handleNotFound() {
  if (state == NetState::AccessPoint) {
    // Captive portal: send every unknown URL to the setup page
    server.sendHeader("Location", "http://" + WiFi.softAPIP().toString() + "/");
    server.send(302);
  } else {
    server.send(404, "text/plain", "Not found");
  }
}

// ---------- modes ----------

void startStation() {
  Serial.printf("Connecting to '%s'...\n", savedSsid.c_str());
  WiFi.mode(hubEnabled() ? WIFI_AP_STA : WIFI_STA);
  WiFi.setHostname(DEVICE_NAME);
  if (hubEnabled()) hubStartAp();
  netLog("connecting to '%s'", savedSsid.c_str());
  beginHome();
  // Super Mini boards have a weak antenna layout; full TX power often fails to connect
  WiFi.setTxPower(WIFI_POWER_8_5dBm);
  WiFi.setAutoReconnect(true);
  startServer();
  state = NetState::Connecting;
  connectStart = millis();
}

void startHubOnly() {
  WiFi.mode(WIFI_AP_STA);  // STA side only for scanning
  WiFi.setTxPower(WIFI_POWER_8_5dBm);
  hubStartAp();
  startServer();
  state = NetState::HubOnly;
  Serial.printf("No home Wi-Fi saved; hub only. Web UI at http://%s/ (add home Wi-Fi at /setup)\n",
                hubIp().c_str());
}

// The hub asks to stop/restart the home Wi-Fi search (channel hopping)
void pauseHome() {
  netLog("home Wi-Fi search paused");
  quietTried = false;
  lastQuiet = millis();
  WiFi.setAutoReconnect(false);
  WiFi.disconnect(false, false);
}

bool homeBlocked() { return blockHomeUntil && (int32_t)(blockHomeUntil - millis()) > 0; }

void resumeHome() {
  if (savedSsid.isEmpty() || homeBlocked()) return;
  WiFi.setAutoReconnect(true);
  netLog("looking for '%s'", savedSsid.c_str());
  beginHome();
}

// Home Wi-Fi unreachable for a while: run the hub so the web UI stays reachable
void startFallback() {
  WiFi.mode(WIFI_AP_STA);
  WiFi.setTxPower(WIFI_POWER_8_5dBm);
  netLog("home Wi-Fi unreachable: fallback hub on");
  hubStartFallback();
  if (!hubHomePaused()) resumeHome();  // keep looking for home Wi-Fi
  Serial.printf("Web UI on the hub: join '%s', open http://%s/ (change Wi-Fi at /setup)\n",
                hubSsid().c_str(), hubIp().c_str());
}

// POST /api/wifi/test-fallback?s=60: drop home Wi-Fi for s seconds to try the fallback
void handleTestFallback() {
  if (!webuiCheckAuth()) return;
  int s = constrain((server.hasArg("s") ? server.arg("s").toInt() : 60), 30, 600);
  server.send(200, "application/json", "{\"ok\":true,\"seconds\":" + String(s) + "}");
  delay(200);
  blockHomeUntil = millis() + s * 1000UL;
  if (!blockHomeUntil) blockHomeUntil = 1;
  netLog("test: ignoring home Wi-Fi for %d s", s);
  pauseHome();
}

void handleLog() {
  if (!webuiCheckAuth()) return;
  String j = "{\"now\":" + String(millis()) + ",\"lines\":[";
  portENTER_CRITICAL(&logMux);
  int n = logCount, start = (logHead - logCount + LOG_LINES) % LOG_LINES;
  portEXIT_CRITICAL(&logMux);
  for (int i = 0; i < n; i++) {
    int k = (start + i) % LOG_LINES;
    if (i) j += ',';
    j += "[" + String(logTimes[k]) + ",\"" + jsonEscape(logLines[k]) + "\"]";
  }
  j += "]}";
  server.send(200, "application/json", j);
}

void handleSetupRoute() {
  if (scanOptions.isEmpty()) scanNetworks();
  handleSetupPage();
}

void startAccessPoint() {
  WiFi.disconnect(true);
  WiFi.mode(WIFI_AP_STA);  // STA side is needed to scan networks
  WiFi.setTxPower(WIFI_POWER_8_5dBm);
  scanNetworks();
  WiFi.softAP(apSsid.c_str(), AP_PASSWORD);
  dns.start(53, "*", WiFi.softAPIP());
  startServer();
  state = NetState::AccessPoint;
  Serial.printf("Setup hotspot '%s' (password '%s') at http://%s/\n", apSsid.c_str(),
                AP_PASSWORD, WiFi.softAPIP().toString().c_str());
}

void onConnected() {
  state = NetState::Connected;
  linkReset();
  if (hubFallback()) hubStopFallback();
  hubSetUpstreamDns((uint32_t)WiFi.dnsIP(0));
  everConnected = true;
  rememberHomeChannel();
  netLog("connected: %s, %d dBm", WiFi.localIP().toString().c_str(), WiFi.RSSI());
  if (!mdnsStarted && MDNS.begin(DEVICE_NAME)) {
    MDNS.addService("http", "tcp", 80);
    mdnsStarted = true;
    Serial.printf("Web UI: http://%s.local/\n", DEVICE_NAME);
  }
}

}  // namespace

void netBegin() {
  uint64_t mac = ESP.getEfuseMac();  // byte 0 of the MAC is the lowest byte
  char suffix[5];
  snprintf(suffix, sizeof(suffix), "%02X%02X", (unsigned)((mac >> 32) & 0xFF),
           (unsigned)((mac >> 40) & 0xFF));
  apSsid = String(AP_SSID_PREFIX) + suffix;
  // Take Wi-Fi buffer counts from include/mem_config.h instead of Arduino's
  // larger built-in ones (must be set before the first WiFi.mode())
  WiFi.useStaticBuffers(true);

  prefs.begin("wifi", false);
  homeChannel = prefs.getInt("homech", 0);
  if (prefs.isKey("ssid")) {
    savedSsid = prefs.getString("ssid", "");
    savedPass = prefs.isKey("pass") ? prefs.getString("pass", "") : "";
  }

  server.on("/", HTTP_GET, handleRoot);
  server.on("/save", HTTP_POST, handleSave);
  server.on("/api/wifi/forget", HTTP_POST, handleForget);
  server.on("/setup", HTTP_GET, handleSetupRoute);
  server.on("/api/wifi/test-fallback", HTTP_POST, handleTestFallback);
  server.on("/api/wifi/log", HTTP_GET, handleLog);
  server.on("/api/wifi/test-dead", HTTP_POST, []() {
    if (!webuiCheckAuth()) return;
    testDead = true;
    netLog("test: treating the router as silent");
    server.send(200, "application/json", "{\"ok\":true}");
  });
  WiFi.onEvent([](arduino_event_id_t e, arduino_event_info_t info) {
    if (e == ARDUINO_EVENT_WIFI_STA_DISCONNECTED) {
      uint8_t r = info.wifi_sta_disconnected.reason;
      netLog("disconnected: reason %u %s", r, WiFi.disconnectReasonName((wifi_err_reason_t)r));
    } else if (e == ARDUINO_EVENT_WIFI_STA_CONNECTED) {
      netLog("associated, ch %u", info.wifi_sta_connected.channel);
    } else if (e == ARDUINO_EVENT_WIFI_STA_GOT_IP) {
      netLog("got IP %s", IPAddress(info.got_ip.ip_info.ip.addr).toString().c_str());
    } else if (e == ARDUINO_EVENT_WIFI_AP_STACONNECTED) {
      netLog("hub: device joined");
    } else if (e == ARDUINO_EVENT_WIFI_AP_STADISCONNECTED) {
      netLog("hub: device left");
    }
  });
  hubBegin(server);
  hubSetHomeCallbacks(pauseHome, resumeHome);
  webuiBegin(server);
  wifiScanBegin(server);
  bleScanBegin(server);
  // Order matters: the generator and DBC must exist before the CAN task runs
  txGenBegin(server);
  dbcBegin(server);
  txGenLoadSaved();  // generator messages are saved by DBC name
  canBegin(server);
  gvretBegin();  // SavvyCAN bridge, TCP port 23
  server.on("/rescan", HTTP_GET, handleRescan);
  server.onNotFound(handleNotFound);

  if (savedSsid.isEmpty()) {
    Serial.println("No Wi-Fi saved");
    if (hubEnabled()) startHubOnly();
    else startAccessPoint();
  } else {
    startStation();
  }
}

void netUpdate() {
  server.handleClient();
  if (state == NetState::AccessPoint) dns.processNextRequest();
  hubUpdate();

  // End of a fallback test: look for home Wi-Fi again
  if (blockHomeUntil && !homeBlocked()) {
    blockHomeUntil = 0;
    netLog("test: home Wi-Fi allowed again");
    if (!hubHomePaused()) resumeHome();
  }

  bool up = WiFi.status() == WL_CONNECTED && !homeBlocked();
  // With devices on the hub, don't let the Wi-Fi library search by itself
  // after a dropout; hubUpdate() and quietReconnect() take over
  static bool autoOn = true;
  if (up && autoOn != (hubClientCount() == 0)) {
    autoOn = !autoOn;
    WiFi.setAutoReconnect(autoOn);
  }
  if (!up && state == NetState::Connecting && hubHomePaused() && !homeBlocked() && !savedSsid.isEmpty())
    quietReconnect();
  if (state == NetState::Connecting) {
    if (up) {
      onConnected();
    } else if (!homeBlocked() && !hubHomePaused() && !savedSsid.isEmpty() &&
               millis() - lastBegin > RETRY_MS) {
      // The Arduino core retries only for some failure reasons: retry ourselves
      netLog("retrying '%s' (status %d)", savedSsid.c_str(), (int)WiFi.status());
      WiFi.disconnect(false, false);
      beginHome();
    }
    if (state == NetState::Connecting && !up && !hubActive() &&
        millis() - connectStart > WIFI_CONNECT_TIMEOUT_MS) {
      // Home Wi-Fi unreachable (at boot or after losing it): start the hub so
      // the web UI stays reachable, and keep retrying home Wi-Fi
      Serial.println("Home Wi-Fi unreachable");
      startFallback();
    }
  } else if (state == NetState::Connected && up && !dongleActive() && linkDead()) {
    netLog("reconnecting to '%s'", savedSsid.c_str());
    WiFi.disconnect(false, false);
    beginHome();
    state = NetState::Connecting;
    connectStart = millis();
  } else if (state == NetState::Connected && !up) {
    // Dropped after working (router reboot etc.): keep retrying, don't open the hotspot
    netLog("home Wi-Fi lost, reconnecting");
    state = NetState::Connecting;
    connectStart = millis();
  }
}

NetState netState() { return state; }

bool netLinkOk() { return state == NetState::Connected && linkOk; }

String netIp() {
  if (state == NetState::AccessPoint) return WiFi.softAPIP().toString();
  if (state == NetState::Connected) return WiFi.localIP().toString();
  if (hubActive()) return hubIp();
  return "";
}

String netSsid() { return state == NetState::AccessPoint ? apSsid : savedSsid; }

int netRssi() { return WiFi.RSSI(); }

uint32_t netConnectingMs() { return millis() - connectStart; }
