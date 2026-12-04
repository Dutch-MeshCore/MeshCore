#pragma once

// Airtime budget bucket used by the Dispatcher to pace transmissions.
// It holds up to window_ms * duty_cycle of airtime and refills at
// duty_cycle ms per elapsed ms. The Dispatcher keeps one bucket per radio
// preset (see radio2), so each preset is held to its own band's limit.

struct TxBudget {
  unsigned long budget_ms = 0;
  unsigned long last_update = 0;

  void reset(unsigned long now, unsigned long window_ms, float duty_cycle) {
    budget_ms = (unsigned long)(window_ms * duty_cycle);
    last_update = now;
  }

  void refill(unsigned long now, unsigned long window_ms, float duty_cycle) {
    unsigned long elapsed = now - last_update;
    unsigned long max_budget = (unsigned long)(window_ms * duty_cycle);
    unsigned long add = (unsigned long)(elapsed * duty_cycle);
    if (add > 0) {
      budget_ms += add;
      if (budget_ms > max_budget) budget_ms = max_budget;
      last_update = now;
    }
  }

  void spend(unsigned long t) {
    budget_ms = t > budget_ms ? 0 : budget_ms - t;
  }
};
