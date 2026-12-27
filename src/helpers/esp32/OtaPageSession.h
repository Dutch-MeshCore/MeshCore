#pragma once

// When the logins of the `start ota` page begin and end. Standard C++ only, tested natively.
// Gate: OtaPageGate. Entropy: EntropyGuard.

namespace OtaPageSession {

// A connection can outlive the server that accepted it: it must not log in any more. The session goes too, because the
// next `start ota` sets the password again before it can be refused.
template <class Gate>
void end() {
  Gate::setPassword("");
  Gate::clearSession();
}

// Starts a new session, which ends all earlier logins. Call it before the server listens. Without real random numbers
// nobody can log in.
template <class Gate, class Entropy>
bool renew() {
  const Entropy entropy;
  if (!entropy.ready()) {
    end<Gate>();
    return false;
  }
  Gate::newSession();
  return true;
}

// Call it first in `start ota`, before anything is claimed. Returns the error to reply, or nullptr to go on.
// `running`: the page is already open, so this start only renews the session.
template <class Gate, class Entropy>
const char* check(bool running) {
  if (!Gate::hasPassword()) return "Error: set an admin password first";
  if (running && !renew<Gate, Entropy>()) return "Error: secure random source unavailable";
  return nullptr;
}

}  // namespace OtaPageSession
