#pragma once

// WiFiServer and WiFiClient of the ESP32 core on fake sockets, for the native tests.

#include <deque>
#include <errno.h>
#include <map>
#include <memory>
#include <stdint.h>
#include <string>

// One TCP connection, as a test sees it from the other end.
struct FakeSocket {
  std::string in;       // sent by the client, not read yet
  std::string out;      // what the client received
  size_t room = 5760;   // free bytes in the send buffer
  bool gone = false;    // the client closed its end
  bool closed = false;  // the server closed its end
  std::map<std::pair<int, int>, int> options;   // {level, option}

  static std::map<int, std::shared_ptr<FakeSocket>>& byFd() {
    static std::map<int, std::shared_ptr<FakeSocket>> all;
    return all;
  }
  static std::deque<int>& listenQueue() {
    static std::deque<int> fds;
    return fds;
  }

  // recv() of 0 bytes. As in lwIP, errno stays as it is while data waits.
  void touch() const {
    if (in.empty()) errno = gone ? ENOTCONN : EWOULDBLOCK;
  }
};

class WiFiClient {
  struct Handle {   // copies of a client share the socket, the last one closes it
    int fd;
    explicit Handle(int f) : fd(f) {}
    ~Handle() { FakeSocket::byFd()[fd]->closed = true; }
  };
  std::shared_ptr<Handle> _handle;
  bool _connected = false;
  FakeSocket& socket() { return *FakeSocket::byFd()[_handle->fd]; }

public:
  WiFiClient() {}
  explicit WiFiClient(int fd) : _handle(new Handle(fd)), _connected(true) {}
  int fd() const { return _handle ? _handle->fd : -1; }
  void stop() {
    _handle.reset();
    _connected = false;
  }
  uint8_t connected() {
    if (!_connected) return false;
    socket().touch();
    if (errno == ENOTCONN || errno == EPIPE || errno == ECONNRESET || errno == ECONNREFUSED || errno == ECONNABORTED)
      _connected = false;
    return _connected;
  }
  operator bool() { return connected(); }
  int available() { return _handle ? (int)socket().in.size() : 0; }
  int read() {
    if (available() == 0) return -1;
    const uint8_t b = (uint8_t)socket().in[0];
    socket().in.erase(0, 1);
    return b;
  }
  int setSocketOption(int level, int option, const void* value, size_t) {
    socket().options[{level, option}] = *(const int*)value;
    return 0;
  }
};

class WiFiServer {
  bool _listening = false;

public:
  void begin(uint16_t) { _listening = true; }
  void stop() { _listening = false; }
  bool hasClient() { return _listening && !FakeSocket::listenQueue().empty(); }
  WiFiClient accept() {
    const int fd = FakeSocket::listenQueue().front();
    FakeSocket::listenQueue().pop_front();
    return WiFiClient(fd);
  }
};
