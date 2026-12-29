#pragma once

#include <stddef.h>
#include <stdint.h>
#include <string.h>
#include <MeshCore.h>
#include <helpers/BaseSerialInterface.h>

// DMC: the packets that the radio hears, for an app that wants every one of them.
//
// MyMesh::logRxRaw() pushes a packet as one frame (0x88), and leaves out what does not fit: over 173 bytes.
// A longer frame is no option. Some apps skip it on USB and then read its bytes as frames, and Bluetooth of
// the ESP32 builds cuts off what is over 173 bytes. So an app that asks gets a long packet in parts, and
// for the others nothing changes. The frames are in docs/companion_rx_log_reference.md.
//
// This header holds no radio, so it runs on `native`. The rest is in CompanionRxLogHook.cpp.
class CompanionRxLog {
public:
  static const uint8_t COMMAND = 56, REPLY = 24, TYPE = 209, LAYOUT = 1;
  static const uint8_t PUSH = 0x88, PUSH_PART = 0xD1;
  static const uint8_t LONG_PACKETS = 1;   // what an app can ask for, bits
  static const size_t LONGEST = 173;       // a frame that fits every link: Bluetooth has an MTU of 176
  static const size_t HEADER = 6;          // of a part

  // Does it matter who asked?
  static bool isLong(int len) { return len + 3 > (int)LONGEST; }

  // `asked` has a bit for each client that wants long packets. `write(mask, frame, len)` sends to clients
  // and returns whether they all took it.
  template <class Write>
  void log(uint8_t asked, float snr, float rssi, const uint8_t* raw, int len, uint8_t* out, Write write) {
    const uint8_t signal = (uint8_t)(int8_t)(snr * 4), strength = (uint8_t)(int8_t)rssi;
    if (!isLong(len)) asked = 0;

    if (asked) {
      for (uint8_t client = 1; client; client <<= 1) {   // a full link is only a gap for that client
        if (!(asked & client)) continue;
        for (size_t at = 0, n; at < (size_t)len; at += n) {
          n = part(out, _number, signal, strength, raw, len, at);
          if (!write(client, out, HEADER + n)) break;
        }
      }
      _number++;
    }

    const uint8_t others = (uint8_t)~asked;
    if (others == 0 || len + 3 > MAX_FRAME_SIZE) return;
    out[0] = PUSH;
    out[1] = signal;
    out[2] = strength;
    memcpy(&out[3], raw, len);
    write(others, out, len + 3);
  }

  // The answer to `56, 209, <bits>`: its length, 0 = another question.
  static size_t answer(const uint8_t* question, size_t len, uint8_t& wants, uint8_t* out) {
    if (len < 3 || question[0] != COMMAND || question[1] != TYPE) return 0;
    wants = question[2] & LONG_PACKETS;
    out[0] = REPLY;
    out[1] = TYPE;
    out[2] = LAYOUT;
    out[3] = wants;
    return 4;
  }

private:
  uint8_t _number = 0;   // of the next long packet

  // Returns how many bytes of the packet are in it.
  static size_t part(uint8_t* out, uint8_t number, uint8_t signal, uint8_t strength, const uint8_t* raw, size_t len, size_t at) {
    const size_t n = len - at < LONGEST - HEADER ? len - at : LONGEST - HEADER;
    out[0] = PUSH_PART;
    out[1] = signal;
    out[2] = strength;
    out[3] = number;
    out[4] = (uint8_t)len;
    out[5] = (uint8_t)at;
    memcpy(&out[HEADER], &raw[at], n);
    return n;
  }
};
