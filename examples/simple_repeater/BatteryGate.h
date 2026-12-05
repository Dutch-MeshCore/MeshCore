#pragma once

#include <stdint.h>

// Battery gate: on a low battery the repeater stops relaying other nodes'
// traffic, while it keeps advertising and answering logins, CLI and status
// requests. Once the battery has recovered it relays again on its own.
//
// Two thresholds give hysteresis: suspend below `cut`, resume at or above
// `resume` (resume > cut). A reading in between changes nothing. On top of
// that, a state only changes after DEBOUNCE_SAMPLES readings in a row are past
// the threshold, so a TX sag or a short charging spike never flips it.
//
// Readings below MIN_VALID_MV mean "no battery reading" (boards without a
// sense line report 0). They never count towards suspending, and while
// suspended they count towards resuming: the gate fails open rather than
// leaving a repeater deaf because its battery sense broke.
//
// Pure logic: the caller supplies every reading and the time, so this is
// unit-tested on the native env.
class BatteryGate {
public:
  static const uint8_t DEBOUNCE_SAMPLES = 6;          // consecutive readings needed to change state
  static const uint32_t SAMPLE_INTERVAL_MS = 10000;   // how often the repeater feeds a reading
  static const uint16_t MIN_VALID_MV = 1000;          // below this the board has no usable reading
  static const uint16_t MIN_CUT_MV = 2000;
  static const uint16_t MAX_RESUME_MV = 30000;
  static const uint16_t DEFAULT_CUT_MV = 3400;
  static const uint16_t DEFAULT_RESUME_MV = 3600;

  enum Change { NO_CHANGE, SUSPENDED, RESUMED };

  static bool validThresholds(uint16_t cut, uint16_t resume) {
    return cut >= MIN_CUT_MV && resume <= MAX_RESUME_MV && resume > cut;
  }

  BatteryGate() { reset(0); clearStats(); }

  // Back to forwarding with no debounce in progress (feature turned off/on).
  // Counters are kept; clearStats() resets those.
  void reset(uint32_t now_secs) {
    _suspended = false;
    _run = 0;
    _since = now_secs;
  }

  void clearStats() {
    _suspend_count = 0;
    _blocked = 0;
  }

  // Feed one battery reading. Returns what changed, if anything.
  Change sample(uint16_t mv, uint16_t cut, uint16_t resume, uint32_t now_secs) {
    _last_mv = mv;
    bool valid = mv >= MIN_VALID_MV;
    _has_reading = valid;

    bool toward_change = _suspended ? (!valid || mv >= resume)
                                    : (valid && mv < cut);
    if (!toward_change) {
      _run = 0;
      return NO_CHANGE;
    }
    if (_run < DEBOUNCE_SAMPLES) _run++;
    if (_run < DEBOUNCE_SAMPLES) return NO_CHANGE;

    _run = 0;
    _since = now_secs;
    _suspended = !_suspended;
    if (_suspended) {
      if (_suspend_count != UINT32_MAX) _suspend_count++;
      return SUSPENDED;
    }
    return RESUMED;
  }

  // Forwarding verdict for one packet; counts the packets held back.
  bool allowForward() {
    if (!_suspended) return true;
    if (_blocked != UINT32_MAX) _blocked++;
    return false;
  }

  bool isSuspended() const { return _suspended; }
  bool hasReading() const { return _has_reading; }
  uint16_t lastMilliVolts() const { return _last_mv; }
  uint32_t suspendCount() const { return _suspend_count; }
  uint32_t blockedCount() const { return _blocked; }
  uint32_t secondsInState(uint32_t now_secs) const { return now_secs - _since; }

private:
  bool _suspended;
  bool _has_reading = false;
  uint8_t _run;            // consecutive readings past the threshold for the next state
  uint16_t _last_mv = 0;
  uint32_t _since;         // time of the last state change (or reset)
  uint32_t _suspend_count;
  uint32_t _blocked;
};
