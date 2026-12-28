// From Elektr0Vodka/meshcomod, commit d07ed8d7, MIT license
#pragma once

#include <stdint.h>

// Tells when a connected client has had no room for data for too long, so that it can be dropped.
// Times are millis(), which may roll over.
class StallTimer {
  bool _running = false;
  uint32_t _since = 0;   // first time without room

public:
  // A client out of reach for a moment comes back within about 9 s: TCP sends again after 3 s, then after 6 s more.
  static const uint32_t LIMIT_MS = 12000;

  void noRoom(uint32_t now) {
    if (!_running) _since = now;
    _running = true;
  }
  void clear() { _running = false; }   // there is room, or a new client
  bool running() const { return _running; }
  bool expired(uint32_t now) const { return _running && (uint32_t)(now - _since) >= LIMIT_MS; }
};
