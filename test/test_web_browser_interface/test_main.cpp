// A browser as a client of the companion: the real router and socket server on fake sockets.

#include <gtest/gtest.h>
#include <Arduino.h>
#include <string>

#define DMC_COMPANION_WEB 1
#include "../../src/helpers/esp32/WebSocketCompanionServer.cpp"
#include <helpers/CompanionClientRouter.h>
#include <helpers/esp32/WebBrowserInterface.h>

using std::string;
using Socket = std::shared_ptr<FakeSocket>;

static const string BROWSER = "GET /companion?t=0123456789abcdef0123456789abcdef HTTP/1.1\r\nHost: radio:8765\r\n"
                              "Origin: http://radio\r\nSec-WebSocket-Version: 13\r\n"
                              "Sec-WebSocket-Key: dGhlIHNhbXBsZSBub25jZQ==\r\n"
                              "Sec-WebSocket-Protocol: meshcore-companion-v1\r\n\r\n";

static string client(int opcode, const string& payload) {
  string out = {(char)(0x80 | opcode), (char)(0x80 | payload.size()), 0, 0, 0, 0};
  return out + payload;
}
static string server(const string& payload) { return string{(char)0x82, (char)payload.size()} + payload; }

struct Gate : WebSocketBrowserGate {
  bool admit(const WsRequest&, uint32_t) override { return true; }
  bool revoked(uint32_t) override { return false; }
  void closed(uint32_t) override {}
};

struct BrowserTest : ::testing::Test {
  WebSocketCompanionServer ws;
  Gate gate;
  WebBrowserInterface a{ws, 0}, b{ws, 1};
  CompanionClientRouter router;
  uint8_t frame[MAX_FRAME_SIZE + 1];
  size_t len = 0;

  void SetUp() override {
    errno = 0;
    g_mock_millis = 100000;
    FakeSocket::listenQueue().clear();
    ws.setBrowserGate(&gate);
    ws.begin(8765);
    router.addInterface(InterfaceType::Browser, &a);
    router.addInterface(InterfaceType::Browser, &b);
    router.enable();
  }

  Socket dial() {
    static int next_fd = 3;
    Socket s = std::make_shared<FakeSocket>();
    s->in = BROWSER;
    FakeSocket::byFd()[next_fd] = s;
    FakeSocket::listenQueue().push_back(next_fd++);
    ws.tick();
    s->out.clear();
    return s;
  }
  int poll() {
    ws.tick();
    return router.poll(frame, len);
  }
};

TEST_F(BrowserTest, ACommandGetsItsReply) {
  Socket s = dial();
  EXPECT_EQ(-1, poll());   // seen, and now a client
  s->in = client(2, "\x16\x03");
  ASSERT_EQ(0, poll());
  EXPECT_EQ("\x16\x03", string((char*)frame, len));
  router.begin(0, len);
  EXPECT_EQ(InterfaceType::Browser, router.askerType());
  const uint8_t reply[] = {13, 1};
  EXPECT_EQ(2u, router.writeFrame(reply, 2));
  router.end();
  EXPECT_EQ(InterfaceType::NONE, router.askerType());
  ws.tick();
  EXPECT_EQ(server("\x0d\x01"), s->out);
}

TEST_F(BrowserTest, TwoBrowsersAreTwoClients) {
  Socket one = dial(), two = dial();
  poll();
  two->in = client(2, "\x01");
  EXPECT_EQ(1, poll());
  EXPECT_NE(0u, router.client(0).conn);
  EXPECT_NE(0u, router.client(1).conn);
}

// Else the next browser gets the state and the answers of the one before.
TEST_F(BrowserTest, TheNextBrowserInAPlaceIsANewConnection) {
  Socket old_tab = dial();
  poll();
  const uint32_t before = router.client(0).conn;
  ASSERT_NE(0u, before);
  old_tab->gone = true;
  Socket reloaded = dial();   // takes the place in the same pass
  ASSERT_NE(0u, ws.connectionId(0));
  EXPECT_EQ(0u, router.client(0).conn);
  EXPECT_EQ(0u, a.writeFrame((const uint8_t*)"x", 1));
  poll();
  EXPECT_NE(0u, router.client(0).conn);
  EXPECT_NE(before, router.client(0).conn);
}

// For "Save and Restore" on the page. Only the browser that asked gets the key.
TEST_F(BrowserTest, APageCanAskForThePrivateKey) {
  Socket other = dial(), s = dial();
  poll();
  s->in = client(2, "\x17");
  ASSERT_EQ(1, poll());
  EXPECT_EQ("\x17", string((char*)frame, len));
  router.begin(1, len);
  const uint8_t key[] = {14, 'k'};
  EXPECT_EQ(2u, router.writeFrame(key, 2));
  router.end();
  ws.tick();
  EXPECT_EQ(server("\x0ek"), s->out);
  EXPECT_EQ("", other->out);
}

TEST_F(BrowserTest, ALongListWaitsForASlowBrowser) {
  Socket s = dial();
  poll();
  s->room = 0;
  EXPECT_TRUE(router.canTake(0));
  for (int i = 0; i < 8; i++) a.writeFrame((const uint8_t*)"x", 1);
  EXPECT_FALSE(router.canTake(0));
  s->room = 1000;
  ws.tick();
  EXPECT_TRUE(router.canTake(0));
}

TEST_F(BrowserTest, NobodyConnected) {
  EXPECT_EQ(-1, poll());
  EXPECT_FALSE(router.isConnected());
  EXPECT_FALSE(a.isWriteBusy());
}

int main(int argc, char** argv) {
  ::testing::InitGoogleTest(&argc, argv);
  return RUN_ALL_TESTS();
}
