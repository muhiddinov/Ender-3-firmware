#pragma once
// Path handling for the file server. Plain C++, tested on a PC.
#include <string>

namespace path {
std::string percentDecode(const std::string& s);   // '+' stays '+'; "" on a bad escape or NUL
std::string percentEncode(const std::string& s);   // keeps '/'
std::string xmlEscape(const std::string& s);
// Absolute path without "//" or a trailing "/". "" when it is not allowed
// ("..", characters FAT forbids, hidden names, too long).
std::string normalize(const std::string& p);
std::string fromUrl(const std::string& url);       // "http://host:81/a%20b" -> "/a b", normalized
std::string parent(const std::string& p);
std::string base(const std::string& p);
bool contains(const std::string& dir, const std::string& p);  // same path or inside it
bool isGcode(const std::string& p);
// A web page from elsewhere must not be able to use the visitor's logged-in browser
// to control the printer. host and origin are the HTTP headers, ip is our address.
bool trustedRequest(const std::string& host, const std::string& origin, const std::string& ip);
}
