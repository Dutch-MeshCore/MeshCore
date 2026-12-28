// From Elektr0Vodka/meshcomod, commit d07ed8d7, MIT license
#pragma once

#include <mutex>
#include <helpers/esp32/WebSocketBrowserGate.h>
#include "CompanionWebAuth.h"
#include "CompanionWebRequest.h"

// Lets browsers with a ticket on the WebSocket. The login on port 80 uses the same CompanionWebAuth from another task,
// so it has to take the same lock. Env has:
//   lock(), unlock()        guard CompanionWebAuth
//   now()                   millis(). Only called with the lock held: an older value would wrap and end live sessions.
//   ip(char (&buf)[16])     the current address
//   hostname(), localName() the names, see CompanionWebRequest::check()
template <class Env>
class CompanionWebGate : public WebSocketBrowserGate {
public:
  CompanionWebGate(CompanionWebAuth& auth, Env& env, unsigned port, unsigned http_port)
    : _auth(auth), _env(env), _port(port), _http_port(http_port) {}

  bool admit(const WsRequest& r, uint32_t conn) override {
    char ip[16];
    _env.ip(ip);
    const char* protocol = r.exact_protocol ? WebSocketHandshake::BrowserProtocol : nullptr;
    if (CompanionWebRequest::check(r.host, ip, _env.hostname(), _port, _http_port, false, true, r.origin, protocol,
                                   _env.localName()))
      return false;

    std::lock_guard<Env> guard(_env);
    CompanionWebAuth::Token owner;
    if (!_auth.consume(_env.now(), r.ticket, owner)) return false;
    // Last, so that nothing is bound when this returns false: closed() is not called then.
    return conn == 0 || _auth.bindSocket(owner, conn);
  }

  bool revoked(uint32_t conn) override {
    std::lock_guard<Env> guard(_env);
    const uint32_t now = _env.now();
    _auth.expire(now);   // first, or a session that ran out would come back
    _auth.refreshSocket(now, conn);
    return _auth.socketRevoked(conn);
  }

  void closed(uint32_t conn) override {
    std::lock_guard<Env> guard(_env);
    _auth.releaseSocket(conn);
  }

private:
  CompanionWebAuth& _auth;
  Env& _env;
  const unsigned _port, _http_port;
};
