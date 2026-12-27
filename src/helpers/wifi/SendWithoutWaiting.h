#pragma once

#include <WiFi.h>
#ifdef ESP32
  #include <errno.h>
  #include <lwip/sockets.h>
#endif

// For TcpFrameSender. WiFiClient::write() waits up to 10 seconds for an app that does not read, and
// the whole radio with it.
struct SendWithoutWaiting {
  WiFiClient& client;

  int operator()(const uint8_t* src, size_t len) {
#ifdef ESP32
    int fd = client.fd();
    if (fd < 0) return -1;
    fd_set set;
    FD_ZERO(&set);
    FD_SET(fd, &set);
    struct timeval no_wait = { 0, 0 };
    if (select(fd + 1, NULL, &set, NULL, &no_wait) <= 0) return 0;
    int n = send(fd, src, len, MSG_DONTWAIT);
    if (n < 0) return errno == EAGAIN || errno == EWOULDBLOCK ? 0 : -1;
    return n;
#else
    client.write(src, len);   // no select() on this board
    return len;
#endif
  }
};
