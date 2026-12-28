// From Elektr0Vodka/meshcomod, commit d07ed8d7, MIT license
#pragma once

// Which place a new connection gets. Standard C++ only, so the native tests can
// run it.

#include <stdint.h>

struct WsSlotView {
  bool in_use;
  uint32_t accept_ms; // millis() when the connection was accepted
};

// A browser never pushes anyone out: a free place, else -1 (close with 4001).
inline int wsBrowserSlot(const WsSlotView* s, int n) {
  for (int i = 0; i < n; ++i) {
    if (!s[i].in_use) return i;
  }
  return -1;
}

// A free place, else the oldest one, so a new connect gets past a stuck socket.
inline int wsLegacySlot(const WsSlotView* s, int n, uint32_t now) {
  const int free_place = wsBrowserSlot(s, n);
  if (free_place >= 0) return free_place;
  int oldest = 0;
  for (int i = 1; i < n; ++i) {
    // Ages, not times: millis() starts again after 49 days.
    const uint32_t age = now - s[i].accept_ms;
    if (age > static_cast<uint32_t>(now - s[oldest].accept_ms)) oldest = i;
  }
  return oldest;
}
