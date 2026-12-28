#pragma once

#include <stddef.h>
#include <stdio.h>

// The address of the web client that needs no IP address: http://dmc-companion.local/ (mDNS).
namespace CompanionWebLocalName {
constexpr char Base[] = "dmc-companion";
constexpr int MaxRadios = 9;
constexpr size_t Size = sizeof("dmc-companion-9.local");

// If another device on the network has the name, the mDNS library takes dmc-companion-2 and so on by itself, and does not
// report that. `isOurs` asks it for one name. Without a match `name` is empty.
template <class IsOurs>
void find(IsOurs isOurs, char (&name)[Size]) {
  char label[Size];
  snprintf(label, sizeof(label), "%s", Base);
  for (int n = 2; !isOurs(label); n++) {
    name[0] = 0;
    if (n > MaxRadios) return;
    snprintf(label, sizeof(label), "%s-%d", Base, n);
  }
  snprintf(name, sizeof(name), "%.*s.local", (int)(sizeof(label) - sizeof(".local")), label);
}
}
