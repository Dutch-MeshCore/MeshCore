#pragma once

#include <stddef.h>
#include <stdint.h>
#include <string.h>

// Loop check: a flood whose recorded path holds the same repeater hash twice
// has gone round a loop of repeaters. Upstream's `set loop.detect` only looks
// for this repeater's own ID; this catches a loop between any repeaters on the
// way, before the packet gets here a second time.
//
// Only 2- and 3-byte path hashes are checked. With 1-byte hashes two different
// repeaters share a hash 1 time in 256, so on a long path a repeat says
// nothing about a loop. Header-only and dependency-free so it runs on `native`.

namespace FilterLoop {

  // Whether this path hash size is checked at all.
  inline bool checks(uint8_t hash_size) {
    return hash_size == 2 || hash_size == 3;
  }

  // True when two entries of the path are equal. Entries are compared whole,
  // aligned to the packet's hash size.
  inline bool hasRepeat(const uint8_t* path, uint8_t hash_size, uint8_t hash_count) {
    if (path == nullptr || !checks(hash_size)) return false;

    for (uint8_t i = 1; i < hash_count; i++) {
      const uint8_t* entry = path + (size_t)i * hash_size;
      for (uint8_t j = 0; j < i; j++) {
        if (memcmp(entry, path + (size_t)j * hash_size, hash_size) == 0) return true;
      }
    }
    return false;
  }
}
