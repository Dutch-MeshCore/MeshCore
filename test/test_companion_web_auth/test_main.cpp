// Ported from agessaman/MeshCore (https://github.com/agessaman/MeshCore),
// branch observer-firmware-dev, commit 28a57bb2, MIT license.
#include <gtest/gtest.h>
#include <string>
#include <vector>
#include "../../examples/companion_radio/CompanionWebAuth.h"
#include "../../examples/companion_radio/CompanionWebGate.h"
#include "../../examples/companion_radio/CompanionWebLocalName.h"
#include "../../examples/companion_radio/CompanionWebLogin.h"
#include "../../examples/companion_radio/CompanionWebRequest.h"
#include "../../examples/companion_radio/CompanionWebRequestLimit.h"

using Auth = CompanionWebAuth;
using Result = Auth::Result;
using Token = Auth::Token;
static const char password[65] = "my secret";

static uint32_t nextWord() {
  static uint32_t word = 0;
  return ++word;
}

class WebAuth : public ::testing::Test {
protected:
  Auth auth{nextWord};
  uint32_t now = UINT32_MAX - 100;
  unsigned retry = 0;
  Token id, ticket, owner;

  void login(Token& session) {
    ASSERT_EQ(Result::Ok, auth.login(now, password, password, strlen(password), session, retry));
    ASSERT_EQ(32u, strlen(session));
    ASSERT_EQ(32u, strspn(session, "0123456789abcdef"));
  }
};

class WebAuthSockets : public WebAuth {};
class WebAuthTickets : public WebAuth {};

TEST_F(WebAuth, IdleExpiryRefreshesAcrossWrap) {
  login(id);
  now += 86399999;
  EXPECT_EQ(Result::Ok, auth.session(now, id));
  EXPECT_EQ(Result::Denied, auth.session(now + 86400000, id));
  EXPECT_EQ(Result::Denied, auth.session(now, ""));
}

TEST_F(WebAuth, TicketsExpireOrAreConsumedOnce) {
  login(id);
  ASSERT_EQ(Result::Ok, auth.session(now, id, &ticket));
  EXPECT_FALSE(auth.consume(now, "", owner));
  EXPECT_FALSE(auth.consume(now, id, owner));
  EXPECT_TRUE(auth.consume(now + 29999, ticket, owner));
  EXPECT_FALSE(auth.consume(now + 29999, ticket, owner));
  now += 30000;
  ASSERT_EQ(Result::Ok, auth.session(now, id, &ticket));
  EXPECT_FALSE(auth.consume(now + 30000, ticket, owner));
}

TEST_F(WebAuth, RevocationIncludesOutstandingTickets) {
  Token other, otherTicket;
  login(id);
  login(other);
  ASSERT_EQ(Result::Ok, auth.session(now, id, &ticket));
  ASSERT_EQ(Result::Ok, auth.session(now, other, &otherTicket));
  auth.logout(id);
  EXPECT_FALSE(auth.consume(now, ticket, owner));
  EXPECT_EQ(Result::Denied, auth.session(now, id));
  EXPECT_EQ(Result::Ok, auth.session(now, other));
  auth.reset();
  EXPECT_FALSE(auth.consume(now, otherTicket, owner));
  EXPECT_EQ(Result::Denied, auth.session(now, other));
}

TEST_F(WebAuth, FullTableEvictsLeastRecentlyUsedSession) {
  login(id);
  ASSERT_EQ(Result::Ok, auth.session(now, id, &ticket));
  Token others[3], next;
  for (auto& other : others) {
    now += 50;
    login(other);
  }
  now += 50;
  ASSERT_TRUE(auth.consume(now, ticket, owner));
  EXPECT_STREQ(id, owner);
  ASSERT_EQ(Result::Ok, auth.session(now, others[0], &ticket));
  ASSERT_EQ(Result::Ok, auth.session(now + 10, others[1]));
  ASSERT_EQ(Result::Ok, auth.session(now + 10, others[2]));
  ASSERT_EQ(Result::Ok, auth.session(now + 10, id));
  now += 50;
  EXPECT_EQ(Result::Denied, auth.login(now, password, "my secreT", 9, next, retry));
  now += 50;
  login(next);
  // The oldest session goes, along with its outstanding ticket.
  EXPECT_EQ(Result::Denied, auth.session(now, others[0]));
  EXPECT_FALSE(auth.consume(now, ticket, owner));
  for (auto* kept : {&id, &others[1], &others[2], &next}) EXPECT_EQ(Result::Ok, auth.session(now, *kept));
}

TEST_F(WebAuth, ReclaimsExpiredTicketsWithoutEvictingLiveOnes) {
  login(id);
  Token tickets[4];
  for (auto& token : tickets) {
    ASSERT_EQ(Result::Ok, auth.session(now, id, &token));
    EXPECT_EQ(32u, strlen(token));
    EXPECT_EQ(32u, strspn(token, "0123456789abcdef"));
    now += 50;
  }
  EXPECT_EQ(Result::Full, auth.session(now, id, &ticket));
  now += 29800;
  EXPECT_EQ(Result::Ok, auth.session(now, id, &ticket));
  EXPECT_FALSE(auth.consume(now, tickets[0], owner));
  for (int i = 1; i < 4; ++i) EXPECT_TRUE(auth.consume(now, tickets[i], owner));
  EXPECT_TRUE(auth.consume(now, ticket, owner));
}

TEST_F(WebAuth, RequiresExactPasswordAndValidLength) {
  char longest[65] = {};
  memset(longest, 'z', 64);
  EXPECT_EQ(Result::Denied, auth.login(now, longest, longest, 65, id, retry));
  EXPECT_EQ(Result::Denied, auth.login(now, longest, longest, 63, id, retry));
  EXPECT_EQ(Result::Ok, auth.login(now, longest, longest, 64, id, retry));
  char empty[65] = {};
  EXPECT_EQ(Result::Denied, auth.login(now, empty, "", 0, id, retry));
}

TEST_F(WebAuth, ParsesOnlyWholeSessionCookies) {
  login(id);
  std::string cookie = std::string("mc_session=") + id;
  EXPECT_TRUE(Auth::cookie(("a=b;  " + cookie + "; c=d").c_str(), ticket));
  EXPECT_STREQ(id, ticket);
  EXPECT_FALSE(Auth::cookie(("prefix_" + cookie).c_str(), ticket));
  EXPECT_FALSE(Auth::cookie((cookie + "x").c_str(), ticket));
  EXPECT_FALSE(Auth::cookie("mc_session=123", ticket));
}

TEST_F(WebAuth, LockoutDoublesCapsAndResets) {
  for (unsigned seconds : {0, 0, 0, 0, 5, 10, 20, 40, 80, 160, 300, 300}) {
    ASSERT_EQ(seconds ? Result::Locked : Result::Denied, auth.login(now, password, "my secreT", 9, id, retry));
    EXPECT_EQ(seconds, retry);
    if (seconds) {
      now += seconds * 1000;
      EXPECT_EQ(Result::Locked, auth.login(now - 1, password, password, 9, id, retry));
      EXPECT_EQ(1u, retry);
    }
  }
  login(id);
  EXPECT_EQ(Result::Denied, auth.login(now, password, "my secre", 8, id, retry));
  EXPECT_EQ(0u, retry);
}

TEST_F(WebAuthTickets, TicketWorksOnceAndNotAfter30Seconds) {
  login(id);
  ASSERT_EQ(Result::Ok, auth.session(now, id, &ticket));
  EXPECT_TRUE(auth.consume(now, ticket, owner));
  EXPECT_STREQ(id, owner);
  EXPECT_FALSE(auth.consume(now, ticket, owner));
  Token ticket2;
  ASSERT_EQ(Result::Ok, auth.session(now, id, &ticket2));
  EXPECT_FALSE(auth.consume(now + 30000, ticket2, owner));
}

TEST_F(WebAuthSockets, LogoutClosesEverySocketOfThatSessionOnly) {
  Token a, b;
  login(a);
  login(b);
  ASSERT_TRUE(auth.bindSocket(a, 11));
  ASSERT_TRUE(auth.bindSocket(b, 12));
  auth.logout(a);
  EXPECT_TRUE(auth.socketRevoked(11));
  EXPECT_FALSE(auth.socketRevoked(12));

  // Both places of one session go with it.
  auth.releaseSocket(11);
  ASSERT_TRUE(auth.bindSocket(b, 13));
  auth.logout(b);
  EXPECT_TRUE(auth.socketRevoked(12));
  EXPECT_TRUE(auth.socketRevoked(13));
}

TEST_F(WebAuthSockets, ResetRevokesAllAndReleaseFreesThePlace) {
  Token a;
  login(a);
  ASSERT_TRUE(auth.bindSocket(a, 11));
  ASSERT_TRUE(auth.bindSocket(a, 12));
  EXPECT_FALSE(auth.bindSocket(a, 13));
  EXPECT_FALSE(auth.socketRevoked(13));
  auth.releaseSocket(11);
  EXPECT_TRUE(auth.bindSocket(a, 13));
  auth.reset();
  EXPECT_TRUE(auth.socketRevoked(12));
  EXPECT_TRUE(auth.socketRevoked(13));
}

TEST_F(WebAuthSockets, RefusesAnOwnerThatIsNoSession) {
  Token none = "";
  EXPECT_FALSE(auth.bindSocket(none, 11));
  login(id);
  ASSERT_EQ(Result::Ok, auth.session(now, id, &ticket));
  ASSERT_TRUE(auth.consume(now, ticket, owner));
  auth.logout(id);
  login(id);
  EXPECT_FALSE(auth.bindSocket(owner, 11));
  EXPECT_FALSE(auth.socketRevoked(11));
  // A refused bind takes no place.
  EXPECT_TRUE(auth.bindSocket(id, 12));
  EXPECT_TRUE(auth.bindSocket(id, 13));
}

TEST_F(WebAuthSockets, BindingABoundConnectionChangesNothing) {
  Token other;
  login(id);
  login(other);
  ASSERT_TRUE(auth.bindSocket(id, 1));
  EXPECT_TRUE(auth.bindSocket(other, 1));
  auth.logout(other);
  EXPECT_FALSE(auth.socketRevoked(1));
  // It took no second place.
  EXPECT_TRUE(auth.bindSocket(id, 2));
  auth.logout(id);
  EXPECT_TRUE(auth.socketRevoked(1));
  EXPECT_TRUE(auth.bindSocket(other, 1));
  EXPECT_TRUE(auth.socketRevoked(1));
  EXPECT_FALSE(auth.socketRevoked(3));
}

TEST_F(WebAuthSockets, ConnectionZeroIsNeverBound) {
  login(id);
  EXPECT_FALSE(auth.bindSocket(id, 0));
  EXPECT_FALSE(auth.socketRevoked(0));
  auth.releaseSocket(0);
  EXPECT_TRUE(auth.bindSocket(id, 1));
  EXPECT_TRUE(auth.bindSocket(id, 2));
}

TEST_F(WebAuthSockets, ReplacedSessionRevokesItsSockets) {
  login(id);
  ASSERT_TRUE(auth.bindSocket(id, 11));
  ASSERT_TRUE(auth.bindSocket(id, 12));
  Token others[3], next;
  for (auto& other : others) {
    now += 50;
    login(other);
  }
  EXPECT_FALSE(auth.socketRevoked(11));
  now += 50;
  login(next);
  EXPECT_TRUE(auth.socketRevoked(11));
  EXPECT_TRUE(auth.socketRevoked(12));
}

TEST_F(WebAuthSockets, ExpiresAfterLastAuthenticatedRequest) {
  login(id);
  ASSERT_EQ(Result::Ok, auth.session(now, id, &ticket));
  ASSERT_TRUE(auth.consume(now, ticket, owner));
  ASSERT_TRUE(auth.bindSocket(owner, 1));
  now += 86399999;
  EXPECT_EQ(Result::Ok, auth.session(now, id));
  auth.expire(now + 86399999);
  EXPECT_FALSE(auth.socketRevoked(1));
  auth.expire(now + 86400000);
  EXPECT_TRUE(auth.socketRevoked(1));
}

TEST_F(WebAuthSockets, OpenSocketKeepsItsSessionForMoreThanADay) {
  login(id);
  ASSERT_TRUE(auth.bindSocket(id, 1));
  for (int hour = 0; hour < 25; ++hour) {
    now += 3600000;
    auth.refreshSocket(now, 1);
    auth.expire(now);
    ASSERT_FALSE(auth.socketRevoked(1));
  }
  EXPECT_EQ(Result::Ok, auth.session(now, id));
  // Another connection's activity does not count.
  now += 86400000;
  auth.refreshSocket(now, 2);
  EXPECT_EQ(Result::Denied, auth.session(now, id));
  EXPECT_TRUE(auth.socketRevoked(1));
}

TEST_F(WebAuthSockets, SocketInUseIsNotTheSessionReplaced) {
  login(id);
  ASSERT_TRUE(auth.bindSocket(id, 1));
  // Logins elsewhere evict each other before the session in use.
  Token other;
  for (int i = 0; i < 8; ++i) {
    now += 1000;
    auth.refreshSocket(now, 1);
    login(other);
  }
  EXPECT_FALSE(auth.socketRevoked(1));
}

TEST(WebRequest, HostAndOrigin) {
  using CompanionWebRequest::check;
  const char* P = "meshcore-companion-v1";
  EXPECT_EQ(0,   check("192.168.1.5:8765", "192.168.1.5", "radio", 8765, 80, false, true, "http://192.168.1.5", P));
  EXPECT_EQ(0,   check("RADIO:8765", "192.168.1.5", "radio", 8765, 80, false, true, "http://radio", P));
  EXPECT_EQ(421, check("evil.example:8765", "192.168.1.5", "radio", 8765, 80, false, true, "http://evil.example", P));
  EXPECT_EQ(401, check("192.168.1.5:8765", "192.168.1.5", "radio", 8765, 80, false, true, "http://evil.example", P));
  EXPECT_EQ(401, check("192.168.1.5:8765", "192.168.1.5", "radio", 8765, 80, false, true, "null", P));
  EXPECT_EQ(403, check("192.168.1.5", "192.168.1.5", "radio", 80, 80, true, false, nullptr, nullptr));
}

TEST(WebRequest, TakesTheLocalName) {
  auto local = [](const char* host, const char* origin, const char* name) {
    return CompanionWebRequest::check(host, "192.0.2.10", "radio", 80, 80, true, false, origin, nullptr, name);
  };
  EXPECT_EQ(0,   local("dmc-companion.local", "http://dmc-companion.local", "dmc-companion.local"));
  EXPECT_EQ(0,   local("DMC-Companion.Local", "http://dmc-companion.local", "dmc-companion.local"));
  EXPECT_EQ(0,   local("radio", "http://radio", "dmc-companion.local"));
  EXPECT_EQ(403, local("dmc-companion.local", "http://192.0.2.10", "dmc-companion.local"));
  EXPECT_EQ(421, local("dmc-companion", "http://dmc-companion", "dmc-companion.local"));
  EXPECT_EQ(421, local("dmc-companion.local", "http://dmc-companion.local", "dmc-companion-2.local"));
  EXPECT_EQ(421, local("dmc-companion.local.example", "http://dmc-companion.local.example", "dmc-companion.local"));
  EXPECT_EQ(421, local("dmc-companion.local", "http://dmc-companion.local", ""));   // mDNS is not running
  EXPECT_EQ(421, local("", "http://", ""));
}

TEST(WebLocalName, FollowsTheNameThatTheLibraryHas) {
  std::string ours;
  char name[CompanionWebLocalName::Size];
  auto find = [&](const char* label) {
    ours = label;
    CompanionWebLocalName::find([&](const char* asked) { return ours == asked; }, name);
    return std::string(name);
  };
  EXPECT_EQ("dmc-companion.local", find("dmc-companion"));
  EXPECT_EQ("dmc-companion-2.local", find("dmc-companion-2"));
  EXPECT_EQ("dmc-companion-9.local", find("dmc-companion-9"));
  EXPECT_EQ("", find("dmc-companion-10"));
}

static int check(const char* host, const char* origin, unsigned port = 80, bool post = true) {
  return CompanionWebRequest::check(host, "192.0.2.10", "radio", port, port == 8765 ? 80 : port,
                                    post, port == 8765, origin, nullptr);
}

TEST(WebRequest, ChecksHostOnEveryRoute) {
  EXPECT_EQ(0, check("192.0.2.10:8080", nullptr, 8080, false));
  EXPECT_EQ(0, check("radio", nullptr, 80, false));
  for (auto host : {"", "radio:80", "radio:8080", "radio.", "radio.example",
                    "192.0.2.10@radio", "192.0.2.10:80", "rad", "192.0.2.1"}) {
    EXPECT_EQ(421, check(host, nullptr, 80, false));
    EXPECT_EQ(421, check(host, "http://radio", 80, true));
  }
  EXPECT_EQ(421, check(nullptr, nullptr, 80, false));
  EXPECT_EQ(421, check("radio", "http://radio:8080", 8080));
  EXPECT_EQ(421, check("radio:08080", "http://radio:8080", 8080));
}

TEST(WebRequest, AnEmptyHostnameMatchesNothing) {
  using CompanionWebRequest::check;
  for (const char* none : {"", (const char*)nullptr}) {
    EXPECT_EQ(421, check("", "192.0.2.10", none, 80, 80, false, false, nullptr, nullptr));
    EXPECT_EQ(421, check("radio", "192.0.2.10", none, 80, 80, false, false, nullptr, nullptr));
    EXPECT_EQ(421, check(":8765", "192.0.2.10", none, 8765, 80, false, true, "http://", "meshcore-companion-v1"));
    EXPECT_EQ(0, check("192.0.2.10", "192.0.2.10", none, 80, 80, false, false, nullptr, nullptr));
  }
}

TEST(WebRequest, RequiresOriginOnPostsIncludingLogin) {
  EXPECT_EQ(0, check("radio", "http://radio"));
  EXPECT_EQ(0, check("radio:8080", "http://RADIO:8080", 8080));
  EXPECT_EQ(403, check("radio", nullptr));
  EXPECT_EQ(403, check("radio:8080", "http://radio", 8080));
  for (auto origin : {"", "null", "http://radio:80", "http://radio/", "https://radio",
                      "http://radio.example", "http://radio:8080", "http://192.0.2.10", "http://rad"}) {
    EXPECT_EQ(403, check("radio", origin));
  }
}

TEST_F(WebAuth, OnlyExactProtocolAndUiOriginReachTicketConsumption) {
  login(id);
  ASSERT_EQ(Result::Ok, auth.session(now, id, &ticket));
  auto upgrade = [&](const char* protocol, const char* origin) {
    int status = CompanionWebRequest::check("radio:8765", "192.0.2.10", "radio", 8765, 80,
                                            false, true, origin, protocol);
    if (status) return status;
    return auth.consume(now, ticket, owner) ? 101 : 401;
  };
  const char* valid = "meshcore-companion-v1";
  const char* ui = "http://radio";
  EXPECT_EQ(401, upgrade(nullptr, ui));
  EXPECT_EQ(401, upgrade("meshcore-companion-v1, other", ui));
  EXPECT_EQ(401, upgrade("other, meshcore-companion-v1", ui));
  EXPECT_EQ(401, upgrade("meshcore-companion-v1, meshcore-companion-v1", ui));
  EXPECT_EQ(401, upgrade(valid, nullptr));
  EXPECT_EQ(401, upgrade(valid, "http://radio:8765"));
  EXPECT_EQ(401, upgrade(valid, "http://radio:8080"));
  EXPECT_EQ(101, upgrade(valid, ui));
  EXPECT_STREQ(id, owner);
  EXPECT_EQ(401, upgrade(valid, ui));
}

TEST(WebRequest, RejectsDuplicateOrTruncatedHeaders) {
  struct Header {
    std::string key, text;
    const std::string& name() const { return key; }
    const std::string& value() const { return text; }
  };
  using CompanionWebRequest::uniqueHeader;
  std::vector<Header> headers{{"Host", "radio"}, {"origin", std::string("bad\0value", 9)},
                              {"Sec-WebSocket-Protocol", "meshcore-companion-v1"}};
  EXPECT_STREQ("radio", uniqueHeader(headers, "HOST"));
  EXPECT_EQ(nullptr, uniqueHeader(headers, "Origin"));
  EXPECT_STREQ("meshcore-companion-v1", uniqueHeader(headers, "sec-websocket-protocol"));
  EXPECT_EQ(nullptr, uniqueHeader(headers, "Hos"));
  EXPECT_EQ(nullptr, uniqueHeader(headers, "Hosts"));
  headers.push_back({"Cookie", ""});
  EXPECT_EQ(nullptr, uniqueHeader(headers, "Cookie"));
  headers.push_back({"host", "radio"});
  headers.push_back({"SEC-WEBSOCKET-PROTOCOL", "meshcore-companion-v1"});
  EXPECT_EQ(nullptr, uniqueHeader(headers, "Host"));
  EXPECT_EQ(nullptr, uniqueHeader(headers, "Sec-WebSocket-Protocol"));
}

// --- The login that the HTTP task, the main loop and the WebSocket gate share ---

struct LoginEnv {
  uint32_t time = 1000;
  bool locked = false;
  void lock() { EXPECT_FALSE(locked); locked = true; }
  void unlock() { EXPECT_TRUE(locked); locked = false; }
  uint32_t now() { EXPECT_TRUE(locked) << "read before the lock was taken"; return time; }
  void ip(char (&buf)[16]) { snprintf(buf, sizeof(buf), "192.0.2.10"); }
  const char* hostname() { return "radio"; }
  const char* localName() { return ""; }
};

struct WebLogin : ::testing::Test {
  using Reply = CompanionWebLogin<LoginEnv>::Reply;
  Auth auth{nextWord};
  LoginEnv env;
  CompanionWebLogin<LoginEnv> web{auth, env};
  CompanionWebGate<LoginEnv> gate{auth, env, 8765, 80};
  Token id, ticket;
  unsigned retry = 0;

  void SetUp() override { web.setPassword("old password"); }
  void TearDown() override { EXPECT_FALSE(env.locked); }
  Reply login(const char* password, Token& token) { return web.login(password, strlen(password), token, retry); }
  bool admit(const Token& t, uint32_t conn) {
    WsRequest r;
    memset(&r, 0, sizeof(r));
    r.complete = r.valid = r.upgrade = r.offers_browser = r.exact_protocol = true;
    strcpy(r.host, "radio:8765");
    strcpy(r.origin, "http://radio");
    memcpy(r.ticket, t, sizeof(Token));
    return gate.admit(r, conn);
  }
};

TEST_F(WebLogin, ALoginDuringAPasswordChangeLeavesNoSession) {
  // The new password is being written to flash. The old one still works, until setPassword().
  ASSERT_EQ(Reply::Ok, login("old password", id));
  ASSERT_EQ(Result::Ok, web.session(id, &ticket));
  Token open;
  ASSERT_EQ(Result::Ok, web.session(id, &open));
  ASSERT_TRUE(admit(open, 1));

  web.setPassword("new password");
  EXPECT_EQ(Result::Denied, web.session(id));
  EXPECT_FALSE(admit(ticket, 2));
  EXPECT_TRUE(gate.revoked(1));
  EXPECT_FALSE(web.takeLoggedIn());   // or a new generated password would count as seen
  EXPECT_EQ(Reply::BadPassword, login("old password", id));
  EXPECT_EQ(Reply::Ok, login("new password", id));
  EXPECT_TRUE(web.takeLoggedIn());
  EXPECT_FALSE(web.takeLoggedIn());
}

TEST_F(WebLogin, AShorterPasswordLeavesNothingOfTheOldOne) {
  web.setPassword("12345678");
  EXPECT_EQ(Reply::Ok, login("12345678", id));
  char now[65];
  web.getPassword(now);
  EXPECT_STREQ("12345678", now);
}

TEST_F(WebLogin, WithoutAPasswordNobodyLogsIn) {
  web.setPassword("");
  for (int i = 0; i < 10; i++) EXPECT_EQ(Reply::Unavailable, login("", id));
  web.setPassword("new password");
  EXPECT_EQ(Reply::Ok, login("new password", id));   // that was no wrong password, so nothing is locked
}

TEST_F(WebLogin, WithoutALoginEveryBrowserGetsItsOwnSession) {
  EXPECT_TRUE(web.required());
  web.setRequired(false);
  EXPECT_FALSE(web.required());
  Token other;
  ASSERT_EQ(Reply::Ok, login("", id));
  ASSERT_EQ(Reply::Ok, login("whatever", other));
  EXPECT_STRNE(id, other);
  ASSERT_EQ(Result::Ok, web.session(id, &ticket));
  EXPECT_TRUE(admit(ticket, 1));
  EXPECT_FALSE(admit(ticket, 2));      // a ticket still works once
  EXPECT_FALSE(web.takeLoggedIn());    // nobody showed that they know the password
  web.setEnabled(false);
  EXPECT_EQ(Reply::Unavailable, login("", id));
}

TEST_F(WebLogin, ALoginIsNotNeededWithoutAPasswordEither) {
  web.setPassword("");
  web.setRequired(false);
  EXPECT_EQ(Reply::Ok, login("", id));
}

TEST_F(WebLogin, TurningTheLoginOnEndsWhatWasOpenedWithoutIt) {
  web.setRequired(false);
  ASSERT_EQ(Reply::Ok, login("", id));
  ASSERT_EQ(Result::Ok, web.session(id, &ticket));
  ASSERT_TRUE(admit(ticket, 1));
  web.setRequired(true);
  EXPECT_TRUE(gate.revoked(1));
  EXPECT_EQ(Result::Denied, web.session(id));
  EXPECT_EQ(Reply::BadPassword, login("", id));
  EXPECT_EQ(Reply::Ok, login("old password", id));
}

TEST_F(WebLogin, TurningTheLoginOffKeepsOpenPages) {
  ASSERT_EQ(Reply::Ok, login("old password", id));
  ASSERT_EQ(Result::Ok, web.session(id, &ticket));
  ASSERT_TRUE(admit(ticket, 1));
  web.setRequired(false);
  EXPECT_FALSE(gate.revoked(1));
  web.setRequired(false);
  web.setRequired(true);
  web.setRequired(true);               // the same again ends nothing
  ASSERT_EQ(Reply::Ok, login("old password", id));
  web.setRequired(true);
  EXPECT_EQ(Result::Ok, web.session(id));
}

TEST_F(WebLogin, OffEndsLiveTicketsSessionsAndConnections) {
  Token open;
  ASSERT_EQ(Reply::Ok, login("old password", id));
  ASSERT_EQ(Result::Ok, web.session(id, &ticket));
  ASSERT_EQ(Result::Ok, web.session(id, &open));
  ASSERT_TRUE(admit(open, 1));
  EXPECT_EQ(1, web.browsers());

  web.setEnabled(false);
  EXPECT_FALSE(web.enabled());
  EXPECT_FALSE(admit(ticket, 2));
  EXPECT_TRUE(gate.revoked(1));
  // A request that came in before the listener closed.
  EXPECT_EQ(Reply::Unavailable, login("old password", id));
  EXPECT_EQ(Result::Denied, web.session(id));
  gate.closed(1);
  EXPECT_EQ(0, web.browsers());

  web.setEnabled(true);
  EXPECT_FALSE(admit(ticket, 3));
  EXPECT_EQ(Reply::Ok, login("old password", id));
}

TEST_F(WebLogin, ASessionThatExpiredIsNotRefreshedByItsConnection) {
  ASSERT_EQ(Reply::Ok, login("old password", id));
  ASSERT_EQ(Result::Ok, web.session(id, &ticket));
  ASSERT_TRUE(admit(ticket, 1));
  env.time += 86399999;
  EXPECT_FALSE(gate.revoked(1));       // counts as activity
  env.time += 86400000;                // the main loop stood still for a day, and HTTP asks first
  EXPECT_EQ(Result::Denied, web.session(id));
  Token next;
  ASSERT_EQ(Reply::Ok, login("old password", next));   // takes the place of the old session
  EXPECT_TRUE(gate.revoked(1));
  EXPECT_TRUE(gate.revoked(1));
  EXPECT_EQ(Result::Ok, web.session(next));
}

TEST_F(WebLogin, RevokeDoesNotWaitForExpiry) {
  ASSERT_EQ(Reply::Ok, login("old password", id));
  ASSERT_EQ(Result::Ok, web.session(id, &ticket));
  ASSERT_TRUE(admit(ticket, 1));
  web.logout(id);
  EXPECT_TRUE(gate.revoked(1));
  env.time += 86400000;
  EXPECT_TRUE(gate.revoked(1));        // still, however late the main loop asks
}

// The body parser of the library crashes on some multipart bodies, so it must not see any.
TEST(CompanionWebRequest, OnlyTheLoginFormMayHaveABody) {
  using CompanionWebRequest::isLoginForm;
  const char* const form = "application/x-www-form-urlencoded";
  EXPECT_TRUE(isLoginForm(true, "/api/login", form, false));
  EXPECT_FALSE(isLoginForm(false, "/api/login", form, false));   // a GET with a body
  EXPECT_FALSE(isLoginForm(true, "/api/login", form, true));     // two Content-Type headers, multipart first
  for (const char* path : {"", "/", "/api/logout", "/api/ws-ticket", "/api/login/", "/api/login/x", "/API/login", "/x"})
    EXPECT_FALSE(isLoginForm(true, path, form, false)) << path;
  for (const char* type : {"", "multipart/form-data", "Multipart/form-data", "text/plain", "application/json",
                           "application/x-www-form-urlencodedx", "application/x-www-form-urlencode"})
    EXPECT_FALSE(isLoginForm(true, "/api/login", type, false)) << type;
}

TEST(CompanionWebRequest, AcceptsGzip) {
  using CompanionWebRequest::acceptsGzip;
  for (const char* yes : {"gzip", "gzip, deflate", "gzip, deflate, br, zstd", "br,GZIP", "br;q=1.0, gzip;q=0.8, *;q=0.1",
                          "gzip;q=0.001", "gzip ; q=1", "*", "br, *;q=0.5", "*;q=0, gzip"})
    EXPECT_TRUE(acceptsGzip(yes)) << yes;
  for (const char* no : {"", ",", " , ", "identity", "br", "deflate, br", "gzip;q=0", "gzip; q=0.000", "gzip;q=0, *",
                         "xgzip", "gzipx", "*;q=0", "br;gzip"})
    EXPECT_FALSE(acceptsGzip(no)) << no;
  EXPECT_FALSE(acceptsGzip(nullptr));
}

TEST(CompanionWebRequest, MatchesTheTagOfThePage) {
  using CompanionWebRequest::matchesTag;
  for (const char* yes : {"\"abc\"", "W/\"abc\"", "\"x\", \"abc\""}) EXPECT_TRUE(matchesTag(yes, "\"abc\"")) << yes;
  for (const char* no : {"", "abc", "\"abcd\"", "\"xabc\""}) EXPECT_FALSE(matchesTag(no, "\"abc\"")) << no;
  EXPECT_FALSE(matchesTag(nullptr, "\"abc\""));
}

// --- Limits on a request ---

using Limit = CompanionWebRequestLimit;

static std::string requestHead(size_t first_line, int headers, const char* end) {
  std::string s = std::string(first_line - strlen(end) + 1, 'G') + end;
  for (int i = 0; i < headers; i++) s += std::string("A: b") + end;
  return s + end;
}

// In two pieces, cut at every position.
static void expectLimit(bool allowed, const std::string& request) {
  for (size_t cut = 0; cut <= request.size(); cut++) {
    Limit limit;
    limit.begin(0);
    const bool ok = limit.take(request.data(), cut) && limit.take(request.data() + cut, request.size() - cut);
    ASSERT_EQ(allowed, ok) << "cut at " << cut;
  }
}

TEST(CompanionWebRequestLimit, CountsTheFirstLineAndTheHeaders) {
  for (const char* end : {"\r\n", "\n"}) {
    expectLimit(true, requestHead(Limit::MaxFirstLine, Limit::MaxHeaders, end));
    expectLimit(false, requestHead(Limit::MaxFirstLine + 1, 0, end));
    expectLimit(false, requestHead(20, Limit::MaxHeaders + 1, end));
  }
  expectLimit(false, "GET /?" + std::string(200, '&'));   // the line does not have to end
}

TEST(CompanionWebRequestLimit, CountsByteByByte) {
  const std::string request = requestHead(20, Limit::MaxHeaders + 1, "\r\n");
  Limit limit;
  limit.begin(0);
  size_t taken = 0;
  while (taken < request.size() && limit.take(&request[taken], 1)) taken++;
  EXPECT_EQ(request.size() - strlen("A: b\r\n\r\n"), taken);
}

TEST(CompanionWebRequestLimit, DoesNotCountTheBody) {
  std::string body;
  for (int i = 0; i < 100; i++) body += "a line\n\n";
  body += std::string(300, 'x');
  expectLimit(true, requestHead(20, 5, "\r\n") + body);
  expectLimit(true, "POST / HTTP/1.1\nA: b\n \t\r\n" + body);   // the library trims a line, so this one is empty
}

TEST(CompanionWebRequestLimit, ALineWithAControlByteIsAHeader) {
  std::string request = "GET / HTTP/1.1\r\n";
  for (int i = 0; i <= Limit::MaxHeaders; i++) request += "\x01\r\n";
  expectLimit(false, request);
}

// The library throws a second request away, so it costs nothing. The next connection starts at zero.
TEST(CompanionWebRequestLimit, ASecondRequestOnTheConnectionIsNotCounted) {
  const std::string request = requestHead(20, 30, "\r\n");
  expectLimit(true, request + request);
  Limit limit;
  limit.begin(0);
  EXPECT_TRUE(limit.take(request.data(), request.size() - 2));
  limit.begin(0);
  EXPECT_TRUE(limit.take(request.data(), request.size()));
}

TEST(CompanionWebRequestLimit, CountsTheFieldsOfAForm) {
  const std::string head = requestHead(20, 5, "\r\n");
  expectLimit(true, head + "a&a&a&a");
  expectLimit(false, head + "a&a&a&a&a");
  expectLimit(false, head + "&&&&");
  expectLimit(false, head + std::string(500, '&'));
  expectLimit(false, head + std::string(4, '\0'));   // the library takes a zero byte as an &
  // Only the body counts, and each connection for itself.
  const std::string other_head = "GET /?a&a&a&a&a HTTP/1.1\r\nA: b&b&b&b&b\r\n\r\n";
  expectLimit(true, other_head + "a&a&a&a");
  expectLimit(false, other_head + "a&a&a&a&a");
  Limit limit;
  for (int i = 0; i < 3; i++) {
    limit.begin(0);
    EXPECT_TRUE(limit.take((head + "a&a&a").data(), head.size() + 5));
  }
}

// A browser sends an & in a password as %26.
TEST(CompanionWebRequestLimit, APasswordMayHoldAnyNumberOfAmpersands) {
  std::string body = "password=";
  for (int i = 0; i < 64; i++) body += "%26";
  expectLimit(true, requestHead(20, 17, "\r\n") + body);
}

TEST(CompanionWebRequestLimit, IsLateAfterTenSeconds) {
  Limit limit;
  limit.begin(0xFFFFF000u);
  EXPECT_FALSE(limit.late(0xFFFFF000u));
  EXPECT_FALSE(limit.late(0xFFFFF000u + 10000));
  EXPECT_TRUE(limit.late(0xFFFFF000u + 10001));
}

TEST(CompanionWebRequestLimit, IsOverAfterAMinute) {
  Limit limit;
  limit.begin(0xFFFFF000u);
  EXPECT_FALSE(limit.over(0xFFFFF000u + 60000));
  EXPECT_TRUE(limit.over(0xFFFFF000u + 60001));
}

// A client that never closes its side must not keep its place.
TEST(CompanionWebRequestLimit, IsSilentWithoutDataOrConfirmations) {
  Limit limit;
  const uint32_t start = 0xFFFFF000u;
  limit.begin(start);
  EXPECT_FALSE(limit.silent(start + 3000, false));
  EXPECT_TRUE(limit.silent(start + 3001, false));
  limit.heard(start + 3000);
  EXPECT_FALSE(limit.silent(start + 6000, false));
  EXPECT_FALSE(limit.silent(start + 13000, true));   // longer once the answer is out
  EXPECT_TRUE(limit.silent(start + 13001, true));
  EXPECT_TRUE(limit.over(start + 60001));            // hearing something does not extend that
  limit.begin(start + 70000);
  EXPECT_FALSE(limit.silent(start + 70000, false));
}

int main(int argc, char** argv) {
  ::testing::InitGoogleTest(&argc, argv);
  return RUN_ALL_TESTS();
}
