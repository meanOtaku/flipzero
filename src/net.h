#pragma once
#include <Arduino.h>

enum class NetState {
  Connecting,   // trying the saved Wi-Fi
  Connected,    // on the saved Wi-Fi, web UI at netIp()
  AccessPoint,  // setup hotspot running, portal at 192.168.4.1
  HubOnly,      // no home Wi-Fi saved; only the hub network runs (192.168.43.1)
};

void netBegin();
void netUpdate();  // call often from loop()

NetState netState();
bool netLinkOk();  // connected, and the router answers
String netIp();          // current IP (station or hotspot)
String netSsid();        // saved network, or hotspot name in AP mode
int netRssi();           // signal strength in dBm when connected
uint32_t netConnectingMs();  // time spent in the current connection attempt
