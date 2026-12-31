#pragma once

// Minimal Arduino.h shim for native (host) unit tests.
// Provides the millis()/delay() clock mocks used by existing tests, plus the
// string helpers and inert File / FILESYSTEM stubs needed by the headers pulled
// in by RegionMap / TransportKeyStore / IdentityStore so they compile off-device.
// The region-gating tests exercise in-memory logic and never touch the filesystem.

#include <cstdint>
#include <cstddef>
#include <cstring>
#include <cstdio>
#include <cstdlib>
#include <cmath>
#include <map>
#include <string>
#include <vector>

// The real Arduino.h pulls in stdlib.h, so device code reaches atoi/atol/atof/strtoul
// without including it. <cstdlib> is already included above; these using-decls are
// what device sources actually need, or they fail only on the native build.
#include "Stream.h"

using std::atof;
using std::atoi;
using std::atol;
using std::isnan;

inline uint32_t g_mock_millis = 0;

inline uint32_t millis() {
  return g_mock_millis;
}

inline void delay(uint32_t ms) {
  g_mock_millis += ms;
}

// Same definition as the Arduino core macro.
#ifndef constrain
  #define constrain(amt, low, high) ((amt) < (low) ? (low) : ((amt) > (high) ? (high) : (amt)))
#endif

// ---- Arduino string helpers not present in the host libc --------------------
// (MinGW/Windows already declares ltoa in <stdlib.h>, so only define it where
//  the host libc lacks it — e.g. glibc on Linux.)
#if !defined(_WIN32) && !defined(__MINGW32__)
static inline char* ltoa(long value, char* result, int base) {
  if (base < 2 || base > 36) { *result = '\0'; return result; }
  char* ptr = result;
  char* low = result;
  if (value < 0 && base == 10) { *ptr++ = '-'; low = ptr; }
  unsigned long uval = (value < 0 && base == 10) ? (unsigned long)(-value) : (unsigned long)value;
  do {
    int digit = (int)(uval % (unsigned long)base);
    *ptr++ = (char)(digit < 10 ? '0' + digit : 'a' + digit - 10);
    uval /= (unsigned long)base;
  } while (uval);
  *ptr-- = '\0';
  while (low < ptr) { char t = *low; *low++ = *ptr; *ptr-- = t; }
  return result;
}
#endif

// ---- filesystem stubs -------------------------------------------------------
// By default nothing exists and nothing opens. An FsMock constructed with
// `true` keeps whatever is written in memory, so a save()/load() round trip
// can be tested.
class File {
  std::vector<uint8_t>* _data;
  size_t _pos;
  bool _lost = false;   // says it was written, and it is not
  size_t* _room;   // bytes the file system can still take, nullptr = no limit
public:
  File() : _data(nullptr), _pos(0), _room(nullptr) {}
  explicit File(std::vector<uint8_t>* data, size_t* room = nullptr, bool lost = false) : _data(data), _pos(0), _lost(lost), _room(room) {}
  operator bool() const { return _data != nullptr; }
  int read(uint8_t* buf, size_t len) {
    if (_data == nullptr) return 0;
    size_t n = _pos < _data->size() ? _data->size() - _pos : 0;
    if (n > len) n = len;
    if (n > 0) memcpy(buf, _data->data() + _pos, n);
    _pos += n;
    return (int)n;
  }
  size_t write(const uint8_t* buf, size_t len) {
    if (_data == nullptr) return 0;
    if (_room != nullptr) {
      if (len > *_room) len = *_room;
      *_room -= len;
    }
    if (!_lost) _data->insert(_data->end(), buf, buf + len);
    return len;
  }
  void close() {}
};

class FsMock {
  bool _keep;
  std::map<std::string, std::vector<uint8_t>> _files;
  bool _limited = false;
  size_t _room = 0;
  std::string _losing;

  File openFor(const char* path, bool write) {
    if (!_keep) return File();
    if (write) {
      _files[path].clear();
      writes[path]++;
      return File(&_files[path], _limited ? &_room : nullptr, _losing == path);
    }
    auto it = _files.find(path);
    return it == _files.end() ? File() : File(&it->second);
  }
public:
  std::map<std::string, int> writes;   // times each path was opened for writing

  explicit FsMock(bool keep = false) : _keep(keep) {}
  // From now on only `bytes` more can be written, in all files together.
  void limitWrites(size_t bytes) { _limited = true; _room = bytes; }
  void unlimitWrites() { _limited = false; }
  // What is written to this file does not arrive, and nothing says so.
  void loseWrites(const char* path) { _losing = path; }
  void keepWrites() { _losing.clear(); }
  // As SPIFFS does it: refused when the new name is taken.
  bool rename(const char* from, const char* to) {
    if (!_keep || _files.count(from) == 0 || _files.count(to) > 0) return false;
    _files[to] = _files[from];
    _files.erase(from);
    return true;
  }
  bool exists(const char* path) { return _keep && _files.count(path) > 0; }
  bool remove(const char* path) { return _keep && _files.erase(path) > 0; }
  bool mkdir(const char* path) { (void)path; return false; }
  File open(const char* path) { return openFor(path, false); }
  File open(const char* path, const char* mode) { return openFor(path, mode != nullptr && mode[0] == 'w'); }
  File open(const char* path, const char* mode, bool create) {
    (void)create;
    return openFor(path, mode != nullptr && mode[0] == 'w');
  }
  // raw access for tests that hand-craft or inspect a file
  std::vector<uint8_t>& raw(const char* path) { return _files[path]; }
};

#ifndef FILESYSTEM
  #define FILESYSTEM FsMock
#endif
