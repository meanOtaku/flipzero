// Web UI: single-page app at "/" plus a small JSON API.
//
//   GET  /api/status                 device, Wi-Fi, memory and storage info
//   GET  /api/files                  list stored files
//   POST /api/files/upload           multipart upload, field "file"
//   GET  /api/files/download?name=   download a file
//   POST /api/files/delete?name=     delete a file
//   POST /api/ota?size=              multipart firmware.bin, then restart
//   POST /api/restart                restart the device

#include "webui.h"
#include <WiFi.h>
#include <LittleFS.h>
#include <Update.h>
#include "esp_ota_ops.h"
#include "esp_core_dump.h"
#include "esp_system.h"
#include "config.h"
#include "net.h"
#include "webui_html.h"
#include "screen.h"
#include "status_led.h"

namespace {

WebServer *srv = nullptr;
bool fsMounted = false;

// Upload in progress
File uploadFile;
String uploadName;
String uploadError;
size_t uploadBytes = 0;

// Firmware update in progress
int otaProgress = -1;
size_t otaSize = 0;
String otaError;

constexpr size_t MAX_NAME_LEN = 48;
constexpr size_t FS_RESERVE = 8 * 1024;  // keep some space so LittleFS stays healthy

void sendJson(int code, const String &body) { srv->send(code, "application/json", body); }

void sendError(int code, const String &msg) {
  sendJson(code, "{\"ok\":false,\"error\":\"" + jsonEscape(msg) + "\"}");
}

// Only letters, digits, dot, dash and underscore; no paths, no hidden files.
String safeName(const String &raw) {
  String name = raw;
  int slash = name.lastIndexOf('/');
  if (slash >= 0) name = name.substring(slash + 1);
  String out;
  for (char c : name) {
    if (isalnum((unsigned char)c) || c == '.' || c == '-' || c == '_') out += c;
    else if (c == ' ') out += '_';
  }
  if (out.length() > MAX_NAME_LEN) out = out.substring(out.length() - MAX_NAME_LEN);
  if (out.isEmpty() || out[0] == '.') return "";
  return out;
}

size_t fsFree() {
  size_t total = LittleFS.totalBytes(), used = LittleFS.usedBytes();
  return used + FS_RESERVE < total ? total - used - FS_RESERVE : 0;
}

// ---------- status ----------

const char *resetReason() {
  switch (esp_reset_reason()) {
    case ESP_RST_POWERON: return "power on";
    case ESP_RST_SW: return "restart requested";
    case ESP_RST_PANIC: return "crash";
    case ESP_RST_INT_WDT:
    case ESP_RST_TASK_WDT:
    case ESP_RST_WDT: return "watchdog";
    case ESP_RST_BROWNOUT: return "brownout (weak USB power)";
    case ESP_RST_USB: return "USB";
    default: return "other";
  }
}

// GET /api/crash: the last crash stored in flash, for riscv32-esp-elf-addr2line
void handleCrash() {
  if (!webuiCheckAuth()) return;
  esp_core_dump_summary_t *c = (esp_core_dump_summary_t *)calloc(1, sizeof(*c));
  if (!c) return srv->send(503, "application/json", "{\"ok\":false,\"error\":\"Out of memory\"}");
  if (esp_core_dump_image_check() != ESP_OK || esp_core_dump_get_summary(c) != ESP_OK) {
    free(c);
    return srv->send(200, "application/json", "{\"crash\":false}");
  }
  char reason[160] = "", b[12];
  esp_core_dump_get_panic_reason(reason, sizeof(reason));
  c->exc_task[sizeof(c->exc_task) - 1] = 0;
  c->app_elf_sha256[sizeof(c->app_elf_sha256) - 1] = 0;
  String j;
  j.reserve(3200);
  j = "{\"crash\":true,\"task\":\"" + jsonEscape(c->exc_task) + "\",\"reason\":\"" + jsonEscape(reason) + "\"";
  j += ",\"elf\":\"" + jsonEscape((const char *)c->app_elf_sha256) + "\"";
  snprintf(b, sizeof(b), "%08lx", (unsigned long)c->exc_pc);
  j += ",\"pc\":\"" + String(b) + "\"";
  snprintf(b, sizeof(b), "%08lx", (unsigned long)c->ex_info.ra);
  j += ",\"ra\":\"" + String(b) + "\",\"stack\":\"";
  for (uint32_t i = 0; i + 4 <= c->exc_bt_info.dump_size; i += 4) {
    uint32_t w;
    memcpy(&w, c->exc_bt_info.stackdump + i, 4);
    if (w < 0x40380000 || w > 0x42800000) continue;  // keep code addresses only
    snprintf(b, sizeof(b), "%08lx ", (unsigned long)w);
    j += b;
  }
  j += "\"}";
  free(c);
  srv->send(200, "application/json", j);
}

void handleStatus() {
  if (!webuiCheckAuth()) return;
  const esp_partition_t *running = esp_ota_get_running_partition();
  const esp_partition_t *next = esp_ota_get_next_update_partition(nullptr);
  String j = "{";
  j += "\"name\":\"" + String(DEVICE_NAME) + "\",";
  j += "\"version\":\"" + String(FW_VERSION) + "\",";
  j += "\"built\":\"" __DATE__ " " __TIME__ "\",";
  j += "\"chip\":\"" + String(ESP.getChipModel()) + " rev " + ESP.getChipRevision() + "\",";
  j += "\"mac\":\"" + WiFi.macAddress() + "\",";
  j += "\"ssid\":\"" + jsonEscape(netSsid()) + "\",";
  j += "\"ip\":\"" + netIp() + "\",";
  j += "\"rssi\":" + String(netState() == NetState::Connected ? netRssi() : 0) + ",";
  j += "\"uptime\":" + String(millis() / 1000) + ",";
  j += "\"reset\":\"" + String(resetReason()) + "\",";
  j += "\"heap_free\":" + String(ESP.getFreeHeap()) + ",";
  j += "\"heap_min\":" + String(ESP.getMinFreeHeap()) + ",";
  j += "\"fs_ok\":" + String(fsMounted ? "true" : "false") + ",";
  j += "\"fs_total\":" + String(fsMounted ? LittleFS.totalBytes() : 0) + ",";
  j += "\"fs_used\":" + String(fsMounted ? LittleFS.usedBytes() : 0) + ",";
  j += "\"app_slot\":\"" + String(running ? running->label : "?") + "\",";
  j += "\"app_size\":" + String(ESP.getSketchSize()) + ",";
  j += "\"app_max\":" + String(next ? next->size : 0) + ",";
  j += "\"auth\":" + String(*WEB_PASSWORD ? "true" : "false");
  j += "}";
  sendJson(200, j);
}

// ---------- files ----------

void handleList() {
  if (!webuiCheckAuth()) return;
  if (!fsMounted) return sendError(500, "Storage not mounted");
  String j = "{\"files\":[";
  File root = LittleFS.open("/");
  bool first = true;
  for (File f = root.openNextFile(); f; f = root.openNextFile()) {
    if (f.isDirectory()) continue;
    if (!first) j += ",";
    first = false;
    j += "{\"name\":\"" + jsonEscape(f.name()) + "\",\"size\":" + String(f.size()) + "}";
  }
  j += "],\"total\":" + String(LittleFS.totalBytes()) + ",\"used\":" + String(LittleFS.usedBytes()) +
       "}";
  sendJson(200, j);
}

void handleUploadData() {
  HTTPUpload &up = srv->upload();
  switch (up.status) {
    case UPLOAD_FILE_START:
      uploadError = "";
      uploadBytes = 0;
      uploadName = safeName(up.filename);
      if (*WEB_PASSWORD && !srv->authenticate(WEB_USER, WEB_PASSWORD)) {
        uploadError = "Login required";
      } else if (!fsMounted) {
        uploadError = "Storage not mounted";
      } else if (uploadName.isEmpty()) {
        uploadError = "Bad file name";
      } else {
        uploadFile = LittleFS.open("/" + uploadName, FILE_WRITE);
        if (!uploadFile) uploadError = "Could not create file";
      }
      Serial.printf("Upload start: %s %s\n", uploadName.c_str(), uploadError.c_str());
      break;
    case UPLOAD_FILE_WRITE:
      if (!uploadError.isEmpty()) break;
      if (up.currentSize > fsFree() ||
          uploadFile.write(up.buf, up.currentSize) != up.currentSize) {
        uploadError = "Storage full";
        uploadFile.close();
        LittleFS.remove("/" + uploadName);
      } else {
        uploadBytes += up.currentSize;
      }
      break;
    case UPLOAD_FILE_END:
      if (uploadFile) uploadFile.close();
      Serial.printf("Upload end: %s, %u bytes %s\n", uploadName.c_str(), uploadBytes,
                    uploadError.c_str());
      break;
    case UPLOAD_FILE_ABORTED:
      if (uploadFile) uploadFile.close();
      if (!uploadName.isEmpty()) LittleFS.remove("/" + uploadName);
      uploadError = "Upload aborted";
      break;
  }
}

void handleUploadDone() {
  if (!webuiCheckAuth()) return;
  if (!uploadError.isEmpty()) return sendError(400, uploadError);
  sendJson(200, "{\"ok\":true,\"name\":\"" + jsonEscape(uploadName) +
                    "\",\"size\":" + String(uploadBytes) + "}");
}

void handleDownload() {
  if (!webuiCheckAuth()) return;
  String name = safeName(srv->arg("name"));
  if (name.isEmpty() || !LittleFS.exists("/" + name)) return sendError(404, "No such file");
  File f = LittleFS.open("/" + name, FILE_READ);
  srv->sendHeader("Content-Disposition", "attachment; filename=\"" + name + "\"");
  srv->streamFile(f, "application/octet-stream");
  f.close();
}

void handleDelete() {
  if (!webuiCheckAuth()) return;
  String name = safeName(srv->arg("name"));
  if (name.isEmpty() || !LittleFS.exists("/" + name)) return sendError(404, "No such file");
  if (!LittleFS.remove("/" + name)) return sendError(500, "Delete failed");
  Serial.printf("Deleted %s\n", name.c_str());
  sendJson(200, "{\"ok\":true}");
}

// ---------- firmware update ----------

void handleOtaData() {
  HTTPUpload &up = srv->upload();
  switch (up.status) {
    case UPLOAD_FILE_START: {
      otaError = "";
      otaSize = srv->arg("size").toInt();
      if (*WEB_PASSWORD && !srv->authenticate(WEB_USER, WEB_PASSWORD)) {
        otaError = "Login required";
        break;
      }
      Serial.printf("Firmware update: %s, %u bytes\n", up.filename.c_str(), otaSize);
      // The default gives up after a 5 s pause, which lost packets can cause on the hub
      srv->client().setTimeout(20000);
      if (!Update.begin(otaSize > 0 ? otaSize : UPDATE_SIZE_UNKNOWN, U_FLASH)) {
        otaError = Update.errorString();
        break;
      }
      otaProgress = 0;
      ledSetMode(LedMode::Updating);
      break;
    }
    case UPLOAD_FILE_WRITE:
      if (!otaError.isEmpty()) break;
      if (Update.write(up.buf, up.currentSize) != up.currentSize) {
        otaError = Update.errorString();
        Update.abort();
        otaProgress = -1;
      } else if (otaSize > 0) {
        otaProgress = min<size_t>(99, Update.progress() * 100 / otaSize);
      }
      // The web server blocks loop() for the whole upload, so refresh from here
      ledUpdate();
      screenUpdate();
      break;
    case UPLOAD_FILE_END:
      if (!otaError.isEmpty()) break;
      if (Update.end(true)) {
        otaProgress = 100;
        Serial.printf("Firmware update written: %u bytes\n", up.totalSize);
      } else {
        otaError = Update.errorString();
        otaProgress = -1;
      }
      break;
    case UPLOAD_FILE_ABORTED:
      Update.abort();
      otaError = "Upload aborted";
      otaProgress = -1;
      break;
  }
}

void handleOtaDone() {
  if (!webuiCheckAuth()) return;
  if (!otaError.isEmpty() || otaProgress != 100) {
    Serial.printf("Firmware update failed: %s\n", otaError.c_str());
    otaProgress = -1;
    return sendError(400, otaError.isEmpty() ? String("No firmware received") : otaError);
  }
  sendJson(200, "{\"ok\":true}");
  Serial.println("Restarting into new firmware");
  delay(800);
  ESP.restart();
}

void handleRestart() {
  if (!webuiCheckAuth()) return;
  sendJson(200, "{\"ok\":true}");
  delay(500);
  ESP.restart();
}

}  // namespace

String jsonEscape(const String &s) {
  String out;
  out.reserve(s.length() + 2);
  for (char c : s) {
    switch (c) {
      case '"': out += "\\\""; break;
      case '\\': out += "\\\\"; break;
      case '\n': out += "\\n"; break;
      case '\r': out += "\\r"; break;
      case '\t': out += "\\t"; break;
      default:
        if ((uint8_t)c < 0x20) {
          char buf[8];
          snprintf(buf, sizeof(buf), "\\u%04x", c);
          out += buf;
        } else {
          out += c;
        }
    }
  }
  return out;
}

bool webuiCheckAuth() {
  if (!*WEB_PASSWORD) return true;
  if (srv->authenticate(WEB_USER, WEB_PASSWORD)) return true;
  srv->requestAuthentication(BASIC_AUTH, DEVICE_NAME);
  return false;
}

void webuiServeApp() {
  if (!webuiCheckAuth()) return;
  srv->send_P(200, "text/html", WEBUI_HTML);
}

void webuiBegin(WebServer &server) {
  srv = &server;

  // "spiffs" is the partition label in partitions.csv; format it on first boot
  fsMounted = LittleFS.begin(true, "/littlefs", 10, "spiffs");
  if (fsMounted) {
    Serial.printf("Storage: %u KB used of %u KB\n", LittleFS.usedBytes() / 1024,
                  LittleFS.totalBytes() / 1024);
  } else {
    Serial.println("Storage: LittleFS mount failed");
  }

  server.on("/api/status", HTTP_GET, handleStatus);
  server.on("/api/crash", HTTP_GET, handleCrash);
  server.on("/api/files", HTTP_GET, handleList);
  server.on("/api/files/upload", HTTP_POST, handleUploadDone, handleUploadData);
  server.on("/api/files/download", HTTP_GET, handleDownload);
  server.on("/api/files/delete", HTTP_POST, handleDelete);
  server.on("/api/ota", HTTP_POST, handleOtaDone, handleOtaData);
  server.on("/api/restart", HTTP_POST, handleRestart);
}

int webuiOtaProgress() { return otaProgress; }

bool webuiFsMounted() { return fsMounted; }
