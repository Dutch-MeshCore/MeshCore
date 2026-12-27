#pragma once

#include <stddef.h>
#include <stdint.h>
#include <string.h>

// The messages of the companion, kept for every client to read once.
// Frames are stored in the newest format: codes 16 (direct), 17 (channel) and 27 (channel data).

// Rewrites a message frame for the app version of the reader. Returns the new length.
inline int companionMessageForVersion(uint8_t* frame, int len, uint8_t app_ver) {
  if (app_ver >= 3 || len < 4 || (frame[0] != 16 && frame[0] != 17)) return len;
  frame[0] = frame[0] == 16 ? 7 : 8;
  memmove(&frame[1], &frame[4], len - 4);   // without SNR and two reserved bytes
  return len - 3;
}

// Over an array of SIZE frames that it does not own, oldest first. `Frame` has len, buf[] and
// isChannelMsg(). A reader is a client number, 0 to 7.
template <class Frame, int SIZE>
class CompanionHistory {
public:
  explicit CompanionHistory(Frame* frames) : _frames(frames) {
    for (int r = 0; r < READERS; r++) _held[r] = -1;
  }

  // `only`: the one client that may read this message, -1 for every client.
  void add(const uint8_t* frame, int len, int only = -1) {
    if (len <= 0 || len > (int)sizeof(_frames->buf)) return;
    if (only != -1 && !isReader(only)) return;
    if (_count == SIZE) removeAt(victim());

    _frames[_count].len = len;
    memcpy(_frames[_count].buf, frame, len);
    _waits[_count] = only == -1 ? 0xFF : (uint8_t)(1 << only);
    _flags[_count] = only == -1 ? 0 : PRIVATE;
    _count++;
  }

  // Copies the oldest message that this reader has not read. It stays unread until taken().
  int take(int reader, uint8_t* frame) {
    if (!isReader(reader)) return 0;
    _known |= 1 << reader;
    _held[reader] = -1;
    for (int i = 0; i < _count; i++) {
      if (!(_waits[i] & (1 << reader))) continue;
      _held[reader] = i;
      memcpy(frame, _frames[i].buf, _frames[i].len);
      return _frames[i].len;
    }
    return 0;
  }

  // What became of the frame of take(): false if it did not reach the client.
  void taken(int reader, bool written) {
    if (!isReader(reader)) return;
    int i = _held[reader];
    _held[reader] = -1;
    if (i < 0 || !written) return;
    _waits[i] &= ~(1 << reader);
    _flags[i] |= READ;
    if (_flags[i] & PRIVATE) removeAt(i);
  }

  int unread() const {
    int n = 0;
    for (int i = 0; i < _count; i++) {
      if (!(_flags[i] & READ)) n++;
    }
    return n;
  }

  int count() const { return _count; }

  // For a new connection of this client: drops what only the earlier one could read.
  void forgetPrivate(int reader) {
    if (!isReader(reader)) return;
    _held[reader] = -1;
    for (int i = _count - 1; i >= 0; i--) {
      if ((_flags[i] & PRIVATE) && _waits[i] == (1 << reader)) removeAt(i);
    }
  }

  // The slot got another key: what every known client has read of the old channel goes.
  // A message that one of them has not read stays.
  void forgetChannel(uint8_t slot) {
    for (int i = _count - 1; i >= 0; i--) {
      if (readByAll(i) && slotOf(_frames[i]) == slot) removeAt(i);
    }
  }

private:
  static const int READERS = 8;
  static const uint8_t READ = 1;      // at least one client has it
  static const uint8_t PRIVATE = 2;

  Frame* _frames;
  uint8_t _waits[SIZE];   // readers that still have to read it
  uint8_t _flags[SIZE];
  int _held[READERS];     // index given out by take(), -1 = none
  int _count = 0;
  uint8_t _known = 0;     // readers that have asked for a message

  static bool isReader(int r) { return r >= 0 && r < READERS; }

  bool readByAll(int i) const { return (_flags[i] & READ) && !(_waits[i] & _known); }

  static int slotOf(const Frame& f) {
    if (!f.isChannelMsg()) return -1;
    int at = f.buf[0] == 8 ? 1 : 4;
    return f.len > at ? f.buf[at] : -1;
  }

  // The oldest of: read by every known client, else read by one, else unread.
  // In the last two groups channel messages go first.
  int victim() const {
    int best = 0, best_rank = 5;
    for (int i = 0; i < _count; i++) {
      int rank = (_flags[i] & READ) ? 1 : 3;
      if (!_frames[i].isChannelMsg()) rank++;
      if (readByAll(i)) rank = 0;
      if (rank < best_rank) {
        best = i;
        best_rank = rank;
      }
    }
    return best;
  }

  void removeAt(int idx) {
    _count--;
    for (int i = idx; i < _count; i++) {
      _frames[i] = _frames[i + 1];
      _waits[i] = _waits[i + 1];
      _flags[i] = _flags[i + 1];
    }
    for (int r = 0; r < READERS; r++) {
      if (_held[r] == idx) _held[r] = -1;
      else if (_held[r] > idx) _held[r]--;
    }
  }
};
