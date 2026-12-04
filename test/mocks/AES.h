#pragma once

#include <stdint.h>
#include <stddef.h>

// Mock AES128 class for testing: not a cipher, just the block XORed with the
// key. Symmetric and key-dependent, so encryptThenMAC() / MACThenDecrypt()
// round-trip and tests can check what a decrypted group text contains.
class AES128 {
  uint8_t _key[16] = {};
public:
  void setKey(const uint8_t* key, size_t keySize) {
    for (size_t i = 0; i < 16; i++) _key[i] = i < keySize ? key[i] : 0;
  }
  void encryptBlock(uint8_t* output, const uint8_t* input) {
    for (int i = 0; i < 16; i++) output[i] = input[i] ^ _key[i];
  }
  void decryptBlock(uint8_t* output, const uint8_t* input) { encryptBlock(output, input); }
};
