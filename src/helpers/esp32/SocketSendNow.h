// From Elektr0Vodka/meshcomod, commit d07ed8d7, MIT license
#pragma once

#include <lwip/sockets.h>
#include <stddef.h>
#include <stdint.h>

// WiFiClient::write() waits up to 10 seconds when the client does not read, and the mesh with it.
// These never wait. `fd` is WiFiClient::fd().

// True if the socket reports room. lwIP does so only with more than half of its send buffer free (2880 of 5760 bytes),
// much more than one frame, see FrameKind.
inline bool socketHasRoom(int fd) {
  if (fd < 0) return false;
  fd_set set;
  FD_ZERO(&set);
  FD_SET(fd, &set);
  struct timeval no_wait = {0, 0};
  return select(fd + 1, NULL, &set, NULL, &no_wait) > 0 && FD_ISSET(fd, &set);
}

// Returns the number of bytes the socket took, 0 if its buffer is full or it is closed. Does not look at socketHasRoom().
inline size_t socketSendNow(int fd, const uint8_t* buf, size_t len) {
  if (fd < 0) return 0;
  int n = send(fd, buf, len, MSG_DONTWAIT);
  return n > 0 ? (size_t)n : 0;
}
