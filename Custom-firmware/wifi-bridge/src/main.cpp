// Web app <-WiFi/HTTP-> ESP32 <-UART-> Marlin. See ../README.md for the API.
// Port 80 (this file): control, status, camera. Port 81 (files.cpp): files.
#include "app.h"
#include <ArduinoJson.h>
#include <ESPmDNS.h>
#include <PathUtil.h>
#include <Preferences.h>
#include <Update.h>
#include <WiFi.h>
#include "web_app.h"            // made from web/index.html by tools/embed_web.py

PrinterHost host;
Mutex hostMutex, storageMutex;

static QuickServer server(80);
static Preferences prefs;
static bool cameraOk = false;
static volatile bool updating = false;

// ---------------------------------------------------------------- printing ---
static File job;
static std::string jobPath;
static size_t jobSize = 0, jobPos = 0, bufLen = 0, bufPos = 0;
static uint8_t jobBuf[1024];
static uint32_t jobMs = 0;                         // time spent printing, without pauses

// ------------------------------------------- temperature history, console ---
struct Sample { int16_t t[4]; };                   // hotend, target, bed, target; tenths of a degree
static constexpr int kSamples = 180, kSampleMs = 5000;   // 15 minutes
static Sample samples[kSamples];
static uint32_t sampleCount = 0;

static constexpr int kLogLines = 60;
static String logLines[kLogLines];
static uint32_t logCount = 0;
static void addLog(const std::string& s) { logLines[logCount++ % kLogLines] = s.c_str(); }

static void track(uint32_t now) {                  // hold hostMutex
  static uint32_t last = 0, lastSample = 0;
  if (host.state() == PrinterHost::State::Printing) jobMs += now - last;
  last = now;
  if (now - lastSample < kSampleMs) return;
  lastSample = now;
  const bool on = host.state() != PrinterHost::State::Offline;
  auto x = [on](float v) { return (int16_t)(on ? v * 10 : 0); };
  samples[sampleCount++ % kSamples] = {{x(host.hotend), x(host.hotendTarget), x(host.bed), x(host.bedTarget)}};
}

static bool readJobLine(std::string& line) {
  for (;;) {
    if (bufPos == bufLen) {
      if (jobPos >= jobSize) return !line.empty();
      bufLen = job.read(jobBuf, sizeof jobBuf);
      bufPos = 0;
      if (bufLen == 0 || bufLen > sizeof jobBuf) {
        bufLen = 0;
        host.fail("cannot read the G-code file");
        return false;
      }
    }
    const char c = jobBuf[bufPos++];
    ++jobPos;
    if (c == '\n') return true;
    if (line.size() < 512) line += c;
  }
}

bool closeJob() {
  if (host.active()) return false;
  if (job) job.close();
  return true;
}

static void printerTask(void*) {
  for (;;) {
    {
      Lock l(hostMutex);
      while (Serial1.available()) host.receive(Serial1.read(), millis());
      host.poll(millis());
      if (job && !host.active()) job.close();
      track(millis());
    }
    vTaskDelay(1);
  }
}

bool jobUses(const std::string& p) {
  Lock l(hostMutex);
  return host.active() && path::contains(p, jobPath);
}

bool startJob(const std::string& p) {
  if (updating || p.empty() || !path::isGcode(p)) return false;
  Lock s(storageMutex);
  Lock l(hostMutex);
  if (host.state() != PrinterHost::State::Idle) return false;
  if (job) job.close();
  job = storage->open(p.c_str(), FILE_READ);
  if (!job || job.isDirectory()) { job.close(); return false; }
  jobPath = p; jobSize = job.size(); jobPos = bufPos = bufLen = 0; jobMs = 0;
  if (host.startPrint()) return true;
  job.close();
  return false;
}

// -------------------------------------------------------------------- HTTP ---
void allowOrigin(WebServer& s) {
  if (s.header("Origin").isEmpty() || !trusted(s)) return;
  s.sendHeader("Access-Control-Allow-Origin", s.header("Origin"));
  s.sendHeader("Access-Control-Allow-Credentials", "true");
}

void sendJson(WebServer& s, int code, const String& body) {
  allowOrigin(s);
  s.sendHeader("Cache-Control", "no-store");
  s.send(code, "application/json", body);
}

void reply(WebServer& s, int code, const char* error) {
  JsonDocument d;
  d["ok"] = error == nullptr;
  if (error) d["error"] = error;
  String b; serializeJson(d, b);
  sendJson(s, code, b);
}

bool trusted(WebServer& s) {
  return path::trustedRequest(s.hostHeader().c_str(), s.header("Origin").c_str(), s.client().localIP().toString().c_str());
}

bool allowed(WebServer& s) {
  if (authorized(s)) return true;
  if (trusted(s)) reply(s, 401, "login required");
  else reply(s, 403, "requests from other web sites are not allowed");
  return false;
}

static void route(const char* uri, HTTPMethod m, void (*fn)()) {
  server.on(uri, m, [fn] { if (allowed(server)) fn(); });
}

static void result(bool ok) { reply(server, ok ? 200 : 409, ok ? nullptr : "not possible in the current state"); }

static void getStatus() {
  JsonDocument d;
  {
    Lock l(hostMutex);
    d["state"] = PrinterHost::name(host.state());
    d["error"] = host.error();
    d["waitingForUser"] = host.waitingForUser();
    d["hotend"]["current"] = host.hotend;
    d["hotend"]["target"] = host.hotendTarget;
    d["bed"]["current"] = host.bed;
    d["bed"]["target"] = host.bedTarget;
    d["busy"] = !host.active() || host.state() == PrinterHost::State::Paused ? host.working() : false;
    d["levelReady"] = host.levelReady();
    d["filamentWanted"] = host.filamentWanted();
    d["fan"] = host.fan;
    d["speed"] = host.speed;
    d["job"]["path"] = jobPath;
    if (host.secondsLeft() >= 0) d["job"]["left"] = host.secondsLeft();
    d["job"]["seconds"] = jobMs / 1000;
    d["job"]["progress"] = jobSize ? 100.0 * jobPos / jobSize : 0;
  }
  d["storage"] = storageName();
  d["camera"] = cameraOk;
  d["rssi"] = WiFi.RSSI();
  String s; serializeJson(d, s);
  sendJson(server, 200, s);
}

static void getHistory() {
  String s = "{\"step\":" + String(kSampleMs / 1000) + ",\"samples\":[";
  s.reserve(kSamples * 22);
  {
    Lock l(hostMutex);
    for (uint32_t i = sampleCount > kSamples ? sampleCount - kSamples : 0, first = i; i < sampleCount; i++) {
      const int16_t* t = samples[i % kSamples].t;
      char b[40]; snprintf(b, sizeof b, "%s[%d,%d,%d,%d]", i == first ? "" : ",", t[0], t[1], t[2], t[3]);
      s += b;
    }
  }
  sendJson(server, 200, s + "]}");
}

static void getLog() {                             // lines after number "after"
  JsonDocument d;
  {
    Lock l(hostMutex);
    uint32_t i = strtoul(server.arg("after").c_str(), nullptr, 10);
    if (i > logCount) i = 0;                       // the bridge has restarted
    if (logCount > kLogLines && i < logCount - kLogLines) i = logCount - kLogLines;
    d["next"] = logCount;
    JsonArray a = d["lines"].to<JsonArray>();
    for (; i < logCount; i++) a.add(logLines[i % kLogLines]);
  }
  String s; serializeJson(d, s);
  sendJson(server, 200, s);
}

static void postCommand() {
  const std::string g = server.arg("gcode").c_str();
  Lock l(hostMutex);
  const bool ok = host.command(g);
  if (ok) addLog("> " + g);
  result(ok);
}

static void postJog() {
  char b[64]; int n = 0; bool any = false;
  static const struct { const char* name; char axis; float max; } axes[] = {{"x", 'X', 235}, {"y", 'Y', 235}, {"z", 'Z', 250}, {"e", 'E', 100}};
  for (auto& a : axes) {
    if (!server.hasArg(a.name)) continue;
    const float v = server.arg(a.name).toFloat();
    if (!(fabsf(v) <= a.max) || v == 0) return reply(server, 400, "bad distance");
    n += snprintf(b + n, sizeof b - n, "%c%.2f ", a.axis, v);
    any = true;
  }
  if (!any) return reply(server, 400, "bad distance");
  snprintf(b + n, sizeof b - n, "F%d", server.hasArg("e") ? 180 : server.hasArg("z") ? 600 : 3000);
  Lock l(hostMutex);
  result(host.jog(b));
}

static void postFilament() {
  const String a = server.arg("action");
  const int t = server.arg("temp").toInt();
  using F = PrinterHost::Filament;
  Lock l(hostMutex);
  if (a == "unload") result(host.filament(F::Unload, t));
  else if (a == "load") result(host.filament(F::Load, t));
  else if (a == "purge") result(host.filament(F::Purge, t));
  else if (a == "stop") result(host.filamentStop());
  else reply(server, 400, "bad action");
}

static void postLevel() {
  if (!server.hasArg("x") || !server.hasArg("y")) return reply(server, 400, "bad point");
  Lock l(hostMutex);
  result(host.level(server.arg("x").toInt(), server.arg("y").toInt(), server.arg("low") == "1"));
}

// ----------------------------------------------------------------- account ---
static void loggedIn() {
  server.sendHeader("Set-Cookie", authCookie(true));
  reply(server, 200);
}

static bool setPassword(const String& p) {
  if (authSet(p)) return true;
  reply(server, 400, "the password must have 6 to 64 characters");
  return false;
}

static void getSession() {
  if (!trusted(server)) return reply(server, 403, "requests from other web sites are not allowed");
  JsonDocument d;
  d["setup"] = !authConfigured();
  const bool in = authorized(server);
  d["login"] = in;
  if (in) server.sendHeader("Set-Cookie", authCookie(true));   // for a slicer's browser, which sends only the key
  String s; serializeJson(d, s);
  sendJson(server, 200, s);
}

static void postSetup() {                          // the first visitor chooses the password
  if (!trusted(server)) return reply(server, 403, "requests from other web sites are not allowed");
  if (authConfigured()) return reply(server, 409, "the password is already set");
  if (setPassword(server.arg("password"))) loggedIn();
}

static bool checkPassword(const String& p) {
  const Login r = authLogin(p);
  if (r == Login::Ok) return true;
  if (r == Login::Wait) reply(server, 429, "too many attempts");
  else reply(server, 403, "wrong password");
  return false;
}

static void postLogin() {
  if (!trusted(server)) return reply(server, 403, "requests from other web sites are not allowed");
  if (checkPassword(server.arg("password"))) loggedIn();
}

static void postPassword() {
  if (checkPassword(server.arg("old")) && setPassword(server.arg("password"))) loggedIn();
}

// ---------------------------------------------------------------- settings ---
static void getInfo() {
  const bool ap = WiFi.getMode() != WIFI_STA;
  JsonDocument d;
  d["version"] = __DATE__ " " __TIME__;
  d["uptime"] = millis() / 1000;
  d["heap"] = ESP.getFreeHeap();
  d["wifi"]["setup"] = ap;
  d["wifi"]["ssid"] = ap ? String("Ender3-Setup") : WiFi.SSID();
  d["wifi"]["ip"] = (ap ? WiFi.softAPIP() : WiFi.localIP()).toString();
  JsonDocument p;
  deserializeJson(p, prefs.getString("presets", "[{\"name\":\"PLA\",\"hotend\":200,\"bed\":60},{\"name\":\"PETG\",\"hotend\":235,\"bed\":75},{\"name\":\"TPU\",\"hotend\":220,\"bed\":50}]"));
  d["presets"] = p;
  String s; serializeJson(d, s);
  sendJson(server, 200, s);
}

static void postPresets() {
  JsonDocument in, out;
  if (deserializeJson(in, server.arg("presets")) || !in.is<JsonArray>() || in.size() > 6) return reply(server, 400, "bad presets");
  JsonArray a = out.to<JsonArray>();
  for (JsonObject p : in.as<JsonArray>()) {
    const String name = p["name"] | "";
    const int h = p["hotend"] | -1, b = p["bed"] | -1;
    if (name.isEmpty() || name.length() > 24 || h < 0 || h > 260 || b < 0 || b > 115) return reply(server, 400, "bad presets");
    JsonObject o = a.add<JsonObject>();
    o["name"] = name; o["hotend"] = h; o["bed"] = b;
  }
  String s; serializeJson(out, s);
  prefs.putString("presets", s);
  reply(server, 200);
}

static void getScan() {                            // starts a scan, or returns its result
  int n = WiFi.scanComplete();
  if (n == WIFI_SCAN_FAILED) {
    { Lock l(hostMutex); if (host.active()) return reply(server, 409, "a print is running"); }
    WiFi.scanNetworks(true);
    n = WIFI_SCAN_RUNNING;
  }
  JsonDocument d;
  d["scanning"] = n < 0;
  JsonArray a = d["networks"].to<JsonArray>();
  for (int i = 0; i < n && i < 30; i++) {
    JsonObject o = a.add<JsonObject>();
    o["ssid"] = WiFi.SSID(i); o["rssi"] = WiFi.RSSI(i); o["open"] = WiFi.encryptionType(i) == WIFI_AUTH_OPEN;
  }
  if (n >= 0) WiFi.scanDelete();
  String s; serializeJson(d, s);
  sendJson(server, 200, s);
}

static void restart() {
  reply(server, 200);
  delay(500);
  ESP.restart();
}

static void postRestart() {
  { Lock l(hostMutex); if (host.active()) return reply(server, 409, "a print is running"); }
  restart();
}

// Firmware update of this board (firmware.bin). The old version stays if anything goes wrong.
static const char* updateError = "no file";
static void updateData() {
  HTTPUpload& u = server.upload();
  if (u.status == UPLOAD_FILE_START) {
    updateError = nullptr;
    if (!authorized(server)) updateError = "login required";
    else {
      Lock s(storageMutex);                        // startJob() holds it too
      Lock l(hostMutex);
      if (host.active()) updateError = "a print is running";
      else updating = true;
    }
    if (!updateError && !Update.begin(UPDATE_SIZE_UNKNOWN)) updateError = "cannot start the update";
  }
  else if (u.status == UPLOAD_FILE_WRITE) {
    if (!updateError && Update.write(u.buf, u.currentSize) != u.currentSize) updateError = "this is not a firmware file for this board";
  }
  else if (u.status == UPLOAD_FILE_END) {
    if (!updateError && !Update.end(true)) updateError = "this is not a firmware file for this board";
  }
  else updateError = "upload aborted";
  if (updateError) { if (Update.isRunning()) Update.abort(); updating = false; }
}

static void updateDone() {
  const char* e = updateError;
  updateError = "no file";
  if (!allowed(server)) return;
  if (e) return reply(server, 400, e);
  restart();
}

static void postReset() {
  Lock l(hostMutex);
  if (host.active()) return reply(server, 409, "cancel the print first");
  if (PIN_PRINTER_RESET >= 0) {
    digitalWrite(PIN_PRINTER_RESET, HIGH); delay(50); digitalWrite(PIN_PRINTER_RESET, LOW);
  }
  host.printerWasReset();
  reply(server, 200);
}

static void postWifi() {
  const String ssid = server.arg("ssid");
  if (ssid.isEmpty()) return reply(server, 400, "ssid is empty");
  { Lock l(hostMutex); if (host.active()) return reply(server, 409, "a print is running"); }
  prefs.putString("ssid", ssid);
  prefs.putString("pass", server.arg("password"));
  restart();
}

// ------------------------------------------------------------------- setup ---
static void startWifi() {
  const String ssid = prefs.getString("ssid", "");
  WiFi.setHostname("ender3");
  if (!ssid.isEmpty()) {
    WiFi.mode(WIFI_STA);
    WiFi.setSleep(false);
    WiFi.setAutoReconnect(true);
    WiFi.begin(ssid.c_str(), prefs.getString("pass", "").c_str());
    for (int i = 0; i < 40 && WiFi.status() != WL_CONNECTED; i++) delay(500);
    if (WiFi.status() == WL_CONNECTED) {
      Serial.printf("WiFi: http://%s/ or http://ender3.local/\n", WiFi.localIP().toString().c_str());
      return;
    }
    Serial.println("WiFi: cannot connect, opening the setup network");
    WiFi.disconnect();
  }
  WiFi.mode(WIFI_AP);
  WiFi.softAP("Ender3-Setup", SETUP_WIFI_PASSWORD);
  Serial.printf("WiFi: join \"Ender3-Setup\" (password " SETUP_WIFI_PASSWORD "), open http://%s/\n",
                WiFi.softAPIP().toString().c_str());
}

void setup() {
  if (PIN_PRINTER_RESET >= 0) { digitalWrite(PIN_PRINTER_RESET, LOW); pinMode(PIN_PRINTER_RESET, OUTPUT); }
#ifdef PIN_LOG_TX
  Serial.begin(115200, SERIAL_8N1, -1, PIN_LOG_TX);  // GPIO 3 belongs to the printer
#else
  Serial.begin(115200);
#endif
#ifdef PIN_FLASH_LED
  pinMode(PIN_FLASH_LED, OUTPUT); digitalWrite(PIN_FLASH_LED, LOW);
#endif
  storageBegin();

  prefs.begin("bridge");
  authBegin();
  Serial.printf("\nStorage: %s\n", storageName());

  cameraOk = cameraBegin();
  startWifi();

#if defined(PIN_LOG_TX) && PIN_LOG_TX == PIN_PRINTER_TX
  Serial.flush();
  Serial.end();                                      // from here on the pin belongs to the printer
#endif
  Serial1.setRxBufferSize(2048);
  Serial1.begin(PRINTER_BAUD, SERIAL_8N1, PIN_PRINTER_RX, PIN_PRINTER_TX);
  host.write = [](const std::string& s) { Serial1.write((const uint8_t*)s.data(), s.size()); };
  host.readLine = readJobLine;
  host.log = addLog;
  xTaskCreatePinnedToCore(printerTask, "printer", 8192, nullptr, 5, nullptr, 1);

  if (MDNS.begin("ender3")) {
    MDNS.addService("http", "tcp", 80);
    MDNS.addService("webdav", "tcp", 81);
  }

  server.on("/", HTTP_GET, [] {
    server.sendHeader("ETag", WEB_APP_ETAG);
    server.sendHeader("Cache-Control", "no-cache");
    server.sendHeader("X-Frame-Options", "DENY");
    if (server.header("If-None-Match") == WEB_APP_ETAG) return server.send(304);
    server.sendHeader("Content-Encoding", "gzip");
    server.send_P(200, "text/html; charset=utf-8", (const char*)kWebApp, sizeof kWebApp);
  });
  // Shown by the slicer as "Mismatched type of print host: ..."
  server.on("/api/version", HTTP_GET, [] { sendJson(server, 200, "{\"api\":\"0.1\",\"text\":\"add :81 to the address\"}"); });
  server.on("/api/session", HTTP_GET, getSession);
  server.on("/api/setup", HTTP_POST, postSetup);
  server.on("/api/login", HTTP_POST, postLogin);
  server.on("/api/logout", HTTP_POST, [] { if (!trusted(server)) return reply(server, 403, "not allowed"); server.sendHeader("Set-Cookie", authCookie(false)); reply(server, 200); });
  server.on("/api/update", HTTP_POST, updateDone, updateData);
  route("/api/password", HTTP_POST, postPassword);
  route("/api/info", HTTP_GET, getInfo);
  route("/api/history", HTTP_GET, getHistory);
  route("/api/log", HTTP_GET, getLog);
  route("/api/presets", HTTP_POST, postPresets);
  route("/api/wifi/scan", HTTP_GET, getScan);
  route("/api/restart", HTTP_POST, postRestart);
  route("/api/jog", HTTP_POST, postJog);
  route("/api/filament", HTTP_POST, postFilament);
  route("/api/level", HTTP_POST, postLevel);
  route("/api/level/done", HTTP_POST, [] { Lock l(hostMutex); result(host.levelDone()); });
  route("/api/status", HTTP_GET, getStatus);
  route("/api/camera.jpg", HTTP_GET, [] { cameraSend(server); });
  route("/api/print", HTTP_POST, [] { result(startJob(path::normalize(server.arg("path").c_str()))); });
  route("/api/pause", HTTP_POST, [] { Lock l(hostMutex); result(host.pause()); });
  route("/api/resume", HTTP_POST, [] { Lock l(hostMutex); result(host.resume()); });
  route("/api/cancel", HTTP_POST, [] { Lock l(hostMutex); result(host.cancel()); });
  route("/api/continue", HTTP_POST, [] { Lock l(hostMutex); host.continueWait(); reply(server, 200); });
  route("/api/command", HTTP_POST, postCommand);
  route("/api/estop", HTTP_POST, [] { Lock l(hostMutex); host.emergencyStop(); reply(server, 200); });
  route("/api/reset", HTTP_POST, postReset);
  route("/api/wifi", HTTP_POST, postWifi);
  server.onNotFound([] { reply(server, 404, "not found"); });
  static const char* headers[] = {"Origin", "Cookie", "X-Api-Key"};
  server.collectHeaders(headers, 3);
  server.begin();
  filesBegin();
}

void loop() {
  server.poll();
  delay(1);
}
