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
  std::vector<int32_t> errors;  // how far beside our frequency, of the packets that came with it
  Bytes joined;
  int number = -1;

  void got(const Bytes& f) {
    frames.push_back(f);
    if (f[0] == 0x88) packets.push_back(Bytes(f.begin() + 1, f.end()));
    if (f[0] != 0xD1 && f[0] != 0xD2 && f[0] != 0xD3) return;
    const size_t header = f[0] == 0xD3 ? 14 : f[0] == 0xD2 ? 10 : 6;
    const size_t total = f[4], at = f[5];
    if (at == 0) {
      joined.assign(f.begin() + 1, f.begin() + 3);
      number = f[3];
    }
    if (number != f[3] || joined.size() != at + 2) return;
    joined.insert(joined.end(), f.begin() + header, f.end());
    if (joined.size() != total + 2) return;
    packets.push_back(joined);
    if (header >= 10) times.push_back(f[6] | f[7] << 8 | f[8] << 16 | (uint32_t)f[9] << 24);
    if (header == 14) errors.push_back((int32_t)(f[10] | f[11] << 8 | f[12] << 16 | (uint32_t)f[13] << 24));
  }
};

struct Radio {
  CompanionRxLog log;
  std::vector<App*> apps;
  uint8_t out[MAX_FRAME_SIZE + 1];
  uint8_t timed = 0;         // the apps that want the time
  uint8_t measured = 0;      // and those that want the frequency error
  int32_t error = 0;
  uint32_t now = 0;

  void hears(const Bytes& raw, uint8_t asked, float snr = 5.25f, float rssi = -97) {
    log.log(asked, timed, measured, now, error, snr, rssi, raw.data(), (int)raw.size(), out, [&](uint8_t mask, const uint8_t* frame, size_t len) {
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

// The frequency error of a packet has a sign, and comes with the time.
TEST(RxLog, EveryPacketComesWithItsFrequencyError) {
  for (int32_t error : { 0, 1, -1, 1234, -31250, CompanionRxLog::NOT_MEASURED }) {
    for (size_t len = 1; len <= MAX_TRANS_UNIT; len++) {
      App app = { 1 };
      Radio radio;
      radio.apps = { &app };
      radio.timed = radio.measured = 1;    // both: still once
      radio.now = 0xFEDCBA98u;
      radio.error = error;
      const Bytes raw = packetOf(len);
      radio.hears(raw, 1);
      Bytes expected = { 21, (uint8_t)-97 };
      expected.insert(expected.end(), raw.begin(), raw.end());
      ASSERT_EQ(1u, app.packets.size()) << len;
      EXPECT_EQ(expected, app.packets[0]) << len;
      EXPECT_EQ(std::vector<uint32_t>{ radio.now }, app.times) << len;
      EXPECT_EQ(std::vector<int32_t>{ error }, app.errors) << len;
      for (const Bytes& f : app.frames) {
        EXPECT_EQ(0xD3, f[0]) << len;
        EXPECT_LE(f.size(), 173u) << len;
      }
    }
  }
}

// The app with the frequency error and the one with only the time count the same packets.
TEST(RxLog, TheFrequencyErrorIsForWhoAsked) {
  App old = { 1 }, timed = { 2 }, measured = { 4 };
  Radio radio;
  radio.apps = { &old, &timed, &measured };
  radio.timed = 2;
  radio.measured = 4;
  for (size_t len : { 100, 255 }) radio.hears(packetOf(len), 0);
  auto codes = [](const App& a) { Bytes c; for (const Bytes& f : a.frames) c.push_back(f[0]); return c; };
  EXPECT_EQ((Bytes{ 0x88 }), codes(old));
  EXPECT_EQ((Bytes{ 0xD2, 0xD2, 0xD2 }), codes(timed));
  EXPECT_EQ((Bytes{ 0xD3, 0xD3, 0xD3 }), codes(measured));
  EXPECT_EQ(timed.frames.back()[3], measured.frames.back()[3]);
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

static Bytes ask(uint8_t& wants, const Bytes& question, uint32_t now = 0, bool measures = false) {
  uint8_t out[MAX_FRAME_SIZE];
  size_t len = CompanionRxLog::answer(question.data(), question.size(), wants, now, measures, out);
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

// Not every radio measures it. One that does always gives the time with it.
TEST(RxLog, TheAnswerSaysWhetherTheRadioMeasuresTheFrequencyError) {
  uint8_t wants = 0;
  EXPECT_EQ((Bytes{ 24, 209, 1, 7, 5, 0, 0, 0 }), ask(wants, { 56, 209, 7 }, 5, true));
  EXPECT_EQ(7, wants);
  EXPECT_EQ((Bytes{ 24, 209, 1, 6, 5, 0, 0, 0 }), ask(wants, { 56, 209, 4 }, 5, true));
  EXPECT_EQ(6, wants);
  EXPECT_EQ((Bytes{ 24, 209, 1, 3, 5, 0, 0, 0 }), ask(wants, { 56, 209, 7 }, 5, false));
  EXPECT_EQ(3, wants);
  EXPECT_EQ((Bytes{ 24, 209, 1, 0 }), ask(wants, { 56, 209, 4 }, 5, false));
  EXPECT_EQ(0, wants);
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
  EXPECT_NE(std::string::npos, hook.find("_rx_log.log(longs, timed, measured, heard,"));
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

// The radio overwrites the frequency error with that of the next packet, so it is read before the radio
// listens again, and a packet that failed does not leave the one of an earlier packet behind.
TEST(RxLogHook, TheFrequencyErrorIsReadBeforeTheRadioListensAgain) {
  const std::string radio = readSource("src/helpers/radiolib/RadioLibWrappers.cpp");
  const size_t recv = radio.find("int RadioLibWrapper::recvRaw("), end = radio.find("void RadioLibWrapper::retune(");
  const size_t data = radio.find("_radio->readData(bytes, len);", recv);
  const size_t read = radio.find("_freq_error_ok = err == RADIOLIB_ERR_NONE && readFrequencyError(_freq_error);", recv);
  const size_t listen = radio.find("tryStartRxDuty()", recv);
  ASSERT_NE(std::string::npos, read);
  EXPECT_LT(data, read);
  EXPECT_LT(read, listen);
  EXPECT_LT(listen, end);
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
