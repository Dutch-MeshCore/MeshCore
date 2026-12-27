// Taken from Elektr0Vodka/meshcomod, commit d07ed8d7, MIT license
#pragma once

#include <stdint.h>

// One companion connection: where to send, and which connection was there.
// A target (slot) is reused by later clients, the connection id is not.
struct CompanionClientRef {
  int target;      // client number of CompanionClientRouter
  uint32_t conn;   // connection id, 0 = not connected
};

inline bool sameClient(const CompanionClientRef& a, const CompanionClientRef& b) {
  return a.target == b.target && a.conn == b.conn;
}
