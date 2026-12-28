#pragma once

// DMC: names in the answers of the web server. Standard C++ only.

#include <stddef.h>
#include <stdio.h>

namespace CompanionWebText {

// Appends `text` as a JSON string. `Out` takes += with a char and with a text.
template <class Out>
void appendJson(Out& out, const char* text) {
  out += '"';
  for (; *text; text++) {
    const unsigned char c = (unsigned char)*text;
    if (c == '"' || c == '\\') out += '\\';
    if (c < 0x20) {
      char code[8];
      snprintf(code, sizeof(code), "\\u%04x", c);
      out += code;
    } else {
      out += (char)c;
    }
  }
  out += '"';
}

// A copy without control characters, whole UTF-8 characters only.
template <size_t N>
void plain(const char* text, char (&out)[N]) {
  size_t n = 0;
  for (; *text && n < N - 1; text++) {
    if ((unsigned char)*text >= 0x20 && *text != 0x7F) out[n++] = *text;
  }
  if (*text) {   // cut off: not halfway a character
    while (n > 0 && ((unsigned char)*text & 0xC0) == 0x80) text = &out[--n];
  }
  out[n] = 0;
}
}
