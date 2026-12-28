// From Elektr0Vodka/meshcomod, commit d07ed8d7, MIT license
#pragma once

#include <stdint.h>
#include "WebSocketHandshake.h"

// Lets the login decide which browsers the WebSocket server accepts. Implemented in examples/companion_radio,
// called from the main loop only.
class WebSocketBrowserGate {
public:
  virtual ~WebSocketBrowserGate() {}

  /** Checks Host, Origin and then the ticket, which is used up, and binds `conn` to its session. False: 401.
   *  `conn` is 0 if no place is free. Then check the same but bind nothing: true lets the server say "busy". */
  virtual bool admit(const WsRequest& r, uint32_t conn) = 0;

  /** True if the session of this connection has ended. Asked about once a second, and counts as activity. */
  virtual bool revoked(uint32_t conn) = 0;

  /** The connection is gone. Called once for every `conn` that was admitted. */
  virtual void closed(uint32_t conn) = 0;
};
