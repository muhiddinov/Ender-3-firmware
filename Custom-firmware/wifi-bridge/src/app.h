#pragma once
#include <Arduino.h>
#include <FS.h>
#include <WebServer.h>
#include <PrinterHost.h>
#include <string>
#include "board_config.h"

// Drops connections that send nothing (browsers open spare ones), so that
// they cannot hold up a STOP request for the library's default 5 seconds.
class QuickServer : public WebServer {
public:
  using WebServer::WebServer;
  void poll() {
    if (_currentStatus == HC_WAIT_READ && !client().available() && millis() - _statusChange > 300) client().stop();
    handleClient();
  }
};

struct Mutex {
  SemaphoreHandle_t h = xSemaphoreCreateRecursiveMutex();
};
struct Lock {
  explicit Lock(Mutex& m) : h(m.h) { xSemaphoreTakeRecursive(h, portMAX_DELAY); }
  ~Lock() { xSemaphoreGiveRecursive(h); }
  Lock(const Lock&) = delete;
  SemaphoreHandle_t h;
};

extern PrinterHost host;
extern Mutex hostMutex;      // guards host and the job; held only briefly
extern Mutex storageMutex;   // guards renaming, deleting and opening jobs. Take it BEFORE hostMutex
extern fs::FS* storage;

bool storageBegin();
bool storageReady();
const char* storageName();   // "sd", "flash", "none" or "ejected"
bool storagePoll();          // call often; true when a card has just been mounted
const char* storageEject();  // nullptr on success, otherwise the reason

bool closeJob();             // hold hostMutex. False while printing
uint64_t freeBytes();

bool startJob(const std::string& path);
bool jobUses(const std::string& path);      // is the running job this file or inside this folder?

void sendJson(WebServer& s, int code, const String& body);
void reply(WebServer& s, int code, const char* error = nullptr);
bool trusted(WebServer& s);  // false for requests made by foreign web pages
bool authorized(WebServer& s);  // trusted and logged in
bool allowed(WebServer& s);  // the same, and answers 403 or 401
void allowOrigin(WebServer& s);  // lets the page on port 80 read answers from port 81

enum class Login { Ok, Wrong, Wait };
void authBegin();            // after storageBegin()
bool authConfigured();       // false until the first visitor has chosen a password
bool authSet(const String& password);          // logs every device out
Login authLogin(const String& password);
String authCookie(bool in);  // value for Set-Cookie

void filesBegin();           // port 81: file API and WebDAV, in its own task
bool cameraBegin();
void cameraSend(WebServer& s);
