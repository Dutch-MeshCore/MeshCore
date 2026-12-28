#include <gtest/gtest.h>
#include <fstream>
#include <regex>
#include <sstream>
#include <string>
#include "../../examples/companion_radio/CompanionClock.h"

static const uint32_t BUILD = 1798000000;          // the firmware
static const uint32_t REAL = BUILD + 40 * 86400;   // what time it is at the start of the radio
static const uint32_t CONTACT = BUILD + 86400;     // the newest contact: after the build, so it looks like a set clock

class ClockTest : public ::testing::Test {
protected:
  CompanionClock clock{ BUILD };
  uint32_t uptime = 0, rtc = CONTACT;   // both go on in go()

  void SetUp() override { clock.begin(rtc, uptime); }
  void go(uint32_t secs) { uptime += secs; rtc += secs; }
  bool loop() {
    uint32_t t;
    if (!clock.poll(rtc, uptime, &t)) return false;
    rtc = t;
    return true;
  }
  void hear(int nodes, int32_t off = 0) {
    for (int i = 0; i < nodes; i++) {
      uint8_t key[32] = { (uint8_t)(i + 1) };
      clock.mesh.addSample(key, REAL + uptime + off, uptime);
    }
  }
  bool ntp(uint32_t time) {
    if (!clock.ntpAnswer(time, rtc, uptime)) return false;
    rtc = time;
    return true;
  }
  std::string status(bool on = true, bool wifi = true) {
    char reply[158];
    clock.ntpStatus(on, wifi, uptime, reply, sizeof(reply));
    return reply;
  }
};

TEST_F(ClockTest, NothingHappensWhenOff) {
  go(100); hear(16);
  EXPECT_FALSE(loop());
  EXPECT_EQ(CONTACT + 100, rtc);
  EXPECT_FALSE(clock.known());
}

// The time of a contact looks like a clock that was set. It is not.
TEST_F(ClockTest, MeshSetsAClockThatIsOnlyAGuess) {
  clock.mesh.setEnabled(true);
  go(100);
  EXPECT_FALSE(loop());
  EXPECT_EQ(MeshClock::WAITING, clock.mesh.getState());
  hear(4);
  EXPECT_FALSE(loop());
  hear(5);
  EXPECT_TRUE(loop());
  EXPECT_EQ(REAL + 100, rtc);
  EXPECT_EQ(MeshClock::SYNCED, clock.mesh.getState());
  go(60);
  EXPECT_FALSE(loop());
  EXPECT_EQ(MeshClock::SYNCED, clock.mesh.getState());
}

TEST_F(ClockTest, MeshLeavesAClockThatAnAppSet) {
  clock.mesh.setEnabled(true);
  go(100);
  EXPECT_FALSE(loop());
  rtc = REAL + 107;
  hear(5);
  EXPECT_FALSE(loop());
  EXPECT_TRUE(clock.known());
  EXPECT_EQ(REAL + 107, rtc);
  EXPECT_EQ(MeshClock::STANDBY, clock.mesh.getState());
}

// Turned on later than the app set the clock.
TEST_F(ClockTest, MeshTurnedOnLater) {
  go(100);
  rtc = REAL + 100;
  EXPECT_FALSE(loop());
  go(500);
  clock.mesh.setEnabled(true);
  hear(5, 200);
  EXPECT_FALSE(loop());
  EXPECT_EQ(MeshClock::STANDBY, clock.mesh.getState());
}

TEST_F(ClockTest, NtpSetsForwardAndBack) {
  go(10);
  EXPECT_TRUE(ntp(REAL + 10));
  EXPECT_EQ("> synced 0s ago, step +39d0h", status());
  rtc += 7200;                       // something put it ahead
  go(3600);
  EXPECT_TRUE(ntp(REAL + 3610));
  EXPECT_EQ("> synced 0s ago, step -2h0m", status());
  go(90);
  rtc += 1;                          // small differences stay
  EXPECT_FALSE(ntp(REAL + 3700));
  EXPECT_EQ("> synced 0s ago, step -1s", status());
}

TEST_F(ClockTest, NtpIsBeforeTheMesh) {
  clock.mesh.setEnabled(true);
  go(10); hear(5, 250);
  EXPECT_TRUE(ntp(REAL + 10));
  EXPECT_FALSE(loop());
  EXPECT_EQ(MeshClock::STANDBY, clock.mesh.getState());
  EXPECT_STREQ("NTP", MeshClock::sourceName(clock.mesh.getSource()));
  EXPECT_EQ(REAL + 10, rtc);
}

// Also when the mesh was first.
TEST_F(ClockTest, NtpCorrectsTheMesh) {
  clock.mesh.setEnabled(true);
  go(10); hear(5, 250);
  EXPECT_TRUE(loop());
  go(60);
  EXPECT_TRUE(ntp(REAL + 70));
  EXPECT_FALSE(loop());
  EXPECT_EQ(REAL + 70, rtc);
  EXPECT_EQ(MeshClock::STANDBY, clock.mesh.getState());
}

TEST_F(ClockTest, WrongTimeFromTheServerIsRefused) {
  for (uint32_t t : { 0u, 1u, BUILD - 1, 0xFFFFFFFFu }) {
    EXPECT_FALSE(ntp(t)) << t;
    EXPECT_EQ("> wrong time from the server", status());
  }
  EXPECT_EQ(CONTACT, rtc);
  EXPECT_FALSE(clock.known());
  EXPECT_FALSE(clock.ntpKeeps(uptime));
}

TEST_F(ClockTest, AppMaySetTheClockWhenNtpIsSilent) {
  EXPECT_FALSE(clock.ntpKeeps(uptime));
  EXPECT_TRUE(ntp(REAL));
  go(7 * 3600);
  EXPECT_TRUE(clock.ntpKeeps(uptime));
  go(1);
  EXPECT_FALSE(clock.ntpKeeps(uptime));
  EXPECT_FALSE(ntp(REAL + uptime));
  EXPECT_TRUE(clock.ntpKeeps(uptime));
  clock.ntpRestart();
  EXPECT_FALSE(clock.ntpKeeps(uptime));
}

TEST_F(ClockTest, StatusBeforeAnAnswer) {
  EXPECT_EQ("> off", status(false));
  EXPECT_EQ("> no Wi-Fi", status(true, false));
  EXPECT_EQ("> waiting for an answer", status());
}

TEST(ClockCommands, Parse) {
  EXPECT_EQ(ClockCommand::NtpGet, CompanionClock::parse("get ntp").cmd);
  EXPECT_EQ(ClockCommand::NtpStatus, CompanionClock::parse("get ntp.status").cmd);
  EXPECT_EQ(ClockCommand::ServerGet, CompanionClock::parse("get ntp.server").cmd);
  EXPECT_TRUE(CompanionClock::parse("set ntp on").on);
  EXPECT_EQ(ClockCommand::NtpSet, CompanionClock::parse("set ntp off").cmd);
  EXPECT_FALSE(CompanionClock::parse("set ntp off").on);
  for (const char* wrong : { "set ntp", "set ntp 1", "set ntp on off", "set ntp.server", "set ntp.server a b" }) {
    EXPECT_EQ(ClockCommand::Invalid, CompanionClock::parse(wrong).cmd) << wrong;
  }
  EXPECT_STREQ("time.example.org", CompanionClock::parse("set ntp.server time.example.org").arg);
  EXPECT_STREQ("", CompanionClock::parse("set ntp.server none").arg);
  EXPECT_STREQ("", CompanionClock::parse("clock mesh").arg);
  EXPECT_STREQ("quorum 5", CompanionClock::parse("clock mesh quorum 5").arg);
  for (const char* other : { "", "get ntpx", "set ntpx on", "clock", "clock meshes", "get name", "set ntp.serverx a" }) {
    EXPECT_EQ(ClockCommand::None, CompanionClock::parse(other).cmd) << other;
  }
}

TEST(ClockCommands, ServerNames) {
  for (const char* good : { "pool.ntp.org", "192.168.1.1", "nas", "a-b.c", "2.nl.pool.ntp.org" }) EXPECT_TRUE(CompanionClock::serverValid(good)) << good;
  for (const char* bad : { "", ".", "a.", ".a", "a..b", "-a", "a-", "a.-b", "a-.b", "http://a", "a b", "a:123", "a_b", "\xC3\xA9.nl" }) {
    EXPECT_FALSE(CompanionClock::serverValid(bad)) << bad;
  }
  EXPECT_TRUE(CompanionClock::serverValid(std::string(63, 'a').c_str()));
  EXPECT_FALSE(CompanionClock::serverValid(std::string(64, 'a').c_str()));
}

static std::string readSource(const char* path) {
  std::ifstream file(path);
  EXPECT_TRUE(file.is_open()) << "cannot read " << path;
  std::stringstream s;
  s << file.rdbuf();
  std::string text = std::regex_replace(s.str(), std::regex("//[^\n]*"), "");
  return std::regex_replace(text, std::regex("\\s+"), " ");
}

TEST(ClockHook, HooksAreInTheirPlaces) {
  const std::string mesh = readSource("examples/companion_radio/MyMesh.cpp");
  EXPECT_NE(std::string::npos, mesh.find("BaseChatMesh::loop(); dmcTempRadioLoop(); dmcSampleLoop(); dmcClockLoop();"));
  EXPECT_NE(std::string::npos, mesh.find("if (dmcClockCommand(command, reply)) return true;"));
  // An app gets a normal answer, and the time stays.
  EXPECT_NE(std::string::npos, mesh.find("cmd_frame[0] == CMD_SET_DEVICE_TIME && len >= 5 && dmcKeepsClock()) { writeOKFrame(); }"));
  const std::string filter = readSource("examples/companion_radio/CompanionFilterHook.cpp");
  EXPECT_NE(std::string::npos, filter.find("if (!imported) dmcClockAdvert(packet, id, timestamp);"));
}

int main(int argc, char** argv) {
  ::testing::InitGoogleTest(&argc, argv);
  return RUN_ALL_TESTS();
}
