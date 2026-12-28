#pragma once

// Who may change the settings of the web client. Standard C++ only.
// From Elektr0Vodka/meshcomod, commit d07ed8d7, MIT license. Here every WebSocket client is a browser with a ticket.

#include <stdint.h>
#include <string.h>
#include "CompanionWebRequest.h"

// Where a command came from. A command from the mesh has none of these.
enum class CliOrigin : uint8_t { Usb, Ble, Tcp, Browser, Screen };

// Anyone on the network can use TCP.
inline bool mayChangeWebSecurity(CliOrigin o) {
  return o == CliOrigin::Usb || o == CliOrigin::Ble;
}

// If the next word of `p` is `word`, in upper or lower case, steps over it and the blanks around it.
inline bool takeCliWord(const char*& p, const char* word) {
  const size_t n = strlen(word);
  const char* s = p + strspn(p, " \t");
  if (!CompanionWebRequest::samePrefix(s, word, n) || (s[n] && s[n] != ' ' && s[n] != '\t')) return false;
  p = s + n;
  p += strspn(p, " \t");
  return true;
}
