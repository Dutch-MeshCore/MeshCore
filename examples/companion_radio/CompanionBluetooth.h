#pragma once

#include <string.h>
#include <helpers/BaseSerialInterface.h>

// DMC: Bluetooth that can be switched off and on, in builds with the web client. It takes about 50 KB
// of memory as soon as it starts, so it only starts when somebody switches it on. Switching it off
// ends the connection at once, but that memory only comes back with a restart.
class CompanionBluetooth : public BaseSerialInterface {
public:
  typedef bool (*Start)();   // false: it cannot start now

  CompanionBluetooth(BaseSerialInterface& link, Start start) : _link(link), _start(start) { }

  // The saved choice, before the interfaces are enabled.
  void setWanted(bool on) { _wanted = on; }

  // False: it could not start, and stays off.
  bool turn(bool on) {
    _wanted = on;
    if (on) enable();
    else disable();
    if (on && !isEnabled()) _wanted = false;
    return isEnabled() == on;
  }

  void enable() override {
    if (!_wanted) return;
    if (!_started) _started = _start();
    if (_started) _link.enable();
  }
  void disable() override { if (_started) _link.disable(); }
  bool isEnabled() const override { return _started && _link.isEnabled(); }

  bool isConnected() const override { return isEnabled() && _link.isConnected(); }
  void loop() override { if (_started) _link.loop(); }
  bool isWriteBusy() const override { return isEnabled() && _link.isWriteBusy(); }
  size_t writeFrame(const uint8_t src[], size_t len) override { return isEnabled() ? _link.writeFrame(src, len) : 0; }
  size_t checkRecvFrame(uint8_t dest[]) override { return isEnabled() ? _link.checkRecvFrame(dest) : 0; }

  // `get ble.enabled` and `set ble.enabled <value>`.
  enum class Command { None, Get, On, Off, Invalid };
  static Command parse(const char* command) {
    if (strcmp(command, "get ble.enabled") == 0) return Command::Get;
    if (strncmp(command, "set ble.enabled", 15) != 0 || (command[15] != ' ' && command[15] != 0)) return Command::None;
    const char* value = command[15] ? &command[16] : "";
    if (strcmp(value, "1") == 0 || strcmp(value, "on") == 0) return Command::On;
    if (strcmp(value, "0") == 0 || strcmp(value, "off") == 0) return Command::Off;
    return Command::Invalid;
  }

  // Free internal memory, and the largest piece of it, that a start needs: about 50 KB, and what the
  // page needs next to it. Without the check a start with too little memory never returns.
  static bool fits(size_t free, size_t block) { return free >= 88 * 1024 && block >= 40 * 1024; }

private:
  BaseSerialInterface& _link;
  Start _start;
  bool _wanted = false, _started = false;
};
