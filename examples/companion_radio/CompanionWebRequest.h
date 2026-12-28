#pragma once

// Ported from agessaman/MeshCore (https://github.com/agessaman/MeshCore),
// branch observer-firmware-dev, commit 28a57bb2, MIT license.

#include <stdint.h>
#include <stdio.h>
#include <string.h>

namespace CompanionWebRequest {
constexpr char LoginPath[] = "/api/login";
constexpr char FormType[] = "application/x-www-form-urlencoded";
constexpr char SessionPath[] = "/api/session";
constexpr char TicketPath[] = "/api/ws-ticket";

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

inline bool matches(const char* host, const char* name, unsigned port) {
  if (!name || !*name) return false;
  size_t n = strlen(name);
  if (!samePrefix(host, name, n)) return false;
  if (port == 80) return !host[n];
  char suffix[12];
  snprintf(suffix, sizeof(suffix), ":%u", port);
  return strcmp(host + n, suffix) == 0;
}

// The only request that may have a body. `multipart`: the library has seen a multipart type, also when another
// Content-Type header came after it.
inline bool isLoginForm(bool post, const char* path, const char* type, bool multipart) {
  return post && !multipart && !strcmp(path, LoginPath) && !strcmp(type, FormType);
}

// For an Accept-Encoding header: may the answer be gzip? `*` counts, `;q=0` forbids. Null, no header: no.
inline bool acceptsGzip(const char* accept) {
  bool any = false;
  while (accept && *accept) {
    accept += strspn(accept, " \t,");
    const size_t name = strcspn(accept, " \t,;");
    const size_t item = strcspn(accept, ",");
    const char* q = accept + name;
    q += strspn(q, " \t;");
    const bool weight = q < accept + item && samePrefix(q, "q=0", 3);
    // Zero, also as 0. or 0.000, but not 0.5.
    const bool refused = weight && strspn(q + 2, "0.") == strcspn(q + 2, " \t,;");
    if (name == 4 && samePrefix(accept, "gzip", 4)) return !refused;
    if (name == 1 && *accept == '*') any = !refused;
    accept += item;
  }
  return any;
}

// For an If-None-Match header. `tag` with its quotes: also found in a list, and as a weak one (W/"...").
// `*` is left out: no browser sends it for a page, and the answer is then the whole page.
inline bool matchesTag(const char* header, const char* tag) { return header && strstr(header, tag); }

// `hostname`: from the router's DNS. `local_name`: with .local. Returns 0, 401, 403 or 421.
inline int check(const char* host, const char* ip, const char* hostname, unsigned port, unsigned httpPort,
                 bool post, bool upgrade, const char* origin, const char* protocol,
                 const char* local_name = nullptr) {
  const char* name = nullptr;
  if (host && *host) {
    if (matches(host, ip, port)) name = ip;
    else if (matches(host, hostname, port)) name = hostname;
    else if (matches(host, local_name, port)) name = local_name;
  }
  if (!name) return 421;
  if (post || upgrade) {
    if (!origin || !*origin || !strcmp(origin, "null")) return upgrade ? 401 : 403;
    if (strncmp(origin, "http://", 7) || !matches(origin + 7, name, httpPort)) return upgrade ? 401 : 403;
  }
  if (upgrade && (!protocol || strcmp(protocol, "meshcore-companion-v1"))) return 401;
  return 0;
}
}
