// One password for everything: the web app keeps a cookie, WebDAV and scripts use
// HTTP Basic (any user name), slicers put it in X-Api-Key. Only a salted hash is stored.
#include "app.h"
#include <Preferences.h>
#include <PBKDF2_HMACBuilder.h>
#include <SHA2Builder.h>
#include <mbedtls/base64.h>

static const char* const kResetFile = "/reset-password.txt";
static Mutex authMutex;                            // both servers ask, from different tasks
static Preferences store;
static String salt, hash, session, goodBasic, goodKey;
static uint32_t lastFail = 0;
static bool failed = false;

static String randomHex() {
  uint8_t b[16]; char s[33];
  esp_fill_random(b, sizeof b);
  for (int i = 0; i < 16; i++) snprintf(s + 2 * i, 3, "%02x", b[i]);
  return s;
}

static String digest(const String& password) {
  SHA256Builder sha;
  PBKDF2_HMACBuilder k(&sha, password, salt, 1000);
  k.begin();
  k.calculate();
  return k.toString();
}

void authBegin() {
  store.begin("auth");
  // Forgotten password: put this file on the card and restart
  if (storageReady() && storage->exists(kResetFile)) { store.clear(); storage->remove(kResetFile); }
  salt = store.getString("salt", ""); hash = store.getString("hash", ""); session = store.getString("session", "");
}

bool authConfigured() { Lock l(authMutex); return !hash.isEmpty() && !session.isEmpty(); }

bool authSet(const String& password) {
  if (password.length() < 6 || password.length() > 64) return false;
  Lock l(authMutex);
  salt = randomHex(); session = randomHex(); hash = digest(password); goodBasic = goodKey = "";
  return store.putString("salt", salt) && store.putString("session", session) && store.putString("hash", hash);
}

Login authLogin(const String& password) {
  Lock l(authMutex);
  if (hash.isEmpty()) return Login::Wrong;
  if (failed && millis() - lastFail < 1000) return Login::Wait;   // slows down guessing
  failed = digest(password) != hash;
  lastFail = millis();
  return failed ? Login::Wrong : Login::Ok;
}

String authCookie(bool in) {
  Lock l(authMutex);
  return "ender3=" + (in ? session : String()) + "; Path=/; HttpOnly; SameSite=Strict; Max-Age=" + (in ? "31536000" : "0");
}

static bool cookieOk(const String& c) {
  for (int i = c.indexOf("ender3="); i >= 0; i = c.indexOf("ender3=", i + 1)) {
    if (i > 0 && c[i - 1] != ' ' && c[i - 1] != ';') continue;
    const int end = c.indexOf(';', i);
    if (c.substring(i + 7, end < 0 ? c.length() : end) == session) return true;
  }
  return false;
}

bool authorized(WebServer& s) {
  if (!trusted(s) || !authConfigured()) return false;
  Lock l(authMutex);
  if (cookieOk(s.header("Cookie"))) return true;
  const String key = s.header("X-Api-Key");
  if (!key.isEmpty() && key.length() <= 64) {
    if (key == goodKey) return true;
    if (authLogin(key) != Login::Ok) return false;
    goodKey = key;
    return true;
  }
  const String h = s.header("Authorization");
  if (!h.startsWith("Basic ") || h.length() > 200) return false;
  if (h == goodBasic) return true;                 // the hash is slow, and WebDAV sends many requests
  unsigned char b[160]; size_t n = 0;
  if (mbedtls_base64_decode(b, sizeof b - 1, &n, (const unsigned char*)h.c_str() + 6, h.length() - 6)) return false;
  b[n] = 0;
  const char* colon = strchr((const char*)b, ':');
  if (!colon || authLogin(colon + 1) != Login::Ok) return false;
  goodBasic = h;
  return true;
}
