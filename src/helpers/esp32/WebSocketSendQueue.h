// From Elektr0Vodka/meshcomod, commit d07ed8d7, MIT license
#pragma once

// What waits to be sent to one browser. Nothing here waits for the socket.
// Standard C++ only, so the native tests can run it.

#include <stddef.h>
#include <stdint.h>
#include <string.h>

enum class WsPush : uint8_t { Queued, Dropped, Overflow };

// FRAMES data frames of at most MAX_FRAME bytes, and one place for a control frame.
template <int FRAMES, int MAX_FRAME> class WsSendQueue {
public:
  WsSendQueue() { reset(); }

  void reset() {
    _head = _count = 0;
    _control_len = 0;
    _pos = 0;
    _sending_control = false;
    _closing = _close_started = false;
  }

  // One binary message. Overflow: the client does not keep up, close it.
  WsPush push(const uint8_t* frame, size_t len) {
    if (!len || len > static_cast<size_t>(MAX_FRAME) || _closing) return WsPush::Dropped;
    if ((frame[0] == LogRxData || frame[0] == LogRxPart || frame[0] == LogRxTimed || frame[0] == LogRxMeasured) && _count >= FRAMES / 2) return WsPush::Dropped;
    if (_count == FRAMES) return WsPush::Overflow;
    Slot& slot = _slots[(_head + _count++) % FRAMES];
    size_t n = 0;
    slot.wire[n++] = BinaryFrame;
    if (len < 126) {
      slot.wire[n++] = static_cast<uint8_t>(len);
    } else {
      slot.wire[n++] = 126;
      slot.wire[n++] = static_cast<uint8_t>(len >> 8);
      slot.wire[n++] = static_cast<uint8_t>(len & 0xFF);
    }
    memcpy(slot.wire + n, frame, len);
    slot.len = static_cast<uint16_t>(n + len);
    return WsPush::Queued;
  }

  // opcode is 0xA (pong) or 0x8 (close). Goes out before the data frames that wait.
  WsPush pushControl(uint8_t opcode, const uint8_t* data, size_t len) {
    if (len > MaxControl) return WsPush::Dropped;
    const bool partly_control = _pos && _sending_control;
    if (opcode == CloseOpcode) {
      if (_close_started) return WsPush::Dropped;
      _closing = true;
      // Nothing may follow a close: only a partly sent frame stays.
      _count = (_pos && !_sending_control) ? 1 : 0;
      if (partly_control) {
        // The control place is busy with a pong, so no data frame is partly sent and all slots are free.
        Slot& slot = _slots[_head];
        slot.len = writeControl(slot.wire, opcode, data, len);
        _count = 1;
        return WsPush::Queued;
      }
    } else if (_closing || partly_control) {
      return WsPush::Dropped;
    }
    _control_len = writeControl(_control, opcode, data, len);
    return WsPush::Queued;
  }

  // Nothing waits, and no frame is partly sent.
  bool empty() const { return !_count && !_control_len; }

  // Contact lists wait while this is true.
  bool nearlyFull() const { return _count > FRAMES / 2; }

  // Hands bytes to send(const uint8_t*, size_t) -> int (sent, 0 = no room, -1 = broken)
  // until all is sent or there is no room. Returns false if the socket is broken.
  template <class Send> bool flush(Send send) {
    for (;;) {
      // Only between two frames is it open which one is next.
      if (!_pos) _sending_control = _control_len != 0;
      if (!_sending_control && !_count) return true;
      const uint8_t* wire = _sending_control ? _control : _slots[_head].wire;
      const size_t len = _sending_control ? _control_len : _slots[_head].len;

      const int n = send(wire + _pos, len - _pos);
      if (n == 0) return true;
      if (n < 0 || static_cast<size_t>(n) > len - _pos) return false;
      if (wire[0] == CloseFrame) _close_started = true;
      _pos += n;
      if (_pos < len) continue;

      _pos = 0;
      if (_sending_control) {
        _control_len = 0;
      } else {
        _head = (_head + 1) % FRAMES;
        --_count;
      }
    }
  }

private:
  static constexpr uint8_t LogRxData = 0x88; // PUSH_CODE_LOG_RX_DATA, the first byte of the message
  static constexpr uint8_t LogRxPart = 0xD1, LogRxTimed = 0xD2, LogRxMeasured = 0xD3; // DMC: CompanionRxLog.h
  static constexpr uint8_t CloseOpcode = 0x8;
  static constexpr uint8_t BinaryFrame = 0x82, CloseFrame = 0x88; // FIN and opcode
  static constexpr size_t MaxControl = 125;
  // A slot also has to hold the longest close frame.
  static constexpr size_t SlotSize =
    static_cast<size_t>(MAX_FRAME) + 4 > MaxControl + 2 ? static_cast<size_t>(MAX_FRAME) + 4 : MaxControl + 2;

  struct Slot {
    uint16_t len;
    uint8_t wire[SlotSize];
  };

  Slot _slots[FRAMES];
  uint8_t _control[MaxControl + 2];
  uint16_t _control_len; // 0: the control place is free
  uint16_t _pos;         // bytes sent of the frame that is partly sent
  int _head, _count;
  bool _sending_control;
  bool _closing;       // a close was queued
  bool _close_started; // and can no longer be replaced

  static uint16_t writeControl(uint8_t* wire, uint8_t opcode, const uint8_t* data, size_t len) {
    wire[0] = 0x80 | opcode;
    wire[1] = static_cast<uint8_t>(len);
    if (len) memcpy(wire + 2, data, len);
    return static_cast<uint16_t>(len + 2);
  }
};
