#pragma once

// DMC: the network that a radio without Wi-Fi settings opens itself, to be set up from a phone. Standard C++ only.

#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

namespace CompanionSetupNet {

static constexpr size_t NameSize = sizeof("DMC-FFFF");

// Only while no network was chosen, so a radio on the road opens nothing.
inline bool wanted(bool wifi_enabled, bool web_enabled, const char* ssid) {
  return wifi_enabled && web_enabled && !ssid[0];
}

inline void name(const uint8_t mac[6], char (&out)[NameSize]) {
  snprintf(out, sizeof(out), "DMC-%02X%02X", mac[4], mac[5]);
}

// The network has the web password: one secret for the user, and never an open network.
inline bool passwordFits(const char* password) {
  const size_t len = strlen(password);
  if (len < 8 || len > 63) return false;
  for (const char* p = password; *p; p++) {
    if (*p < 0x20 || *p > 0x7E) return false;
  }
  return true;
}

// For a line of the screen. A generated password has 12 characters.
template <size_t N>
void passwordLine(const char* password, char (&out)[N]) {
  snprintf(out, N, "Pwd: %s", strlen(password) + sizeof("Pwd: ") <= N ? password : "web password");
}

}
