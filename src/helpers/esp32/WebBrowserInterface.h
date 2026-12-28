#pragma once

#include "WebSocketCompanionServer.h"

// DMC: one browser of the web client, as a client of CompanionClientRouter. There is one for every
// place of the server. The owner of the server calls its tick().
class WebBrowserInterface : public BaseSerialInterface {
public:
  WebBrowserInterface(WebSocketCompanionServer& server, int index) : _server(server), _index(index) {}

  void enable() override { _enabled = true; }
  void disable() override { _enabled = false; }
  bool isEnabled() const override { return _enabled; }

  // A place can go from one browser to the next between two looks. The router has to see that, so the
  // new one only counts after checkRecvFrame().
  bool isConnected() const override { return _conn != 0 && _server.connectionId(_index) == _conn; }
  bool isWriteBusy() const override { return isConnected() && !_server.hasRoom(_index); }

  size_t writeFrame(const uint8_t src[], size_t len) override {
    return isConnected() ? _server.write(_index, src, len) : 0;
  }

  size_t checkRecvFrame(uint8_t dest[]) override {
    const uint32_t conn = _server.connectionId(_index);
    if (conn != _conn) {
      _conn = conn;
      return 0;
    }
    if (conn == 0) return 0;
    return _server.receive(_index, dest);
  }

private:
  WebSocketCompanionServer& _server;
  const int _index;
  bool _enabled = false;
  uint32_t _conn = 0;
};
