#pragma once

// The login of the page that `start ota` opens. Standard C++ only, tested natively.

#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

namespace OtaPageLogin {

static const char* const User = "admin";
static constexpr size_t PasswordSize = 16;

// The paths that ask for the login. All others answer 404.
inline bool isPagePath(const char* path) {
  if (!path) return false;
  const auto under = [path](const char* dir) {
    const size_t n = strlen(dir);
    return strncmp(path, dir, n) == 0 && (path[n] == 0 || path[n] == '/');
  };
  return strcmp(path, "/") == 0 || under("/log") || under("/update");
}

struct Field {
  const char* text;
  size_t len;   // 0: empty or missing
};

// `name=value` or `name="value"` of a digest header. A comma always ends a value.
inline Field field(const char* header, const char* name) {
  const size_t n = strlen(name);
  for (const char* p = header; *p;) {
    p += strspn(p, " \t,");
    const size_t len = strcspn(p, ",");
    if (len > n && memcmp(p, name, n) == 0 && p[n] == '=') {
      Field f = {p + n + 1, len - n - 1};
      while (f.len > 0 && (f.text[f.len - 1] == ' ' || f.text[f.len - 1] == '\t')) --f.len;
      if (f.len >= 2 && f.text[0] == '"' && f.text[f.len - 1] == '"') f = {f.text + 1, f.len - 2};
      return f;
    }
    p += len;
  }
  return {"", 0};
}

static constexpr size_t MaxHeader = 512;   // browsers send about 300

// The digest login, checked here without heap use.
// `header`: what follows "Digest ". `path`: the requested path without its query. `nonce`: the one of `challenge`.
// Md5: update(const char*, size_t), then once hex(char (&)[33]) in lower case.
template <class Md5>
bool digestOk(const char* header, const char* method, const char* path, const char* nonce, const char* password) {
  if (!header || !path || !path[0] || !nonce || !nonce[0] || !password[0]) return false;
  if (strnlen(header, MaxHeader + 1) > MaxHeader) return false;
  const Field user = field(header, "username");
  const Field response = field(header, "response");
  if (user.len != strlen(User) || memcmp(user.text, User, user.len) != 0 || response.len != 32) return false;
  const Field sent = field(header, "nonce");
  if (sent.len != strlen(nonce) || memcmp(sent.text, nonce, sent.len) != 0) return false;
  const Field uri = field(header, "uri");
  const char* const query = static_cast<const char*>(memchr(uri.text, '?', uri.len));
  const size_t path_len = query ? static_cast<size_t>(query - uri.text) : uri.len;
  if (path_len != strlen(path) || memcmp(uri.text, path, path_len) != 0) return false;

  const auto add = [](Md5& md5, const char* text, size_t len) {
    md5.update(text, len);
    md5.update(":", 1);
  };
  char ha1[33], ha2[33], expected[33];
  Md5 first;
  add(first, User, strlen(User));
  const Field realm = field(header, "realm");
  add(first, realm.text, realm.len);
  first.update(password, strlen(password));
  first.hex(ha1);

  Md5 second;
  add(second, method, strlen(method));
  second.update(uri.text, uri.len);
  second.hex(ha2);

  Md5 all;
  add(all, ha1, 32);
  for (const char* name : {"nonce", "nc", "cnonce", "qop"}) {
    const Field f = field(header, name);
    add(all, f.text, f.len);
  }
  all.update(ha2, 32);
  all.hex(expected);
  unsigned difference = 0;   // of all characters, so the time taken does not tell how many are right
  for (size_t i = 0; i < 32; ++i) difference |= static_cast<unsigned char>(expected[i] ^ response.text[i]);
  return difference == 0;
}

static constexpr size_t NonceSize = 33;   // 32 hex digits and the end

inline void makeNonce(char (&nonce)[NonceSize], uint32_t (*random)()) {
  for (size_t i = 0; i < 4; ++i) {
    const uint32_t value = random();
    for (size_t j = 0; j < 8; ++j) nonce[i * 8 + j] = "0123456789abcdef"[(value >> (28 - 4 * j)) & 15];
  }
  nonce[NonceSize - 1] = 0;
}

static constexpr size_t ChallengeSize = 96;

// The value of WWW-Authenticate.
inline void challenge(char (&out)[ChallengeSize], const char* nonce) {
  snprintf(out, ChallengeSize, "Digest realm=\"Login Required\", qop=\"auth\", nonce=\"%s\"", nonce);
}

}  // namespace OtaPageLogin
