#pragma once
#include <WebServer.h>

// Registers the web UI page and /api routes on the server.
void webuiBegin(WebServer &server);
void webuiServeApp();          // the single-page UI at "/"

// Checks the optional login (config.h). On failure it has already sent the
// login request, so the handler should just return.
bool webuiCheckAuth();

// Escapes a string for use inside a JSON string literal.
String jsonEscape(const String &s);

int webuiOtaProgress();       // 0-100 while a firmware update runs, -1 otherwise
bool webuiFsMounted();
