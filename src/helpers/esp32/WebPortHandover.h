// From Elektr0Vodka/meshcomod, commit d07ed8d7, MIT license
#pragma once

// Port 80 goes from the web login (CompanionWebServer) to an update and back. Pure C++, tested natively.

#include <stdint.h>

// What keeps the web login off port 80. Each takes back only its own, so that a failed `ota update` does not open the
// port again while the page of `ota start` uses it.
class WebPortHold {
public:
  enum Reason : uint8_t {
    Download = 1,     // `ota update`, `ota url`
    UpdatePage = 2,   // `ota start`, until a restart
  };
  void add(Reason reason) { _reasons |= reason; }
  void remove(Reason reason) { _reasons &= ~reason; }
  bool any() const { return _reasons != 0; }
  // For `get web.status`.
  const char* text() const {
    return _reasons & UpdatePage ? "closed, update page open until a restart" : "closed for an update";
  }

private:
  uint8_t _reasons = 0;
};

// Waits until nobody listens on the port, then opens it. Port has:
//   bool free()          nobody listens on it
//   bool open()          false: it did not work, try again
//   void wait(uint32_t ms)
template <class Port>
bool openWebPort(Port& port, uint32_t max_wait_ms) {
  const uint32_t step = 20;
  for (uint32_t waited = 0;; waited += step) {
    if (port.free() && port.open()) return true;
    if (waited >= max_wait_ms) return false;
    port.wait(step);
  }
}
