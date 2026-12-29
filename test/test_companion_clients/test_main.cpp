#include <gtest/gtest.h>
#include <deque>
#include <memory>
#include <random>
#include <set>
#include "fake_companion.h"

// ---- commands of an app ------------------------------------------------------

static Bytes text(char node, char type, const Bytes& t) {
  return Bytes("\x02") + Bytes(1, type) + Bytes(1, '\0') + num(0) + Bytes(6, node) + t;
}
static Bytes withKey(char cmd, char node) { return Bytes(1, cmd) + keyOf(node); }
static Bytes binary(char node, const Bytes& data = "x") { return withKey(50, node) + data; }
static Bytes telemetry(char node) { return Bytes("\x27\0\0\0", 4) + keyOf(node); }
static Bytes discover(char node) { return Bytes("\x34\0", 2) + keyOf(node); }
static Bytes version(char v) { return Bytes("\x16") + Bytes(1, v); }
static Bytes scopeTo(char s) { return Bytes("\x36\0", 2) + Bytes(16, s); }
static Bytes setChannel(int slot, char key) { return Bytes("\x20") + Bytes(1, slot) + Bytes(32, 'n') + Bytes(16, key); }
static Bytes toChannel(int slot, char key) { return Bytes("\x03\0", 2) + Bytes(1, slot) + num(0) + Bytes(1, key); }
static const Bytes NEXT("\x0A"), NO_MORE("\x0A"), WAITING("\x83"), OK_(1, '\0');

class ClientsTest : public ::testing::Test {
protected:
  Link phone, tcp;
  Companion c { true, { &phone, &tcp } };

  void SetUp() override {
    c.repeaters['r'] = c.repeaters['s'] = true;
    phone.connect(); tcp.connect();
    run();
  }
  void run(int rounds = 8) { while (rounds--) c.loop(); }
  std::vector<Bytes> take(Link& l) { run(); std::vector<Bytes> g; g.swap(l.got); return g; }
  std::vector<Bytes> ask(Link& l, const Bytes& f) { l.got.clear(); l.in.push_back(f); return take(l); }
  uint32_t tagOf(Link& l, const Bytes& f) { auto g = ask(l, f); return g.empty() ? 0 : numAt(g[0], 2); }
  void reconnect(Link& l) { l.disconnect(); run(1); l.connect(); run(1); }
  // everything this client has to read, without the header of each message
  std::vector<Bytes> read(Link& l) {
    std::vector<Bytes> texts;
    run();
    for (int i = 0; i < 300; i++) {
      auto g = ask(l, NEXT);
      if (g.empty() || g[0] == NO_MORE) break;
      texts.push_back(g[0].substr(g[0][0] == 0x10 ? 16 : g[0][0] == 0x11 ? 11 : g[0][0] == 7 ? 13 : 8));
    }
    return texts;
  }
  typedef std::vector<Bytes> Texts;
};

// ---- the fields of the companion ---------------------------------------------

TEST_F(ClientsTest, BetweenCommandsTheFieldsHoldNoClient) {
  c.contacts = { 'a', 'b', 'c' };
  ask(phone, version(1));
  phone.in = { Bytes("\x21"), binary('r'), Bytes("\x04") };
  run(4);
  EXPECT_EQ(0xFF, c.app_ver);
  EXPECT_FALSE(c.iter_started);
  EXPECT_EQ(nullptr, c.sign_data);
  EXPECT_EQ(0u, c.pending_req);
}

TEST_F(ClientsTest, EachClientSignsItsOwnData) {
  ask(phone, "\x21"); ask(tcp, "\x21");
  ask(phone, "\x22phone"); ask(tcp, "\x22tcp"); ask(phone, "\x22 data");
  EXPECT_EQ(Texts{ "\x14phone data" }, ask(phone, "\x23"));
  EXPECT_EQ(Texts{ "\x14tcp" }, ask(tcp, "\x23"));
  ask(phone, "\x21");
  reconnect(phone);
  EXPECT_EQ(Texts{ "\x01\x04" }, ask(phone, "\x22x"));   // the buffer went with the connection
}

TEST_F(ClientsTest, ScopeBelongsToAClientAndTheLastOneAppliesInBetween) {
  ask(phone, scopeTo('A')); ask(tcp, scopeTo('B'));
  EXPECT_EQ('A', ask(phone, binary('r'))[0][6]);
  EXPECT_EQ('B', c.scope[0]);
  EXPECT_EQ('B', ask(tcp, binary('r'))[0][6]);
  ask(phone, Bytes("\x36\x01"));
  EXPECT_TRUE(c.unscoped);
  reconnect(phone);
  EXPECT_EQ(1, ask(phone, binary('r'))[0][6]);           // stays with the door
}

static Bytes hashSize(char size) { return Bytes("\x3D\x01") + Bytes(1, size); }

TEST_F(ClientsTest, PathHashSizeIsOnlyForTheConnectionThatSetIt) {
  EXPECT_EQ(Texts{ OK_ }, ask(phone, hashSize(2)));
  c.hashes.clear();
  ask(phone, binary('r')); ask(tcp, binary('r')); ask(phone, text('a', 0, "hello"));
  ask(phone, withKey(26, 'r')); ask(phone, withKey(27, 'r'));   // login and status
  EXPECT_EQ((std::vector<int>{ 3, 1, 3, 3, 3 }), c.hashes);
  EXPECT_EQ(1, c.pathHashSize());                        // between commands, unlike the scope

  ask(tcp, hashSize(1)); ask(tcp, binary('r')); ask(phone, binary('r'));
  EXPECT_EQ(2, c.hashes[5]);
  EXPECT_EQ(3, c.hashes[6]);
}

TEST_F(ClientsTest, PathHashSizeGoesBackToThatOfTheRadio) {
  ask(phone, hashSize(0));
  ask(tcp, Bytes("\x3D\0\x01", 3));                      // the saved one: 2 bytes
  c.hashes.clear();
  ask(phone, binary('r')); ask(tcp, binary('r'));
  EXPECT_EQ(Texts{ OK_ }, ask(phone, hashSize('\xFF')));
  ask(phone, binary('r'));
  EXPECT_EQ((std::vector<int>{ 1, 2, 2 }), c.hashes);
}

TEST_F(ClientsTest, PathHashSizeEndsWithTheConnection) {
  ask(phone, hashSize(2)); ask(tcp, hashSize(1));
  reconnect(phone);
  c.hashes.clear();
  ask(phone, binary('r')); ask(tcp, binary('r'));
  EXPECT_EQ((std::vector<int>{ 1, 2 }), c.hashes);
}

TEST_F(ClientsTest, WrongPathHashSizeChangesNothing) {
  ask(phone, hashSize(1));
  for (int size : { 3, 4, 127, 128, 254 }) EXPECT_EQ(Texts{ "\x01\x06" }, ask(phone, hashSize((char)size))) << size;
  c.hashes.clear();
  ask(phone, binary('r'));
  EXPECT_EQ(std::vector<int>{ 2 }, c.hashes);
}

// ---- messages ------------------------------------------------------------------

TEST_F(ClientsTest, EveryClientReadsAMessageInItsOwnFormat) {
  ask(phone, version(2)); ask(tcp, version(3));
  c.message('a', 0, "hello"); c.channelMessage(1, "all");
  EXPECT_EQ((Texts{ WAITING, WAITING }), take(phone)); EXPECT_EQ((Texts{ WAITING, WAITING }), take(tcp));
  EXPECT_EQ('\x07', ask(phone, NEXT)[0][0]); EXPECT_EQ('\x08', ask(phone, NEXT)[0][0]);
  EXPECT_EQ((Texts{ "hello", "all" }), read(tcp));
  EXPECT_EQ(Texts{ NO_MORE }, ask(phone, NEXT));
}

TEST_F(ClientsTest, MessageIsReadAtTheNextCommandOfThatConnection) {
  c.message('a', 0, "hello");
  run(); c.shown.clear();
  ask(phone, NEXT);
  EXPECT_EQ(1, c.queue_len);                             // the frame can still be lost
  c.message('a', 0, "later");
  run(); c.shown.clear();
  phone.in = { NEXT }; run(1);
  EXPECT_EQ((std::vector<int>{ 1, 1 }), c.shown);        // never the old number
  reconnect(phone);
  EXPECT_EQ(Texts{ "later" }, read(phone));
  EXPECT_EQ(0, c.queue_len);
  EXPECT_EQ(0, c.shown.back());                          // the display hears it
}

TEST_F(ClientsTest, FrameThatDidNotFitIsFetchedAgain) {
  c.message('a', 0, "one"); c.message('a', 0, "two");
  phone.stuck = true;                                    // its queue: 2 x waiting
  phone.in = { version(3), version(3), NEXT };           // full, so the message does not fit
  run(5);
  phone.stuck = false;
  run();
  EXPECT_EQ((Texts{ "one", "two" }), read(phone));
}

TEST_F(ClientsTest, PrivateMessagesOfAGoneClientDoNotCount) {
  ask(phone, text('r', 1, "ver"));
  c.message('r', 1, "v1");
  EXPECT_EQ(1, c.queue_len);
  phone.disconnect(); run(1);
  EXPECT_EQ(0, c.queue_len);
  EXPECT_EQ(0, c.shown.back());
}

// ---- a node's console ------------------------------------------------------------

TEST_F(ClientsTest, WhatIsAConsoleQuestionAndWhatIsAnAnswer) {
  struct { char node, asked, answered; bool shared; } const cases[] = {
    { 'r', 1, 1, false }, { 'r', 3, 1, false }, { 'r', 0, 1, false },   // a repeater also runs plain text
    { 'r', 0, 0, false }, { 'r', 1, 0, false },                         // and older ones answer with it
    { 'o', 1, 1, false }, { 'o', 3, 1, false },                         // room server, sensor
    { 'a', 1, 1, false }, { 'a', 3, 1, false }, { 'a', 0, 1, true },    // a person's radio
    { 'a', 0, 0, true },  { 'a', 1, 0, true }, { 'a', 0, 2, true }, { 'a', 0, 3, true },   // ordinary messages
  };
  for (const auto& t : cases) {
    SCOPED_TRACE(Bytes(1, t.node) + " " + std::to_string(t.asked) + " " + std::to_string(t.answered));
    Link p, q;
    Companion m(true, { &p, &q });
    m.repeaters['r'] = m.servers['o'] = true;
    p.connect(); q.connect(); m.loop();
    p.in = { text(t.node, t.asked, "get x") };
    for (int i = 0; i < 4; i++) m.loop();
    p.got.clear();
    m.message(t.node, t.answered, "secret");
    for (int i = 0; i < 4; i++) m.loop();
    EXPECT_EQ(Texts{ WAITING }, p.got);
    EXPECT_EQ(t.shared ? 1u : 0u, q.got.size());
    q.got.clear(); q.in = { NEXT };
    for (int i = 0; i < 4; i++) m.loop();
    EXPECT_EQ(t.shared, q.got[0] != NO_MORE);
  }
}

TEST_F(ClientsTest, ConsoleAnswerNobodyAskedForIsNotKept) {
  c.message('r', 1, "secret");
  EXPECT_EQ(Texts{}, take(phone)); EXPECT_EQ(Texts{}, take(tcp));
  ask(phone, text('r', 1, "get guest.password"));
  reconnect(phone);
  phone.got.clear();
  c.message('r', 1, "secret");
  EXPECT_EQ(Texts{}, take(phone)); EXPECT_EQ(Texts{}, take(tcp));
  EXPECT_EQ(Texts{}, read(phone)); EXPECT_EQ(Texts{}, read(tcp));
  EXPECT_EQ(0, c.queue_len);
}

// Older apps send a command as text type 1 too, for instance to a bot behind this companion.
TEST_F(ClientsTest, CommandFromAPersonIsAnOrdinaryMessage) {
  c.servers['e'] = true;
  c.message('a', 1, "status please");
  EXPECT_EQ(Texts{ WAITING }, take(phone)); EXPECT_EQ(Texts{ WAITING }, take(tcp));
  EXPECT_EQ(Texts{ "status please" }, read(phone)); EXPECT_EQ(Texts{ "status please" }, read(tcp));
  c.message('e', 1, "secret");
  EXPECT_EQ(Texts{}, read(phone)); EXPECT_EQ(Texts{}, read(tcp));
}

// But a person's radio can also answer a console: "get wifi.pwd", if it allows that.
TEST_F(ClientsTest, ConsoleAnswerOfAPersonsRadio) {
  ask(phone, text('a', 3, "get wifi.pwd"));
  c.message('a', 1, "> secret");
  EXPECT_EQ(Texts{ "> secret" }, read(phone)); EXPECT_EQ(Texts{}, read(tcp));

  ask(phone, text('a', 3, "get wifi.pwd")); ask(tcp, text('a', 3, "ver"));
  c.message('a', 1, "> secret");                         // in doubt
  EXPECT_EQ(Texts{}, read(phone)); EXPECT_EQ(Texts{}, read(tcp));

  c.now += 121000;
  ask(phone, text('a', 3, "get wifi.pwd"));
  reconnect(phone);
  c.message('a', 1, "> secret");
  EXPECT_EQ(Texts{}, read(phone)); EXPECT_EQ(Texts{}, read(tcp));

  c.now += 121000;
  c.message('a', 1, "status please");
  EXPECT_EQ(Texts{ "status please" }, read(phone)); EXPECT_EQ(Texts{ "status please" }, read(tcp));
}

// The same text can be a command of that person. An app that is alone gets it in any case, as without the layer.
TEST_F(ClientsTest, OneClientGetsEveryTextOfAPerson) {
  for (int i = 0; i < 4; i++) ask(tcp, text('a', 1, "ver"));
  tcp.disconnect(); run();
  c.message('a', 1, "one");                              // the other one asked, but it left
  EXPECT_EQ(Texts{ "one" }, read(phone));

  ask(phone, text('a', 1, "07|ver"));
  reconnect(phone);
  c.message('a', 1, "one"); c.message('a', 1, "two");    // an earlier connection asked
  EXPECT_EQ((Texts{ "one", "two" }), read(phone));

  ask(phone, text('a', 1, "ver"));                       // in doubt with the one that left
  c.message('a', 1, "one"); c.message('a', 1, "two");
  EXPECT_EQ((Texts{ "one", "two" }), read(phone));

  for (int i = 0; i < 60; i++) ask(phone, text('a' + i % 5, 1, "ver"));
  phone.got.clear();
  c.message('b', 1, "one"); c.message('h', 1, "two");    // more questions than can be remembered
  EXPECT_EQ((Texts{ "one", "two" }), read(phone));

  tcp.connect(); run();
  EXPECT_EQ(Texts{}, read(tcp));                         // each could have been an answer
}

TEST_F(ClientsTest, OneClientDoesNotGetTheRepeaterAnswerOfAnother) {
  ask(tcp, text('r', 1, "get password"));
  tcp.disconnect(); run();
  c.message('r', 1, "secret");
  EXPECT_EQ(Texts{}, read(phone));
}

TEST_F(ClientsTest, NameWithABarIsNoPrefix) {
  ask(phone, text('r', 1, "get name"));
  c.message('r', 1, "> |NL| North");
  EXPECT_EQ(Texts{ "> |NL| North" }, read(phone)); EXPECT_EQ(Texts{}, read(tcp));
}

TEST_F(ClientsTest, PrefixTellsTwoAskersApart) {
  ask(phone, text('r', 1, "  01|ver")); ask(tcp, text('r', 1, "02|ver"));
  c.message('r', 1, "01|"); c.message('r', 1, "02|t");
  EXPECT_EQ(Texts{ "01|" }, read(phone)); EXPECT_EQ(Texts{ "02|t" }, read(tcp));
}

// The answer may be for the earlier connection. The later one gets it if it asked that node too.
TEST_F(ClientsTest, ConsoleAnswerAfterAReconnect) {
  ask(phone, text('r', 1, "ver"));                       // its answer is lost
  reconnect(phone);
  ask(phone, text('r', 1, "ver"));
  c.message('r', 1, "v1");
  EXPECT_EQ(Texts{ "v1" }, read(phone));

  ask(phone, text('s', 1, "01|get guest.password"));
  reconnect(phone);
  ask(phone, text('s', 1, "02|ver")); ask(phone, text('r', 1, "ver"));
  c.message('s', 1, "01|secret");                        // asked nothing that fits
  EXPECT_EQ(Texts{}, read(phone));
}

TEST_F(ClientsTest, ConsoleAnswerForTwoDoorsIsInDoubt) {
  ask(phone, text('r', 1, "ver"));
  reconnect(phone);
  ask(phone, text('r', 1, "ver")); ask(tcp, text('r', 1, "ver"));
  c.message('r', 1, "v1");
  EXPECT_EQ(Texts{}, read(phone)); EXPECT_EQ(Texts{}, read(tcp));
}

TEST_F(ClientsTest, ChatIsNoConsoleQuestion) {
  c.servers['o'] = true;
  ask(phone, text('o', 0, "hi")); ask(tcp, text('o', 1, "ver"));
  c.message('o', 1, "v1");
  EXPECT_EQ(Texts{ "v1" }, read(tcp)); EXPECT_EQ(Texts{}, read(phone));
}

// A message in the format from before the first round.
TEST_F(ClientsTest, OldFormatConsoleAnswerIsRecognised) {
  c.app_ver = 0;
  c.message('r', 1, "secret");
  EXPECT_EQ(Texts{}, read(phone)); EXPECT_EQ(Texts{}, read(tcp));
}

// ---- answers -------------------------------------------------------------------

TEST_F(ClientsTest, AnswerGoesToWhoAsked) {
  uint32_t t = tagOf(phone, binary('r')), u = tagOf(tcp, telemetry('r'));
  uint32_t v = tagOf(phone, discover('r'));
  tcp.got.clear(); phone.got.clear();
  c.response('r', t, "b"); c.response('r', u, "t"); c.path('r', v, "p");
  auto p = take(phone), q = take(tcp);
  EXPECT_EQ((Texts{ Bytes("\x8C\0", 2) + num(t) + "b", Bytes("\x8D\0", 2) + "rrrrrrp" }), p);
  EXPECT_EQ((Texts{ Bytes("\x8B\0", 2) + "rrrrrrt" }), q);
}

TEST_F(ClientsTest, LateAnswerGoesToTheDoorButABinaryOneToTheConnection) {
  uint32_t s = tagOf(phone, withKey(27, 'r'));
  reconnect(phone); phone.got.clear();
  c.response('r', s, "status");
  EXPECT_EQ(Texts{ Bytes("\x87\0", 2) + "rrrrrrstatus" }, take(phone));
  ask(phone, withKey(26, 'r'));
  reconnect(phone); phone.got.clear();
  c.response('r', 77, "login");
  EXPECT_EQ(Texts{ Bytes("\x85\0", 2) + "rrrrrr" }, take(phone));

  uint32_t b = tagOf(phone, binary('r'));
  reconnect(phone); phone.got.clear(); tcp.got.clear();
  c.response('r', b, "secret");
  EXPECT_EQ(Texts{}, take(phone)); EXPECT_EQ(Texts{}, take(tcp));
}

// As old repeaters answer.
TEST_F(ClientsTest, StatusWithoutTagAfterAReconnect) {
  const Texts status { Bytes("\x87\0", 2) + "rrrrrrstatus" };
  ask(phone, telemetry('r'));                            // its answer is lost
  reconnect(phone);
  ask(phone, withKey(27, 'r')); phone.got.clear();
  c.response('r', 0xD0000001u, "status");
  EXPECT_EQ(status, take(phone));
  ask(phone, withKey(26, 'r'));                          // without a reconnect: a login that got no answer
  ask(phone, withKey(27, 'r')); phone.got.clear();
  c.response('r', 0xD0000002u, "status");
  EXPECT_EQ(status, take(phone));
}

TEST_F(ClientsTest, StatusWithoutTagForTwoDoorsIsInDoubt) {
  ask(tcp, binary('r')); ask(phone, withKey(27, 'r'));
  phone.got.clear(); tcp.got.clear();
  c.response('r', 0xD0000001u, "status");
  EXPECT_EQ(Texts{}, take(phone)); EXPECT_EQ(Texts{}, take(tcp));
}

// The status request may take the answer of a request that lost its place, but then it is no status.
TEST_F(ClientsTest, AnswerOfADroppedRequestIsNotForALaterApp) {
  uint32_t t = tagOf(tcp, binary('r'));
  for (int i = 0; i < 7; i++) ask(tcp, binary('a'));
  ask(tcp, withKey(27, 'r'));
  reconnect(tcp); tcp.got.clear(); phone.got.clear();
  c.response('r', t, "secret");
  EXPECT_EQ(Texts{}, take(tcp)); EXPECT_EQ(Texts{}, take(phone));
}

// As without the layer: an app may have any number of requests under way.
TEST_F(ClientsTest, AnswerOfADroppedRequestStillReachesItsApp) {
  uint32_t t = tagOf(tcp, binary('r'));
  for (int i = 0; i < 8; i++) ask(tcp, binary('a'));
  tcp.got.clear(); phone.got.clear();
  c.response('r', t, "data");
  EXPECT_EQ(Texts{ Bytes("\x8C\0", 2) + num(t) + "data" }, take(tcp)); EXPECT_EQ(Texts{}, take(phone));
  c.response('r', t, "data");
  EXPECT_EQ(Texts{}, take(phone));
}

TEST_F(ClientsTest, SecondCopyOfABinaryAnswerIsNotForALaterApp) {
  uint32_t t = tagOf(tcp, binary('r'));
  c.response('r', t, "secret");
  ask(tcp, withKey(27, 'r'));
  reconnect(tcp); tcp.got.clear();
  c.response('r', t, "secret");
  EXPECT_EQ(Texts{}, take(tcp));
}

// A login answer has the clock of the node as its tag. If that is the tag of an open request to that
// node, it counts as the answer to that one, and the real one is taken for a second copy.
TEST_F(ClientsTest, LoginAnswerInTheSecondOfARequest) {
  ask(phone, withKey(26, 'r'));
  uint32_t t = tagOf(phone, binary('r'));
  phone.got.clear(); tcp.got.clear();
  c.response('r', t, "login");
  EXPECT_EQ(Texts{ Bytes("\x8C\0", 2) + num(t) + "login" }, take(phone)); EXPECT_EQ(Texts{}, take(tcp));
}

TEST_F(ClientsTest, PushedTelemetryFollowsTheDoor) {
  Bytes sub = binary('r', Bytes("\x08") + num(4242) + Bytes("\x10\x0E", 2) + Bytes(1, '\0') + Bytes("\x03") + Bytes(3, '\0'));
  tagOf(phone, sub);
  reconnect(phone); phone.got.clear(); tcp.got.clear();
  c.response('r', 4242, "push"); c.response('r', 4242, "push");
  EXPECT_EQ(2u, take(phone).size()); EXPECT_EQ(0u, take(tcp).size());
}

// What the radio asks from its own screen has no client.
TEST_F(ClientsTest, AnswerWithoutAnAskerIsForTheScreenOnly) {
  c.screen_handles = true;
  c.response('r', 99, "for the screen");
  EXPECT_EQ(std::vector<uint32_t>{ 99 }, c.screen_got);
  c.screen_handles = false;
  c.response('r', 98, "for nobody"); c.path('r', 97, "for nobody");
  EXPECT_EQ(Texts{ Bytes("\x81") + keyOf('r') }, take(phone));
  EXPECT_EQ(1u, take(tcp).size());
}

TEST_F(ClientsTest, DeliveryMarkGoesToTheSender) {
  uint32_t a = tagOf(phone, text('a', 0, "hi")), b = tagOf(tcp, text('r', 0, "ver"));
  phone.got.clear(); tcp.got.clear();
  c.ack(a); EXPECT_EQ(1u, take(phone).size()); EXPECT_EQ(0u, take(tcp).size());
  c.ack(b); EXPECT_EQ(0u, take(phone).size()); EXPECT_EQ(1u, take(tcp).size());
  ask(phone, text('r', 1, "ver"));                       // SENT with tag 0 is no owner of ack 0
  phone.got.clear(); c.ack(0);
  EXPECT_EQ(1u, take(tcp).size());
}

// ---- contacts and channels ---------------------------------------------------------

TEST_F(ClientsTest, OthersHearOfAContactChange) {
  ask(tcp, NEXT);
  ask(phone, withKey(9, 'k')); EXPECT_EQ(Texts{ Bytes("\x80") + keyOf('k') }, take(tcp));
  tcp.got.clear(); ask(phone, withKey(9, 'k')); EXPECT_EQ(Texts{ Bytes("\x81") + keyOf('k') }, take(tcp));
  tcp.got.clear(); EXPECT_EQ(Texts{ OK_ }, ask(phone, withKey(15, 'k')));
  EXPECT_EQ(Texts{ Bytes("\x8F") + keyOf('k') }, take(tcp));
  tcp.got.clear(); ask(phone, withKey(15, 'k')); EXPECT_EQ(Texts{}, take(tcp));   // refused: nothing to tell
}

static Bytes listed(const std::vector<Bytes>& got) {
  Bytes s;
  for (const Bytes& f : got) s += f[0] == 3 ? f.substr(1, 1) : f[0] == 4 ? "." : "";
  return s;
}

TEST_F(ClientsTest, RemovedContactMakesNoListSkipOne) {
  c.contacts = { 'a', 'b', 'c', 'd', 'e' };
  phone.in = { "\x04" }; run(1);
  tcp.in = { "\x04" }; run(1);
  run(4);                                                // both sent a and b
  phone.in = { withKey(15, 'a') };
  run(20);
  EXPECT_EQ("abcde.", listed(phone.got)); EXPECT_EQ("abcde.", listed(tcp.got));

  phone.got.clear(); tcp.got.clear();
  phone.in = { "\x04" }; run(1);
  tcp.in = { "\x04" }; run(1);
  run(4);                                                // both sent b and c
  phone.in = { withKey(15, 'd') };
  run(20);
  EXPECT_EQ("bcce.", listed(phone.got)); EXPECT_EQ("bcce.", listed(tcp.got));   // one twice, none skipped
}

TEST_F(ClientsTest, KeyImportRestartsTheListOfTheOther) {
  c.contacts = { 'a', 'b', 'c' };
  phone.in = { "\x04" }; run(1);
  tcp.in = { "\x04" }; run(1);
  run(4);
  phone.in = { "\x18" };
  run(20);
  EXPECT_EQ("abc.", listed(phone.got)); EXPECT_EQ("ababc.", listed(tcp.got));
}

TEST_F(ClientsTest, ListWaitsForRoomButNotForever) {
  for (char k = 'a'; k <= 'z'; k++) c.contacts.push_back(k);
  phone.in = { "\x04" }; phone.stuck = true;
  run(100); phone.stuck = false; run(60);
  EXPECT_EQ("abcdefghijklmnopqrstuvwxyz.", listed(phone.got));

  phone.got.clear(); phone.in = { "\x04" }; phone.stuck = true;
  run(10); c.now += 6000; run(2);                        // nobody reads
  phone.stuck = false; run(60);
  EXPECT_EQ("abc", listed(phone.got));
  phone.got.clear(); phone.in = { "\x04" }; run(60);     // a new list works
  EXPECT_EQ(27u, listed(phone.got).size());
}

TEST_F(ClientsTest, ListThatStartsInAFullQueueGetsItsTimeToo) {
  for (char k = 'a'; k <= 'z'; k++) c.contacts.push_back(k);
  c.now += 60000;
  phone.stuck = true;
  for (int i = 0; i < 3; i++) c.message('a', 0, "m");
  phone.in = { "\x04" };                                  // its first frame takes the last place
  run(100); phone.stuck = false; run(60);
  EXPECT_EQ("abcdefghijklmnopqrstuvwxyz.", listed(phone.got));
}

TEST_F(ClientsTest, SigningOfAnAppThatLeftIsFreed) {
  const int before = g_sign_buffers;
  ask(phone, "\x21"); ask(tcp, "\x21");
  EXPECT_EQ(before + 2, g_sign_buffers);
  reconnect(tcp);
  EXPECT_EQ(before + 1, g_sign_buffers);
  ask(phone, "\x22" "x"); ask(phone, "\x23");
  EXPECT_EQ(before, g_sign_buffers);
}

// Bluetooth takes a frame each 60 millis at most.
TEST_F(ClientsTest, WaitsForASlowLink) {
  for (char k = 'a'; k <= 'z'; k++) c.contacts.push_back(k);
  phone.gap = 60;
  phone.in = { "\x04" };
  for (int i = 0; i < 6; i++) c.message('a', 0, Bytes("m") + num(i));
  tcp.in = { NEXT, NEXT, NEXT };                         // more than one command under way
  run(30);
  int messages = 0;
  for (const Bytes& f : tcp.got) if (f[0] == 7) messages++;
  EXPECT_EQ(3, messages);
  EXPECT_GT(10u, phone.got.size());
  run(500);
  EXPECT_EQ("abcdefghijklmnopqrstuvwxyz.", listed(phone.got));
}

TEST_F(ClientsTest, ChangedSlotIsRefusedUntilReadAgain) {
  EXPECT_EQ(Texts{ OK_ }, ask(tcp, toChannel(1, 'Q')));
  ask(phone, setChannel(1, 'Z'));
  EXPECT_EQ(Texts{ "\x01\x02" }, ask(tcp, toChannel(1, 'Q')));
  EXPECT_EQ(Texts{ OK_ }, ask(phone, toChannel(1, 'Z')));
  EXPECT_EQ(Texts{ OK_ }, ask(tcp, toChannel(2, 'R')));
  ask(tcp, "\x1F\x01");
  EXPECT_EQ(Texts{ OK_ }, ask(tcp, toChannel(1, 'Z')));
  ask(phone, setChannel(1, 'Z'));                        // only another name
  EXPECT_EQ(Texts{ OK_ }, ask(tcp, toChannel(1, 'Z')));
  ask(phone, setChannel(1, 'Y')); ask(tcp, setChannel(1, 'Y'));
  EXPECT_EQ(Texts{ OK_ }, ask(tcp, toChannel(1, 'Y')));  // set it itself
  ask(phone, setChannel(1, 'X'));
  reconnect(tcp);                                        // a new connection reads the slots itself
  EXPECT_EQ(Texts{ OK_ }, ask(tcp, toChannel(1, 'X')));
}

// A browser asks for the samples of the last 24 hours in pages, while others are connected.
TEST(ClientsThreeTest, SamplesGoToWhoAsked) {
  Link browser, other, app;
  Companion c { true, { &browser, &other, &app } };
  CompanionReading r = {};
  for (int i = 1; i <= 20; i++) { r.battery_mv = i; c.samples.add(i * CompanionSamples::PERIOD, r); }
  for (Link* l : { &browser, &other, &app }) l->connect();
  for (int i = 0; i < 4; i++) c.loop();

  browser.in = { Bytes("\x38\xD0\0\0\0\0", 6), Bytes("\x38\xD0\x08\0\0\0", 6) };
  other.in = { Bytes("\x38\xD0\x10\0\0\0", 6) };
  app.in = { Bytes("\x38\xD0\0", 3) };
  for (int i = 0; i < 12; i++) c.loop();

  ASSERT_EQ(2u, browser.got.size());
  EXPECT_EQ(168u, browser.got[0].size());
  EXPECT_EQ(0u, numAt(browser.got[0], 13));
  EXPECT_EQ(8u, numAt(browser.got[1], 13));
  ASSERT_EQ(1u, other.got.size());
  EXPECT_EQ(16u, numAt(other.got[0], 13));
  EXPECT_EQ(4, other.got[0][17]);
  EXPECT_EQ(std::vector<Bytes>{ "\x01\x06" }, app.got);
}

// Long packets in parts are for the connection that asked, and only for as long as it lasts.
TEST(ClientsThreeTest, LongPacketsGoToWhoAsked) {
  Link asked, old, app;
  Companion c { true, { &asked, &old, &app } };
  for (Link* l : { &asked, &old, &app }) l->connect();
  for (int i = 0; i < 4; i++) c.loop();
  const Bytes on("\x38\xD1\x01", 3), start("\x01\0\0\0\0\0\0\0", 8);
  auto heard = [&](Link& l, size_t size) {
    for (int i = 0; i < 8; i++) c.loop();
    l.got.clear();
    c.heard(Bytes(size, 'r'));
    for (int i = 0; i < 8; i++) c.loop();
    return l.got.size();
  };

  asked.in = { start, on };
  EXPECT_EQ(2u, heard(asked, 255));
  EXPECT_EQ(0u, heard(old, 255));
  EXPECT_EQ(1u, heard(old, 100));
  EXPECT_EQ(1u, heard(asked, 100));

  asked.in = { start };                 // the next app on the same cable
  EXPECT_EQ(0u, heard(asked, 255));
  asked.in = { on };
  EXPECT_EQ(2u, heard(asked, 255));
  asked.disconnect(); c.loop();
  asked.connect();
  c.heard(Bytes(255, 'r'));             // before the radio looked at the new connection
  EXPECT_EQ(0u, asked.queue.size());
  EXPECT_EQ(0u, heard(asked, 255));
}

// Each of two apps side by side gets what it asked, for the packet that they both hear.
TEST(ClientsThreeTest, ReceptionTimesGoToWhoAsked) {
  Link timed, longs, old;
  Companion c { true, { &timed, &longs, &old } };
  for (Link* l : { &timed, &longs, &old }) l->connect();
  for (int i = 0; i < 4; i++) c.loop();
  timed.in = { Bytes("\x38\xD1\x03", 3) };
  longs.in = { Bytes("\x38\xD1\x01", 3) };
  for (int i = 0; i < 8; i++) c.loop();
  for (Link* l : { &timed, &longs, &old }) l->got.clear();
  c.heard(Bytes(20, 'r'));
  for (int i = 0; i < 8; i++) c.loop();
  ASSERT_EQ(1u, timed.got.size());
  EXPECT_EQ('\xD2', timed.got[0][0]);
  EXPECT_EQ(30u, timed.got[0].size());
  for (Link* l : { &longs, &old }) {
    ASSERT_EQ(1u, l->got.size());
    EXPECT_EQ('\x88', l->got[0][0]);
  }
}

TEST(ClientsThreeTest, ReadMessagesOfAChangedSlotGo) {
  Link a, b, late;
  Companion m(true, { &a, &b, &late });
  auto fetch = [&](Link& l) {
    l.got.clear(); l.in = { version(3), NEXT, version(3) };
    for (int i = 0; i < 12; i++) m.loop();
    Bytes t;
    for (const Bytes& f : l.got) if (f[0] == 0x11) t = f.substr(11);
    return t;
  };
  a.connect(); b.connect(); m.loop();
  fetch(a); fetch(b);
  m.channelMessage(1, "old"); m.channelMessage(1, "unread");
  EXPECT_EQ("old", fetch(a)); EXPECT_EQ("old", fetch(b));
  a.in = { setChannel(1, 'Z') }; m.loop();
  EXPECT_EQ("unread", fetch(b));
  late.connect(); m.loop();
  EXPECT_EQ("unread", fetch(late));                      // "old" is not for who came after the change
}

// ---- random traffic -------------------------------------------------------------------

// An app that sends a command, waits for its reply and checks everything it gets.
struct App {
  int door;
  Link link;
  bool listing = false, empty = false;
  std::deque<Bytes> pending;        // the commands that wait for their reply
  bool waiting() const { return !pending.empty(); }
  bool asks(uint8_t cmd) const { for (const Bytes& f : pending) if (f[0] == cmd) return true; return false; }
  char scope = 0;
  int count = 0, seen_at = 0;
  size_t looked = 0;
  std::set<Bytes> texts;            // shared messages that arrived, on any connection of this door
  std::map<int, char> slots;        // channel keys as this app last read them
  std::set<char> before, arrived;   // contact list
  std::set<uint32_t> tags;          // of its requests, on this connection
  std::vector<Bytes> useful;        // all it got, but no binary answer with a tag it does not know
  Bytes signing;
  Bytes me() const { return std::to_string(door) + "." + std::to_string(link.session); }
};

struct Event { uint32_t at; int kind; char node; uint32_t tag; Bytes data; char cmd; };

// A question to a node's console, and who asked it.
struct Question {
  int door, session; char node; Bytes prefix; uint32_t at;
  bool fits(char n, const Bytes& answer) const {
    const Bytes p = answer[2] == '|' ? answer.substr(0, 2) : Bytes();
    return node == n && (p.empty() || p == prefix);
  }
};

struct World {
  std::mt19937 rnd;
  std::deque<App> apps;
  std::unique_ptr<Companion> c;
  std::vector<Event> due;
  std::vector<Bytes> sent;          // shared messages
  bool one_app;
  bool own_accord = false;          // the person also sends texts of type 1 that answer nothing
  int answers = 0, asked = 0, kept = 0;
  std::vector<Question> questions;
  std::map<Bytes, Bytes> readers;   // console answer -> the connection that may read it, "" = none
  int console = 0;
  Bytes reader;                     // the connection whose command runs now

  World(unsigned seed, int doors, bool layer) : rnd(seed), one_app(doors == 1) {
    std::vector<Link*> links;
    for (int i = 0; i < doors; i++) { apps.emplace_back(); apps.back().door = i; links.push_back(&apps.back().link); }
    for (App& a : apps) {
      if (one_app) a.link.burst = a.link.room = 64;   // a frame more or less does not shift the next ones
      else if (a.door == 0) { a.link.gap = 60; a.link.room = 64; }   // with 4 places replies get lost, as today
      a.link.on_read = [this, &a] { reader = a.me(); };
    }
    c.reset(new Companion(layer, links));
    c->step = 40;
    c->on_sent = [this](const Bytes& cmd, uint32_t tag) { answer(cmd, tag, "for " + reader + "."); };
    c->repeaters['r'] = c->repeaters['s'] = true;           // 'a' is a person
    for (char k : { 'a', 'r', 's', 'd', 'e', 'f' }) c->contacts.push_back(k);
    for (App& a : apps) start(a);
  }
  int roll(int n) { return rnd() % n; }

  void start(App& a) {
    a.link.connect();
    a.pending.clear(); a.link.in.clear(); a.listing = false;
    a.signing.clear(); a.slots.clear(); a.tags.clear();
    c->loop();
    send(a, version(a.door == 1 ? 2 : 14)); settle(a);
    send(a, scopeTo(a.scope = 'A' + a.door * 8 + roll(8))); settle(a);
    for (int s = 0; s < 4; s++) { send(a, Bytes("\x1F") + Bytes(1, s)); settle(a); }
  }
  void settle(App& a) { for (int i = 0; i < 50 && a.waiting(); i++) step(); EXPECT_FALSE(a.waiting()) << "no reply"; }
  void send(App& a, const Bytes& f) { a.pending.push_back(f); a.link.in.push_back(f); }

  void step() {
    for (size_t i = 0; i < due.size();) {
      if (due[i].at > c->now) { i++; continue; }
      Event e = due[i];
      due.erase(due.begin() + i);
      if (e.kind == 0) consoleAnswer(e);
      else if (e.kind == 1) c->response(e.node, e.tag, e.data);
      else if (e.kind == 2) c->path(e.node, e.tag, e.data);
      else c->ack(e.tag);
    }
    c->loop();
    for (App& a : apps) {                                     // a contact that was away need not be in the list
      for (char k : std::set<char>(a.before)) if (c->find(k) < 0) a.before.erase(k);
    }
    for (App& a : apps) for (; a.looked < a.link.got.size(); a.looked++) check(a, a.link.got[a.looked]);
  }

  // Who may read it: the connection that asked, or the present one of that door if it has asked too.
  // From a person also an app that is alone.
  void consoleAnswer(const Event& e) {
    const int door = e.data[e.data.find("for ") + 4] - '0';
    const App& a = apps[door];
    const Bytes text = e.data + std::to_string(console++);   // each one is different
    bool other_door = false, own = false;
    int open = 0;                      // from 33 on some lose their place, and then there is more doubt
    for (const Question& q : questions) {
      if (c->now - q.at > 120000) continue;
      open++;
      if (!q.fits(e.node, e.data)) continue;
      if (q.door != door) other_door = true;
      else if (q.session == a.link.session) own = true;
    }
    const bool present = e.data.find("for " + a.me() + ".") != Bytes::npos;
    readers[text] = a.link.up && (present || own) ? a.me() : Bytes();
    const App* alone = nullptr;
    int up = 0;
    for (const App& o : apps) if (o.link.up) { alone = &o; up++; }
    const bool for_alone = up == 1 && e.node == 'a';
    if (for_alone) readers[text] = alone->me();
    const int before = c->queue_len;
    c->message(e.node, 1, text);
    if (c->layer && a.link.up && present && !other_door && (one_app || open <= 32)) {
      EXPECT_EQ(before + 1, c->queue_len) << text << " did not reach " << a.me();
      kept++;
    }
    if (c->layer && for_alone) { EXPECT_EQ(before + 1, c->queue_len) << text << " did not reach " << alone->me(); }
  }

  void later(int kind, char node, uint32_t tag, const Bytes& data, char cmd = 0) {
    if (roll(6) == 0) return;                                 // lost on the air
    const uint32_t at = c->now + 50 + roll(2000);
    // The clock of the node. With one app no two are equal: see LoginAnswerInTheSecondOfARequest.
    if (kind == 1 && tag == 0) tag = one_app ? 0xC0000000u + at : c->clock(at);
    due.push_back({ at, kind, node, tag, data, cmd });
    if (!one_app && kind == 1 && roll(8) == 0) due.push_back({ c->now + 50 + roll(4000), kind, node, tag, data, cmd });   // comes twice
  }

  // the node will answer, and says in the answer who asked
  void answer(const Bytes& cmd, uint32_t tag, const Bytes& me) {
    asked++;
    switch (cmd[0]) {
      case 2: {
        if (tag) later(3, 0, tag, "");
        if (cmd[1] == 0 && !c->repeaters[cmd[7]]) break;
        Bytes t = cmd.substr(13);
        questions.push_back({ reader[0] - '0', std::stoi(reader.substr(2)), (char)cmd[7], t[2] == '|' ? t.substr(0, 2) : Bytes(), c->now });
        later(0, cmd[7], 0, (t[2] == '|' ? t.substr(0, 3) : Bytes()) + me);
        break;
      }
      case 26: later(1, cmd[1], 0, "login"); break;   // same for every client
      case 27:
        if (roll(4)) later(1, cmd[1], tag, me, 27);
        else later(1, cmd[1], 0, "status");                    // old repeaters: no tag
        break;
      case 39: later(1, cmd[4], tag, me, 39); break;
      case 50: later(1, cmd[1], tag, me, 50); break;
      case 52: later(2, cmd[2], tag, me, 52); break;
    }
  }

  // Is an answer with a tag under way from this node, other than to `but`?
  bool dueFrom(char node, char but = 0) const {
    for (const Event& e : due) if (e.node == node && e.cmd != 0 && e.cmd != but) return true;
    return false;
  }

  void act(App& a) {
    if (a.waiting() || !a.link.up) return;
    const char node = "ars"[roll(3)];
    const Bytes prefix = roll(2) ? Bytes(1, '0' + roll(3)) + Bytes(1, '0' + a.count++ % 10) + "|" : Bytes();
    switch (roll(19)) {
      case 0: case 1: case 2: send(a, NEXT); break;
      case 3: send(a, text(node, 1, prefix + "get x")); break;
      case 4: send(a, text(node, 0, prefix + "hello")); break;
      // Without the layer a login or status takes any answer of that node. There it is no measure.
      case 5: if (!one_app || !dueFrom(node)) send(a, withKey(26, node)); break;
      case 6: if (!one_app || !dueFrom(node, 27)) send(a, withKey(27, node)); break;
      case 7: send(a, telemetry(node)); break;
      case 8: send(a, binary(node)); break;
      case 9: send(a, discover(node)); break;
      case 10: send(a, Bytes("\x42") + a.me() + "/" + std::to_string(a.count++)); break;
      case 11:
        if (a.listing) break;
        a.before.clear(); a.arrived.clear();
        for (char k : c->contacts) a.before.insert(k);
        send(a, "\x04"); break;
      case 12: send(a, withKey(9, "defgh"[roll(5)])); break;
      case 13: if (one_app && a.listing) break; send(a, withKey(15, "defgh"[roll(5)])); break;
      case 14: { int s = roll(4); send(a, roll(3) ? toChannel(s, a.slots[s]) : Bytes("\x1F") + Bytes(1, s)); break; }
      case 15: { int s = roll(4); char k = 'A' + roll(26); a.slots[s] = k; send(a, setChannel(s, k)); break; }
      case 16: send(a, "\x17"); break;
      case 17:
        if (a.signing.empty()) { a.signing = "."; send(a, "\x21"); }
        else if (a.signing.size() < 20) { a.signing += a.me(); send(a, Bytes("\x22") + a.me()); }
        else send(a, "\x23");
        break;
      case 18:                                               // does not wait for each reply
        send(a, Bytes("\x42") + a.me() + "/" + std::to_string(a.count++));
        send(a, binary(node)); send(a, NEXT);
        break;
    }
  }

  void check(App& a, const Bytes& f) {
    const uint8_t code = f[0];
    if (code == 6) a.tags.insert(numAt(f, 2));
    if (code != 0x8C || a.tags.count(numAt(f, 2))) a.useful.push_back(f);
    const bool mine = f.find("for " + a.me() + ".") != Bytes::npos;
    const bool my_door = f.find("for " + std::to_string(a.door) + ".") != Bytes::npos;
    if (code == 3) { a.arrived.insert(f[1]); EXPECT_TRUE(a.listing); return; }
    if (code == 4) {
      a.listing = false;
      for (char k : c->contacts) EXPECT_TRUE(!a.before.count(k) || a.arrived.count(k)) << "list skipped " << k;
      return;
    }
    if (code < 0x80) {
      ASSERT_TRUE(a.waiting()) << "reply " << (int)code << " that " << a.me() << " did not ask for";
      const Bytes last = a.pending.front();
      a.pending.pop_front();
      const uint8_t cmd = last[0];
      a.empty = f == NO_MORE;
      if (cmd == 10 && code != 10) {
        const Bytes t = f.substr(code == 16 ? 16 : code == 7 ? 13 : code == 17 ? 11 : 8);
        if (t.find("for ") != Bytes::npos) { EXPECT_TRUE(!c->layer || readers[t] == a.me()) << t << " read by " << a.me(); answers++; }
        else a.texts.insert(t);
        EXPECT_EQ(a.door == 1, code < 16);
      }
      if (code == 6) { EXPECT_EQ(a.scope, f[6]) << "scope of another app"; }
      if (cmd == 4) a.listing = code == 2;
      if (cmd == 66) { EXPECT_EQ(Bytes("\x1D") + last.substr(1), f); }
      if (cmd == 23) { EXPECT_EQ(14, code); }
      if (cmd == 31) a.slots[f[1]] = f[34];
      if (cmd == 3) { EXPECT_NE(Bytes("\x01\x63"), f) << "sent on another channel"; }
      if (cmd == 35) { EXPECT_EQ("\x14" + a.signing.substr(1), f); a.signing.clear(); }
      return;
    }
    const Bytes data = f.substr(f.size() < 6 ? 0 : code == 0x8C ? 6 : 8);
    const bool for_all = data == "login" || data == "status";
    if (code == 0x8C && c->layer) { EXPECT_TRUE(mine || for_all) << data << " at " << a.me(); answers++; }
    if (code == 0x87 || code == 0x8B || code == 0x8D) { EXPECT_TRUE(my_door || for_all) << data << " at " << a.me(); answers++; }
    if (code == 0x85 || code == 0x86) answers++;
  }

  void mesh() {
    if (roll(12) || sent.size() >= 200) return;
    Bytes t = "msg " + std::to_string(sent.size());
    sent.push_back(t);
    if (roll(2)) c->channelMessage(roll(4), t);
    else c->message('a', own_accord && apps[0].link.up ? roll(3) : roll(2) * 2, t);
  }
  void drain(App& a) {
    for (int i = 0; i < 400; i++) {
      send(a, NEXT); settle(a);
      if (a.empty) break;
    }
  }
};

static void expectAllRead(World& w) {
  for (App& a : w.apps) for (const Bytes& t : w.sent) EXPECT_TRUE(a.texts.count(t)) << "door " << a.door << " missed " << t;
}

TEST(Simulation, TwoAppsGetTheirOwnAnswersAndEveryMessage) {
  int answers = 0, asked = 0, kept = 0;
  for (unsigned seed = 1; seed <= 300 && !::testing::Test::HasFailure(); seed++) {
    SCOPED_TRACE("seed " + std::to_string(seed));
    World w(seed, 2, true);
    for (App& a : w.apps) w.drain(a);
    for (int i = 0; i < 3000; i++) {
      App& a = w.apps[w.roll(2)];
      if (w.roll(4) == 0) w.act(a);
      if (w.roll(150) == 0) { if (a.link.up) a.link.disconnect(); else w.start(a); }
      w.mesh();
      w.step();
    }
    for (App& a : w.apps) { if (!a.link.up) w.start(a); w.settle(a); }
    for (int i = 0; i < 900; i++) w.step();                  // the last answers
    for (App& a : w.apps) w.drain(a);
    expectAllRead(w);
    EXPECT_EQ(0, w.c->queue_len);
    answers += w.answers; asked += w.asked; kept += w.kept;
  }
  EXPECT_GT(answers, 20000);   // the rules were really tried
  RecordProperty("answers", answers); RecordProperty("asked", asked);
  EXPECT_GT(kept, 500);
  printf("%d answers to %d requests, %d console answers that had to arrive\n", answers, asked, kept);
}

static void leave(World& w, App& a) {
  a.link.disconnect();
  for (int n = 0; n < 5; n++) { w.mesh(); w.step(); }
  w.start(a);
}

TEST(Simulation, OneAppSeesTheSameAsWithoutTheLayer) {
  size_t frames = 0;
  for (unsigned seed = 1; seed <= 300 && !::testing::Test::HasFailure(); seed++) {
    SCOPED_TRACE("seed " + std::to_string(seed));
    World with(seed, 1, true), without(seed, 1, false);
    for (World* w : { &with, &without }) {
      App& a = w->apps[0];
      w->own_accord = true;
      for (int i = 0; i < 3000; i++) {
        if (w->roll(4) == 0) w->act(a);
        if (w->roll(500) == 0 && !a.waiting() && !a.listing) {   // leaves when nothing is under way
          while (!w->due.empty() || !a.link.queue.empty()) w->step();
          if (!a.waiting()) { w->drain(a); leave(*w, a); }
        }
        w->mesh();
        w->step();
      }
      w->settle(a);
      for (int i = 0; i < 900; i++) w->step();
      w->drain(a);
      expectAllRead(*w);
    }
    const auto &x = with.apps[0].useful, &y = without.apps[0].useful;
    for (size_t i = 0; i < x.size() && i < y.size(); i++) {
      ASSERT_EQ(y[i], x[i]) << "frame " << i << " after " << ::testing::PrintToString(x[i ? i - 1 : 0]);
    }
    ASSERT_EQ(y.size(), x.size());
    EXPECT_EQ(without.c->queue_len, with.c->queue_len);
    frames += x.size();
  }
  printf("%u frames compared\n", (unsigned)frames);
}

static std::vector<Bytes> noMessages(const App& a) {
  std::vector<Bytes> r;
  for (const Bytes& f : a.useful) if (f[0] != 10 && f[0] != 16 && f[0] != 17 && (uint8_t)f[0] != 0x83) r.push_back(f);
  return r;
}

// Leaves at any moment, but not during a contact list: without the layer the rest of that list goes to
// the next connection, which has to wait for its end. Not compared: which message comes when. The
// layer gives a message again if it got lost, and no console answer that only an earlier connection
// asked for. World::consoleAnswer() checks that the present connection gets its own.
TEST(Simulation, OneAppThatReconnectsWhileAnswersAreUnderWay) {
  size_t frames = 0;
  int kept = 0;
  for (unsigned seed = 1; seed <= 300 && !::testing::Test::HasFailure(); seed++) {
    SCOPED_TRACE("seed " + std::to_string(seed));
    World with(seed, 1, true), without(seed, 1, false);
    for (World* w : { &with, &without }) {
      App& a = w->apps[0];
      for (int i = 0; i < 3000; i++) {
        if (w->roll(4) == 0) w->act(a);
        if (w->roll(150) == 0 && !a.listing && !a.asks(4)) leave(*w, a);
        w->mesh();
        w->step();
      }
      w->settle(a);
    }
    const auto x = noMessages(with.apps[0]), y = noMessages(without.apps[0]);
    for (size_t i = 0; i < x.size() && i < y.size(); i++) {
      ASSERT_EQ(y[i], x[i]) << "frame " << i << " after " << ::testing::PrintToString(x[i ? i - 1 : 0]);
    }
    ASSERT_EQ(y.size(), x.size());
    with.drain(with.apps[0]);
    expectAllRead(with);
    frames += x.size(); kept += with.kept;
  }
  printf("%u frames compared, %d console answers\n", (unsigned)frames, kept);
}

int main(int argc, char** argv) {
  ::testing::InitGoogleTest(&argc, argv);
  return RUN_ALL_TESTS();
}
