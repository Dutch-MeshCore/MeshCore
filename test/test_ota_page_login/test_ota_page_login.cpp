#include <gtest/gtest.h>
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>
#include "helpers/esp32/OtaPageLogin.h"

// Not MD5, but it shows what is hashed, in which pieces does not matter.
static std::vector<std::string> hashed;
struct FakeMd5 {
  std::string text;
  void update(const char* data, size_t len) { text.append(data, len); }
  void hex(char (&out)[33]) {
    hashed.push_back(text);
    uint64_t h = 14695981039346656037ull;
    for (char c : text) h = (h ^ (uint8_t)c) * 1099511628211ull;
    snprintf(out, sizeof(out), "%016llx%016llx", (unsigned long long)h, (unsigned long long)~h);
  }
};
static std::string md5(const std::string& text) {
  FakeMd5 m;
  m.update(text.data(), text.size());
  char out[33];
  m.hex(out);
  return out;
}
static std::string answer(const std::string& password, const std::string& method = "GET", const std::string& user = "admin",
                          const std::string& uri = "/update", const std::string& nonce = "n1") {
  return md5(md5(user + ":Login Required:" + password) + ":" + nonce + ":00000001:c1:auth:" + md5(method + ":" + uri));
}
static std::string header(const std::string& response, const std::string& user = "admin",
                          const std::string& uri = "/update", const std::string& nonce = "n1") {
  return "username=\"" + user + "\", realm=\"Login Required\", nonce=\"" + nonce + "\", uri=\"" + uri +
         "\", response=\"" + response + "\", opaque=\"o\", qop=auth, nc=00000001, cnonce=\"c1\"";
}
static bool ok(const std::string& h, const char* method = "GET", const char* password = "abcd2345",
               const char* path = "/update", const char* nonce = "n1") {
  return OtaPageLogin::digestOk<FakeMd5>(h.c_str(), method, path, nonce, password);
}
// A login that is right in every way for the request of `uri`, checked against `path`.
static bool okFor(const std::string& uri, const char* path) {
  return ok(header(answer("abcd2345", "GET", "admin", uri), "admin", uri), "GET", "abcd2345", path);
}

TEST(OtaPageLogin, TheRightDigestPasses) {
  EXPECT_TRUE(ok(header(answer("abcd2345"))));
  hashed.clear();
  ok(header(answer("abcd2345")));
  EXPECT_NE(hashed.end(), std::find(hashed.begin(), hashed.end(), "admin:Login Required:abcd2345"));
}

TEST(OtaPageLogin, AWrongDigestDoesNot) {
  EXPECT_FALSE(ok(header(answer("abcd2346"))));
  EXPECT_FALSE(ok(header(answer("abcd2345")), "POST"));              // made for another method
  EXPECT_FALSE(ok(header(answer("abcd2345", "GET", "x"), "x")));     // another user
  EXPECT_FALSE(ok(header("")));
  EXPECT_FALSE(ok(header(answer("abcd2345").substr(0, 31))));
  EXPECT_FALSE(ok(header(answer("abcd2345") + "0")));
}

TEST(OtaPageLogin, MissingFieldsDoNotPass) {
  EXPECT_FALSE(ok(""));
  EXPECT_FALSE(ok(","));
  EXPECT_FALSE(ok("response"));
  EXPECT_FALSE(ok("response="));
  EXPECT_FALSE(ok("response=\""));
  EXPECT_FALSE(ok("username=admin"));
  EXPECT_FALSE(ok("username=admin,response=" + md5("")));
  EXPECT_FALSE(ok("nonce=n1,response=" + answer("abcd2345")));
}

TEST(OtaPageLogin, AMissingOrEmptyHeaderDoesNotPass) {
  EXPECT_FALSE(OtaPageLogin::digestOk<FakeMd5>(nullptr, "GET", "/update", "n1", "abcd2345"));
  EXPECT_FALSE(ok(""));
  EXPECT_FALSE(OtaPageLogin::isPagePath(nullptr));
}

TEST(OtaPageLogin, NobodyLogsInWithoutAPassword) {
  EXPECT_FALSE(ok(header(answer("")), "GET", ""));
}

// A header over the limit is refused, even with the right response.
TEST(OtaPageLogin, AHeaderOverTheLimitDoesNotPass) {
  std::string h = header(answer("abcd2345"));
  h += ",x=" + std::string(OtaPageLogin::MaxHeader - h.size() - 3, 'a');
  EXPECT_TRUE(ok(h));
  EXPECT_FALSE(ok(h + "a"));
}

TEST(OtaPageLogin, AcceptsPasswordsWithPunctuation) {
  for (const char* p : {"a\"b", "a:b", "a,b", "two words", "back\\slash", "123456789012345"}) {
    EXPECT_TRUE(ok(header(answer(p)), "GET", p)) << p;
    EXPECT_FALSE(ok(header(answer("other")), "GET", p)) << p;
  }
}

TEST(OtaPageLogin, APostLoginPasses) {
  EXPECT_TRUE(ok(header(answer("abcd2345", "POST")), "POST"));
}

TEST(OtaPageLogin, OnlyTheIssuedNoncePasses) {
  const std::string h = header(answer("abcd2345"));
  for (const char* nonce : {"n2", "n", "n12", ""}) {
    EXPECT_FALSE(ok(h, "GET", "abcd2345", "/update", nonce)) << nonce;
  }
  EXPECT_FALSE(ok(h, "GET", "abcd2345", "/update", nullptr));
  const std::string none = header(answer("abcd2345", "GET", "admin", "/update", ""), "admin", "/update", "");
  EXPECT_FALSE(ok(none, "GET", "abcd2345", "/update", ""));
}

TEST(OtaPageLogin, ALoginIsForOnePath) {
  EXPECT_TRUE(okFor("/update?x=1", "/update"));
  EXPECT_TRUE(okFor("/log", "/log"));
  EXPECT_FALSE(okFor("/log", "/update"));
  EXPECT_FALSE(okFor("/updatex", "/update"));
  EXPECT_FALSE(okFor("/up", "/update"));
  EXPECT_FALSE(okFor("/update", ""));
  EXPECT_FALSE(okFor("", ""));
  EXPECT_FALSE(okFor("/update", nullptr));
}

TEST(OtaPageLogin, TheFirstOfARepeatedFieldCounts) {
  const std::string h = header(answer("abcd2345"));
  for (const std::string& wrong : {std::string("username=\"x\""), std::string("nonce=\"n2\""),
                                   std::string("uri=\"/log\""), "response=\"" + std::string(32, '0') + "\""}) {
    EXPECT_FALSE(ok(wrong + ", " + h)) << wrong;
  }
}

TEST(OtaPageLogin, AnotherRealmDoesNotPass) {
  std::string h = header(answer("abcd2345"));
  h.replace(h.find("Login Required"), 5, "Other");
  EXPECT_FALSE(ok(h));
}

TEST(OtaPageLogin, EveryCharacterOfTheResponseCounts) {
  const std::string right = answer("abcd2345");
  for (size_t i : {size_t(0), size_t(31)}) {
    std::string response = right;
    response[i] = response[i] == '0' ? '1' : '0';
    EXPECT_FALSE(ok(header(response))) << i;
  }
}

static uint32_t random_calls;
static uint32_t counting() { return 0x89abcdefu + random_calls++; }
static uint32_t small() { return 1; }

TEST(OtaPageLogin, ANonceIsFourRandomNumbersInHex) {
  char first[OtaPageLogin::NonceSize], second[OtaPageLogin::NonceSize];
  random_calls = 0;
  OtaPageLogin::makeNonce(first, counting);
  EXPECT_EQ(4u, random_calls);
  EXPECT_STREQ("89abcdef89abcdf089abcdf189abcdf2", first);
  OtaPageLogin::makeNonce(second, counting);
  EXPECT_EQ(8u, random_calls);
  EXPECT_STRNE(first, second);
  OtaPageLogin::makeNonce(first, small);
  EXPECT_STREQ("00000001000000010000000100000001", first);   // leading zeros stay
}

TEST(OtaPageLogin, TheChallengeNamesTheNonce) {
  char out[OtaPageLogin::ChallengeSize];
  OtaPageLogin::challenge(out, "0123456789abcdef0123456789abcdef");
  EXPECT_STREQ("Digest realm=\"Login Required\", qop=\"auth\", nonce=\"0123456789abcdef0123456789abcdef\"", out);
}

TEST(OtaPageLogin, OnlyItsOwnPathsAskForTheLogin) {
  for (const char* path : {"/", "/log", "/log/x", "/update", "/update/", "/update/identity"}) {
    EXPECT_TRUE(OtaPageLogin::isPagePath(path)) << path;
  }
  for (const char* path : {"", "/api/session", "/x", "/logs", "/updates", "/favicon.ico"}) {
    EXPECT_FALSE(OtaPageLogin::isPagePath(path)) << path;
  }
}

int main(int argc, char** argv) {
  ::testing::InitGoogleTest(&argc, argv);
  return RUN_ALL_TESTS();
}
