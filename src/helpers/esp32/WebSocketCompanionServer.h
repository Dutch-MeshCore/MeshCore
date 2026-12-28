// From Elektr0Vodka/meshcomod, commit d07ed8d7, MIT license
#pragma once

#include "../BaseSerialInterface.h"
#include "../StallTimer.h"
#include <WiFi.h>
#include "WebSocketBrowserGate.h"
#include "WebSocketFrames.h"
#include "WebSocketSendQueue.h"

#ifndef WS_HANDSHAKE_MAX_LEN
#define WS_HANDSHAKE_MAX_LEN  1536
#endif

#ifndef WS_HANDSHAKE_TIMEOUT_MS
#define WS_HANDSHAKE_TIMEOUT_MS  5000
#endif

#ifndef WS_BROWSER_MAX_CLIENTS
#define WS_BROWSER_MAX_CLIENTS  2
#endif

// A new connection waits here until its request shows what it is, so it pushes nobody out before that.
struct WSHandshake {
  WiFiClient client;
  bool in_use = false;
  bool waits_for_place;   // a browser, with its request complete
  uint32_t accept_ms;
  uint16_t len;
  char buf[WS_HANDSHAKE_MAX_LEN];
};

struct WSBrowserState {
  mutable WiFiClient client;
  bool in_use = false;
  bool closing;        // a close frame waits in the queue or was sent; for the callers the client is gone
  bool peer_closed;    // its close frame was read, so nothing more comes in
  uint32_t accept_ms;
  uint32_t close_ms;   // since when it is closing
  uint32_t gate_ms;    // when the gate was last asked
  uint32_t conn_id;
  StallTimer stall;    // runs while the queue makes no progress
  WsBrowserReader<MAX_FRAME_SIZE> reader;
  WsSendQueue<8, MAX_FRAME_SIZE> queue;
};

// The companion protocol over a WebSocket (RFC 6455, plain), for browsers with a ticket only. Main loop only.
// `index` is the place of a browser, 0 up to WS_BROWSER_MAX_CLIENTS. A browser pushes nobody out.
class WebSocketCompanionServer {
public:
  void begin(uint16_t port);   // after Wi-Fi was started
  void stop();
  bool listening() const { return _listening; }

  /** Null: every browser gets 401. */
  void setBrowserGate(WebSocketBrowserGate* gate) { _gate = gate; }
  /** On while the main loop does not run (update over Wi-Fi): write() tries to empty the queue. */
  void setDirectWrites(bool on) { _direct_writes = on; }

  /** Takes new browsers, drops those that left, and sends what waits. */
  void tick();
  /** The next frame of this browser, 0 = none. */
  size_t receive(int index, uint8_t dest[]);
  /** Puts the frame in the queue. If that is full, it first sends what the socket takes without waiting. If that makes
   *  no room, the browser is closed and this returns 0. */
  size_t write(int index, const uint8_t src[], size_t len);

  /** New for every accepted browser, 0 = not connected. */
  uint32_t connectionId(int index) const;
  /** Connected, and able to take part of a long list now. */
  bool hasRoom(int index) const;

private:
  WiFiServer _server;
  bool _listening = false;
  uint32_t _next_conn_id = 1;   // keeps counting across stop() and begin()
  WSHandshake _handshakes[2];
  WSBrowserState _browsers[WS_BROWSER_MAX_CLIENTS];
  WebSocketBrowserGate* _gate = nullptr;
  bool _direct_writes = false;

  uint32_t nextConnId();
  void acceptNewClients();
  void tickBrowsers();
  void readHandshake(WSHandshake& h);
  bool placeMayGetFree();
  bool browserWaits() const;
  bool answerHandshake(WSHandshake& h, const WsRequest& r);
  void startBrowser(WSHandshake& h, int place, uint32_t conn);
  void tickBrowser(WSBrowserState& b);
  void discardInput(WSBrowserState& b);
  void flushBrowser(WSBrowserState& b);
  void closeBrowser(WSBrowserState& b, uint16_t code, const char* reason);
  void dropBrowser(WSBrowserState& b);
};
