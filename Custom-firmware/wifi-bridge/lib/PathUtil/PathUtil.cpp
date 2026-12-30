#include "PathUtil.h"
#include <cctype>
#include <cstdio>
#include <cstring>

namespace path {

std::string percentDecode(const std::string& s) {
  std::string o;
  for (size_t i = 0; i < s.size(); i++) {
    if (s[i] != '%') { o += s[i]; continue; }
    if (i + 2 >= s.size() || !isxdigit((unsigned char)s[i + 1]) || !isxdigit((unsigned char)s[i + 2])) return "";
    const char h[3] = {s[i + 1], s[i + 2], 0};
    unsigned v = 0;
    sscanf(h, "%x", &v);
    if (!v) return "";
    o += (char)v; i += 2;
  }
  return o;
}

std::string percentEncode(const std::string& s) {
  std::string o;
  for (unsigned char c : s) {
    if (isalnum(c) || strchr("/-_.~", c)) o += (char)c;
    else { char b[4]; snprintf(b, sizeof b, "%%%02X", c); o += b; }
  }
  return o;
}

std::string xmlEscape(const std::string& s) {
  std::string o;
  for (char c : s) {
    if (c == '&') o += "&amp;";
    else if (c == '<') o += "&lt;";
    else if (c == '>') o += "&gt;";
    else if (c == '"') o += "&quot;";
    else o += c;
  }
  return o;
}

std::string normalize(const std::string& p) {
  std::string out, seg;
  for (size_t i = 0; i <= p.size(); i++) {
    const char c = i < p.size() ? p[i] : '/';
    if (c != '/') {
      if ((unsigned char)c < 32 || c == 127 || strchr("\\:*?\"<>|", c)) return "";
      seg += c;
      continue;
    }
    if (seg.empty()) continue;
    if (seg[0] == '.' || seg.back() == '.' || seg.back() == ' ') return "";
    out += "/" + seg;
    seg.clear();
  }
  if (out.size() > 200) return "";
  return out.empty() ? "/" : out;
}

std::string fromUrl(const std::string& url) {
  std::string u = url;
  const size_t scheme = u.find("://");
  if (scheme != std::string::npos) {
    const size_t slash = u.find('/', scheme + 3);
    u = slash == std::string::npos ? "/" : u.substr(slash);
  }
  u = u.substr(0, u.find('?'));
  const std::string d = percentDecode(u);
  return d.empty() ? "" : normalize(d);
}

std::string parent(const std::string& p) {
  const size_t s = p.rfind('/');
  return s == std::string::npos || s == 0 ? "/" : p.substr(0, s);
}

std::string base(const std::string& p) { return p.substr(p.rfind('/') + 1); }

// FAT ignores letter case, so /A.gcode and /a.gcode are the same file
static std::string lower(std::string s) {
  for (char& c : s) c = (char)tolower((unsigned char)c);
  return s;
}

bool contains(const std::string& dir, const std::string& p) {
  const std::string a = lower(dir), b = lower(p);
  return a == "/" || a == b || b.rfind(a + "/", 0) == 0;
}

bool isGcode(const std::string& p) {
  const std::string l = lower(p);
  for (const char* e : {".gcode", ".gco", ".g"}) {
    const size_t n = strlen(e);
    if (l.size() > n && l.compare(l.size() - n, n, e) == 0) return true;
  }
  return false;
}

static std::string hostName(const std::string& h) { return lower(h.substr(0, h.find(':'))); }

bool trustedRequest(const std::string& host, const std::string& origin, const std::string& ip) {
  const std::string h = hostName(host);
  bool ours = h.empty() || h == ip;
  for (const char* n : {"ender3", "ender3.local", "ender3.lan", "ender3.home"}) ours = ours || h == n;
  if (!ours) return false;                       // a foreign name pointed at our address
  if (origin.empty()) return true;               // not sent by a web page
  const size_t p = origin.find("://");
  return p != std::string::npos && hostName(origin.substr(p + 3)) == h;
}

}
