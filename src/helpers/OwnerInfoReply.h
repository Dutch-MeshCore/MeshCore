#pragma once

#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <MeshCore.h>
#include <helpers/UTF8Helpers.h>

namespace mesh {

// The most data Mesh::createDatagram() accepts for a PAYLOAD_TYPE_RESPONSE.
constexpr size_t MAX_RESPONSE_DATA = MAX_PACKET_PAYLOAD - CIPHER_MAC_SIZE - (CIPHER_BLOCK_SIZE - 1);

// Writes "<version>\n<name>\n<owner>" at reply[offset], where `reply` holds MAX_PACKET_PAYLOAD
// bytes. A text that is too long to send loses its end, on a whole UTF-8 character.
// Returns the length of the reply, `offset` included.
inline size_t writeOwnerInfoReply(uint8_t* reply, size_t offset, const char* version, const char* name, const char* owner) {
  char* text = (char*)&reply[offset];
  const size_t max_len = MAX_RESPONSE_DATA - offset;

  // one byte more than can be sent, to see whether the cut falls inside a character
  int n = snprintf(text, max_len + 2, "%s\n%s\n%s", version, name, owner);
  size_t len = n < 0 ? 0 : (size_t)n;
  if (len > max_len) {
    len = max_len;
    while (len > 0 && isUtf8Continuation((uint8_t)text[len])) len--;
  }
  text[len] = 0;
  return offset + len;
}

}  // namespace mesh
