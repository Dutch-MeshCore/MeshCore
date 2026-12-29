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
// for the others nothing changes. An app can also ask for the time at which the radio heard each packet, on
// the running clock of the radio: a frame can wait for a slow connection. The frames are in docs/companion_rx_log_reference.md.
//
// This header holds no radio, so it runs on `native`. The rest is in CompanionRxLogHook.cpp.
class CompanionRxLog {
public:
  static const uint8_t COMMAND = 56, REPLY = 24, TYPE = 209, LAYOUT = 1;
  static const uint8_t PUSH = 0x88, PUSH_PART = 0xD1, PUSH_TIMED = 0xD2;
  static const uint8_t LONG_PACKETS = 1, WITH_TIME = 2;   // what an app can ask for, bits
  static const size_t LONGEST = 173;       // a frame that fits every link: Bluetooth has an MTU of 176
  static const size_t HEADER = 6;          // of a part. PUSH_TIMED has 4 bytes more, the time

  // Does it matter who asked for long packets?
  static bool isLong(int len) { return len + 3 > (int)LONGEST; }

  // `longs` and `timed` have a bit for each client that wants long packets, or every packet with its time.
  // `heard` is millis() when it came in. `write(mask, frame, len)` sends to clients and returns whether they
  // all took it.
  template <class Write>
  void log(uint8_t longs, uint8_t timed, uint32_t heard, float snr, float rssi, const uint8_t* raw, int len,
      uint8_t* out, Write write) {
    const uint8_t signal = (uint8_t)(int8_t)(snr * 4), strength = (uint8_t)(int8_t)rssi;
    longs = isLong(len) ? longs & ~timed : 0;
    out[1] = signal;
    out[2] = strength;
    if (longs) {
      out[0] = PUSH_PART;
      out[3] = _number++;
      parts(longs, HEADER, raw, len, out, write);
    }
    if (timed) {
      out[0] = PUSH_TIMED;
      out[3] = _timed_number++;   // its own, so that a gap is a missed packet for both kinds
      putTime(&out[HEADER], heard);
      parts(timed, HEADER + 4, raw, len, out, write);
    }

    const uint8_t others = (uint8_t)~(longs | timed);
    if (others == 0 || len + 3 > MAX_FRAME_SIZE) return;
    out[0] = PUSH;
    memcpy(&out[3], raw, len);
    write(others, out, len + 3);
  }

  // The answer to `56, 209, <bits>`: its length, 0 = another question. `now` is millis().
  static size_t answer(const uint8_t* question, size_t len, uint8_t& wants, uint32_t now, uint8_t* out) {
    if (len < 3 || question[0] != COMMAND || question[1] != TYPE) return 0;
    wants = question[2] & (LONG_PACKETS | WITH_TIME);
    out[0] = REPLY;
    out[1] = TYPE;
    out[2] = LAYOUT;
    out[3] = wants;
    if (!(wants & WITH_TIME)) return 4;
    putTime(&out[4], now);
    return 8;
  }

private:
  uint8_t _number = 0, _timed_number = 0;   // of the next packet

  static void putTime(uint8_t* out, uint32_t time) {
    for (int i = 0; i < 4; i++) out[i] = (uint8_t)(time >> (8 * i));
  }

  // The rest of the header is in `out`.
  template <class Write>
  static void parts(uint8_t clients, size_t header, const uint8_t* raw, size_t len, uint8_t* out, Write& write) {
    out[4] = (uint8_t)len;
    for (uint8_t client = 1; client; client <<= 1) {   // a full link is only a gap for that client
      if (!(clients & client)) continue;
      for (size_t at = 0, n; at < len; at += n) {
        n = len - at < LONGEST - header ? len - at : LONGEST - header;
        out[5] = (uint8_t)at;
        memcpy(&out[header], &raw[at], n);
        if (!write(client, out, header + n)) break;
      }
    }
  }
};
