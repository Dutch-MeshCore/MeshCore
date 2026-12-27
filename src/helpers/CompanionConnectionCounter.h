// Taken from Elektr0Vodka/meshcomod, commit d07ed8d7, MIT license
#pragma once

#include <stdint.h>

// Gives every connection its own id, on a transport that only tells whether a client is connected.
class CompanionConnectionCounter {
  bool _was_connected;   // state at the last update()
  uint32_t _id;          // id of the current or last connection, 0 = none yet

public:
  explicit CompanionConnectionCounter(uint32_t last_id = 0) : _was_connected(false), _id(last_id) { }

  // Call after anything that can change the connection.
  void update(bool connected) {
    if (connected && !_was_connected && ++_id == 0) _id = 1;   // 0 means not connected
    _was_connected = connected;
  }

  // `connected` is the state now. A connection that update() has not seen yet has no id, so it does not get the old one.
  uint32_t id(bool connected) const { return connected && _was_connected ? _id : 0; }
};
