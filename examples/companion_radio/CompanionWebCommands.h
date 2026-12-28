#pragma once

// From Elektr0Vodka/meshcomod, commit d07ed8d7, MIT license.
//
// The `web.` commands of a build with the web client, and who may run them. Standard C++ only. A command from the
// mesh has no CliOrigin: its caller must not come here.

#include "CompanionBrowserPolicy.h"
#include "CompanionWebAuth.h"

enum class WebCommand : uint8_t {
  None,            // not one of these commands
  GetPassword,     // get web.password
  SetPassword,     // set web.password <8 to 64 bytes>
  ResetPassword,   // web.password reset
  GetEnabled,      // get web.enabled
  SetEnabled,      // set web.enabled 0|1|off|on
  GetStatus,       // get web.status
  GetLogin,        // get web.login
  SetLogin,        // set web.login 0|1|off|on: does a browser need the password?
  Invalid,         // set web.enabled or web.login with a wrong value
  InvalidPassword  // a password command written wrong: permission as for the others, checked first
};

struct WebCommandParsed {
  WebCommand cmd;
  const char* arg;   // SetPassword: the new password, inside `text`. Invalid and InvalidPassword: the reply.
  bool on;           // SetEnabled, SetLogin
};

// The `text` of an InvalidPassword can hold a password too: keep it out of logs and histories, as SetPassword.
inline WebCommandParsed parseWebCommand(const char* text) {
  const auto parsed = [](WebCommand cmd) { return WebCommandParsed{cmd, nullptr, false}; };
  const auto wrong = [](const char* reply) { return WebCommandParsed{WebCommand::InvalidPassword, reply, false}; };

  const char* p = text;
  if (takeCliWord(p, "web.password")) {
    if (takeCliWord(p, "reset") && !*p) return parsed(WebCommand::ResetPassword);
    return wrong("ERR: use web.password reset");
  }
  const bool read = takeCliWord(p, "get");
  if (!read && !takeCliWord(p, "set")) return parsed(WebCommand::None);

  const char* const name = p;
  if (takeCliWord(p, "web.password")) {
    if (read) return parsed(WebCommand::GetPassword);
    if (!*p) return wrong("ERR: use set web.password <new password>");
    // One blank or tab separates the password from the name. All that follows is the password, nothing is cut off.
    const char* const password = name + strlen("web.password") + 1;
    const size_t len = strlen(password);
    // A password field on a web page cannot take control characters, so nobody could log in with them.
    for (size_t i = 0; i < len; ++i) {
      const unsigned char byte = password[i];
      if (byte < 0x20 || byte == 0x7F) return wrong("ERR: password has a control character");
    }
    if (password[0] == ' ' || password[len - 1] == ' ') {
      return wrong("ERR: password must not start or end with a blank");
    }
    if (len < 8 || len > CompanionWebAuth::MaxPassword) return wrong("ERR: password must be 8 to 64 bytes");
    return WebCommandParsed{WebCommand::SetPassword, password, false};
  }
  const bool login = takeCliWord(p, "web.login");
  if (login || takeCliWord(p, "web.enabled")) {
    if (read) return parsed(login ? WebCommand::GetLogin : WebCommand::GetEnabled);
    const bool on = takeCliWord(p, "1") || takeCliWord(p, "on");
    if ((!on && !takeCliWord(p, "0") && !takeCliWord(p, "off")) || *p) {
      return WebCommandParsed{WebCommand::Invalid, "ERR: use 0, 1, on or off", false};
    }
    return WebCommandParsed{login ? WebCommand::SetLogin : WebCommand::SetEnabled, nullptr, on};
  }
  if (read && takeCliWord(p, "web.status")) return parsed(WebCommand::GetStatus);
  return parsed(WebCommand::None);
}

// These and their replies are for the client that asked, and stay out of logs and histories.
inline bool isWebPasswordCommand(WebCommand cmd) {
  return cmd == WebCommand::GetPassword || cmd == WebCommand::SetPassword || cmd == WebCommand::ResetPassword ||
         cmd == WebCommand::InvalidPassword;
}

// For a line that was cut off: anywhere in it, because a prefix like `xx|` can stand before the command.
inline bool mentionsWebPassword(const char* text) {
  static const char name[] = "web.password";
  for (; *text; ++text) {
    if (CompanionWebRequest::samePrefix(text, name, sizeof(name) - 1)) return true;
  }
  return false;
}

// The password is read over USB and Bluetooth only. They and an open page can set it, so that a phone is enough.
// Everything else is for any local client.
inline bool webCommandAllowed(WebCommand cmd, CliOrigin origin) {
  if (cmd == WebCommand::None) return false;
  if (!isWebPasswordCommand(cmd) && cmd != WebCommand::SetLogin) return true;
  const bool sets = cmd == WebCommand::SetPassword || cmd == WebCommand::SetLogin || cmd == WebCommand::InvalidPassword;
  return mayChangeWebSecurity(origin) || (sets && origin == CliOrigin::Browser);
}
