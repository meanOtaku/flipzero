#include "hub.h"
#include <WiFi.h>
#include <Preferences.h>
#include "esp_wifi.h"
#include "esp_netif.h"
#include "esp_netif_net_stack.h"
#include "esp_wifi_ap_get_sta_list.h"
#include "dhcpserver/dhcpserver.h"
#include "lwip/etharp.h"
#include "lwip/tcpip.h"
#include "ping/ping_sock.h"
#include "webui.h"
#include "net.h"

namespace {

const IPAddress HUB_IP(192, 168, 43, 1);
const IPAddress HUB_MASK(255, 255, 255, 0);
const IPAddress HUB_DHCP_START(192, 168, 43, 100);
constexpr int HUB_MAX_CLIENTS = 8;  // DHCP server limit in this SDK

WebServer *srv = nullptr;
Preferences prefs;
bool enabled = false;
String ssid, pass;
int channel = 6;
bool apUp = false;
bool fallback = false;
bool share = true;        // internet sharing (NAT) through the upstream Wi-Fi
bool napt = false;
bool sharePaused = false; // sharing paused while Bluetooth needs the memory
uint32_t upstreamDns = 0; // DNS server of the upstream network (network order)

// Clients (refreshed every 2 s from loop context)
struct Client {
  uint8_t mac[6];
  int8_t rssi;
  uint32_t ip;  // network byte order, 0 = unknown
  bool dhcp;
};
Client clients[HUB_MAX_CLIENTS + 2];
int clientCount = 0;
uint32_t lastRefresh = 0;

// ARP table snapshot, filled in the TCP/IP thread
struct ArpEnt {
  uint8_t mac[6];
  uint32_t ip;
};
ArpEnt arp[ARP_TABLE_SIZE];
volatile int arpCount = 0;
volatile bool droneSeen = false;
uint32_t droneSeenMs = 0;

bool homePaused = false;
void (*pauseHome)() = nullptr;
void (*resumeHome)() = nullptr;

esp_netif_t *apNetif() { return esp_netif_get_handle_from_ifkey("WIFI_AP_DEF"); }

// Runs in the lwIP thread: probe the drone's address and copy the ARP table
void arpWork(void *) {
  esp_netif_t *ap = apNetif();
  if (!ap) return;
  struct netif *nif = (struct netif *)esp_netif_get_netif_impl(ap);
  if (!nif) return;
  ip4_addr_t drone;
  IP4_ADDR(&drone, 192, 168, 43, HUB_DRONE_IP_LAST);
  etharp_request(nif, &drone);
  int n = 0;
  bool seen = false;
  for (size_t i = 0; i < ARP_TABLE_SIZE; i++) {
    ip4_addr_t *ip;
    struct netif *ni;
    struct eth_addr *eth;
    if (etharp_get_entry(i, &ip, &ni, &eth) && ni == nif) {
      memcpy(arp[n].mac, eth->addr, 6);
      arp[n].ip = ip->addr;
      if (ip->addr == drone.addr) seen = true;
      n++;
    }
  }
  arpCount = n;
  droneSeen = seen;
}

void refreshClients() {
  wifi_sta_list_t wl;
  wifi_sta_mac_ip_list_t nl;
  memset(&wl, 0, sizeof(wl));
  memset(&nl, 0, sizeof(nl));
  if (esp_wifi_ap_get_sta_list(&wl) != ESP_OK) {
    clientCount = 0;
    return;
  }
  esp_wifi_ap_get_sta_list_with_ip(&wl, &nl);
  int n = 0;
  for (int i = 0; i < wl.num && n < (int)(sizeof(clients) / sizeof(clients[0])); i++) {
    Client &c = clients[n++];
    memcpy(c.mac, wl.sta[i].mac, 6);
    c.rssi = wl.sta[i].rssi;
    c.ip = nl.sta[i].ip.addr;
    c.dhcp = c.ip != 0;
    if (!c.ip) {  // static address (e.g. the drone): look it up in the ARP table
      for (int a = 0; a < arpCount; a++)
        if (!memcmp(arp[a].mac, c.mac, 6)) c.ip = arp[a].ip;
    }
  }
  clientCount = n;
  if (droneSeen) droneSeenMs = millis();
  tcpip_callback(arpWork, nullptr);
}

String ipStr(uint32_t ip) { return IPAddress(ip).toString(); }

String macStr(const uint8_t *m) {
  char b[18];
  snprintf(b, sizeof(b), "%02X:%02X:%02X:%02X:%02X:%02X", m[0], m[1], m[2], m[3], m[4], m[5]);
  return b;
}

void sendError(int code, const String &msg) {
  srv->send(code, "application/json", "{\"ok\":false,\"error\":\"" + jsonEscape(msg) + "\"}");
}

// ---------- API ----------

void handleStatus() {
  if (!webuiCheckAuth()) return;
  String j = "{\"on\":" + String(enabled ? "true" : "false");
  j += ",\"up\":" + String(apUp ? "true" : "false") + ",\"fallback\":" + String(fallback ? "true" : "false");
  j += ",\"ssid\":\"" + jsonEscape(ssid) + "\",\"pass\":\"" + jsonEscape(pass) + "\"";
  j += ",\"ch_setting\":" + String(channel);
  uint8_t pri = 0;
  wifi_second_chan_t sec;
  if (apUp && esp_wifi_get_channel(&pri, &sec) == ESP_OK) j += ",\"ch\":" + String(pri);
  j += ",\"ip\":\"" + HUB_IP.toString() + "\",\"drone_ip\":\"192.168.43." + String(HUB_DRONE_IP_LAST) + "\"";
  j += ",\"drone\":" + String(hubHasDrone() ? "true" : "false");
  j += ",\"home_paused\":" + String(homePaused ? "true" : "false");
  j += ",\"share\":" + String(share ? "true" : "false") + ",\"napt\":" + String(napt ? "true" : "false");
  j += ",\"share_paused\":" + String(sharePaused ? "true" : "false");
  j += ",\"internet\":" + String(napt && netLinkOk() ? "true" : "false");
  if (napt) j += ",\"dns\":\"" + ipStr(upstreamDns ? upstreamDns : (uint32_t)IPAddress(8, 8, 8, 8)) + "\"";
  j += ",\"max\":" + String(HUB_MAX_CLIENTS) + ",\"clients\":[";
  for (int i = 0; i < clientCount; i++) {
    const Client &c = clients[i];
    if (i) j += ',';
    j += "{\"mac\":\"" + macStr(c.mac) + "\",\"rssi\":" + String(c.rssi);
    j += ",\"ip\":\"" + (c.ip ? ipStr(c.ip) : String("")) + "\",\"dhcp\":" + String(c.dhcp ? "true" : "false");
    bool drone = c.ip == (uint32_t)IPAddress(192, 168, 43, HUB_DRONE_IP_LAST);
    j += ",\"drone\":" + String(drone ? "true" : "false") + "}";
  }
  j += "]}";
  srv->send(200, "application/json", j);
}

void handleConfig() {
  if (!webuiCheckAuth()) return;
  bool on = srv->arg("on") == "1";
  String s = srv->hasArg("ssid") ? srv->arg("ssid") : ssid;
  String p = srv->hasArg("pass") ? srv->arg("pass") : pass;
  int ch = srv->hasArg("ch") ? srv->arg("ch").toInt() : channel;
  bool sh = srv->hasArg("share") ? srv->arg("share") == "1" : share;
  s.trim();
  if (s.isEmpty() || s.length() > 32) return sendError(400, "Network name must be 1-32 characters");
  if (p.length() && (p.length() < 8 || p.length() > 63))
    return sendError(400, "Password must be 8-63 characters (or empty for an open network)");
  if (ch < 1 || ch > 13) return sendError(400, "Channel must be 1-13");
  prefs.putBool("on", on);
  prefs.putString("ssid", s);
  prefs.putString("pass", p);
  prefs.putInt("ch", ch);
  prefs.putBool("share", sh);
  Serial.printf("Hub: %s '%s' ch %d, sharing %s, restarting\n", on ? "ON" : "off", s.c_str(), ch,
                sh ? "on" : "off");
  srv->send(200, "application/json", "{\"ok\":true,\"restart\":true}");
  delay(800);
  ESP.restart();
}

struct PingResult {
  SemaphoreHandle_t done;
  uint32_t sent, recv, minMs, maxMs, totalMs;
};

void onPingOk(esp_ping_handle_t h, void *arg) {
  PingResult *r = (PingResult *)arg;
  uint32_t t;
  esp_ping_get_profile(h, ESP_PING_PROF_TIMEGAP, &t, sizeof(t));
  r->recv++;
  r->totalMs += t;
  r->minMs = min(r->minMs, t);
  r->maxMs = max(r->maxMs, t);
}

void onPingTimeout(esp_ping_handle_t, void *) {}

void onPingEnd(esp_ping_handle_t h, void *arg) {
  PingResult *r = (PingResult *)arg;
  esp_ping_get_profile(h, ESP_PING_PROF_REQUEST, &r->sent, sizeof(r->sent));
  xSemaphoreGive(r->done);
}

void handlePing() {
  if (!webuiCheckAuth()) return;
  IPAddress ip;
  if (!ip.fromString(srv->arg("ip"))) return sendError(400, "Bad IP");
  PingResult r = {xSemaphoreCreateBinary(), 0, 0, UINT32_MAX, 0, 0};
  esp_ping_config_t cfg = ESP_PING_DEFAULT_CONFIG();
  cfg.target_addr.type = IPADDR_TYPE_V4;
  cfg.target_addr.u_addr.ip4.addr = (uint32_t)ip;
  cfg.count = 10;
  cfg.interval_ms = 100;
  cfg.timeout_ms = 500;
  esp_ping_callbacks_t cbs = {&r, onPingOk, onPingTimeout, onPingEnd};
  esp_ping_handle_t h;
  if (esp_ping_new_session(&cfg, &cbs, &h) != ESP_OK) {
    vSemaphoreDelete(r.done);
    return sendError(500, "Could not start ping");
  }
  esp_ping_start(h);
  xSemaphoreTake(r.done, pdMS_TO_TICKS(8000));
  esp_ping_delete_session(h);
  vSemaphoreDelete(r.done);
  String j = "{\"ok\":true,\"sent\":" + String(r.sent) + ",\"recv\":" + String(r.recv);
  if (r.recv) {
    j += ",\"min\":" + String(r.minMs) + ",\"avg\":" + String(r.totalMs / r.recv) + ",\"max\":" + String(r.maxMs);
  }
  j += "}";
  srv->send(200, "application/json", j);
}

}  // namespace

void hubBegin(WebServer &server) {
  srv = &server;
  prefs.begin("hub", false);
  enabled = prefs.getBool("on", false);
  ssid = prefs.getString("ssid", "flipzero-hub");
  pass = prefs.isKey("pass") ? prefs.getString("pass", "") : "flipzero";
  channel = prefs.getInt("ch", 6);
  share = prefs.getBool("share", true);
  server.on("/api/hub", HTTP_GET, handleStatus);
  server.on("/api/hub/config", HTTP_POST, handleConfig);
  server.on("/api/hub/ping", HTTP_POST, handlePing);
}

bool hubEnabled() { return enabled; }
bool hubActive() { return apUp; }
bool hubFallback() { return fallback; }

void startAp() {
  if (!WiFi.softAP(ssid.c_str(), pass.length() ? pass.c_str() : nullptr, channel, 0, HUB_MAX_CLIENTS)) {
    Serial.println("Hub: could not start the network");
    return;
  }
  esp_netif_t *ap = apNetif();
  if (share) {
    // Offer flipzero as gateway and the upstream DNS server; NAT does the rest
    IPAddress dns(upstreamDns ? upstreamDns : (uint32_t)IPAddress(8, 8, 8, 8));
    WiFi.softAPConfig(HUB_IP, HUB_IP, HUB_MASK, HUB_DHCP_START, dns);
    napt = !sharePaused && WiFi.AP.enableNAPT(true);
    Serial.printf("Hub: internet sharing %s, DNS %s\n", sharePaused ? "paused" : napt ? "on" : "FAILED",
                  dns.toString().c_str());
  } else {
    // Local only: no gateway or DNS, so clients keep their other internet
    WiFi.softAPConfig(HUB_IP, IPAddress(0, 0, 0, 0), HUB_MASK, HUB_DHCP_START);
    if (ap) {
      esp_netif_dhcps_stop(ap);
      dhcps_offer_t off = 0;
      esp_netif_dhcps_option(ap, ESP_NETIF_OP_SET, ESP_NETIF_ROUTER_SOLICITATION_ADDRESS, &off, sizeof(off));
      esp_netif_dhcps_option(ap, ESP_NETIF_OP_SET, ESP_NETIF_DOMAIN_NAME_SERVER, &off, sizeof(off));
      esp_netif_dhcps_start(ap);
    }
  }
  apUp = true;
  Serial.printf("Hub: '%s' on channel %d, flipzero at %s, drone expected at 192.168.43.%d\n", ssid.c_str(),
                channel, HUB_IP.toString().c_str(), HUB_DRONE_IP_LAST);
}

void hubStartAp() {
  if (enabled) startAp();
}

void hubStartFallback() {
  if (apUp) return;
  fallback = true;
  Serial.println("Hub: home Wi-Fi unreachable, starting hub as fallback");
  startAp();
}

void hubStopFallback() {
  if (!fallback) return;
  WiFi.softAPdisconnect(true);
  apUp = false;
  napt = false;
  fallback = false;
  clientCount = 0;
  homePaused = false;
  Serial.println("Hub: home Wi-Fi is back, fallback hub stopped");
}

void hubSetHomeCallbacks(void (*pause)(), void (*resume)()) {
  pauseHome = pause;
  resumeHome = resume;
}

void hubUpdate() {
  if (!apUp) return;
  if (millis() - lastRefresh < 2000) return;
  lastRefresh = millis();
  refreshClients();
  // Searching for home Wi-Fi hops channels, which would interrupt the hub.
  // Only search while nobody is on the hub.
  // (net.cpp still reconnects quietly when the router is on the hub's channel.)
  bool homeUp = WiFi.status() == WL_CONNECTED;
  if (homeUp) homePaused = false;
  if (clientCount > 0 && !homeUp && !homePaused && pauseHome) {
    homePaused = true;
    Serial.println("Hub: devices connected, pausing home Wi-Fi search");
    pauseHome();
  } else if (clientCount == 0 && homePaused && resumeHome) {
    homePaused = false;
    Serial.println("Hub: empty, resuming home Wi-Fi search");
    resumeHome();
  }
}

int hubClientCount() { return apUp ? clientCount : 0; }

bool hubHasDrone() { return apUp && droneSeenMs && millis() - droneSeenMs < 6000; }

int hubDroneRssi() {
  for (int i = 0; apUp && i < clientCount; i++)
    if (clients[i].ip == (uint32_t)IPAddress(192, 168, 43, HUB_DRONE_IP_LAST)) return clients[i].rssi;
  return 0;
}

String hubSsid() { return ssid; }

String hubPassword() { return pass; }

String hubIp() { return HUB_IP.toString(); }

bool hubHomePaused() { return homePaused; }

bool hubSharing() { return napt; }

void hubPauseSharing(bool pause) {
  if (pause == sharePaused) return;
  sharePaused = pause;
  if (!apUp || !share) return;
  uint32_t before = ESP.getFreeHeap();
  if (pause) {
    WiFi.AP.enableNAPT(false);
    napt = false;
  } else {
    napt = WiFi.AP.enableNAPT(true);
  }
  Serial.printf("Hub: internet sharing %s (%d bytes)\n", pause ? "paused" : "resumed",
                (int)ESP.getFreeHeap() - (int)before);
}

void hubSetUpstreamDns(uint32_t dns) {
  if (!dns || dns == upstreamDns) return;
  upstreamDns = dns;
  if (!apUp || !napt) return;
  // New leases get the upstream network's DNS server
  esp_netif_t *ap = apNetif();
  if (!ap) return;
  esp_netif_dns_info_t d = {};
  d.ip.type = ESP_IPADDR_TYPE_V4;
  d.ip.u_addr.ip4.addr = dns;
  esp_netif_dhcps_stop(ap);
  esp_netif_set_dns_info(ap, ESP_NETIF_DNS_MAIN, &d);
  dhcps_offer_t on = OFFER_DNS;
  esp_netif_dhcps_option(ap, ESP_NETIF_OP_SET, ESP_NETIF_DOMAIN_NAME_SERVER, &on, sizeof(on));
  esp_netif_dhcps_start(ap);
  Serial.printf("Hub: DNS for devices now %s\n", IPAddress(dns).toString().c_str());
}
