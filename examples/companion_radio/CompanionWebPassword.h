#pragma once

// The password of the web client in its own file. After a power cut at any step of a save, either the old or the
// new password loads. Standard C++ only.
//
// Ported from agessaman/MeshCore (https://github.com/agessaman/MeshCore),
// branch observer-firmware-dev, commit 28a57bb2, MIT license.

#include <errno.h>
#include "CompanionWebAuth.h"

// The files through stdio, which the ESP32 serves from SPIFFS under "/spiffs".
struct CompanionWebStdio {
  // Bytes read, at most `size`. -1: no such file. -2: it could not be read.
  int read(const char* path, uint8_t* data, size_t size) const {
    FILE* file = fopen(path, "rb");
    if (!file) return errno == ENOENT ? -1 : -2;
    setvbuf(file, nullptr, _IONBF, 0);
    const size_t n = fread(data, 1, size, file);
    const bool failed = ferror(file) != 0;
    if (fclose(file) || failed) return -2;
    return (int)n;
  }
  // Creates or replaces the file. False if not all of it was written.
  bool write(const char* path, const uint8_t* data, size_t size) const {
    FILE* file = fopen(path, "wb");
    if (!file) return false;
    setvbuf(file, nullptr, _IONBF, 0);
    const bool written = fwrite(data, 1, size, file) == size;
    return !fclose(file) && written;
  }
  // SPIFFS does not rename onto an existing file.
  bool rename(const char* from, const char* to) const { return ::rename(from, to) == 0; }
  // True too if there is no such file.
  bool remove(const char* path) const { return ::remove(path) == 0 || errno == ENOENT; }
};

// Files: as CompanionWebStdio. Only a missing file counts as none, so that a read error never leads to a new
// password by itself.
template <class Files>
class BasicCompanionWebPassword {
public:
  enum class Load { Ready, Missing, Error };

  BasicCompanionWebPassword(const char* path, const char* temp, const char* backup, Files files = Files())
      : _path(path), _temp(temp), _backup(backup), _files(files) {}

  // 12 characters, for save() with `announce`. 32 characters divide the range of `random`, so none is preferred.
  static void generate(char (&password)[13], CompanionWebAuth::Random random) {
    static const char alphabet[] = "ABCDEFGHJKLMNPQRSTUVWXYZ23456789";
    static_assert(sizeof(alphabet) - 1 == 32, "a power of two");
    for (int i = 0; i < 12; ++i) password[i] = alphabet[random() % 32];
    password[12] = 0;
  }

  // Empty if there is none, then nobody can log in. Zero-padded, as CompanionWebAuth::login() wants it.
  const char* value() const { return _value; }
  // A generated password that is still to be shown.
  bool announce() const { return _announce; }

  Load load() {
    clear();
    Load result = readFile(_path);
    if (result == Load::Missing) {
      result = readFile(_backup);
      // The password is good where it is. If it cannot take its place now, a later load tries again.
      if (result == Load::Ready) _files.rename(_backup, _path);
    }
    return result;
  }

  // `password` may be value(). After a failure value() is empty and load() tells what the file holds.
  // `replace_unreadable`: only for a change that somebody asked for over USB or Bluetooth. Without it a file that
  // cannot be read or holds no valid record stays, so that a read error never leads to a new password by itself.
  bool save(const char* password, bool announce, bool replace_unreadable = false) {
    bool ok = replace(password, announce, replace_unreadable);
    if (!ok) clear();
    return ok;
  }

private:
  const char *_path, *_temp, *_backup;
  Files _files;
  char _value[CompanionWebAuth::MaxPassword + 1] = {};
  bool _announce = false;

  void clear() {
    memset(_value, 0, sizeof(_value));
    _announce = false;
  }

  // A record is a flag byte and the password. Flag 2: still to be announced.
  Load readFile(const char* path) {
    uint8_t bytes[sizeof(_value) + 1];
    const int n = _files.read(path, bytes, sizeof(bytes));
    if (n == -1) return Load::Missing;
    if (n < 9 || n > (int)sizeof(_value) || memchr(bytes + 1, 0, n - 1) ||
        bytes[0] > 2 || (bytes[0] == 2 && n != 13)) return Load::Error;
    // Legacy flags 0 and 1 could both describe a user-set password.
    _announce = bytes[0] == 2;
    memcpy(_value, bytes + 1, n - 1);
    return Load::Ready;
  }

  bool replace(const char* password, bool announce, bool replace_unreadable) {
    const size_t len = strlen(password);
    if (len < 8 || len > CompanionWebAuth::MaxPassword || (announce && len != 12)) return false;
    uint8_t record[sizeof(_value)];
    record[0] = announce ? 2 : 1;
    memcpy(record + 1, password, len);
    if (!_files.write(_temp, record, len + 1)) return false;
    BasicCompanionWebPassword check(_path, _temp, _backup, _files);
    if (check.readFile(_temp) != Load::Ready || check.announce() != announce ||
        strcmp(check.value(), password)) return false;

    // The old file steps aside and stays until the new one has been read back.
    BasicCompanionWebPassword old(_path, _temp, _backup, _files);
    const Load current = old.readFile(_path);
    // The same files as in load(), so that this refuses whenever load() says Error.
    if (!replace_unreadable && (current == Load::Error ||
                                (current == Load::Missing && old.readFile(_backup) == Load::Error))) return false;
    const bool replacing = current != Load::Missing;
    if (replacing && (!_files.remove(_backup) || !_files.rename(_path, _backup))) return false;
    if (!_files.rename(_temp, _path)) {
      if (replacing) _files.rename(_backup, _path);
      return false;
    }
    clear();
    if (readFile(_path) != Load::Ready || _announce != announce || strcmp(_value, check.value())) {
      // Whatever is there now must not load later. A backup is the password so far, also if nothing was replaced.
      if (_files.remove(_path)) _files.rename(_backup, _path);
      return false;
    }
    // The new password counts from here on. A backup that stays behind is removed by the next save.
    if (replacing) _files.remove(_backup);
    return true;
  }
};

using CompanionWebPassword = BasicCompanionWebPassword<CompanionWebStdio>;

// When to show a generated password on USB once more. Starting a radio can interrupt native USB, which loses what is
// printed right after it (see RadioStart.h).
class WebPasswordNotice {
public:
  static constexpr uint32_t RepeatMillis = 15000;

  void shown(uint32_t now) {
    _waiting = true;
    _shown_at = now;
  }
  void cancel() { _waiting = false; }
  // True once. `usb_free`: no app talks on USB, text would mix with its frames.
  bool due(uint32_t now, bool usb_free) {
    if (!_waiting || !usb_free || now - _shown_at < RepeatMillis) return false;
    _waiting = false;
    return true;
  }

private:
  bool _waiting = false;
  uint32_t _shown_at = 0;
};
