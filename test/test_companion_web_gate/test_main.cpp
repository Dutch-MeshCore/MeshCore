#include <gtest/gtest.h>
#include <string.h>
#include <string>
#include "../../examples/companion_radio/CompanionWebGate.h"

using Auth = CompanionWebAuth;
static const char PASSWORD[65] = "my secret";

static uint32_t nextWord() {
  static uint32_t word = 0;
  return ++word;
}

struct Env {
  uint32_t time = 1000;
  bool locked = false;
  std::string address = "192.0.2.10", name = "radio", local_name = "dmc-companion.local";
  void lock() { EXPECT_FALSE(locked); locked = true; }
  void unlock() { EXPECT_TRUE(locked); locked = false; }
  uint32_t now() { EXPECT_TRUE(locked) << "read before the lock was taken"; return time; }
  void ip(char (&buf)[16]) { snprintf(buf, sizeof(buf), "%s", address.c_str()); }
  const char* hostname() { return name.c_str(); }
  const char* localName() { return local_name.c_str(); }
};

struct WebGate : ::testing::Test {
  Auth auth{nextWord};
  Env env;
  CompanionWebGate<Env> gate{auth, env, 8765, 80};
  Auth::Token session;

  void SetUp() override {
    unsigned retry;
    ASSERT_EQ(Auth::Result::Ok, auth.login(env.time, PASSWORD, PASSWORD, strlen(PASSWORD), session, retry));
  }
  void TearDown() override { EXPECT_FALSE(env.locked); }
  WsRequest request(const char* host = "radio:8765", const char* origin = "http://radio") {
    WsRequest r;
    memset(&r, 0, sizeof(r));
    r.complete = r.valid = r.upgrade = r.offers_browser = r.exact_protocol = true;
    snprintf(r.host, sizeof(r.host), "%s", host);
    snprintf(r.origin, sizeof(r.origin), "%s", origin);
    Auth::Token ticket;
    EXPECT_EQ(Auth::Result::Ok, auth.session(env.time, session, &ticket));
    memcpy(r.ticket, ticket, sizeof(r.ticket));
    return r;
  }
};

TEST_F(WebGate, ATicketWorksOnce) {
  const WsRequest r = request();
  EXPECT_TRUE(gate.admit(r, 5));
  EXPECT_FALSE(gate.admit(r, 6));
  EXPECT_FALSE(gate.revoked(5));
}
TEST_F(WebGate, TakesAddressAndNameOfTheRadio) {
  EXPECT_TRUE(gate.admit(request("192.0.2.10:8765", "http://192.0.2.10"), 5));
  EXPECT_TRUE(gate.admit(request("dmc-companion.local:8765", "http://dmc-companion.local"), 6));
  EXPECT_FALSE(gate.admit(request("dmc-companion-2.local:8765", "http://dmc-companion-2.local"), 7));
  EXPECT_FALSE(gate.admit(request("dmc-companion.local:8765", "http://radio"), 7));
  gate.closed(6);
  env.address = "192.0.2.11";   // new lease
  EXPECT_FALSE(gate.admit(request("192.0.2.10:8765", "http://192.0.2.10"), 6));
  EXPECT_TRUE(gate.admit(request("192.0.2.11:8765", "http://192.0.2.11"), 6));
}
TEST_F(WebGate, AWrongRequestDoesNotUseUpTheTicket) {
  WsRequest r = request("evil.example:8765");
  EXPECT_FALSE(gate.admit(r, 5));
  strcpy(r.host, "radio:8765");
  strcpy(r.origin, "http://evil.example");
  EXPECT_FALSE(gate.admit(r, 5));
  strcpy(r.origin, "http://radio");
  r.exact_protocol = false;
  EXPECT_FALSE(gate.admit(r, 5));
  r.exact_protocol = true;
  EXPECT_TRUE(gate.admit(r, 5));
}
TEST_F(WebGate, WithoutAPlaceItChecksTheSameAndBindsNothing) {
  ASSERT_TRUE(gate.admit(request(), 5));
  ASSERT_TRUE(gate.admit(request(), 6));
  const WsRequest third = request();
  EXPECT_TRUE(gate.admit(third, 0));
  EXPECT_FALSE(gate.admit(third, 0));   // used up
  EXPECT_FALSE(gate.admit(request("evil.example:8765"), 0));
  gate.closed(5);
  EXPECT_TRUE(gate.admit(request(), 7));
}
TEST_F(WebGate, ARefusedBrowserKeepsNoPlace) {
  ASSERT_TRUE(gate.admit(request(), 5));
  const WsRequest used = request();
  ASSERT_TRUE(gate.admit(used, 0));
  EXPECT_FALSE(gate.admit(used, 6));
  EXPECT_TRUE(gate.admit(request(), 7));    // the second place is still free
  EXPECT_FALSE(gate.admit(request(), 8));   // no third one
  gate.closed(7);
  EXPECT_TRUE(gate.admit(request(), 9));
}
TEST_F(WebGate, LogoutEndsTheConnection) {
  ASSERT_TRUE(gate.admit(request(), 5));
  auth.logout(session);
  EXPECT_TRUE(gate.revoked(5));
  gate.closed(5);
}
TEST_F(WebGate, AnOpenConnectionKeepsItsSession) {
  ASSERT_TRUE(gate.admit(request(), 5));
  for (int hour = 0; hour < 30; hour++) {
    env.time += 3600000;
    ASSERT_FALSE(gate.revoked(5));
  }
}
TEST_F(WebGate, AnExpiredSessionDoesNotComeBack) {
  ASSERT_TRUE(gate.admit(request(), 5));
  env.time += 86400000;
  EXPECT_TRUE(gate.revoked(5));
  EXPECT_TRUE(gate.revoked(5));
}

int main(int argc, char** argv) { ::testing::InitGoogleTest(&argc, argv); return RUN_ALL_TESTS(); }
