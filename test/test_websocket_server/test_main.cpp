// From Elektr0Vodka/meshcomod, commit d07ed8d7, MIT license
// Runs the real WebSocket server against fake sockets (test/mocks/WiFi.h). They show what the server
// does, not what lwIP and the network do with it.

#include <gtest/gtest.h>
#include <Arduino.h>
#include <set>
#include <stdio.h>
#include <string>
#include <vector>

#define DMC_COMPANION_WEB 1
#include "../../src/helpers/esp32/WebSocketCompanionServer.cpp"

using Socket = std::shared_ptr<FakeSocket>;
using std::string;

static const string KEY = "Sec-WebSocket-Version: 13\r\nSec-WebSocket-Key: dGhlIHNhbXBsZSBub25jZQ==\r\n";
static const string OTHER_CLIENT = "GET / HTTP/1.1\r\nHost: radio:8765\r\n" + KEY + "\r\n";
static const string BROWSER = "GET /companion?t=0123456789abcdef0123456789abcdef HTTP/1.1\r\nHost: radio:8765\r\n"
                              "Origin: http://radio\r\n" + KEY + "Sec-WebSocket-Protocol: meshcore-companion-v1\r\n\r\n";
static const string UPGRADED = "HTTP/1.1 101 Switching Protocols\r\nUpgrade: websocket\r\nConnection: Upgrade\r\n"
                               "Sec-WebSocket-Accept: s3pPLMBiTxaQ9kYGzzhZRbK+xOo=\r\n";
static const string UPGRADED_BROWSER = UPGRADED + "Sec-WebSocket-Protocol: meshcore-companion-v1\r\n\r\n";

enum { TEXT = 1, BINARY = 2, CLOSE = 8, PING = 9, PONG = 10 };

// A short frame as a client sends it.
static string client(int opcode, const string& payload) {
  const char mask[] = {0x11, 0x22, 0x33, 0x44};
  string out = {(char)(0x80 | opcode), (char)(0x80 | payload.size())};
  out.append(mask, 4);
  for (size_t i = 0; i < payload.size(); i++) out += (char)(payload[i] ^ mask[i & 3]);
  return out;
}
// The same as the server sends it.
static string server(int opcode, const string& payload) {
  return string{(char)(0x80 | opcode), (char)payload.size()} + payload;
}
static string closeData(int code, const string& reason = "") {
  return string{(char)(code >> 8), (char)code} + reason;
}

struct Gate : WebSocketBrowserGate {
  bool right_ticket = true;
  std::vector<uint32_t> admitted;    // also 0
  std::set<uint32_t> bound, ended;
  int asked = 0;
  bool admit(const WsRequest&, uint32_t conn) override {
    admitted.push_back(conn);
    if (right_ticket && conn) bound.insert(conn);
    return right_ticket;
  }
  bool revoked(uint32_t conn) override {
    asked++;
    return ended.count(conn) > 0;
  }
  void closed(uint32_t conn) override { EXPECT_EQ(1u, bound.erase(conn)) << "not bound, or closed twice"; }
};

struct ServerTest : ::testing::Test {
  static constexpr int WEB0 = 0;
  WebSocketCompanionServer ws;
  Gate gate;
  int from = -1;   // who sent the last frame
  int next = 0;

  void SetUp() override {
    errno = 0;
    g_mock_millis = 100000;
    FakeSocket::listenQueue().clear();
    ws.setBrowserGate(&gate);
    ws.begin(8765);
  }
  void TearDown() override {
    ws.stop();
    EXPECT_TRUE(gate.bound.empty());
  }

  Socket dial(const string& text) {
    static int next_fd = 3;
    Socket s = std::make_shared<FakeSocket>();
    s->in = text;
    FakeSocket::byFd()[next_fd] = s;
    FakeSocket::listenQueue().push_back(next_fd++);
    return s;
  }
  // One pass of the main loop: one frame at most, starting after the browser that was served last.
  string pass() {
    uint8_t buf[MAX_FRAME_SIZE];
    from = -1;
    ws.tick();
    for (int n = 0; n < WS_BROWSER_MAX_CLIENTS; n++) {
      const int i = (next + n) % WS_BROWSER_MAX_CLIENTS;
      const size_t len = ws.receive(i, buf);
      if (len == 0) continue;
      from = i;
      next = (i + 1) % WS_BROWSER_MAX_CLIENTS;
      return string((const char*)buf, len);
    }
    next = (next + 1) % WS_BROWSER_MAX_CLIENTS;
    return "";
  }
  Socket connect(const string& request, const string& reply) {
    Socket s = dial(request);
    pass();
    EXPECT_EQ(reply, s->out);
    s->out.clear();
    return s;
  }
  Socket browser() { return connect(BROWSER, UPGRADED_BROWSER); }
  size_t write(int index, const string& frame) {
    return ws.write(index, (const uint8_t*)frame.data(), frame.size());
  }
};

// --- no browser ---

TEST_F(ServerTest, ANormalPageRequestGetsTheInfoPage) {
  Socket s = dial("GET / HTTP/1.1\r\n\r\n");
  pass();
  EXPECT_EQ(0u, s->out.find("HTTP/1.1 200 OK\r\n"));
  EXPECT_TRUE(s->closed);
}

TEST_F(ServerTest, AClientWithoutATicketIsRefused) {
  Socket web = browser();
  Socket refused = dial(OTHER_CLIENT);
  pass();
  EXPECT_EQ(0u, refused->out.find("HTTP/1.1 401 "));
  EXPECT_TRUE(refused->closed);
  EXPECT_FALSE(web->closed);
}

// The core looks at errno after a recv() that does not always set it.
TEST_F(ServerTest, ABrowserThatLeftDoesNotTakeAnotherOneAlong) {
  Socket left = browser(), stays = browser();
  left->gone = true;
  stays->in = client(BINARY, "hi");
  std::set<string> got;
  for (int i = 0; i < 4; i++) got.insert(pass());
  EXPECT_TRUE(left->closed);
  EXPECT_FALSE(stays->closed);
  EXPECT_EQ((std::set<string>{"", "hi"}), got);
}

TEST_F(ServerTest, AHandshakeSurvivesABrowserThatLeft) {
  Socket left = browser();
  left->gone = true;
  browser();
}

// --- handshake ---

TEST_F(ServerTest, WaitsFiveSecondsForTheRequest) {
  Socket slow = dial(BROWSER.substr(0, 40)), silent = dial("GET /");
  pass();
  slow->in = BROWSER.substr(40);
  g_mock_millis += WS_HANDSHAKE_TIMEOUT_MS;
  pass();
  EXPECT_EQ(UPGRADED_BROWSER, slow->out);
  EXPECT_FALSE(silent->closed);
  g_mock_millis++;
  pass();
  EXPECT_TRUE(silent->closed);
  EXPECT_EQ("", silent->out);
}

TEST_F(ServerTest, ClosesATooLongRequest) {
  Socket s = dial(string(WS_HANDSHAKE_MAX_LEN - 1, 'x'));
  pass();
  EXPECT_TRUE(s->closed);
}

TEST_F(ServerTest, AConnectionThatIsDeadOnArrivalIsClosedAtOnce) {
  Socket s = dial("");
  s->gone = true;
  pass();
  EXPECT_TRUE(s->closed);
}

TEST_F(ServerTest, OnlyTwoHandshakesAtATime) {
  Socket a = dial("GET"), b = dial("GET"), web = dial(BROWSER);
  pass();
  EXPECT_EQ("", web->out);
  a->gone = true;
  pass();
  pass();
  EXPECT_EQ(UPGRADED_BROWSER, web->out);
  EXPECT_FALSE(b->closed);
}

TEST_F(ServerTest, ABrowserNeedsTheGate) {
  Socket a = browser();
  gate.right_ticket = false;
  Socket wrong = dial(BROWSER);
  pass();
  ws.setBrowserGate(nullptr);
  Socket no_gate = dial(BROWSER);
  pass();
  for (const Socket& s : {wrong, no_gate}) {
    EXPECT_EQ(0u, s->out.find("HTTP/1.1 401 "));
    EXPECT_TRUE(s->closed);
  }
  EXPECT_FALSE(a->closed);
  ws.setBrowserGate(&gate);   // it hears about the end of the first one
}

TEST_F(ServerTest, ABrowserThatIsGoneBeforeTheAnswerIsNotBound) {
  Socket s = dial(BROWSER);
  s->room = 10;
  pass();
  EXPECT_TRUE(s->closed);
  EXPECT_TRUE(gate.bound.empty());
}

// --- browser places ---

TEST_F(ServerTest, ABrowserGetsItsOwnPlace) {
  Socket web = browser();
  EXPECT_NE(0u, ws.connectionId(WEB0));
  EXPECT_EQ(0u, ws.connectionId(WEB0 + 1));
  EXPECT_EQ(0u, ws.connectionId(-1));
  EXPECT_EQ(0u, ws.connectionId(WS_BROWSER_MAX_CLIENTS));
  EXPECT_EQ(1u, gate.bound.count(ws.connectionId(WEB0)));
  EXPECT_EQ(1, (web->options[{SOL_SOCKET, SO_KEEPALIVE}]));
  EXPECT_EQ(10, (web->options[{IPPROTO_TCP, TCP_KEEPIDLE}]));
  EXPECT_EQ(10, (web->options[{IPPROTO_TCP, TCP_KEEPINTVL}]));
  EXPECT_EQ(3, (web->options[{IPPROTO_TCP, TCP_KEEPCNT}]));
  EXPECT_EQ(1, (web->options[{IPPROTO_TCP, TCP_NODELAY}]));
}

TEST_F(ServerTest, AThirdBrowserIsToldThatThereIsNoPlace) {
  Socket a = browser(), b = browser();
  Socket c = dial(BROWSER);
  pass();
  EXPECT_EQ(UPGRADED_BROWSER + server(CLOSE, closeData(4001, "busy")), c->out);
  EXPECT_TRUE(c->closed);
  EXPECT_EQ(0u, gate.admitted.back());   // checked, not bound
  EXPECT_FALSE(a->closed || b->closed);
}

TEST_F(ServerTest, AReloadGetsThePlaceOfItsOldTab) {
  for (const string& before : {string(), client(BINARY, "cmd1") + client(BINARY, "cmd2")}) {
    Socket a = browser(), old_tab = browser();
    old_tab->in = before + client(CLOSE, closeData(1001));
    gate.admitted.clear();
    Socket reloaded = dial(BROWSER);
    for (int i = 0; i < 6; i++) {
      pass();
      if (reloaded->out.empty()) EXPECT_TRUE(gate.admitted.empty()) << "asked during the wait";
    }
    ASSERT_EQ(1u, gate.admitted.size());   // more often would use up the ticket
    EXPECT_NE(0u, gate.admitted[0]);
    EXPECT_EQ(server(CLOSE, closeData(1001)), old_tab->out);
    EXPECT_TRUE(old_tab->closed);
    EXPECT_EQ(UPGRADED_BROWSER, reloaded->out);
    EXPECT_FALSE(a->closed);
    ws.stop();
    ws.begin(8765);
  }
}

TEST_F(ServerTest, AReloadDoesNotWaitForeverForAPlace) {
  Socket a = browser(), b = browser(), c = dial(BROWSER);
  // One frame is read in each pass, so there is always more to read.
  for (int i = 0; i < 100 && c->out.empty(); i++) {
    a->in = client(BINARY, "x") + client(BINARY, "x");
    g_mock_millis += 100;
    pass();
  }
  EXPECT_EQ(UPGRADED_BROWSER + server(CLOSE, closeData(4001, "busy")), c->out);
  EXPECT_FALSE(a->closed || b->closed);
}

TEST_F(ServerTest, AWaitingBrowserThatLeavesFreesItsHandshakePlace) {
  Socket a = browser(), b = browser();
  a->in = client(BINARY, "x") + client(BINARY, "x") + client(BINARY, "x") + client(BINARY, "x");
  gate.admitted.clear();
  Socket waiting = dial(BROWSER), slow = dial("GET"), next = dial("GET / HTTP/1.1\r\n\r\n");
  pass();
  EXPECT_EQ("", waiting->out);
  EXPECT_EQ("", next->out);   // both handshake places are taken
  waiting->gone = true;
  pass();
  pass();
  EXPECT_TRUE(waiting->closed);
  EXPECT_TRUE(gate.admitted.empty());
  EXPECT_EQ(0u, next->out.find("HTTP/1.1 200 OK\r\n"));
  EXPECT_FALSE(slow->closed);
}

TEST_F(ServerTest, OnlyOneBrowserWaitsForAPlace) {
  Socket a = browser(), b = browser();
  const string busy = UPGRADED_BROWSER + server(CLOSE, closeData(4001, "busy"));
  for (int i = 0; i < 12; i++) a->in += client(BINARY, "x");
  gate.admitted.clear();
  Socket first = dial(BROWSER), second = dial(BROWSER);
  pass();
  EXPECT_EQ("", first->out);
  EXPECT_EQ(busy, second->out);
  EXPECT_EQ(std::vector<uint32_t>{0}, gate.admitted);
  EXPECT_EQ("", first->out);
  // Also if the one that waits is the later handshake place.
  first->gone = true;
  pass();
  Socket silent = dial("GET");
  pass();
  Socket third = dial(BROWSER);
  pass();
  EXPECT_EQ("", third->out);
  silent->gone = true;
  pass();
  Socket fourth = dial(BROWSER);
  pass();
  EXPECT_EQ(busy, fourth->out);
  EXPECT_EQ("", third->out);
}

// --- frames of a browser ---

TEST_F(ServerTest, ReadsFramesAndAnswersPings) {
  Socket s = browser();
  s->in = client(BINARY, "one") + client(PING, "pp") + client(BINARY, "two");
  EXPECT_EQ("one", pass());
  EXPECT_EQ(WEB0, from);
  EXPECT_EQ("two", pass());
  pass();
  EXPECT_EQ(server(PONG, "pp"), s->out);
}

TEST_F(ServerTest, OneBrowserCannotKeepThePassBusy) {
  Socket s = browser();
  string pings;
  while (pings.size() < 6000) pings += client(PING, string(100, 'p'));
  s->in = pings + client(BINARY, "cmd");
  EXPECT_EQ("", pass());
  EXPECT_GE(s->in.size(), pings.size() - 2100);
  EXPECT_LE(s->in.size(), pings.size() - 1900);
  string got;
  for (int i = 0; i < 4 && got.empty(); i++) got = pass();
  EXPECT_EQ("cmd", got);
}

TEST_F(ServerTest, ClosesABrowserThatBreaksTheRules) {
  const struct { string in; int code; } cases[] = {
    {client(TEXT, "t"), 1003}, {client(BINARY, ""), 1003}, {string("\x82\x01", 2), 1002},
    {string("\x82\xfe\x00\xb1", 4), 1009},
  };
  for (const auto& c : cases) {
    SCOPED_TRACE(c.code);
    Socket s = browser();
    s->in = c.in;
    pass();
    pass();
    EXPECT_EQ(server(CLOSE, closeData(c.code)), s->out);
    s->gone = true;
    pass();
    EXPECT_TRUE(s->closed);
  }
}

// --- closing ---

TEST_F(ServerTest, AnswersACloseAndThenClosesTheSocket) {
  Socket s = browser();
  s->in = client(CLOSE, closeData(1000));
  pass();
  EXPECT_EQ(0u, ws.connectionId(WEB0));
  EXPECT_EQ(0u, write(WEB0, "x"));
  pass();
  EXPECT_EQ(server(CLOSE, closeData(1000)), s->out);
  EXPECT_TRUE(s->closed);   // the browser waits for that
}

TEST_F(ServerTest, KeepsReadingUntilTheBrowserHasSeenTheClose) {
  for (bool answers : {true, false}) {
    SCOPED_TRACE(answers);
    Socket s = browser();
    gate.ended = gate.bound;
    g_mock_millis += 1000;
    pass();
    EXPECT_EQ(server(CLOSE, closeData(1008, "session ended")), s->out);
    // Commands that were on their way: unread, they would turn the close of the socket into a reset.
    for (int i = 0; i < 3; i++) {
      EXPECT_FALSE(s->closed);
      s->in = client(BINARY, "late");
      EXPECT_EQ("", pass());
      EXPECT_EQ("", s->in);
      g_mock_millis += 500;
    }
    if (answers) s->in = client(BINARY, "late") + client(CLOSE, closeData(1008));
    else s->gone = true;
    pass();
    EXPECT_TRUE(s->closed);
    EXPECT_EQ("", s->in);
  }
}

TEST_F(ServerTest, ClosesAfterTwoSecondsAtMost) {
  for (size_t room : {0, 5760}) {
    SCOPED_TRACE(room);
    Socket s = browser();
    s->room = room;
    s->in = client(TEXT, "t");
    pass();
    pass();
    g_mock_millis += 1999;
    pass();
    EXPECT_FALSE(s->closed);
    g_mock_millis++;
    pass();
    EXPECT_TRUE(s->closed);
  }
}

TEST_F(ServerTest, AsksTheGateOnceASecond) {
  Socket s = browser();
  for (int i = 0; i < 100; i++) {
    g_mock_millis += 100;
    pass();
  }
  EXPECT_EQ(10, gate.asked);
  EXPECT_FALSE(s->closed);
}

// --- the send queue ---

TEST_F(ServerTest, OnlyTheMainLoopWritesToTheSocket) {
  Socket s = browser();
  EXPECT_EQ(3u, write(WEB0, "abc"));
  EXPECT_EQ("", s->out);
  ws.tick();
  EXPECT_EQ(server(BINARY, "abc"), s->out);
}

TEST_F(ServerTest, AFullQueueClosesTheBrowser) {
  Socket s = browser();
  s->room = 0;
  for (int i = 0; i < 8; i++) {
    EXPECT_EQ(i <= 4, ws.hasRoom(WEB0)) << i;
    EXPECT_EQ(1u, write(WEB0, "a"));
  }
  EXPECT_EQ(1u, write(WEB0, "\x88"));   // RX log: left out
  EXPECT_EQ(0u, write(WEB0, "a"));
  EXPECT_EQ(0u, ws.connectionId(WEB0));
  s->room = 1000;
  pass();
  EXPECT_EQ(server(CLOSE, closeData(1013, "queue full")), s->out);
}

TEST_F(ServerTest, AFullQueueGoesOutFirstIfTheSocketHasRoom) {
  Socket s = browser();
  string want;
  for (int i = 0; i < 30; i++) {   // all in one pass
    const string frame(1 + i % 3, (char)('a' + i % 26));
    EXPECT_EQ(frame.size(), write(WEB0, frame)) << i;
    want += server(BINARY, frame);
  }
  pass();
  EXPECT_EQ(want, s->out);
}

TEST_F(ServerTest, AFullQueueKeepsTheOrderWithLittleRoom) {
  Socket s = browser();
  s->room = 5;   // one frame of 4 bytes and a part of the next one
  string want;
  for (int i = 0; i < 9; i++) {
    const string frame(2, (char)('a' + i));
    EXPECT_EQ(2u, write(WEB0, frame)) << i;
    want += server(BINARY, frame);
  }
  EXPECT_EQ(want.substr(0, 5), s->out);
  EXPECT_EQ(0u, write(WEB0, "zz"));   // no room now
  s->room = 1000;
  pass();
  // The frame that was partly sent is completed, then comes the close.
  EXPECT_EQ(want.substr(0, 8) + server(CLOSE, closeData(1013, "queue full")), s->out);
}

TEST_F(ServerTest, AWriteToABrowserThatIsGoneIsSafe) {
  Socket s = browser();
  s->in = "x";   // so that the server does not see it yet
  s->gone = true;
  for (int i = 0; i < 12; i++) write(WEB0, "a");
  s->in.clear();
  pass();
  EXPECT_TRUE(s->closed);
  EXPECT_TRUE(gate.bound.empty());
  browser();
}

TEST_F(ServerTest, DropsABrowserWithoutProgress) {
  Socket s = browser();
  s->room = 0;
  write(WEB0, "aaaa");
  pass();
  g_mock_millis += StallTimer::LIMIT_MS - 1;
  s->room = 1;   // starts again
  pass();
  pass();
  g_mock_millis += StallTimer::LIMIT_MS - 1;
  pass();
  EXPECT_FALSE(s->closed);
  g_mock_millis++;
  pass();
  EXPECT_TRUE(s->closed);
}

TEST_F(ServerTest, DirectWritesEmptyTheQueueForAShortTime) {
  Socket s = browser();
  ws.setDirectWrites(true);
  write(WEB0, "abc");
  EXPECT_EQ(server(BINARY, "abc"), s->out);
  s->out.clear();
  s->room = 0;
  const uint32_t started = g_mock_millis;
  write(WEB0, "x");
  EXPECT_EQ(120u, g_mock_millis - started);
  s->room = 1000;
  write(WEB0, "y");
  EXPECT_EQ(server(BINARY, "x") + server(BINARY, "y"), s->out);
}

int main(int argc, char** argv) {
  ::testing::InitGoogleTest(&argc, argv);
  return RUN_ALL_TESTS();
}
