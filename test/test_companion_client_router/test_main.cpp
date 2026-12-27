#include <gtest/gtest.h>
#include <fstream>
#include <regex>
#include <sstream>
#include <string>
#include <vector>
#include <helpers/CompanionClientRouter.h>

// ---- the contract ----------------------------------------------------------

TEST(FrameRules, FollowTheContract) {
  for (int c = 0; c <= 29; c++) {
    EXPECT_EQ(FrameTo::Asker, companionFrameTo(c, true)) << c;
    EXPECT_EQ(FrameTo::Nobody, companionFrameTo(c, false)) << c;
  }
  EXPECT_EQ(FrameTo::Asker, companionFrameTo(0x8B, true));
  for (int c : {0x85, 0x86, 0x87, 0x8B, 0x8C, 0x8D}) EXPECT_EQ(FrameTo::Answer, companionFrameTo(c, false)) << c;
  EXPECT_EQ(FrameTo::AckOwner, companionFrameTo(0x82, false));
  EXPECT_EQ(FrameTo::TraceOwner, companionFrameTo(0x89, false));
  EXPECT_EQ(FrameTo::Reader, companionFrameTo(0x83, false));
  for (int c : {0x80, 0x81, 0x84, 0x88, 0x8A, 0x8E, 0x8F, 0x90})
    for (bool in : {true, false}) EXPECT_EQ(FrameTo::Everybody, companionFrameTo(c, in)) << c;
}

// A code that is not in the contract yet reaches at most the client that asked.
TEST(FrameRules, UnknownCodeIsNotSharedOut) {
  for (int c = 0; c <= 0xFF; c++) {
    if (c >= 0x80 && c <= 0x90) continue;
    EXPECT_EQ(FrameTo::Asker, companionFrameTo(c, true)) << c;
    EXPECT_EQ(FrameTo::Nobody, companionFrameTo(c, false)) << c;
  }
}

// Reads the code definitions from source text. Returns one line for each that the contract does not cover.
static std::string uncoveredCodes(std::istream& source, int& pushes, int& replies) {
  static const std::regex definition("^\\s*#\\s*define\\s+((PUSH_CODE|RESP)_\\w+)\\s+(\\S+)");
  std::string line, problems;
  pushes = replies = 0;
  while (std::getline(source, line)) {
    std::smatch m;
    if (!std::regex_search(line, m, definition)) continue;
    bool is_push = m[2] == "PUSH_CODE";
    is_push ? pushes++ : replies++;

    const std::string value = m[3];
    char* end;
    long code = strtol(value.c_str(), &end, 0);
    if (*end || code < 0 || code > 0xFF) {
      problems += m[1].str() + " " + value + " is not a plain number from 0 to 255\n";
    } else if (is_push && companionFrameTo(code, false) == FrameTo::Nobody) {
      problems += m[1].str() + " " + value + " is not in the contract, so no app gets it\n";
    } else if (!is_push && (companionFrameTo(code, true) != FrameTo::Asker || companionFrameTo(code, false) != FrameTo::Nobody)) {
      problems += m[1].str() + " " + value + " is a reply, but does not go to the asker only\n";
    }
  }
  return problems;
}

// The path is from the project folder, where PlatformIO runs the tests.
TEST(FrameRules, CoverEveryCodeOfTheCompanion) {
  std::ifstream source("examples/companion_radio/MyMesh.cpp");
  ASSERT_TRUE(source.is_open()) << "cannot read examples/companion_radio/MyMesh.cpp";
  int pushes, replies;
  std::string problems = uncoveredCodes(source, pushes, replies);
  EXPECT_EQ("", problems) << "Decide who gets each of these and add it to companionFrameTo() in src/helpers/CompanionFrameRules.h";
  EXPECT_GE(pushes, 17) << "PUSH_CODE_ definitions are missing from MyMesh.cpp: were they moved?";
  EXPECT_GE(replies, 30) << "RESP_ definitions are missing from MyMesh.cpp: were they moved?";
}

TEST(FrameRules, UncoveredCodeIsReported) {
  std::istringstream source("#define PUSH_CODE_ADVERT 0x80\r\n#define PUSH_CODE_NEW   0x91 // v15+\r\n"
                            "#define RESP_CODE_OK 0\n#define RESP_CODE_HIGH 0x8E\n#define RESP_CODE_ODD (1 + 2)\n");
  int pushes, replies;
  EXPECT_EQ("PUSH_CODE_NEW 0x91 is not in the contract, so no app gets it\n"
            "RESP_CODE_HIGH 0x8E is a reply, but does not go to the asker only\n"
            "RESP_CODE_ODD (1 is not a plain number from 0 to 255\n", uncoveredCodes(source, pushes, replies));
  EXPECT_EQ(2, pushes); EXPECT_EQ(3, replies);
}

// ---- reading a command -----------------------------------------------------

struct Request {
  uint8_t code;
  size_t min_len;
  int node_at;   // -1: names no node
  RequestKind kind;
};

TEST(ParseCommand, ParsesEveryRequest) {
  const Request requests[] = {
    { 2, 14, 7, RequestKind::Message },
    { 26, 33, 1, RequestKind::Login },
    { 27, 33, 1, RequestKind::Status },
    { 36, 11, -1, RequestKind::Trace },
    { 39, 36, 4, RequestKind::Telemetry },
    { 50, 34, 1, RequestKind::Binary },
    { 52, 34, 2, RequestKind::PathDiscovery },
    { 57, 34, 1, RequestKind::Binary },
  };
  for (const Request& q : requests) {
    uint8_t frame[64] = { q.code };
    CompanionCommand cmd = companionParseCommand(frame, q.min_len);
    EXPECT_EQ(q.code, cmd.code);
    EXPECT_EQ(q.kind, cmd.kind) << (int)q.code;
    EXPECT_EQ(q.node_at < 0 ? nullptr : &frame[q.node_at], cmd.node) << (int)q.code;

    cmd = companionParseCommand(frame, q.min_len - 1);
    EXPECT_EQ(q.code, cmd.code);
    EXPECT_EQ(RequestKind::None, cmd.kind) << (int)q.code;
    EXPECT_EQ(nullptr, cmd.node) << (int)q.code;
  }
}

TEST(ParseCommand, TextTypeDecidesTheKind) {
  uint8_t frame[14] = { 2 };
  const RequestKind kinds[] = { RequestKind::Message, RequestKind::RemoteCli, RequestKind::None, RequestKind::RemoteCli, RequestKind::None };
  for (uint8_t type = 0; type < 5; type++) {
    frame[1] = type;
    EXPECT_EQ(kinds[type], companionParseCommand(frame, sizeof(frame)).kind) << (int)type;
  }
}

TEST(ParseCommand, OtherCommandsAreNoRequest) {
  uint8_t frame[64] = { 0 };
  EXPECT_EQ(RequestKind::None, companionParseCommand(frame, 0).kind);
  frame[0] = 23;
  EXPECT_EQ(23, companionParseCommand(frame, sizeof(frame)).code);
  EXPECT_EQ(RequestKind::None, companionParseCommand(frame, sizeof(frame)).kind);
  frame[0] = 39;   // own sensors, answered at once
  EXPECT_EQ(RequestKind::None, companionParseCommand(frame, 4).kind);
  frame[0] = 52; frame[1] = 1;   // handleCmdFrame() only accepts 0 here
  EXPECT_EQ(RequestKind::None, companionParseCommand(frame, sizeof(frame)).kind);
}

// ---- the router ------------------------------------------------------------

struct FakeInterface : public BaseSerialInterface {
  bool on = false, con = true, busy = false;
  size_t room = 100;   // frames that still fit in the send queue
  bool connects_on_read = false;   // reports the connection with its first frame
  std::vector<std::string> in, out;

  void enable() override { on = true; }
  void disable() override { on = false; }
  bool isEnabled() const override { return on; }
  bool isConnected() const override { return con; }
  bool isWriteBusy() const override { return busy; }
  size_t writeFrame(const uint8_t src[], size_t len) override {
    if (!con || len == 0 || out.size() >= room) return 0;
    out.push_back(std::string((const char*)src, len));
    return len;
  }
  size_t checkRecvFrame(uint8_t dest[]) override {
    if (in.empty()) return 0;
    if (connects_on_read) con = true;
    std::string f = in.front();
    in.erase(in.begin());
    memcpy(dest, f.data(), f.size());
    return f.size();
  }
};

class RouterTest : public ::testing::Test {
protected:
  FakeInterface phone, tcp;
  CompanionClientRouter r;
  uint8_t b[MAX_FRAME_SIZE] = {};
  size_t len = 0;

  void SetUp() override {
    ASSERT_TRUE(r.addInterface(InterfaceType::Bluetooth, &phone));
    ASSERT_TRUE(r.addInterface(InterfaceType::WiFi, &tcp));
    r.enable();
    ASSERT_EQ(-1, r.poll(b, len));   // sees both connections
  }

  size_t w(const std::string& f) { return r.writeFrame((const uint8_t*)f.data(), f.size()); }
  void reconnect(FakeInterface& c) {
    c.con = false; EXPECT_EQ(-1, r.poll(b, len));
    c.con = true; EXPECT_EQ(-1, r.poll(b, len));
  }
  static std::string confirmed(char tag) { return std::string("\x82") + std::string(4, tag) + std::string(4, '\0'); }
  static std::string trace(char tag) { return std::string("\x89\0\0\0", 4) + std::string(4, tag) + std::string(5, '\0'); }
  static uint32_t tagOf(char tag) { uint32_t t; memset(&t, tag, 4); return t; }
};

TEST_F(RouterTest, SecretReplyNeverLeavesTheAsker) {
  for (char code : {13, 14, 18, 28, 29}) {
    r.begin(1, 1); w(std::string(40, code)); r.end();
    w(std::string(40, code));                       // late, outside the command
  }
  EXPECT_EQ(5u, tcp.out.size());
  r.begin(1, 1); tcp.con = false; w(std::string(65, 14)); r.end();
  EXPECT_TRUE(r.failed());
  EXPECT_EQ(5u, tcp.out.size());
  EXPECT_EQ(0u, phone.out.size());
}

TEST_F(RouterTest, ReplyIsNotForTheNextConnection) {
  // replaced while the command runs, and the router saw the gap
  r.begin(1, 1);
  tcp.con = false; w(std::string(65, 14));
  tcp.con = true;  w(std::string(65, 14));
  r.end();
  EXPECT_TRUE(r.failed());
  // replaced between poll() and the reply
  r.poll(b, len);
  r.begin(1, 1); reconnect(tcp); w(std::string(65, 14)); r.end();
  EXPECT_TRUE(r.failed());
  EXPECT_EQ(0u, tcp.out.size()); EXPECT_EQ(0u, phone.out.size());

  r.begin(1, 1); w(std::string(65, 14)); r.end();   // its own command
  EXPECT_FALSE(r.failed());
  EXPECT_EQ(1u, tcp.out.size());
}

// Bluetooth still hands over frames it received before the phone left.
TEST_F(RouterTest, CommandOfAGoneClientHasNoAsker) {
  phone.con = false; phone.in = {"\x17"};
  ASSERT_EQ(0, r.poll(b, len));
  EXPECT_EQ(0u, r.client(0).conn);
  r.begin(0, len);
  w(std::string(65, 14));
  phone.con = true; r.poll(b, len);
  w(std::string(65, 14));
  r.end();
  EXPECT_TRUE(r.failed());
  EXPECT_EQ(0u, phone.out.size()); EXPECT_EQ(0u, tcp.out.size());
}

TEST_F(RouterTest, ClientsTakeTurns) {
  phone.in = {"a", "b"}; tcp.in = {"c"};
  EXPECT_EQ(0, r.poll(b, len)); EXPECT_EQ(1, r.poll(b, len));
  EXPECT_EQ(0, r.poll(b, len)); EXPECT_EQ(-1, r.poll(b, len));
}

TEST_F(RouterTest, PollGivesTheFrame) {
  tcp.in = {"hello"};
  EXPECT_EQ(1, r.poll(b, len));
  EXPECT_EQ("hello", std::string((char*)b, len));
  EXPECT_EQ(-1, r.poll(b, len)); EXPECT_EQ(0u, len);
}

TEST_F(RouterTest, NewConnectionGetsANewId) {
  CompanionClientRef before = r.client(1);
  EXPECT_EQ(1, before.target); EXPECT_NE(0u, before.conn);
  tcp.con = false;
  EXPECT_EQ(0u, r.client(1).conn);
  reconnect(tcp);
  EXPECT_NE(0u, r.client(1).conn);
  EXPECT_FALSE(sameClient(before, r.client(1)));
  EXPECT_EQ(0u, r.client(-1).conn);
  EXPECT_EQ(0u, r.client(2).conn);   // no such interface
  EXPECT_EQ(0u, r.client(CompanionClientRouter::MAX_CLIENTS).conn);
}

// The new client on a door is not the old one, also when the other door has a frame in that round.
TEST_F(RouterTest, ReplacedWhileTheOtherClientHasAFrame) {
  CompanionClientRef old = r.client(1);
  tcp.con = false; phone.in = {"a"};
  EXPECT_EQ(0, r.poll(b, len));
  tcp.con = true; r.poll(b, len);
  EXPECT_NE(0u, r.client(1).conn);
  EXPECT_NE(old.conn, r.client(1).conn);
}

TEST_F(RouterTest, ConnectionThatComesWithItsFirstFrame) {
  tcp.con = false; EXPECT_EQ(-1, r.poll(b, len));
  tcp.connects_on_read = true; tcp.in = {"a"};
  ASSERT_EQ(1, r.poll(b, len));
  r.begin(1, len); w(std::string("\0", 1)); r.end();
  EXPECT_FALSE(r.failed());
  EXPECT_EQ(1u, tcp.out.size());
}

TEST_F(RouterTest, CanTakeNeedsAConnectionThatIsNotBusy) {
  EXPECT_TRUE(r.canTake(0));
  phone.busy = true; EXPECT_FALSE(r.canTake(0)); EXPECT_TRUE(r.canTake(1));
  tcp.con = false; EXPECT_FALSE(r.canTake(1));
  EXPECT_FALSE(r.canTake(2)); EXPECT_FALSE(r.canTake(-1));
}

TEST_F(RouterTest, AckGoesToTheSender) {
  r.own(FrameTo::AckOwner, 0x01010101, 0);
  w(std::string("\x82\x01\x01\x01\x01\0\0\0\0", 9));
  EXPECT_EQ(1u, phone.out.size()); EXPECT_EQ(0u, tcp.out.size());
  w(std::string("\x82\x02\x01\x01\x01\0\0\0\0", 9));   // nobody known: everybody
  EXPECT_EQ(2u, phone.out.size()); EXPECT_EQ(1u, tcp.out.size());
}

TEST_F(RouterTest, TraceGoesToTheSender) {
  r.own(FrameTo::TraceOwner, tagOf(5), 1);
  w(trace(5));
  EXPECT_EQ(0u, phone.out.size()); EXPECT_EQ(1u, tcp.out.size());
  w(confirmed(5));   // the same number as an ack is another thing
  EXPECT_EQ(1u, phone.out.size()); EXPECT_EQ(2u, tcp.out.size());
}

// Both apps sent the same text at the same second: one ack confirms both.
TEST_F(RouterTest, SharedTagGoesToEveryOwner) {
  FakeInterface usb; r.addInterface(InterfaceType::USB, &usb); r.enable(); r.poll(b, len);
  r.own(FrameTo::AckOwner, tagOf(7), 0);
  r.own(FrameTo::AckOwner, tagOf(7), 1);
  w(confirmed(7));
  EXPECT_EQ(1u, phone.out.size()); EXPECT_EQ(1u, tcp.out.size()); EXPECT_EQ(0u, usb.out.size());
}

TEST_F(RouterTest, AckFollowsTheDoor) {
  r.own(FrameTo::AckOwner, tagOf(7), 1);
  tcp.con = false; EXPECT_EQ(0u, w(confirmed(7)));   // the owner is known, so nobody else gets it
  EXPECT_EQ(0u, phone.out.size());
  reconnect(tcp); w(confirmed(7));
  EXPECT_EQ(0u, phone.out.size()); EXPECT_EQ(1u, tcp.out.size());
}

TEST_F(RouterTest, RemembersTheLast16Owners) {
  for (char t = 1; t <= 17; t++) r.own(FrameTo::AckOwner, tagOf(t), 1);
  w(confirmed(2)); EXPECT_EQ(0u, phone.out.size());
  w(confirmed(17)); EXPECT_EQ(0u, phone.out.size());
  w(confirmed(1)); EXPECT_EQ(1u, phone.out.size());   // forgotten: everybody
  EXPECT_EQ(3u, tcp.out.size());
}

TEST_F(RouterTest, OwnIgnoresWhatHasNoOwner) {
  r.own(FrameTo::AckOwner, tagOf(7), -1);
  r.own(FrameTo::AckOwner, tagOf(7), CompanionClientRouter::MAX_CLIENTS);
  r.own(FrameTo::Asker, tagOf(7), 0);
  w(confirmed(7));
  w("\x82");   // too short to hold a tag
  EXPECT_EQ(2u, phone.out.size()); EXPECT_EQ(2u, tcp.out.size());
}

// The buffer holds the tag, but the frame ends before it does.
TEST_F(RouterTest, TagOutsideTheFrameIsNotRead) {
  r.own(FrameTo::AckOwner, tagOf(7), 0);
  r.own(FrameTo::TraceOwner, tagOf(7), 0);
  const std::string ack = confirmed(7), path = trace(7);
  r.writeFrame((const uint8_t*)ack.data(), 4);
  r.writeFrame((const uint8_t*)path.data(), 7);
  EXPECT_EQ(2u, phone.out.size()); EXPECT_EQ(2u, tcp.out.size());
}

TEST_F(RouterTest, AnswerRouteCountsForOneFrame) {
  r.answerTo(1 << 1); w("\x87""x"); w("\x87""y");
  EXPECT_EQ(0u, phone.out.size()); EXPECT_EQ(1u, tcp.out.size());
}

// Nobody is known to wait for it, and it can hold a secret.
TEST_F(RouterTest, AnswerWithoutARouteGoesToNobody) {
  for (int code : {0x85, 0x86, 0x87, 0x8B, 0x8C, 0x8D}) {
    EXPECT_EQ(0u, w(std::string(20, (char)code))) << code;
    EXPECT_EQ(0u, phone.out.size()) << code; EXPECT_EQ(0u, tcp.out.size()) << code;
  }
}

// A frame that was never written leaves no route behind for a later one.
TEST_F(RouterTest, RouteEndsWithTheRound) {
  r.answerTo(CompanionClientRouter::ALL); r.tickleTo(0);
  EXPECT_EQ(-1, r.poll(b, len));
  w("\x8C""x");
  EXPECT_EQ(0u, phone.out.size()); EXPECT_EQ(0u, tcp.out.size());
  w("\x83");
  EXPECT_EQ(1u, phone.out.size()); EXPECT_EQ(1u, tcp.out.size());
}

TEST_F(RouterTest, AnswerForAGoneClientIsDropped) {
  r.answerTo(0);
  EXPECT_EQ(0u, w("\x8C""secret"));
  EXPECT_EQ(0u, phone.out.size()); EXPECT_EQ(0u, tcp.out.size());
}

TEST_F(RouterTest, AnswerRouteEndsWithTheConnection) {
  r.answerTo(1 << 1); reconnect(tcp); w("\x8C""x");      // replaced after the route was set
  tcp.con = false; r.answerTo(1 << 1); tcp.con = true; r.poll(b, len);
  w("\x8C""x");                                          // away when the route was set
  EXPECT_EQ(0u, phone.out.size()); EXPECT_EQ(0u, tcp.out.size());
}

TEST_F(RouterTest, OtherFramesLeaveTheRouteAlone) {
  r.answerTo(1 << 1);
  w("\x80""k"); w("\x83");                               // everybody
  r.begin(0, 1); w(std::string("\0", 1)); r.end();       // the phone's own reply
  EXPECT_EQ(3u, phone.out.size()); EXPECT_EQ(2u, tcp.out.size());
  w("\x87""x");
  EXPECT_EQ(3u, phone.out.size()); EXPECT_EQ(3u, tcp.out.size());
}

TEST_F(RouterTest, TickleRouteCountsForOneFrame) {
  r.tickleTo(1 << 0); w("\x83");
  EXPECT_EQ(1u, phone.out.size()); EXPECT_EQ(0u, tcp.out.size());
  r.tickleTo(0); w("\x83");
  EXPECT_EQ(1u, phone.out.size()); EXPECT_EQ(0u, tcp.out.size());
  w("\x83");
  EXPECT_EQ(2u, phone.out.size()); EXPECT_EQ(1u, tcp.out.size());
}

TEST_F(RouterTest, BusyLinkHoldsUpOnlyItself) {
  phone.busy = true;
  r.begin(1, 0); EXPECT_FALSE(r.isWriteBusy()); r.end();
  r.begin(0, 0); EXPECT_TRUE(r.isWriteBusy()); r.end();
}

TEST_F(RouterTest, HeldFrameIsReadOnce) {
  r.begin(0, 7); EXPECT_EQ(7u, r.checkRecvFrame(b)); EXPECT_EQ(0u, r.checkRecvFrame(b)); r.end();
}

// Outside a command a frame would have no asker, so it stays where it is.
TEST_F(RouterTest, FramesComeInThroughPollOnly) {
  phone.in = {"a"};
  EXPECT_EQ(0u, r.checkRecvFrame(b));
  r.begin(1, 7); r.end();                                // the command did not read its frame
  EXPECT_EQ(0u, r.checkRecvFrame(b));
  EXPECT_EQ(0, r.poll(b, len));
}

TEST_F(RouterTest, RemembersTheReply) {
  r.begin(1, 1); EXPECT_EQ(255, r.reply()); EXPECT_EQ(0u, r.sentTag()); EXPECT_FALSE(r.failed());
  w(std::string("\x06\0\x04\x03\x02\x01\0\0\0\0", 10)); w("\x8F""key"); r.end();
  EXPECT_EQ(6, r.reply()); EXPECT_EQ(0x01020304u, r.sentTag()); EXPECT_FALSE(r.failed());
  r.begin(1, 1); w(std::string("\0", 1)); r.end();
  EXPECT_EQ(0, r.reply()); EXPECT_EQ(0u, r.sentTag());
}

TEST_F(RouterTest, OnlyASentReplyHasATag) {
  r.begin(1, 1); w(std::string(10, '\x09')); r.end();
  EXPECT_EQ(9, r.reply()); EXPECT_EQ(0u, r.sentTag());
}

// The command ran, so what it did still counts when its reply does not fit.
TEST_F(RouterTest, FullQueueFailsTheReply) {
  tcp.room = 0;
  r.begin(1, 1); EXPECT_EQ(0u, w(std::string("\x06\0\x04\x03\x02\x01\0\0\0\0", 10))); r.end();
  EXPECT_TRUE(r.failed()); EXPECT_EQ(6, r.reply()); EXPECT_EQ(0x01020304u, r.sentTag());
  EXPECT_EQ(0u, phone.out.size());
}

TEST_F(RouterTest, FullQueueDoesNotStopTheOthers) {
  FakeInterface usb; r.addInterface(InterfaceType::USB, &usb); r.enable(); r.poll(b, len);
  tcp.room = 0;
  r.begin(0, 1);
  EXPECT_EQ(0u, w("\x80""k"));                           // one of three did not take it
  r.end();
  EXPECT_FALSE(r.failed());                              // that was not the reply
  EXPECT_EQ(1u, phone.out.size()); EXPECT_EQ(0u, tcp.out.size()); EXPECT_EQ(1u, usb.out.size());
}

TEST_F(RouterTest, WriteToFollowsTheMask) {
  const uint8_t f[] = { 0x80, 1 };
  EXPECT_EQ(2u, r.writeTo(1 << 0, f, 2)); EXPECT_EQ(1u, phone.out.size()); EXPECT_EQ(0u, tcp.out.size());
  EXPECT_EQ(2u, r.writeTo(CompanionClientRouter::ALL, f, 2)); EXPECT_EQ(2u, phone.out.size()); EXPECT_EQ(1u, tcp.out.size());
  EXPECT_EQ(0u, r.writeTo(1 << 7, f, 2)); EXPECT_EQ(0u, r.writeTo(0, f, 2));
  EXPECT_EQ(0u, r.writeTo(CompanionClientRouter::ALL, f, 0));
  EXPECT_EQ(2u, phone.out.size()); EXPECT_EQ(1u, tcp.out.size());
}

TEST_F(RouterTest, DisabledInterfaceIsNoClient) {
  uint32_t before = r.client(0).conn;
  phone.on = false; phone.in = {"a"};                    // an interface can still say "connected" then
  EXPECT_EQ(0u, r.client(0).conn); EXPECT_FALSE(r.canTake(0));
  r.begin(0, 1); w(std::string(65, 14)); r.end();
  EXPECT_TRUE(r.failed());
  r.answerTo(1 << 0); w("\x8C""x");
  w("\x80""k");
  EXPECT_EQ(-1, r.poll(b, len));
  EXPECT_EQ(0u, phone.out.size()); EXPECT_EQ(1u, tcp.out.size());
  phone.on = true; EXPECT_EQ(0, r.poll(b, len));
  EXPECT_NE(0u, r.client(0).conn); EXPECT_NE(before, r.client(0).conn);
}

TEST_F(RouterTest, DisabledRouterIsSilent) {
  r.disable(); phone.on = tcp.on = true; phone.in = {"a"};
  EXPECT_EQ(-1, r.poll(b, len));
  EXPECT_EQ(0u, w("\x80""k"));
  EXPECT_EQ(0u, phone.out.size()); EXPECT_EQ(0u, tcp.out.size());
}

TEST(Router, AddInterfaceFollowsTheBase) {
  CompanionClientRouter r;
  FakeInterface f[CompanionClientRouter::MAX_CLIENTS + 1];
  EXPECT_FALSE(r.addInterface(InterfaceType::USB, nullptr));
  for (int i = 0; i < CompanionClientRouter::MAX_CLIENTS; i++) EXPECT_TRUE(r.addInterface(InterfaceType::USB, &f[i]));
  EXPECT_FALSE(r.addInterface(InterfaceType::USB, &f[CompanionClientRouter::MAX_CLIENTS]));
}

int main(int argc, char** argv) { ::testing::InitGoogleTest(&argc, argv); return RUN_ALL_TESTS(); }
