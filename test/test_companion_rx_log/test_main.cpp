#include <gtest/gtest.h>
#include <fstream>
#include <regex>
#include <sstream>
#include <string>
#include <vector>
#include "../../examples/companion_radio/CompanionRxLog.h"

typedef std::vector<uint8_t> Bytes;

static Bytes packetOf(size_t len) {
  Bytes raw(len);
  for (size_t i = 0; i < len; i++) raw[i] = (uint8_t)(i * 7 + len);
  return raw;
}

// An app as docs/companion_rx_log_reference.md describes it.
struct App {
  uint8_t bit;
  size_t room = 100;          // frames that its link takes
  std::vector<Bytes> frames;
  std::vector<Bytes> packets;   // snr, rssi and the raw packet
  std::vector<uint32_t> times;  // of the packets that came with one
  Bytes joined;
  int number = -1;

  void got(const Bytes& f) {
    frames.push_back(f);
    if (f[0] == 0x88) packets.push_back(Bytes(f.begin() + 1, f.end()));
    if (f[0] != 0xD1 && f[0] != 0xD2) return;
    const size_t header = f[0] == 0xD2 ? 10 : 6;
    const size_t total = f[4], at = f[5];
    if (at == 0) {
      joined.assign(f.begin() + 1, f.begin() + 3);
      number = f[3];
    }
    if (number != f[3] || joined.size() != at + 2) return;
    joined.insert(joined.end(), f.begin() + header, f.end());
    if (joined.size() != total + 2) return;
    packets.push_back(joined);
    if (header == 10) times.push_back(f[6] | f[7] << 8 | f[8] << 16 | (uint32_t)f[9] << 24);
  }
};

struct Radio {
  CompanionRxLog log;
  std::vector<App*> apps;
  uint8_t out[MAX_FRAME_SIZE + 1];
  uint8_t timed = 0;         // the apps that want the time
  uint32_t now = 0;

  void hears(const Bytes& raw, uint8_t asked, float snr = 5.25f, float rssi = -97) {
    log.log(asked, timed, now, snr, rssi, raw.data(), (int)raw.size(), out, [&](uint8_t mask, const uint8_t* frame, size_t len) {
      EXPECT_LE(len, (size_t)MAX_FRAME_SIZE);
      bool all = true;
      for (App* a : apps) {
        if (!(mask & a->bit)) continue;
        if (a->frames.size() < a->room) a->got(Bytes(frame, frame + len));
        else all = false;
      }
      return all;
    });
  }
};

// The point of it all: every size a radio can hear arrives whole, with SNR and RSSI.
TEST(RxLog, AnAppThatAskedGetsEveryPacketWhole) {
  for (size_t len = 1; len <= MAX_TRANS_UNIT; len++) {
    App app = { 1 };
    Radio radio;
    radio.apps = { &app };
    const Bytes raw = packetOf(len);
    radio.hears(raw, 1);
    Bytes expected = { 21, (uint8_t)-97 };
    expected.insert(expected.end(), raw.begin(), raw.end());
    ASSERT_EQ(1u, app.packets.size()) << len;
    EXPECT_EQ(expected, app.packets[0]) << len;
  }
}

// Bluetooth of the ESP32 builds: an MTU of 176, 3 of it for the notification itself.
TEST(RxLog, NoFrameIsTooLongForBluetooth) {
  for (size_t len = 1; len <= MAX_TRANS_UNIT; len++) {
    App app = { 1 };
    Radio radio;
    radio.apps = { &app };
    radio.hears(packetOf(len), 1);
    for (const Bytes& f : app.frames) EXPECT_LE(f.size(), 173u) << len;
    EXPECT_EQ(len + 3 <= 173 ? 0x88 : 0xD1, app.frames.empty() ? 0 : app.frames[0][0]) << len;
  }
}

TEST(RxLog, AnAppThatDidNotAskSeesNoChange) {
  for (size_t len = 1; len <= MAX_TRANS_UNIT; len++) {
    App old = { 1 }, asked = { 2 };
    Radio radio;
    radio.apps = { &old, &asked };
    radio.hears(packetOf(len), 2);
    ASSERT_EQ(len + 3 <= 176 ? 1u : 0u, old.frames.size()) << len;
    if (len + 3 > 176) continue;
    EXPECT_EQ(0x88, old.frames[0][0]);
    EXPECT_EQ(len + 3, old.frames[0].size());
  }
}

TEST(RxLog, ThePartsOfOnePacketShareANumber) {
  App app = { 1 };
  Radio radio;
  radio.apps = { &app };
  for (int i = 0; i < 300; i++) {
    app.frames.clear();
    radio.hears(packetOf(255), 1);
    ASSERT_EQ(2u, app.frames.size());
    EXPECT_EQ((uint8_t)i, app.frames[0][3]);
    EXPECT_EQ((uint8_t)i, app.frames[1][3]);
  }
}

// Half a packet helps nobody, and one full link must not cost the other app anything.
TEST(RxLog, AFullLinkGetsNoMoreParts) {
  App full = { 1, 0 }, other = { 2 };
  Radio radio;
  radio.apps = { &full, &other };
  radio.hears(packetOf(255), 3);
  EXPECT_EQ(0u, full.frames.size());
  EXPECT_EQ(1u, other.packets.size());
  full.room = 1;                       // room again for one frame
  radio.hears(packetOf(255), 3);
  EXPECT_EQ(1u, full.frames.size());
  EXPECT_EQ(0u, full.packets.size());
  EXPECT_EQ(2u, other.packets.size());
}

// With the time, every packet has the same layout, the short ones too.
TEST(RxLog, EveryPacketComesWithItsTime) {
  for (size_t len = 1; len <= MAX_TRANS_UNIT; len++) {
    App app = { 1 };
    Radio radio;
    radio.apps = { &app };
    radio.timed = 1;
    radio.now = 0xFEDCBA98u + len;
    const Bytes raw = packetOf(len);
    radio.hears(raw, 1);                 // it asked for long packets as well: still once
    Bytes expected = { 21, (uint8_t)-97 };
    expected.insert(expected.end(), raw.begin(), raw.end());
    ASSERT_EQ(1u, app.packets.size()) << len;
    EXPECT_EQ(expected, app.packets[0]) << len;
    EXPECT_EQ(std::vector<uint32_t>{ radio.now }, app.times) << len;
    for (const Bytes& f : app.frames) {
      EXPECT_EQ(0xD2, f[0]) << len;
      EXPECT_LE(f.size(), 173u) << len;
    }
  }
}

// Three apps with three wishes, on one radio.
TEST(RxLog, EachAppGetsItsOwnKind) {
  App old = { 1 }, longs = { 2 }, timed = { 4 };
  Radio radio;
  radio.apps = { &old, &longs, &timed };
  radio.timed = 4;
  radio.hears(packetOf(100), 2);
  radio.hears(packetOf(255), 2);
  auto codes = [](const App& a) { Bytes c; for (const Bytes& f : a.frames) c.push_back(f[0]); return c; };
  EXPECT_EQ((Bytes{ 0x88 }), codes(old));
  EXPECT_EQ((Bytes{ 0x88, 0xD1, 0xD1 }), codes(longs));
  EXPECT_EQ((Bytes{ 0xD2, 0xD2, 0xD2 }), codes(timed));
}

// Each packet has the next number, so a gap is a packet that did not reach the app. Short packets must not
// make a gap for an app that only asked for long ones.
TEST(RxLog, AGapInTheNumbersIsAMissedPacket) {
  App longs = { 1 }, timed = { 2 };
  Radio radio;
  radio.apps = { &longs, &timed };
  radio.timed = 2;
  for (size_t len : { 255, 20, 20, 255 }) radio.hears(packetOf(len), 1);
  Bytes numbers;
  for (const Bytes& f : timed.frames) numbers.push_back(f[3]);
  EXPECT_EQ((Bytes{ 0, 0, 1, 2, 3, 3 }), numbers);
  EXPECT_EQ(0, longs.frames[0][3]);
  EXPECT_EQ(1, longs.frames.back()[3]);
}

static Bytes ask(uint8_t& wants, const Bytes& question, uint32_t now = 0) {
  uint8_t out[MAX_FRAME_SIZE];
  size_t len = CompanionRxLog::answer(question.data(), question.size(), wants, now, out);
  return Bytes(out, out + len);
}

TEST(RxLog, AnAppAsksForItAndCanStop) {
  uint8_t wants = 0;
  EXPECT_EQ((Bytes{ 24, 209, 1, 1 }), ask(wants, { 56, 209, 1 }));
  EXPECT_EQ(1, wants);
  EXPECT_EQ((Bytes{ 24, 209, 1, 0 }), ask(wants, { 56, 209, 0 }));
  EXPECT_EQ(0, wants);
}

// The clock of the radio at this moment, to tie the times to a clock of the app.
TEST(RxLog, TheAnswerHasTheTimeOfTheRadio) {
  uint8_t wants = 0;
  EXPECT_EQ((Bytes{ 24, 209, 1, 3, 0x98, 0xBA, 0xDC, 0xFE }), ask(wants, { 56, 209, 3 }, 0xFEDCBA98u));
  EXPECT_EQ(3, wants);
  EXPECT_EQ((Bytes{ 24, 209, 1, 2, 5, 0, 0, 0 }), ask(wants, { 56, 209, 2 }, 5));
  EXPECT_EQ(2, wants);
}

// A later app can ask for more than this firmware has: the answer says what it gets.
TEST(RxLog, TheAnswerSaysWhatTheFirmwareHas) {
  uint8_t wants = 0;
  EXPECT_EQ((Bytes{ 24, 209, 1, 3, 0, 0, 0, 0 }), ask(wants, { 56, 209, 0xFF }));
  EXPECT_EQ(3, wants);
}

TEST(RxLog, OtherQuestionsAreNotForIt) {
  uint8_t wants = 1;
  for (const Bytes& q : { Bytes{ 56, 209 }, Bytes{ 56, 208, 1 }, Bytes{ 56, 2, 1 }, Bytes{ 55, 209, 0 } }) {
    EXPECT_TRUE(ask(wants, q).empty());
    EXPECT_EQ(1, wants);
  }
}

// The time is asked for before anything is sent: a send can wait for a slow connection.
TEST(RxLogHook, TheTimeIsThatOfHearing) {
  std::ifstream file("examples/companion_radio/CompanionRxLogHook.cpp");
  std::stringstream s;
  s << file.rdbuf();
  const std::string hook = s.str();
  EXPECT_NE(std::string::npos, hook.find("_rx_log.log(longs, timed, heard,"));
  EXPECT_LT(hook.find("const uint32_t heard = millis();"), hook.find("auto write"));
}

// ---- MyMesh.cpp needs the whole companion, so these read its source, as test_companion_client_hook does

static std::string readSource(const char* path) {
  std::ifstream file(path);
  EXPECT_TRUE(file.is_open()) << "cannot read " << path;
  std::stringstream s;
  s << file.rdbuf();
  std::string text = std::regex_replace(s.str(), std::regex("//[^\n]*"), "");
  return std::regex_replace(text, std::regex("\\s+"), " ");
}

TEST(RxLogHook, HooksAreInTheirPlaces) {
  const std::string mesh = readSource("examples/companion_radio/MyMesh.cpp");
  EXPECT_NE(std::string::npos, mesh.find("if (_serial->isConnected() && !dmcLogRx(snr, rssi, raw, len) && len + 3 <= MAX_FRAME_SIZE) {"));
  EXPECT_NE(std::string::npos, mesh.find("} else if (dmcSendSamples(len) || dmcRxLogCommand(len)) {"));
  // An app starts with this command, so what the one before it on the same cable asked ends here.
  const size_t start = mesh.find("cmd_frame[0] == CMD_APP_START"), reset = mesh.find("rx_log_wants = 0;");
  EXPECT_NE(std::string::npos, reset);
  EXPECT_GT(reset, start);
  EXPECT_LT(reset, mesh.find("RESP_CODE_SELF_INFO;"));
}

int main(int argc, char** argv) {
  ::testing::InitGoogleTest(&argc, argv);
  return RUN_ALL_TESTS();
}
