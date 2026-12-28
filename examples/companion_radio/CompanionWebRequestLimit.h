// From Elektr0Vodka/meshcomod, commit d07ed8d7, MIT license
#pragma once

// Limits on an HTTP request that the library itself does not have. It keeps every query parameter, header and form
// field in its own list nodes, and does that before any of our checks run. So this looks at the bytes first. Standard
// C++ only.

#include <stddef.h>
#include <stdint.h>

class CompanionWebRequestLimit {
public:
  static constexpr size_t MaxFirstLine = 128;     // with its \r. No route takes a query.
  static constexpr int MaxHeaders = 40;           // browsers send about 10 to 20
  static constexpr int MaxFields = 4;             // of a form in the body. The login has one.
  static constexpr uint32_t MaxMillis = 10000;    // from the connection to the answer
  static constexpr uint32_t MaxLifeMillis = 60000;   // to the end of the answer. The page needs 1 KB/s for that.

  static constexpr uint32_t MaxSilentMillis = 3000;         // before the answer
  // After it, until the client closes the connection. lwIP sends a lost piece again after 3 s at first, and a client on
  // weak Wi-Fi needs time for more than one try.
  static constexpr uint32_t MaxSilentAfterMillis = 10000;

  void begin(uint32_t now) {
    _started = _heard = now;
    _first_line = 0;
    _headers = 0;
    _fields = 1;
    _in_first_line = _blank = true;
    _in_body = false;
  }

  // The next bytes of the connection. False: too much, reset it. Lines as in the library: they end in \n, and one
  // with only white space ends the headers. What follows is the body or is thrown away: it takes one request per
  // connection. In the raw body, an & or a zero byte starts a new field. An & inside a value
  // comes as %26.
  bool take(const char* data, size_t len) {
    for (size_t i = 0; i < len; ++i) {
      const char c = data[i];
      if (_in_body) {
        if ((c == '&' || c == '\0') && ++_fields > MaxFields) return false;
      } else if (_in_first_line) {
        if (c == '\n') _in_first_line = false;
        else if (++_first_line > MaxFirstLine) return false;
      } else if (c == '\n') {
        _in_body = _blank;
        _blank = true;
      } else if (_blank && !(c == ' ' || (c >= '\t' && c <= '\r'))) {
        _blank = false;
        if (++_headers > MaxHeaders) return false;
      }
    }
    return true;
  }

  bool late(uint32_t now) const { return now - _started > MaxMillis; }
  // The client sent something or confirmed a part of the answer.
  void heard(uint32_t now) { _heard = now; }
  bool silent(uint32_t now, bool answered) const {
    return now - _heard > (answered ? MaxSilentAfterMillis : MaxSilentMillis);
  }
  bool over(uint32_t now) const { return now - _started > MaxLifeMillis; }

private:
  uint32_t _started, _heard;
  size_t _first_line;
  int _headers, _fields;
  bool _in_first_line, _blank, _in_body;
};
