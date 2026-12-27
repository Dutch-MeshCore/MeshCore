#pragma once

// Ported from agessaman/MeshCore (https://github.com/agessaman/MeshCore),
// branch observer-firmware-dev, commit 28a57bb2, MIT license.

#include <stddef.h>
#include <stdint.h>
#include <string.h>

// Decides per request whether the settings page answers. Accepted: every IP address and every local
// name, with any port. The node cannot know its forwarded address or the names its network gives it.
namespace WebConfigRequest {

enum class Outcome : uint8_t { Allow, RedirectHome, WrongHost, WrongOrigin };

// ASCII case-insensitive strncmp == 0. strings.h is not a standard C++ header.
inline bool samePrefix(const char* a, const char* b, size_t n) {
  for (size_t i = 0; i < n; ++i) {
    char x = a[i], y = b[i];
    if (x >= 'A' && x <= 'Z') x += 'a' - 'A';
    if (y >= 'A' && y <= 'Z') y += 'a' - 'A';
    if (x != y) return false;
    if (!x) break;
  }
  return true;
}

// Null when the header is missing, empty or there more than once.
template <class Headers>
const char* uniqueHeader(const Headers& headers, const char* name) {
  const char* result = nullptr;
  for (const auto& header : headers) {
    const char* key = header.name().c_str();
    if (!samePrefix(key, name, strlen(name) + 1)) continue;
    const char* value = header.value().c_str();
    if (result || !value || !*value || header.value().length() != strlen(value)) return nullptr;
    result = value;
  }
  return result;
}

inline bool isDigit(char c) { return c >= '0' && c <= '9'; }

inline bool isLetterOrDigit(char c) { return isDigit(c) || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'); }

// Nothing, or `:` with 1 to 5 digits.
inline bool isPortSuffix(const char* s) {
  if (!*s) return true;
  if (*s++ != ':') return false;
  size_t n = 0;
  while (isDigit(s[n])) ++n;
  return n >= 1 && n <= 5 && !s[n];
}

// Four numbers of 0 to 255 with dots between them.
inline bool isIPv4(const char* s, size_t n) {
  int parts = 0, digits = 0, value = 0;
  for (size_t i = 0; i <= n; ++i) {
    if (i == n || s[i] == '.') {
      if (!digits || value > 255) return false;
      ++parts;
      digits = value = 0;
    } else {
      if (!isDigit(s[i]) || ++digits > 3) return false;
      value = value * 10 + (s[i] - '0');
    }
  }
  return parts == 4;
}

// For a Host header: an IP address, a name without a dot or a name with a local suffix.
inline bool isLocalHost(const char* host) {
  if (!host || !*host) return false;

  if (*host == '[') {
    const char* p = host + 1;
    while (*p && (isLetterOrDigit(*p) || strchr(":.%_-", *p))) ++p;
    return p > host + 1 && *p == ']' && isPortSuffix(p + 1);
  }

  size_t n = 0;
  while (isLetterOrDigit(host[n]) || host[n] == '-' || host[n] == '_' || host[n] == '.') ++n;
  if (!isPortSuffix(host + n)) return false;
  if (n && host[n - 1] == '.') --n;
  if (!n) return false;
  if (isIPv4(host, n) || !memchr(host, '.', n)) return true;

  static const char* const suffixes[] = {".local",    ".lan",         ".home",     ".home.arpa",
                                         ".internal", ".localdomain", ".fritz.box"};
  for (const char* suffix : suffixes) {
    const size_t len = strlen(suffix);
    if (n > len && samePrefix(host + n - len, suffix, len)) return true;
  }
  return false;
}

// The page's own Origin: http or https, then exactly the text of Host.
inline bool originMatches(const char* origin, const char* host) {
  if (!origin || !host || !*host) return false;
  if (samePrefix(origin, "http://", 7))
    origin += 7;
  else if (samePrefix(origin, "https://", 8))
    origin += 8;
  else
    return false;
  return samePrefix(origin, host, strlen(host) + 1);
}

// `path`: without the query. A request without an Origin header passes: scripts send none.
template <class Headers>
Outcome check(const Headers& headers, bool get, const char* path) {
  const char* host = uniqueHeader(headers, "Host");
  // The library gives the route "/" every path that starts with "//" too.
  const bool page = !strcmp(path, "/") || !strncmp(path, "//", 2);
  if (!isLocalHost(host)) {
    if (!strncmp(path, "/api/", 5)) return Outcome::WrongHost;
    if (page) return get ? Outcome::RedirectHome : Outcome::WrongHost;
    return Outcome::Allow;  // among them the captive portal checks of phones
  }
  if (get) return Outcome::Allow;
  for (const auto& header : headers) {
    if (!samePrefix(header.name().c_str(), "Origin", 7)) continue;
    // Null when empty or double.
    return originMatches(uniqueHeader(headers, "Origin"), host) ? Outcome::Allow : Outcome::WrongOrigin;
  }
  return Outcome::Allow;
}

}  // namespace WebConfigRequest
