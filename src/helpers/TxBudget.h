#pragma once

// Airtime budget bucket used by the Dispatcher to pace transmissions.
// It holds up to window_ms * duty_cycle of airtime and refills at
// duty_cycle ms per elapsed ms. The Dispatcher keeps one bucket per radio
// preset (see radio2), so each preset is held to its own band's limit.

struct TxBudget {
  unsigned long budget_ms = 0;
  unsigned long last_update = 0;
  float carry = 0;   // fraction of a ms earned but not yet added

  void reset(unsigned long now, unsigned long window_ms, float duty_cycle) {
    budget_ms = (unsigned long)(window_ms * duty_cycle);
    last_update = now;
    carry = 0;
  }

  void refill(unsigned long now, unsigned long window_ms, float duty_cycle) {
    unsigned long elapsed = now - last_update;
    unsigned long max_budget = (unsigned long)(window_ms * duty_cycle);
    float add = elapsed * duty_cycle + carry;   // truncating the fraction lost up to 1 ms per call
    if (add >= 1.0f) {
      budget_ms += (unsigned long)add;
      carry = add - (unsigned long)add;
      if (budget_ms > max_budget) budget_ms = max_budget;
      last_update = now;
    }
  }

  void spend(unsigned long t) {
    budget_ms = t > budget_ms ? 0 : budget_ms - t;
  }
};
