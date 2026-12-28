// From Elektr0Vodka/meshcomod, commit d07ed8d7, MIT license
#pragma once

// Checks the WebSocket frames a browser sends and joins split messages.
// Standard C++ only, so the native tests can run it.

#include <stddef.h>
#include <stdint.h>

enum class WsEvent : uint8_t { None, Frame, Ping, Closed, Fail };

// MAX_FRAME is the longest binary message, split or not.
template <int MAX_FRAME> class WsBrowserReader {
public:
  WsBrowserReader() { reset(); }

  void reset() {
    _state = State::First;
    _split = false;
    _ping = false;
    _frame_len = 0;
    _control_len = 0;
    _close_code = 0;
  }

  // One byte from the socket. After Fail and Closed nothing more happens until reset().
  WsEvent feed(uint8_t b) {
    switch (_state) {
    case State::First:
      return first(b);
    case State::Second:
      return second(b);
    case State::LengthHigh:
      _length = static_cast<uint16_t>(b << 8);
      _state = State::LengthLow;
      return WsEvent::None;
    case State::LengthLow:
      _length |= b;
      return haveLength();
    case State::Mask:
      _mask[_pos++] = b;
      if (_pos < 4) return WsEvent::None;
      _pos = 0;
      _state = State::Payload;
      return _length ? WsEvent::None : endOfFrame();
    case State::Payload:
      b ^= _mask[_pos & 3];
      if (isControl()) {
        _control[_pos] = b;
      } else {
        _frame[_frame_len++] = b;
      }
      return ++_pos < _length ? WsEvent::None : endOfFrame();
    case State::Done:
      break;
    }
    return WsEvent::None;
  }

  // Frame: the joined message. Ping: the data to send back. Valid until the next feed().
  const uint8_t* data() const { return _ping ? _control : _frame; }
  size_t len() const { return _ping ? _control_len : _frame_len; }

  // Fail: 1002, 1003 or 1009. Closed: the code to answer with.
  uint16_t closeCode() const { return _close_code; }

private:
  enum class State : uint8_t { First, Second, LengthHigh, LengthLow, Mask, Payload, Done };
  enum : uint8_t { Continuation = 0x0, Text = 0x1, Binary = 0x2, Close = 0x8, Ping = 0x9, Pong = 0xA };
  static constexpr int MaxControl = 125;

  State _state;
  bool _split; // a binary message waits for more parts
  bool _ping;  // the last event was a ping
  bool _fin;
  uint8_t _opcode;
  uint8_t _mask[4];
  uint16_t _length; // of the current frame
  uint16_t _pos;    // in the mask or in the payload
  uint16_t _frame_len, _control_len;
  uint16_t _close_code;
  uint8_t _frame[MAX_FRAME];
  uint8_t _control[MaxControl];

  bool isControl() const { return (_opcode & 0x08) != 0; }

  WsEvent fail(uint16_t code) {
    _state = State::Done;
    _close_code = code;
    return WsEvent::Fail;
  }

  WsEvent first(uint8_t b) {
    _fin = (b & 0x80) != 0;
    _opcode = b & 0x0F;
    if (b & 0x70) return fail(1002); // no extension was agreed
    switch (_opcode) {
    case Continuation:
      if (!_split) return fail(1002);
      break;
    case Text:
      return fail(1003);
    case Binary:
      if (_split) return fail(1002);
      _frame_len = 0;
      break;
    case Close:
    case Ping:
    case Pong:
      if (!_fin) return fail(1002);
      break;
    default:
      return fail(1002);
    }
    _state = State::Second;
    return WsEvent::None;
  }

  WsEvent second(uint8_t b) {
    if (!(b & 0x80)) return fail(1002); // a client has to mask
    const uint8_t len7 = b & 0x7F;
    if (isControl() && len7 > MaxControl) return fail(1002); // also with a 64 bit length
    if (len7 == 127) return fail(1009); // 64 bit length
    if (len7 == 126) {
      _state = State::LengthHigh;
      return WsEvent::None;
    }
    _length = len7;
    return haveLength();
  }

  WsEvent haveLength() {
    if (!isControl() && static_cast<long>(_frame_len) + _length > MAX_FRAME) return fail(1009);
    _pos = 0;
    _state = State::Mask;
    return WsEvent::None;
  }

  WsEvent endOfFrame() {
    _state = State::First;
    switch (_opcode) {
    case Ping:
      _ping = true;
      _control_len = _length;
      return WsEvent::Ping;
    case Pong:
      return WsEvent::None;
    case Close:
      return closeFrame();
    default:
      _split = !_fin;
      if (_split) return WsEvent::None;
      if (!_frame_len) return fail(1003);
      _ping = false;
      return WsEvent::Frame;
    }
  }

  WsEvent closeFrame() {
    uint16_t code = 1000;
    if (_length) {
      if (_length < 2) return fail(1002);
      code = static_cast<uint16_t>(_control[0] << 8 | _control[1]);
      const bool valid = (code >= 1000 && code <= 1003) || (code >= 1007 && code <= 1014) ||
                         (code >= 3000 && code <= 4999);
      if (!valid) return fail(1002);
    }
    _state = State::Done;
    _close_code = code;
    return WsEvent::Closed;
  }
};
