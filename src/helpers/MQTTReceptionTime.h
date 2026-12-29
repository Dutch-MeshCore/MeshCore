#pragma once

// DMC: when the radio had a packet, for the MQTT messages. A packet waits in the queue of the bridge: for its
// turn, for a retry, or for a broker that is away. The queue keeps millis(), as the clock may not be set yet
// when the packet comes in. So its time is the clock of now minus how long it waited.
//
// `now` and `now_ms` are read together. The wait is right when millis() started again meanwhile (49 days).

#include <stdint.h>
#include <sys/time.h>

static inline struct timeval mqttReceptionTime(struct timeval now, uint32_t now_ms, uint32_t received_ms) {
  const uint32_t waited = now_ms - received_ms;
  struct timeval heard = now;
  heard.tv_sec -= waited / 1000;
  heard.tv_usec -= (waited % 1000) * 1000L;
  if (heard.tv_usec < 0) {
    heard.tv_usec += 1000000L;
    heard.tv_sec--;
  }
  return heard.tv_sec < 0 ? now : heard;   // before 1970: this clock was never set
}
