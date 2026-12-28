#pragma once

#include <stddef.h>
#include <stdint.h>
#include <string.h>

// DMC: how the radio did in the last 24 hours, one sample per 5 minutes, for the graphs of the web page.
// Only in RAM, and without the clock: sample n belongs to the moment (n + 1) x 5 minutes after the start.
//
// The main loop can be late. A sample that is less than 5 minutes late keeps its number, and the next one is
// taken at its own time. When whole steps went by, the sample gets the number of the last one and the numbers
// before it stay without a sample: nothing is made up and every other sample keeps its time. What was counted
// since the previous sample is in the one after the gap.
//
// This header holds no radio and no clock, so it runs on `native`. The rest is in CompanionSamplesHook.cpp.

// What the radio says now. The counters go on from the start.
struct CompanionReading {
  uint16_t battery_mv;                   // 0 = unknown
  float noise_floor, last_rssi, last_snr;
  uint32_t sending_ms, receiving_ms;
  uint32_t received, sent, errors;       // packets
  uint32_t free_bytes;
};

class CompanionSamples {
public:
  static const uint32_t PERIOD = 300000;   // millis
  static const uint32_t KEPT = 288;        // 24 hours
  static const uint8_t KINDS = 6;          // channels, direct messages, adverts, confirmations and paths, requests, others
  static const size_t SAMPLE = 18 + 2 * KINDS, HEADER = 18, QUESTION = 6;
  static const uint8_t PER_ANSWER = 5;     // 168 bytes, a frame has room for 176
  static const uint8_t COMMAND = 56, REPLY = 24, TYPE = 208, LAYOUT = 1;

  // A packet that the radio heard, by its first byte. The page counts in the same way, see packetKind in samples.js.
  void heard(uint8_t header) {
    static const uint8_t KIND[16] = { 4, 4, 1, 3, 2, 0, 0, 4, 3, 5, 3, 5, 5, 5, 5, 5 };
    uint16_t& n = _kinds[KIND[(header >> 2) & 15]];
    if (n < 0xFFFF) n++;
  }

  // Measure and call add()?
  bool due(uint32_t now) const { return now - _last >= PERIOD; }

  void add(uint32_t now, const CompanionReading& r) {
    const uint32_t steps = (now - _last) / PERIOD;
    if (steps == 0) return;
    for (uint32_t i = 0; i + 1 < steps && i < KEPT; i++) at(_count + i)[PRESENT] = 0;
    _last += steps * PERIOD;
    _count += steps;

    uint8_t* p = at(_count - 1);
    p = put16(p, r.battery_mv);
    *p++ = (uint8_t)signedByte(r.noise_floor);
    *p++ = (uint8_t)signedByte(r.last_rssi);
    *p++ = (uint8_t)signedByte(r.last_snr * 4);
    *p++ = 1;   // PRESENT
    p = put16(p, since(r.sending_ms, _before.sending_ms, 100));
    p = put16(p, since(r.receiving_ms, _before.receiving_ms, 100));
    p = put16(p, since(r.received, _before.received));
    p = put16(p, since(r.sent, _before.sent));
    p = put16(p, since(r.errors, _before.errors));
    p = put16(p, atMost16(r.free_bytes / 1024));
    for (uint16_t& n : _kinds) {
      p = put16(p, n);
      n = 0;
    }
    _before = r;
  }

  // The answer to `56, 208, <u32 first>`: its length, 0 = another question or no room. The layout is in
  // docs/companion_web_client_reference.md. The samples follow each other, so it stops before a gap and
  // starts after one.
  size_t answer(const uint8_t* question, size_t len, uint32_t now, uint8_t* out, size_t room) const {
    if (len < QUESTION || question[0] != COMMAND || question[1] != TYPE || room < HEADER) return 0;
    uint32_t first = question[2] | (uint32_t)question[3] << 8 | (uint32_t)question[4] << 16 | (uint32_t)question[5] << 24;
    if (_count > KEPT && first < _count - KEPT) first = _count - KEPT;
    while (first < _count && !at(first)[PRESENT]) first++;

    size_t size = HEADER;
    uint8_t n = 0;
    while (n < PER_ANSWER && first < _count && first + n < _count && size + SAMPLE <= room && at(first + n)[PRESENT]) {
      memcpy(&out[size], at(first + n), SAMPLE);
      out[size + PRESENT] = 0;
      size += SAMPLE;
      n++;
    }

    out[0] = REPLY;
    out[1] = TYPE;
    out[2] = LAYOUT;
    put16(&out[3], PERIOD / 1000);
    put32(&out[5], _count);
    put32(&out[9], (now - _last) / 1000);
    put32(&out[13], first);
    out[17] = n;
    return size;
  }

private:
  static const size_t PRESENT = 5;   // the spare byte of a sample, 0 in an answer

  uint8_t _ring[KEPT][SAMPLE] = {};  // as in the answer
  uint32_t _count = 0;               // the number of the next sample
  uint32_t _last = 0;                // when the newest one was due. millis() starts at 0 too
  CompanionReading _before = {};
  uint16_t _kinds[KINDS] = {};       // since the newest sample

  uint8_t* at(uint32_t n) { return _ring[n % KEPT]; }
  const uint8_t* at(uint32_t n) const { return _ring[n % KEPT]; }

  static uint16_t atMost16(uint32_t v) { return v > 0xFFFF ? 0xFFFF : (uint16_t)v; }

  // A counter that went back was reset, so it counts from 0. Dividing first keeps the rest for the next sample.
  static uint16_t since(uint32_t now, uint32_t before, uint32_t unit = 1) {
    return atMost16(now < before ? now / unit : now / unit - before / unit);
  }

  static int8_t signedByte(float v) { return v <= -128 ? -128 : v >= 127 ? 127 : (int8_t)v; }

  static uint8_t* put16(uint8_t* p, uint16_t v) {
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
    return p + 2;
  }
  static void put32(uint8_t* p, uint32_t v) { put16(put16(p, (uint16_t)v), (uint16_t)(v >> 16)); }
};
