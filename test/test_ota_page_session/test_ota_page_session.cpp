#include <gtest/gtest.h>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include "helpers/esp32/OtaPageLogin.h"
#include "helpers/esp32/OtaPageSession.h"

namespace {

// Not MD5: any hash will do here.
struct FakeMd5 {
  std::string text;
  void update(const char* data, size_t len) { text.append(data, len); }
  void hex(char (&out)[33]) {
    uint64_t h = 14695981039346656037ull;
    for (char c : text) h = (h ^ (uint8_t)c) * 1099511628211ull;
    snprintf(out, sizeof(out), "%016llx%016llx", (unsigned long long)h, (unsigned long long)~h);
  }
};
std::string md5(const std::string& text) {
  FakeMd5 m;
  m.update(text.data(), text.size());
  char out[33];
  m.hex(out);
  return out;
}

bool entropy_ready;
int entropy_open;
struct Entropy {
  Entropy() { ++entropy_open; }
  ~Entropy() { --entropy_open; }
  bool ready() const { return entropy_ready; }
};

uint32_t random_value;
uint32_t fakeRandom() { return ++random_value; }

// OtaPageGate without the web server: the same password, nonce and check.
struct Gate {
  static char password[OtaPageLogin::PasswordSize];
  static char nonce[OtaPageLogin::NonceSize];
  static int sessions;
  static int sessions_without_entropy;
  static void setPassword(const char* p) { strncpy(password, p, sizeof(password) - 1); }
  static bool hasPassword() { return password[0] != 0; }
  static void clearSession() { memset(nonce, 0, sizeof(nonce)); }
  static void newSession() {
    ++sessions;
    if (entropy_open == 0) ++sessions_without_entropy;
    OtaPageLogin::makeNonce(nonce, fakeRandom);
  }
};
char Gate::password[OtaPageLogin::PasswordSize];
char Gate::nonce[OtaPageLogin::NonceSize];
int Gate::sessions;
int Gate::sessions_without_entropy;

// What a browser sends for the current session.
std::string login(const std::string& password) {
  const std::string n = Gate::nonce;
  return "username=\"admin\", realm=\"Login Required\", nonce=\"" + n + "\", uri=\"/update\", response=\"" +
         md5(md5("admin:Login Required:" + password) + ":" + n + ":00000001:c1:auth:" + md5("POST:/update")) +
         "\", qop=auth, nc=00000001, cnonce=\"c1\"";
}
bool accepted(const std::string& header) {
  return OtaPageLogin::digestOk<FakeMd5>(header.c_str(), "POST", "/update", Gate::nonce, Gate::password);
}

const char* check(bool running) { return OtaPageSession::check<Gate, Entropy>(running); }
bool renew() { return OtaPageSession::renew<Gate, Entropy>(); }

class OtaPageSessionTest : public ::testing::Test {
protected:
  void SetUp() override {
    memset(Gate::password, 0, sizeof(Gate::password));
    memset(Gate::nonce, 0, sizeof(Gate::nonce));
    Gate::sessions = Gate::sessions_without_entropy = 0;
    entropy_ready = true;
    entropy_open = 0;
  }
};

}  // namespace

TEST_F(OtaPageSessionTest, AnEmptyPasswordIsRefusedWhetherThePageRunsOrNot) {
  for (bool running : {false, true}) {
    EXPECT_STREQ("Error: set an admin password first", check(running)) << running;
  }
  EXPECT_EQ(0, Gate::sessions);
}

// The first start makes its session later, once the network is up.
TEST_F(OtaPageSessionTest, TheCheckOfAFirstStartOnlyLooks) {
  Gate::setPassword("abcd2345");
  EXPECT_EQ(nullptr, check(false));
  EXPECT_EQ(0, Gate::sessions);
}

TEST_F(OtaPageSessionTest, ALoginWorksWithinItsSession) {
  Gate::setPassword("abcd2345");
  ASSERT_TRUE(renew());
  EXPECT_TRUE(accepted(login("abcd2345")));
  EXPECT_FALSE(accepted(login("abcd2346")));
}

TEST_F(OtaPageSessionTest, ASecondStartEndsEarlierLogins) {
  Gate::setPassword("abcd2345");
  ASSERT_TRUE(renew());
  const std::string earlier = login("abcd2345");
  ASSERT_TRUE(accepted(earlier));
  EXPECT_EQ(nullptr, check(true));
  EXPECT_FALSE(accepted(earlier));
  EXPECT_TRUE(accepted(login("abcd2345")));
}

TEST_F(OtaPageSessionTest, TheEntropySourceIsOnWhileTheSessionIsMade) {
  Gate::setPassword("abcd2345");
  EXPECT_TRUE(renew());
  EXPECT_EQ(nullptr, check(true));
  EXPECT_EQ(2, Gate::sessions);
  EXPECT_EQ(0, Gate::sessions_without_entropy);
  EXPECT_EQ(0, entropy_open);
}

TEST_F(OtaPageSessionTest, NobodyLogsInWithoutRandomNumbers) {
  Gate::setPassword("abcd2345");
  ASSERT_TRUE(renew());
  const std::string earlier = login("abcd2345");
  entropy_ready = false;
  EXPECT_STREQ("Error: secure random source unavailable", check(true));
  EXPECT_FALSE(accepted(earlier));
  EXPECT_FALSE(accepted(login("abcd2345")));
  EXPECT_FALSE(renew());
  EXPECT_EQ(1, Gate::sessions);
  Gate::setPassword("abcd2345");
  EXPECT_FALSE(accepted(earlier));
}

// A connection that is still open when the page stops must not get in either.
TEST_F(OtaPageSessionTest, StoppingThePageEndsItsLogins) {
  Gate::setPassword("abcd2345");
  ASSERT_TRUE(renew());
  const std::string earlier = login("abcd2345");
  ASSERT_TRUE(accepted(earlier));
  OtaPageSession::end<Gate>();
  EXPECT_FALSE(accepted(earlier));
  EXPECT_FALSE(accepted(login("")));
  EXPECT_FALSE(Gate::hasPassword());

  // The next `start ota` sets the password again. It may be refused, for example because port 80 is in use.
  Gate::setPassword("abcd2345");
  EXPECT_EQ(nullptr, check(false));
  EXPECT_FALSE(accepted(earlier));
  EXPECT_FALSE(accepted(login("abcd2345")));
  ASSERT_TRUE(renew());
  EXPECT_FALSE(accepted(earlier));
  EXPECT_TRUE(accepted(login("abcd2345")));
}

int main(int argc, char** argv) {
  ::testing::InitGoogleTest(&argc, argv);
  return RUN_ALL_TESTS();
}
