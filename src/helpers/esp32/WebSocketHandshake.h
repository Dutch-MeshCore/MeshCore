// From Elektr0Vodka/meshcomod, commit d07ed8d7, MIT license
#pragma once

// Reads the HTTP request that opens a connection to the companion WebSocket
// port and decides what that connection may do. Standard C++ only, so the
// native tests can run it.

#include <stddef.h>
#include <stdint.h>
#include <string.h>

struct WsRequest {
  bool complete;       // the empty line was found
  bool valid;          // GET, HTTP/1.1, no header repeated that must be unique, no folded line,
                       // no blanks between the name and the colon of a Sec-WebSocket-Protocol
  bool upgrade;        // has a Sec-WebSocket-Key
  bool offers_browser; // some Sec-WebSocket-Protocol value contains meshcore-companion-v1
  bool exact_protocol; // exactly one such header with exactly that value
  char key[129], version[4], host[64], origin[80], ticket[33];
};

enum class WsVerdict : uint8_t { InfoPage, Legacy, Browser, Unauthorized };

namespace WebSocketHandshake {

constexpr char BrowserProtocol[] = "meshcore-companion-v1";

inline bool isBlank(char c) {
  return c == ' ' || c == '\t';
}

// ASCII case-insensitive. `name` must be lower case. strings.h is not a standard C++ header.
inline bool nameIs(const char* s, size_t n, const char* name) {
  if (n != strlen(name)) return false;
  for (size_t i = 0; i < n; ++i) {
    char c = s[i];
    if (c >= 'A' && c <= 'Z') c += 'a' - 'A';
    if (c != name[i]) return false;
  }
  return true;
}

inline bool contains(const char* s, size_t n, const char* word) {
  const size_t len = strlen(word);
  for (size_t i = 0; i + len <= n; ++i) {
    if (!memcmp(s + i, word, len)) return true;
  }
  return false;
}

// Leaves `field` empty when the value does not fit, so a cut value can never pass a check.
template <size_t N> void storeField(char (&field)[N], const char* value, size_t n) {
  if (n >= N || memchr(value, '\0', n)) return;
  memcpy(field, value, n);
  field[n] = '\0';
}

// True for "GET <target> HTTP/1.1". Takes the ticket from the target.
inline bool requestLine(const char* s, size_t n, WsRequest& out) {
  if (n <= 13 || memcmp(s, "GET ", 4) || memcmp(s + n - 9, " HTTP/1.1", 9)) return false;
  const char* target = s + 4;
  const size_t len = n - 13;
  if (memchr(target, ' ', len)) return false;

  static const char path[] = "/companion?t=";
  const size_t path_len = sizeof(path) - 1;
  if (len != path_len + 32 || memcmp(target, path, path_len)) return true;
  for (size_t i = path_len; i < len; ++i) {
    if (!target[i] || !strchr("0123456789abcdefABCDEF", target[i])) return true;
  }
  storeField(out.ticket, target + path_len, 32);
  return true;
}

} // namespace WebSocketHandshake

// Reads at most `len` bytes. Nothing but `complete == false` comes out of half a request.
inline void wsParseRequest(const char* text, size_t len, WsRequest& out) {
  using namespace WebSocketHandshake;
  memset(&out, 0, sizeof(out));

  size_t end = 0; // just past the last header line
  for (size_t i = 0; i + 4 <= len; ++i) {
    if (!memcmp(text + i, "\r\n\r\n", 4)) {
      end = i + 2;
      break;
    }
  }
  if (!end) return;
  out.complete = true;

  unsigned keys = 0, versions = 0, hosts = 0, origins = 0, protocols = 0;
  bool first = true, folded = false, in_protocol = false, odd_protocol = false;
  for (size_t pos = 0; pos < end;) {
    const char* line = text + pos;
    // Always found: the byte before `end` is a line feed.
    size_t n = static_cast<const char*>(memchr(line, '\n', end - pos)) - line;
    pos += n + 1;
    if (n && line[n - 1] == '\r') --n;

    if (first) {
      first = false;
      out.valid = requestLine(line, n, out);
      continue;
    }
    if (n && isBlank(line[0])) { // continues the header above, whose value was therefore cut
      folded = true;
      if (in_protocol) {
        out.exact_protocol = false;
        if (contains(line, n, BrowserProtocol)) out.offers_browser = true;
      }
      continue;
    }

    in_protocol = false;
    const char* colon = static_cast<const char*>(memchr(line, ':', n));
    if (!colon) continue;
    size_t name_len = colon - line;
    const char* value = colon + 1;
    size_t value_len = n - name_len - 1;
    while (value_len && isBlank(value[0])) {
      ++value;
      --value_len;
    }
    while (value_len && isBlank(value[value_len - 1])) --value_len;

    if (nameIs(line, name_len, "sec-websocket-key")) {
      // Ends at the first NUL or CR, as it always has for the other clients.
      size_t key_len = 0;
      while (key_len < value_len && value[key_len] != '\0' && value[key_len] != '\r') ++key_len;
      while (key_len && isBlank(value[key_len - 1])) --key_len;
      if (++keys == 1) storeField(out.key, value, key_len);
    } else if (nameIs(line, name_len, "sec-websocket-version")) {
      if (++versions == 1) storeField(out.version, value, value_len);
    } else if (nameIs(line, name_len, "host")) {
      if (++hosts == 1) storeField(out.host, value, value_len);
    } else if (nameIs(line, name_len, "origin")) {
      if (++origins == 1) storeField(out.origin, value, value_len);
    } else {
      // The one name that is also found with blanks before the colon: who offers the browser protocol in an odd
      // way must not pass as another client.
      const size_t full_len = name_len;
      while (name_len && isBlank(line[name_len - 1])) --name_len;
      if (!nameIs(line, name_len, "sec-websocket-protocol")) continue;
      if (name_len != full_len) odd_protocol = true;
      in_protocol = true;
      if (contains(value, value_len, BrowserProtocol)) out.offers_browser = true;
      out.exact_protocol = ++protocols == 1 && !odd_protocol && value_len == strlen(BrowserProtocol) &&
                           !memcmp(value, BrowserProtocol, value_len);
    }
  }

  out.upgrade = out.key[0] != '\0';
  if (folded || odd_protocol || keys > 1 || versions > 1 || hosts > 1 || origins > 1) out.valid = false;
}

// `gate_ok` is called at most once, and only when everything else is right.
template <class Gate>
WsVerdict wsDecide(const WsRequest& r, bool require_ticket, bool web_build, Gate gate_ok) {
  if (!r.upgrade) return WsVerdict::InfoPage;
  if (!web_build) return WsVerdict::Legacy;
  // `valid` does not matter here: any request with a key has always been a client.
  if (!r.offers_browser) return require_ticket ? WsVerdict::Unauthorized : WsVerdict::Legacy;
  const bool right = r.valid && r.exact_protocol && !strcmp(r.version, "13") && r.host[0] && r.origin[0] &&
                     r.ticket[0];
  return right && gate_ok() ? WsVerdict::Browser : WsVerdict::Unauthorized;
}
