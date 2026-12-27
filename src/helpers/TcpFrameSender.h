#pragma once

#include <stdint.h>
#include <string.h>
#include "BaseSerialInterface.h"

// Sends the frames of one TCP connection without waiting for an app that does not read. A frame that
// does not fit goes on with the next call, and an app that takes nothing for 30 seconds is let go.
// Call reset() when the connection changes. `now` is a millisecond clock.
class TcpFrameSender {
public:
  static const uint32_t GIVE_UP = 30000;

  enum class Result {
    Sent,    // the whole frame, take it out of the queue
    Wait,    // offer the same frame again
    Close,   // close the connection
  };

  // `socket(bytes, len)` returns how many bytes it took, 0 = no room now, below 0 = the connection is gone.
  template <class Socket>
  Result send(Socket& socket, const uint8_t* frame, uint8_t len, uint32_t now) {
    uint8_t pkt[3 + MAX_FRAME_SIZE];   // same header as the serial interface, so the app can delimit frames
    size_t size = 3 + (size_t)len;
    if (size > sizeof(pkt)) return Result::Sent;   // no such frame, writeFrame() refuses it
    pkt[0] = '>';
    pkt[1] = len;   // LSB
    pkt[2] = 0;     // MSB
    memcpy(&pkt[3], frame, len);

    int n = socket(&pkt[_done], size - _done);
    if (n < 0) return Result::Close;
    _done += n;
    if (_done >= size) {
      reset();
      return Result::Sent;
    }
    if (n > 0 || !_waiting) _since = now;
    _waiting = true;
    return (uint32_t)(now - _since) >= GIVE_UP ? Result::Close : Result::Wait;
  }

  void reset() {
    _done = 0;
    _waiting = false;
  }

  bool isWaiting() const { return _waiting; }
  bool isPartSent() const { return _done > 0; }

private:
  size_t _done = 0;        // bytes of the frame that are gone
  uint32_t _since = 0;     // when it took bytes last, or the first try without room
  bool _waiting = false;
};
