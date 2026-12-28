#pragma once

// The few socket calls of lwIP that the firmware uses, on the fake sockets of WiFi.h. The names are macros, because
// the system headers may have their own.

#include <WiFi.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>

#undef FD_ZERO
#undef FD_SET
#undef FD_ISSET
#undef MSG_DONTWAIT
#undef SOL_SOCKET
#undef SO_KEEPALIVE
#undef IPPROTO_TCP
#undef TCP_NODELAY
#undef TCP_KEEPIDLE
#undef TCP_KEEPINTVL
#undef TCP_KEEPCNT
#define FD_ZERO(set)       ((set)->fd = -1)
#define FD_SET(f, set)     ((set)->fd = (f))
#define FD_ISSET(f, set)   ((set)->fd == (f))
#define MSG_DONTWAIT       0x08
#define SOL_SOCKET         0xfff
#define SO_KEEPALIVE       0x0008
#define IPPROTO_TCP        6
#define TCP_NODELAY        0x01
#define TCP_KEEPIDLE       0x03
#define TCP_KEEPINTVL      0x04
#define TCP_KEEPCNT        0x05
#define fd_set             lwip_fd_set
#define timeval            lwip_timeval
#define select             lwip_select
#define send               lwip_send

struct lwip_fd_set { int fd; };
struct lwip_timeval { long tv_sec, tv_usec; };

// Writable only with more than half of the send buffer free.
inline int lwip_select(int, lwip_fd_set*, lwip_fd_set* writable, lwip_fd_set*, lwip_timeval*) {
  return FakeSocket::byFd()[writable->fd]->room > 2880;
}

inline int lwip_send(int fd, const void* data, size_t len, int) {
  FakeSocket& s = *FakeSocket::byFd()[fd];
  if (s.gone || s.room == 0) {
    errno = s.gone ? ENOTCONN : EWOULDBLOCK;
    return -1;
  }
  if (len > s.room) len = s.room;
  s.out.append((const char*)data, len);
  s.room -= len;
  return (int)len;
}
