#ifdef DMC_COMPANION_WEB

// From Elektr0Vodka/meshcomod, commit d07ed8d7, MIT license

#include "WebSocketCompanionServer.h"
#include "SocketSendNow.h"
#include "StillConnected.h"
#include "WebSocketSlots.h"
#include <Arduino.h>
#include <mbedtls/sha1.h>
#include <string.h>

#define WS_MAGIC "258EAFA5-E914-47DA-95CA-C5AB0DC85B11"

// For somebody who opens this port as a page.
static const char WS_HTTP_INFO_PAGE[] =
  "HTTP/1.1 200 OK\r\n"
  "Content-Type: text/plain; charset=utf-8\r\n"
  "Connection: close\r\n"
  "\r\n"
  "This port is for the web client of this radio. Open the same address without the port number.\n";

#define WS_BROWSER_CLOSE_MS         2000   // for sending the close frame and for the answer to it, together
#define WS_BROWSER_PLACE_WAIT_MS    3000   // how long a new browser waits for one that is leaving
#define WS_BROWSER_GATE_MS          1000
#define WS_BROWSER_DIRECT_WRITE_MS   120
#define WS_BROWSER_READ_MAX         2048   // bytes per pass, so that one browser cannot hold up the main loop

static const char BASE64[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

static void base64Encode20(const uint8_t* in, char* out) {
  for (int i = 0; i < 20; i += 3) {
    uint32_t v = in[i] << 16;
    if (i + 1 < 20) v |= in[i + 1] << 8;
    if (i + 2 < 20) v |= in[i + 2];
    out[0] = BASE64[(v >> 18) & 63];
    out[1] = BASE64[(v >> 12) & 63];
    out[2] = (i + 1 < 20) ? BASE64[(v >> 6) & 63] : '=';
    out[3] = (i + 2 < 20) ? BASE64[v & 63] : '=';
    out += 4;
  }
  *out = '\0';
}

// The Sec-WebSocket-Accept value for a key of at most 128 characters.
static void acceptValue(const char* key, size_t key_len, char* b64) {
  char concat[128 + sizeof(WS_MAGIC)];
  memcpy(concat, key, key_len);
  memcpy(concat + key_len, WS_MAGIC, sizeof(WS_MAGIC) - 1);
  size_t concat_len = key_len + sizeof(WS_MAGIC) - 1;
  uint8_t hash[20];
  mbedtls_sha1((const unsigned char*)concat, concat_len, hash);
  base64Encode20(hash, b64);
}

static const char WS_UPGRADE_REPLY[] =
  "HTTP/1.1 101 Switching Protocols\r\n"
  "Upgrade: websocket\r\n"
  "Connection: Upgrade\r\n"
  "Sec-WebSocket-Accept: ";

// Closes the connection, or only frees the place after the socket was copied to another one.
static void closeHandshake(WSHandshake& h) {
  h.client.stop();
  h.in_use = false;
}

void WebSocketCompanionServer::begin(uint16_t port) {
  if (_listening) return;
  _server.begin(port);
  _listening = true;
}

void WebSocketCompanionServer::stop() {
  if (_listening) _server.stop();
  _listening = false;
  for (WSHandshake& h : _handshakes) closeHandshake(h);
  for (WSBrowserState& b : _browsers) dropBrowser(b);
}

void WebSocketCompanionServer::tick() {
  acceptNewClients();
  tickBrowsers();
}

uint32_t WebSocketCompanionServer::connectionId(int index) const {
  if (index < 0 || index >= WS_BROWSER_MAX_CLIENTS) return 0;
  const WSBrowserState& b = _browsers[index];
  return b.in_use && !b.closing && stillConnected(b.client) ? b.conn_id : 0;
}

bool WebSocketCompanionServer::hasRoom(int index) const {
  return connectionId(index) != 0 && !_browsers[index].queue.nearlyFull();
}

static const char WS_UNAUTHORIZED_REPLY[] =
  "HTTP/1.1 401 Unauthorized\r\n"
  "Content-Length: 0\r\n"
  "Connection: close\r\n"
  "\r\n";

// All or nothing, without waiting. The buffer of a new connection is empty, so this only fails if it is gone.
static bool sendReply(WSHandshake& h, const char* text, size_t len) {
  return socketSendNow(h.client.fd(), (const uint8_t*)text, len) == len;
}

uint32_t WebSocketCompanionServer::nextConnId() {
  uint32_t id = _next_conn_id++;
  if (_next_conn_id == 0) _next_conn_id = 1;   // 0 means not connected
  return id;
}

void WebSocketCompanionServer::acceptNewClients() {
  if (!_listening) return;
  for (WSHandshake& h : _handshakes) {
    // hasClient() already accepts, so it is only asked with a place free. The rest waits in the listen queue.
    if (h.in_use || !_server.hasClient()) continue;
    h.client = _server.accept();
    if (!stillConnected(h.client)) {   // already gone: do not keep its socket until this place is used again
      h.client.stop();
      continue;
    }
    h.in_use = true;
    h.waits_for_place = false;
    h.accept_ms = millis();
    h.len = 0;
  }
}

void WebSocketCompanionServer::tickBrowsers() {
  // Browsers first: one that leaves makes room for a new one.
  for (WSBrowserState& b : _browsers) {
    if (b.in_use) tickBrowser(b);
  }
  for (WSHandshake& h : _handshakes) {
    if (!h.in_use) continue;
    if (!stillConnected(h.client) || (uint32_t)(millis() - h.accept_ms) > WS_HANDSHAKE_TIMEOUT_MS) closeHandshake(h);
    else readHandshake(h);
  }
}

void WebSocketCompanionServer::readHandshake(WSHandshake& h) {
  // Stops at the empty line: what follows belongs to the parser of the client.
  auto at_end = [&h]() { return h.len >= 4 && memcmp(h.buf + h.len - 4, "\r\n\r\n", 4) == 0; };
  while (!at_end() && h.len < WS_HANDSHAKE_MAX_LEN - 1 && h.client.available()) {
    h.buf[h.len++] = (char)h.client.read();
  }
  if (at_end()) {
    WsRequest r;
    wsParseRequest(h.buf, h.len, r);
    if (r.complete && !answerHandshake(h, r)) return;
    closeHandshake(h);
  } else if (h.len >= WS_HANDSHAKE_MAX_LEN - 1) {
    closeHandshake(h);
  }
}

// When a page is reloaded, the close frame of its old connection can still be unread, behind commands that
// pollRecvFrame() hands out one by one.
bool WebSocketCompanionServer::placeMayGetFree() {
  for (WSBrowserState& b : _browsers) {
    if (b.closing || b.client.available() > 0) return true;
  }
  return false;
}

bool WebSocketCompanionServer::browserWaits() const {
  for (const WSHandshake& h : _handshakes) {
    if (h.in_use && h.waits_for_place) return true;
  }
  return false;
}

// Copies the socket to its place if the client is accepted.
bool WebSocketCompanionServer::answerHandshake(WSHandshake& h, const WsRequest& r) {
  WsSlotView places[WS_BROWSER_MAX_CLIENTS];
  for (int i = 0; i < WS_BROWSER_MAX_CLIENTS; i++) places[i] = {_browsers[i].in_use, _browsers[i].accept_ms};
  const int place = wsBrowserSlot(places, WS_BROWSER_MAX_CLIENTS);
  // Before the gate is asked, because that uses up the ticket. Only one waits, so that the other handshake place stays
  // free.
  if (place < 0 && r.upgrade && r.offers_browser && (h.waits_for_place || !browserWaits()) &&
      (uint32_t)(millis() - h.accept_ms) < WS_BROWSER_PLACE_WAIT_MS && placeMayGetFree()) {
    h.waits_for_place = true;
    return false;
  }
  const uint32_t conn = place >= 0 ? nextConnId() : 0;

  const WsVerdict verdict =
    wsDecide(r, true, true, [&]() { return _gate != nullptr && _gate->admit(r, conn); });
  if (verdict == WsVerdict::InfoPage) {
    sendReply(h, WS_HTTP_INFO_PAGE, sizeof(WS_HTTP_INFO_PAGE) - 1);
    return true;
  }
  if (verdict != WsVerdict::Browser) {   // a client without a ticket is refused too, TCP is for the other apps
    sendReply(h, WS_UNAUTHORIZED_REPLY, sizeof(WS_UNAUTHORIZED_REPLY) - 1);
    return true;
  }

  char b64[32];
  acceptValue(r.key, strlen(r.key), b64);
  char reply[224];
  int len = snprintf(reply, sizeof(reply), "%s%s\r\nSec-WebSocket-Protocol: %s\r\n\r\n", WS_UPGRADE_REPLY, b64,
                     WebSocketHandshake::BrowserProtocol);
  if (place < 0) {
    // A browser cannot read why a handshake was refused, so accept it and close with a code.
    static const char busy[] = "\x88\x06\x0F\xA1" "busy";   // close, 6 bytes, 4001
    memcpy(reply + len, busy, sizeof(busy) - 1);
    sendReply(h, reply, len + sizeof(busy) - 1);
  } else if (sendReply(h, reply, len)) {
    startBrowser(h, place, conn);
  } else {
    _gate->closed(conn);
  }
  return true;
}

void WebSocketCompanionServer::startBrowser(WSHandshake& h, int place, uint32_t conn) {
  WSBrowserState& b = _browsers[place];
  b.client = h.client;
  b.in_use = true;
  b.closing = false;
  b.peer_closed = false;
  b.accept_ms = h.accept_ms;
  b.gate_ms = millis();
  b.conn_id = conn;
  b.stall.clear();
  b.reader.reset();
  b.queue.reset();

  // A browser that disappears without a word is found after about 40 s.
  const int on = 1, idle_s = 10, interval_s = 10, probes = 3;
  b.client.setSocketOption(SOL_SOCKET, SO_KEEPALIVE, &on, sizeof(on));
  b.client.setSocketOption(IPPROTO_TCP, TCP_KEEPIDLE, &idle_s, sizeof(idle_s));
  b.client.setSocketOption(IPPROTO_TCP, TCP_KEEPINTVL, &interval_s, sizeof(interval_s));
  b.client.setSocketOption(IPPROTO_TCP, TCP_KEEPCNT, &probes, sizeof(probes));
  b.client.setSocketOption(IPPROTO_TCP, TCP_NODELAY, &on, sizeof(on));
}

void WebSocketCompanionServer::tickBrowser(WSBrowserState& b) {
  if (!stillConnected(b.client)) {
    dropBrowser(b);
    return;
  }
  if (!b.closing && (uint32_t)(millis() - b.gate_ms) >= WS_BROWSER_GATE_MS) {
    b.gate_ms = millis();
    if (_gate == nullptr || _gate->revoked(b.conn_id)) closeBrowser(b, 1008, "session ended");
  }
  flushBrowser(b);
  if (b.closing) {
    // Input that is unread, or comes in after the socket is closed, causes a reset, and the browser could lose the
    // close frame. So read on until its own close frame. It then waits for the server to close the socket.
    discardInput(b);
    if ((b.queue.empty() && b.peer_closed) || (uint32_t)(millis() - b.close_ms) >= WS_BROWSER_CLOSE_MS) {
      dropBrowser(b);
    }
  } else if (b.stall.expired(millis())) {
    dropBrowser(b);
  }
}

void WebSocketCompanionServer::discardInput(WSBrowserState& b) {
  for (int left = WS_BROWSER_READ_MAX; left > 0 && !b.peer_closed && b.client.available(); left--) {
    const int in = b.client.read();
    if (in < 0) break;
    // After an error the reader finds no close frame any more. Then the browser closes the socket, or time runs out.
    if (b.reader.feed((uint8_t)in) == WsEvent::Closed) b.peer_closed = true;
  }
}

size_t WebSocketCompanionServer::receive(int index, uint8_t dest[]) {
  if (index < 0 || index >= WS_BROWSER_MAX_CLIENTS) return 0;
  WSBrowserState& b = _browsers[index];
  for (int left = WS_BROWSER_READ_MAX; left > 0 && b.in_use && !b.closing && b.client.available(); left--) {
    const int in = b.client.read();
    if (in < 0) break;
    switch (b.reader.feed((uint8_t)in)) {
      case WsEvent::Frame:
        memcpy(dest, b.reader.data(), b.reader.len());
        return b.reader.len();
      case WsEvent::Ping:
        b.queue.pushControl(0xA, b.reader.data(), b.reader.len());
        break;
      case WsEvent::Closed:
        b.peer_closed = true;
        closeBrowser(b, b.reader.closeCode(), "");
        break;
      case WsEvent::Fail:
        closeBrowser(b, b.reader.closeCode(), "");
        break;
      case WsEvent::None:
        break;
    }
  }
  return 0;
}

size_t WebSocketCompanionServer::write(int index, const uint8_t src[], size_t len) {
  if (len > MAX_FRAME_SIZE || connectionId(index) == 0) return 0;
  WSBrowserState& b = _browsers[index];
  WsPush pushed = b.queue.push(src, len);
  if (pushed == WsPush::Overflow) {   // many frames in one pass: the socket may have room for the older ones
    flushBrowser(b);
    pushed = b.queue.push(src, len);
  }
  const bool full = pushed == WsPush::Overflow;
  if (full) closeBrowser(b, 1013, "queue full");
  if (_direct_writes) {
    const uint32_t started = millis();
    flushBrowser(b);
    while (!b.queue.empty() && (uint32_t)(millis() - started) < WS_BROWSER_DIRECT_WRITE_MS) {
      delay(5);
      flushBrowser(b);
    }
  }
  // An RX log frame that the queue left out also counts as written: sending it again would not help.
  return full ? 0 : len;
}

void WebSocketCompanionServer::flushBrowser(WSBrowserState& b) {
  const int fd = b.client.fd();
  bool progress = false;
  b.queue.flush([&](const uint8_t* buf, size_t len) {
    const int sent = (int)socketSendNow(fd, buf, len);
    if (sent > 0) progress = true;
    return sent;
  });
  if (progress || b.queue.empty()) b.stall.clear();
  else b.stall.noRoom(millis());
}

void WebSocketCompanionServer::closeBrowser(WSBrowserState& b, uint16_t code, const char* reason) {
  if (b.closing) return;
  uint8_t data[32] = {(uint8_t)(code >> 8), (uint8_t)code};
  const size_t reason_len = strnlen(reason, sizeof(data) - 2);
  memcpy(data + 2, reason, reason_len);
  b.queue.pushControl(0x8, data, 2 + reason_len);
  b.closing = true;
  b.close_ms = millis();
}

void WebSocketCompanionServer::dropBrowser(WSBrowserState& b) {
  if (!b.in_use) return;
  b.client.stop();
  b.in_use = false;
  if (_gate != nullptr) _gate->closed(b.conn_id);
}

#endif
