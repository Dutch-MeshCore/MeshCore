#pragma once

// DMC: when there is enough internal memory for the web client. Standard C++ only.

#include <stdint.h>

namespace CompanionWebMemory {
const uint32_t SERVER = 8 * 1024;   // routes and connections
const uint32_t TASK = 8 * 1024;     // stack of the library's task. It stays after the first start
const uint32_t NAME = 10 * 1024;    // the .local name (mDNS)
const uint32_t LEFT = 24 * 1024;    // for Wi-Fi at work and the rest of the radio
const uint32_t PAGE = 24 * 1024;    // sending the page, measured on a board without PSRAM

// Whether to send the page now, while `sending` other browsers are getting it: those may still have to take
// their memory. With Bluetooth on, a board without PSRAM has room for one at a time.
inline bool pageFits(uint32_t free_bytes, uint32_t sending) { return free_bytes >= (sending + 1) * PAGE + LEFT; }

inline bool serverFits(uint32_t free_bytes, uint32_t largest_block, bool opened_before) {
  return free_bytes >= SERVER + LEFT + (opened_before ? 0 : TASK) && largest_block >= TASK;
}

// Leaves enough to open the server again.
inline bool nameFits(uint32_t free_bytes, uint32_t largest_block) {
  return free_bytes >= NAME && largest_block >= NAME && serverFits(free_bytes - NAME, largest_block - NAME, true);
}
}
