#pragma once

#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "../MeshCore.h"
#include "MQTTConnectionPolicy.h"
#include "UTF8Helpers.h"

// The neighbours of the settings page: what the table keeps from an advert, the snapshot the main
// loop makes of the table, and the JSON of GET /api/neighbours. No firmware includes: host-tested
// by test/test_neighbour_page.
namespace NeighbourPage {

#if defined(MAX_NEIGHBOURS) && MAX_NEIGHBOURS > 0
static const int kMaxRows = MAX_NEIGHBOURS;
#else
static const int kMaxRows = 50;
#endif
static_assert(kMaxRows <= 255, "Snapshot::count is 8 bits");

// The longest name an advert can carry: its data without the flags byte. With a position, which
// takes 8 bytes, it is 23.
static const int kMaxName = MAX_ADVERT_DATA_SIZE - 1;

static const uint32_t kUnknownAge = 0xFFFFFFFF;
static const uint32_t kWatchMs = 15000;    // a request keeps the snapshot this long
static const uint32_t kRefreshMs = 5000;   // and it is filled again this often

// Name and position from an advert; 0,0 is no position. No initialisers: the table is cleared with
// memset, and that is an empty entry too.
struct Details {
  int32_t lat, lon;   // millionths of a degree
  char name[kMaxName + 1];
};

struct Row {
  uint8_t key[4];
  int8_t snr4;        // SNR times 4
  Details details;
  uint32_t age;       // seconds, or kUnknownAge
};

struct Snapshot {
  int32_t self_lat, self_lon;
  uint8_t count;
  Row rows[kMaxRows];
};

inline void clear(Details& d) {
  memset(&d, 0, sizeof(d));
}

// Stores 0,0 for a place that does not exist.
inline void setPosition(int32_t& lat, int32_t& lon, int32_t new_lat, int32_t new_lon) {
  const bool valid = new_lat >= -90000000 && new_lat <= 90000000 &&
                     new_lon >= -180000000 && new_lon <= 180000000;
  lat = valid ? new_lat : 0;
  lon = valid ? new_lon : 0;
}

// An advert describes the whole node, so what it leaves out is cleared.
inline void setDetails(Details& d, const char* name, bool has_pos, int32_t lat, int32_t lon) {
  clear(d);
  const size_t len = mesh::validUtf8PrefixLength(name, sizeof(d.name) - 1);
  if (len) memcpy(d.name, name, len);
  if (has_pos) setPosition(d.lat, d.lon, lat, lon);
}

// `heard` is a wall-clock time, so an age needs both times from the same clock: unknown when the
// clock was set in between or went back.
inline uint32_t heardAge(uint32_t heard, uint32_t now) {
  if (heard == 0 || now < heard) return kUnknownAge;
  if (now >= MQTTConnectionPolicy::kSyncedClockEpoch && heard < MQTTConnectionPolicy::kSyncedClockEpoch) {
    return kUnknownAge;
  }
  return now - heard;
}

// Writes the JSON in pieces of any size, one row at a time. The snapshot must stay unchanged until
// the last piece.
class Writer {
public:
  explicit Writer(const Snapshot* s) : _s(s), _next(kHead), _len(0), _pos(0) {}

  // Returns 0 only at the end: the web server takes 0 as the end of the answer.
  size_t read(char* out, size_t max) {
    size_t done = 0;
    while (done < max) {
      if (_pos == _len && !fill()) break;
      size_t n = _len - _pos;
      if (n > max - done) n = max - done;
      memcpy(out + done, _buf + _pos, n);
      _pos += n;
      done += n;
    }
    return done;
  }

private:
  static const int kHead = -1;

  const Snapshot* _s;
  int _next;           // kHead, a row, _s->count for the tail, one more at the end
  size_t _len, _pos;
  char _buf[88 + 6 * kMaxName];   // the largest row: 87 bytes, the name with every byte as \u00xx, and a zero

  void put(const char* text) {
    const size_t n = strlen(text);
    if (n >= sizeof(_buf) - _len) return;
    memcpy(_buf + _len, text, n);
    _len += n;
  }

  void putNumber(long value) {
    char text[24];
    snprintf(text, sizeof(text), "%ld", value);
    put(text);
  }

  void putPosition(int32_t lat, int32_t lon) {
    if (lat == 0 && lon == 0) { put("null"); return; }
    put("[");
    putNumber(lat);
    put(",");
    putNumber(lon);
    put("]");
  }

  // Names come from other people's radios.
  void putEscaped(const char* text) {
    for (; *text; text++) {
      const unsigned char c = (unsigned char)*text;
      char piece[8] = {(char)c, 0};
      if (c < 0x20) snprintf(piece, sizeof(piece), "\\u%04x", c);
      else if (c == '"' || c == '\\') { piece[0] = '\\'; piece[1] = (char)c; piece[2] = 0; }
      put(piece);
    }
  }

  bool fill() {
    _len = _pos = 0;
    if (_next > _s->count) return false;
    if (_next == kHead) {
      put("{\"self\":");
      putPosition(_s->self_lat, _s->self_lon);
      put(",\"max\":");
      putNumber(kMaxRows);
      put(",\"list\":[");
    } else if (_next == _s->count) {
      put("]}");
    } else {
      putRow(_s->rows[_next], _next > 0);
    }
    _next++;
    return true;
  }

  void putRow(const Row& r, bool comma) {
    char text[32];
    snprintf(text, sizeof(text), "%s{\"key\":\"%02x%02x%02x%02x\"", comma ? "," : "",
             r.key[0], r.key[1], r.key[2], r.key[3]);
    put(text);
    put(",\"name\":\"");
    putEscaped(r.details.name);
    put("\",\"pos\":");
    putPosition(r.details.lat, r.details.lon);
    put(",\"snr4\":");
    putNumber(r.snr4);
    put(",\"age\":");
    if (r.age == kUnknownAge) {
      put("null");
    } else {
      snprintf(text, sizeof(text), "%lu", (unsigned long)r.age);
      put(text);
    }
    put("}");
  }
};

// What the main loop does with the one snapshot. `in_use`: an answer is still being sent from it,
// so it may not change. Free also ends the watch, so an old time cannot come back when millis()
// starts again at 0.
enum class Refresh : uint8_t { Keep, Build, Free };

inline Refresh nextStep(bool have, bool in_use, uint32_t wanted_until, uint32_t built_at, uint32_t now) {
  if (wanted_until == 0) return have ? Refresh::Free : Refresh::Keep;
  if ((int32_t)(wanted_until - now) <= 0) return Refresh::Free;
  if (!have) return Refresh::Build;
  if (in_use || now - built_at < kRefreshMs) return Refresh::Keep;
  return Refresh::Build;
}

}  // namespace NeighbourPage
