// Port 81: file API for the web app plus WebDAV (the card as a network folder).
#include "app.h"
#include <ArduinoJson.h>
#include <PathUtil.h>
#include <time.h>

static QuickServer server(81);
static const char* const kPart = "/.upload";       // hidden: normalize() refuses names with a leading dot

// ------------------------------------------------------- shared operations ---
struct Result { int code; const char* error; };    // error == nullptr means success

static Result removeTree(const std::string& p, int depth = 0) {
  if (depth > 8) return {409, "folders are nested too deeply"};
  File f = storage->open(p.c_str());
  if (!f) return {404, "no such file"};
  if (!f.isDirectory()) {
    f.close();
    if (!storage->remove(p.c_str())) return {500, "cannot delete"};
    return {200, nullptr};
  }
  for (;;) {                                       // reopen each time: the listing changes as we delete
    File dir = storage->open(p.c_str());
    File e = dir.openNextFile();
    if (!e) break;
    const std::string child = p + "/" + path::base(e.name());
    e.close(); dir.close();
    const Result r = removeTree(child, depth + 1);
    if (r.error) return r;
  }
  f.close();
  if (!storage->rmdir(p.c_str())) return {500, "cannot delete the folder"};
  return {200, nullptr};
}

static bool isDir(const std::string& p) {
  File f = storage->open(p.c_str());
  return f && f.isDirectory();
}

static Result removePath(const std::string& p) {
  if (p.empty() || p == "/") return {400, "bad path"};
  Lock s(storageMutex);
  if (jobUses(p)) return {409, "it is being printed"};
  return removeTree(p);
}

static Result makeDir(const std::string& p) {
  if (p.empty() || p == "/") return {400, "bad path"};
  Lock s(storageMutex);
  if (storage->exists(p.c_str())) return {405, "already exists"};
  if (!isDir(path::parent(p))) return {409, "the parent folder does not exist"};
  if (!storage->mkdir(p.c_str())) return {500, "cannot create the folder"};
  return {201, nullptr};
}

static Result movePath(const std::string& from, const std::string& to, bool overwrite) {
  if (from.empty() || to.empty() || from == "/" || to == "/") return {400, "bad path"};
  Lock s(storageMutex);
  if (!storage->exists(from.c_str())) return {404, "no such file"};
  if (from == to) return {200, nullptr};
  if (jobUses(from) || jobUses(to)) return {409, "it is being printed"};
  if (!isDir(path::parent(to))) return {409, "the target folder does not exist"};
  const bool sameName = path::contains(from, to) && path::contains(to, from);   // only letter case differs
  if (path::contains(from, to) && !sameName) return {409, "cannot move a folder into itself"};
  if (path::contains(to, from) && !sameName) return {409, "cannot replace a parent folder"};
  bool replaced = false;
  if (!sameName && storage->exists(to.c_str())) {
    if (!overwrite) return {412, "the target already exists"};
    const Result r = removeTree(to);
    if (r.error) return r;
    replaced = true;
  }
  if (!storage->rename(from.c_str(), to.c_str())) return {500, "cannot move"};
  return {replaced ? 204 : 201, nullptr};
}

// Receives into a hidden file, so that a broken transfer never replaces a good file.
static struct Incoming {
  File f;
  std::string target;
  Result result{400, "no file"};
  size_t got = 0;

  void fail(int code, const char* why) {
    result = {code, why};
    if (f) { f.close(); storage->remove(kPart); }
  }
  void start(const std::string& to, uint64_t size) {
    target = to; got = 0; result = {0, nullptr};
    if (!storageReady()) return fail(503, "no SD card");
    if (to.empty() || to == "/") return fail(400, "bad file name");
    if (isDir(to)) return fail(409, "a folder has this name");
    if (!isDir(path::parent(to))) return fail(409, "the folder does not exist");
    if (size + 65536 > freeBytes()) return fail(507, "not enough storage");
    f = storage->open(kPart, FILE_WRITE);
    if (!f) fail(500, "cannot write to storage");
  }
  void data(const uint8_t* b, size_t n) {
    if (!f) return;
    if (f.write(b, n) != n) return fail(507, "write failed");
    got += n;
  }
  void finish() {
    if (!f) return;
    f.close();
    save();
  }
  void save() {                                    // the received file gets its real name
    Lock s(storageMutex);
    if (jobUses(target)) { storage->remove(kPart); return fail(409, "it is being printed"); }
    const bool existed = storage->exists(target.c_str());
    if (existed) storage->remove(target.c_str());
    if (!storage->rename(kPart, target.c_str())) { storage->remove(kPart); return fail(500, "cannot save the file"); }
    result = {existed ? 204 : 201, nullptr};
  }
  Result take() { const Result r = result; result = {400, "no file"}; return r; }
} incoming;

static bool sendFile(const std::string& p, bool attachment) {
  File f = storage->open(p.c_str());
  if (!f || f.isDirectory()) return false;
  allowOrigin(server);
  if (attachment) server.sendHeader("Content-Disposition", ("attachment; filename*=UTF-8''" + path::percentEncode(path::base(p))).c_str());
  if (server.method() == HTTP_HEAD) {
    server.setContentLength(f.size());
    server.send(200, "application/octet-stream", "");
  }
  else server.streamFile(f, "application/octet-stream");
  return true;
}

// ---------------------------------------------------------------- JSON API ---
static std::string argPath(const char* name) { return path::normalize(server.arg(name).c_str()); }

static void replyJson(const Result& r) { reply(server, r.error ? r.code : 200, r.error); }

static void apiList() {
  const std::string p = argPath("path");
  File dir = storage->open(p.empty() ? "/" : p.c_str());
  if (p.empty() || !dir || !dir.isDirectory()) return reply(server, 404, "no such folder");
  JsonDocument d;
  d["path"] = p;
  d["free"] = freeBytes();
  JsonArray a = d["files"].to<JsonArray>();
  for (File f = dir.openNextFile(); f; f = dir.openNextFile()) {
    const std::string n = path::base(f.name());
    if (n.empty() || n[0] == '.') continue;
    JsonObject o = a.add<JsonObject>();
    o["name"] = n; o["dir"] = f.isDirectory(); o["size"] = f.isDirectory() ? 0 : f.size();
  }
  String s; serializeJson(d, s);
  sendJson(server, 200, s);
}

static void apiUploadData() {
  static std::string dir;
  HTTPUpload& u = server.upload();
  if (u.status == UPLOAD_FILE_START) {
    if (!authorized(server)) return incoming.fail(401, "login required");
    dir = argPath("path");
    std::string name = u.filename.c_str();
    name = name.substr(name.find_last_of("/\\") + 1);
    const int size = server.clientContentLength();
    incoming.start(dir.empty() || name.empty() ? "" : path::normalize(dir + "/" + name), size > 0 ? size : 0);
  }
  else if (u.status == UPLOAD_FILE_WRITE) incoming.data(u.buf, u.currentSize);
  else if (u.status == UPLOAD_FILE_END) incoming.finish();
  else incoming.fail(400, "upload aborted");
}

static void apiUploadDone() {
  const Result r = incoming.take();
  if (!allowed(server)) return;
  if (r.error) return replyJson(r);
  if (server.arg("print") == "true" && !startJob(incoming.target))
    return reply(server, 409, "the file is saved, but the print could not start");
  JsonDocument d;
  d["ok"] = true; d["path"] = incoming.target;
  String s; serializeJson(d, s);
  sendJson(server, 201, s);
}

// --------------------------------------------------------------- OctoPrint ---
// The part of OctoPrint's API that slicers use to send a file (Creality Print: "Octo/Klipper").
static std::string octoName;

static void octoUploadData() {
  HTTPUpload& u = server.upload();
  if (u.status == UPLOAD_FILE_START) {
    octoName = "";
    if (!authorized(server)) return incoming.fail(401, "login required");
    std::string name = u.filename.c_str();
    name = name.substr(name.find_last_of("/\\") + 1);
    const int size = server.clientContentLength();
    incoming.start(name.empty() ? "" : path::normalize("/" + name), size > 0 ? size : 0);
    if (!incoming.result.error) octoName = name;
  }
  else if (u.status == UPLOAD_FILE_WRITE) incoming.data(u.buf, u.currentSize);
  else if (u.status == UPLOAD_FILE_END) { if (incoming.f) incoming.f.close(); }   // saved below, once the folder is known
  else incoming.fail(400, "upload aborted");
}

static void octoUploadDone() {
  if (!incoming.result.error && !octoName.empty()) {
    const std::string dir = path::normalize(("/" + server.arg("path")).c_str());
    const std::string to = dir.empty() ? "" : path::normalize(dir + "/" + octoName);
    if (!to.empty() && dir != "/") makeDir(dir);
    if (to.empty() || !isDir(dir) || isDir(to)) { storage->remove(kPart); incoming.fail(409, "bad path"); }
    else { incoming.target = to; incoming.save(); }
  }
  octoName = "";
  const Result r = incoming.take();
  if (!allowed(server)) return;
  if (r.error) return replyJson(r);
  if (server.arg("print") == "true" && !startJob(incoming.target))
    return reply(server, 409, "the file is saved, but the print could not start");
  JsonDocument d;
  d["done"] = true;
  JsonObject f = d["files"]["local"].to<JsonObject>();
  f["name"] = path::base(incoming.target); f["path"] = incoming.target.substr(1); f["origin"] = "local";
  String s; serializeJson(d, s);
  sendJson(server, 201, s);
}

// ------------------------------------------------------------------ WebDAV ---
static String httpDate(time_t t) {
  char b[40]; struct tm g;
  gmtime_r(&t, &g);
  strftime(b, sizeof b, "%a, %d %b %Y %H:%M:%S GMT", &g);
  return b;
}

static void davEntry(const std::string& p, File& f) {
  const bool dir = f.isDirectory();
  std::string href = path::percentEncode(p);
  if (dir && p != "/") href += "/";
  String x = "<D:response><D:href>";
  x += href.c_str();
  x += "</D:href><D:propstat><D:prop><D:displayname>";
  x += path::xmlEscape(path::base(p)).c_str();
  x += "</D:displayname><D:getlastmodified>" + httpDate(f.getLastWrite()) + "</D:getlastmodified>";
  if (dir) x += "<D:resourcetype><D:collection/></D:resourcetype>";
  else x += "<D:resourcetype/><D:getcontentlength>" + String((unsigned long)f.size()) + "</D:getcontentlength>";
  x += "</D:prop><D:status>HTTP/1.1 200 OK</D:status></D:propstat></D:response>";
  server.sendContent(x);
}

static void davPropfind(const std::string& p) {
  File f = p.empty() ? File() : storage->open(p.c_str());
  if (!f) return server.send(404, "text/plain", "not found");
  server.setContentLength(CONTENT_LENGTH_UNKNOWN);
  server.send(207, "application/xml; charset=utf-8", "<?xml version=\"1.0\" encoding=\"utf-8\"?><D:multistatus xmlns:D=\"DAV:\">");
  davEntry(p, f);
  if (f.isDirectory() && server.header("Depth") != "0") {
    for (File e = f.openNextFile(); e; e = f.openNextFile()) {
      const std::string n = path::base(e.name());
      if (n.empty() || n[0] == '.') continue;
      davEntry(p == "/" ? "/" + n : p + "/" + n, e);
    }
  }
  server.sendContent("</D:multistatus>");
  server.sendContent("");
}

static void davStatus(const Result& r) { server.send(r.code, "text/plain", r.error ? r.error : ""); }

class DavHandler : public RequestHandler {
  bool canHandle(WebServer&, HTTPMethod, const String& uri) override { return !uri.startsWith("/api/"); }
  bool canRaw(WebServer& s, const String& uri) override { return s.method() == HTTP_PUT && !uri.startsWith("/api/"); }

  void raw(WebServer& s, const String& uri, HTTPRaw& r) override {
    if (r.status == RAW_START) {
      if (!authorized(s)) incoming.fail(401, "login required");
      else if (s.header("Content-Length").isEmpty()) incoming.fail(411, "Content-Length is required");
      else incoming.start(path::fromUrl(uri.c_str()), s.clientContentLength());
    }
    else if (r.status == RAW_WRITE) incoming.data(r.buf, r.currentSize);
    else if (r.status == RAW_END) incoming.finish();
    else incoming.fail(400, "upload aborted");
  }

  bool handle(WebServer& s, HTTPMethod m, const String& uri) override {
    const Result put = m == HTTP_PUT ? incoming.take() : Result{0, nullptr};
    // The library leaves the body of these requests unread; closing then would reset the connection
    if (m != HTTP_PUT && m != HTTP_DELETE && m != HTTP_POST) {
      int left = min(s.header("Content-Length").toInt(), 16384L);
      uint8_t b[128];
      while (left > 0) {
        const int n = s.client().readBytes(b, min(left, (int)sizeof b));
        if (n <= 0) break;
        left -= n;
      }
    }
    if (m == HTTP_GET && uri == "/") {               // a slicer or a person opened port 81 in a browser
      String h = s.hostHeader();
      if (h.indexOf(':') > 0) h.remove(h.indexOf(':'));
      s.sendHeader("Location", "http://" + h + "/");
      s.send(302);
      return true;
    }
    if (!authorized(s)) {
      if (trusted(s)) s.sendHeader("WWW-Authenticate", "Basic realm=\"Ender-3\"");
      s.send(trusted(s) ? 401 : 403, "text/plain", "login required");
      return true;
    }
    if (m != HTTP_OPTIONS && !storageReady()) { s.send(503, "text/plain", "no SD card"); return true; }
    const std::string p = path::fromUrl(uri.c_str());
    switch (m) {
      case HTTP_OPTIONS:
        s.sendHeader("DAV", "1, 2");
        s.sendHeader("MS-Author-Via", "DAV");
        s.sendHeader("Allow", "OPTIONS, GET, HEAD, PUT, DELETE, PROPFIND, PROPPATCH, MKCOL, MOVE, LOCK, UNLOCK");
        s.send(200);
        break;
      case HTTP_PROPFIND: davPropfind(p); break;
      case HTTP_GET:
      case HTTP_HEAD:
        if (p.empty() || !sendFile(p, false)) s.send(404, "text/plain", "not found");
        break;
      case HTTP_PUT:    davStatus(put); break;
      case HTTP_DELETE: { Result r = removePath(p); if (!r.error) r.code = 204; davStatus(r); break; }
      case HTTP_MKCOL:  davStatus(makeDir(p)); break;
      case HTTP_MOVE:   davStatus(movePath(p, path::fromUrl(s.header("Destination").c_str()), s.header("Overwrite") != "F")); break;
      // Windows and macOS refuse to write without locks and property updates, so agree to both
      case HTTP_LOCK:
        s.sendHeader("Lock-Token", "<opaquelocktoken:ender3>");
        s.send(200, "application/xml; charset=utf-8",
          "<?xml version=\"1.0\" encoding=\"utf-8\"?><D:prop xmlns:D=\"DAV:\"><D:lockdiscovery><D:activelock>"
          "<D:locktype><D:write/></D:locktype><D:lockscope><D:exclusive/></D:lockscope><D:depth>0</D:depth>"
          "<D:timeout>Second-3600</D:timeout><D:locktoken><D:href>opaquelocktoken:ender3</D:href></D:locktoken>"
          "</D:activelock></D:lockdiscovery></D:prop>");
        break;
      case HTTP_UNLOCK: s.send(204); break;
      case HTTP_PROPPATCH:
        s.send(207, "application/xml; charset=utf-8",
          String("<?xml version=\"1.0\" encoding=\"utf-8\"?><D:multistatus xmlns:D=\"DAV:\"><D:response><D:href>") +
          path::percentEncode(p).c_str() + "</D:href><D:propstat><D:prop/><D:status>HTTP/1.1 200 OK</D:status>"
          "</D:propstat></D:response></D:multistatus>");
        break;
      default: s.send(501, "text/plain", "not supported");
    }
    return true;
  }
};

// ------------------------------------------------------------------- setup ---
static void route(const char* uri, HTTPMethod m, void (*fn)()) {
  server.on(uri, m, [fn] {
    if (!allowed(server)) return;
    if (!storageReady()) return reply(server, 503, "no SD card");
    fn();
  });
}

void filesBegin() {
  storage->remove(kPart);
  static const char* headers[] = {"Origin", "Cookie", "X-Api-Key", "Content-Length", "Depth", "Destination", "Overwrite"};
  server.collectHeaders(headers, 7);

  route("/api/files", HTTP_GET, apiList);
  route("/api/files", HTTP_DELETE, [] { replyJson(removePath(argPath("path"))); });
  server.on("/api/files", HTTP_POST, apiUploadDone, apiUploadData);
  server.on("/api/files/local", HTTP_POST, octoUploadDone, octoUploadData);
  server.on("/api/files/sdcard", HTTP_POST, octoUploadDone, octoUploadData);
  server.on("/api/version", HTTP_GET, [] {
    if (allowed(server)) sendJson(server, 200, "{\"api\":\"0.1\",\"server\":\"1.10.0\",\"text\":\"OctoPrint (Ender-3 ESP32)\"}");
  });
  route("/api/mkdir", HTTP_POST, [] { replyJson(makeDir(argPath("path"))); });
  route("/api/eject", HTTP_POST, [] { const char* e = storageEject(); reply(server, e ? 409 : 200, e); });
  route("/api/move", HTTP_POST, [] { replyJson(movePath(argPath("from"), argPath("to"), false)); });
  route("/api/download", HTTP_GET, [] {
    const std::string p = argPath("path");
    if (p.empty() || !sendFile(p, true)) reply(server, 404, "no such file");
  });
  server.addHandler(new DavHandler());
  server.onNotFound([] {
    if (server.method() == HTTP_OPTIONS && trusted(server)) {   // CORS preflight from the page on port 80
      allowOrigin(server);
      server.sendHeader("Access-Control-Allow-Headers", "X-Api-Key");   // added by the slicer's built-in browser
      server.sendHeader("Access-Control-Allow-Methods", "GET, POST, DELETE");
      return server.send(204);
    }
    reply(server, 404, "not found");
  });
  server.begin();
  xTaskCreatePinnedToCore([](void*) { for (;;) { server.poll(); if (storagePoll()) storage->remove(kPart); delay(1); } }, "files", 12288, nullptr, 1, nullptr, 0);
}
