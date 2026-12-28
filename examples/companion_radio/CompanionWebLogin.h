// From Elektr0Vodka/meshcomod, commit d07ed8d7, MIT license
#pragma once

// The login of the web client. The HTTP task and the main loop both use it, and CompanionWebGate uses the same
// CompanionWebAuth. So every function takes the lock of `Env` (see CompanionWebGate.h) for as long as it reads or
// changes that, and never while something is sent or written to flash: the callers do that before or after.
// Standard C++ only.

#include <mutex>
#include "CompanionWebAuth.h"

template <class Env>
class CompanionWebLogin {
public:
  using Token = CompanionWebAuth::Token;
  enum class Reply { Ok, BadPassword, Locked, Unavailable };

  CompanionWebLogin(CompanionWebAuth& auth, Env& env) : _auth(auth), _env(env) {}

  // --- HTTP task ---

  // `retry`: seconds, if locked.
  Reply login(const char* supplied, size_t length, Token& id, unsigned& retry) {
    std::lock_guard<Env> guard(_env);
    if (_enabled && !_required) {
      _auth.open(_env.now(), id);
      return Reply::Ok;
    }
    if (!_enabled || !_password[0]) return Reply::Unavailable;
    switch (_auth.login(_env.now(), _password, supplied, length, id, retry)) {
      case CompanionWebAuth::Result::Ok:
        _logged_in = true;
        return Reply::Ok;
      case CompanionWebAuth::Result::Locked:
        return Reply::Locked;
      default:
        return Reply::BadPassword;
    }
  }

  // Ok, Denied, or Full if a ticket was asked for and none is free.
  CompanionWebAuth::Result session(const char* id, Token* ticket = nullptr) {
    std::lock_guard<Env> guard(_env);
    return _auth.session(_env.now(), id, ticket);   // while off there is none
  }

  void logout(const char* id) {
    std::lock_guard<Env> guard(_env);
    _auth.logout(id);
  }

  // --- Main loop ---

  // Ends all sessions in the same step, so none that was opened with the old password is left. Call it after the
  // password was saved. Empty: nobody can log in.
  void setPassword(const char* password) {
    std::lock_guard<Env> guard(_env);
    strncpy(_password, password, CompanionWebAuth::MaxPassword);   // pads with zeros, as _auth.login() wants it
    _logged_in = false;                                            // that was with the old password
    _auth.reset();
  }

  void getPassword(char (&password)[CompanionWebAuth::MaxPassword + 1]) {
    std::lock_guard<Env> guard(_env);
    memcpy(password, _password, sizeof(_password));
  }

  // Off ends all sessions, and a request that is still being answered cannot open a new one.
  void setEnabled(bool on) {
    std::lock_guard<Env> guard(_env);
    _enabled = on;
    if (!on) _auth.reset();
  }

  // Does a browser need the password? On ends all sessions, since they can be opened without it.
  void setRequired(bool on) {
    std::lock_guard<Env> guard(_env);
    if (on && !_required) _auth.reset();
    _required = on;
  }

  bool required() {
    std::lock_guard<Env> guard(_env);
    return _required;
  }

  bool enabled() {
    std::lock_guard<Env> guard(_env);
    return _enabled;
  }

  // True once after a login with the current password.
  bool takeLoggedIn() {
    std::lock_guard<Env> guard(_env);
    const bool was = _logged_in;
    _logged_in = false;
    return was;
  }

  int browsers() {
    std::lock_guard<Env> guard(_env);
    return _auth.socketCount();
  }

private:
  CompanionWebAuth& _auth;
  Env& _env;
  char _password[CompanionWebAuth::MaxPassword + 1] = {};
  bool _enabled = true;
  bool _required = true;
  bool _logged_in = false;
};
