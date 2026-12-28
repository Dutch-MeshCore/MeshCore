#include <gtest/gtest.h>
#include <fstream>
#include <regex>
#include <sstream>
#include <string>
#include "../../examples/companion_radio/CompanionTempRadio.h"

typedef CompanionTempRadio::Step Step;
static const uint32_t MINUTE = 60000;

class TempRadioTest : public ::testing::Test {
protected:
  CompanionTempRadio radio;
  uint32_t now = 5000;

  // The reply, or "?" for a command that is not for this class.
  std::string say(const std::string& command) {
    char reply[160];
    memset(reply, '#', sizeof(reply));
    if (!radio.handleCommand(command.c_str(), now, reply)) return "?";
    EXPECT_NE(nullptr, memchr(reply, 0, sizeof(reply)));
    return reply;
  }
  Step after(uint32_t ms, bool sending = false) { now += ms; return radio.step(now, sending); }
  void start(const std::string& settings) {
    EXPECT_EQ(0u, say("tempradio " + settings).find("OK"));
    EXPECT_EQ(Step::Apply, after(2000));
  }
};

TEST_F(TempRadioTest, RepliesAsARepeater) {
  EXPECT_EQ("OK - temp params for 60 mins", say("tempradio 869.618,62.5,8,8,60"));
  EXPECT_EQ("OK - temp params for 1 mins", say("tempradio 150,7,5,5,1"));
  EXPECT_EQ("OK - temp params for 10080 mins", say("tempradio 2500,500,12,8,10080"));
  EXPECT_EQ("OK - temp params for 5 mins", say("tempradio 869.618, 62.5, 8, 8, 5 "));
}

TEST_F(TempRadioTest, RefusesWhatIsOutOfRange) {
  const char* const wrong[] = {
    "149.9,62.5,8,8,60", "2500.1,62.5,8,8,60", "869.618,6.9,8,8,60", "869.618,500.1,8,8,60",
    "869.618,62.5,4,8,60", "869.618,62.5,13,8,60", "869.618,62.5,8,4,60", "869.618,62.5,8,9,60",
    "869.618,62.5,8,8,0", "869.618,62.5,8,8,10081", "869.618,62.5,8,8,-1", "869.618,62.5,8,8,99999999999",
    "869.618,62.5,264,8,60", "869.618,62.5,8,264,60",      // 264 is 8 in a byte
    "nan,62.5,8,8,60", "869.618,inf,8,8,60",               // a range check alone does not stop these with -Ofast
    "869.618,62.5,8,8", "869.618,62.5,8,8,", "869.618,62.5,8,8,60,1", "869.618,62.5,8,8,60x", "", "on", "off now",
  };
  for (const char* w : wrong) {
    EXPECT_EQ("Error, invalid params", say(std::string("tempradio ") + w)) << w;
    EXPECT_EQ("> off", say("get tempradio")) << w;
  }
  EXPECT_EQ(Step::None, after(3000));
}

TEST_F(TempRadioTest, WrongCommandLeavesTheOneInUse) {
  start("868.1,125,7,5,10");
  say("tempradio 1,2,3");
  EXPECT_EQ("> 868.1,125,7,5 10", say("get tempradio"));
  EXPECT_EQ(Step::None, after(3000));
}

TEST_F(TempRadioTest, OtherCommandsAreNotForThisClass) {
  for (const char* c : { "tempradio", "tempradios 1", "get tempradio x", "get temp", "set tempradio off", "get radio" }) {
    EXPECT_EQ("?", say(c)) << c;
  }
}

TEST_F(TempRadioTest, AppliesAfterTwoSecondsAndGoesBack) {
  say("tempradio 869.618,62.5,8,7,2");
  EXPECT_EQ(nullptr, radio.inUse());
  EXPECT_EQ(Step::None, after(1999));
  EXPECT_EQ(Step::Apply, after(1));
  ASSERT_NE(nullptr, radio.inUse());
  EXPECT_FLOAT_EQ(869.618f, radio.inUse()->freq);
  EXPECT_FLOAT_EQ(62.5f, radio.inUse()->bw);
  EXPECT_EQ(8, radio.inUse()->sf);
  EXPECT_EQ(7, radio.inUse()->cr);
  EXPECT_EQ(Step::None, after(2 * MINUTE - 1));
  EXPECT_EQ(Step::Restore, after(1));
  EXPECT_EQ(nullptr, radio.inUse());
  EXPECT_EQ("> off", say("get tempradio"));
  EXPECT_EQ(Step::None, after(10 * MINUTE));
}

TEST_F(TempRadioTest, WaitsForTheEndOfATransmission) {
  say("tempradio 869.618,62.5,8,8,1");
  EXPECT_EQ(Step::None, after(2500, true));
  EXPECT_EQ(Step::Apply, after(1));
  EXPECT_EQ(Step::None, after(MINUTE, true));
  EXPECT_NE(nullptr, radio.inUse());                        // so the duty cycle is still that of this frequency
  EXPECT_EQ("> 869.618,62.5,8,8 1", say("get tempradio"));
  EXPECT_EQ(Step::Restore, after(1));
}

TEST_F(TempRadioTest, MinutesLeftAreRoundedUp) {
  say("tempradio 869.618,62.5,8,8,42");
  EXPECT_EQ("> 869.618,62.5,8,8 42", say("get tempradio"));   // not 43 while it waits
  after(2000);
  EXPECT_EQ("> 869.618,62.5,8,8 42", say("get tempradio"));
  after(MINUTE - 1);
  EXPECT_EQ("> 869.618,62.5,8,8 42", say("get tempradio"));
  after(1);
  EXPECT_EQ("> 869.618,62.5,8,8 41", say("get tempradio"));
  after(41 * MINUTE - 1);
  EXPECT_EQ("> 869.618,62.5,8,8 1", say("get tempradio"));
}

TEST_F(TempRadioTest, WritesNumbersWithoutNeedlessZeros) {
  say("tempradio 915,500,8,8,3");
  EXPECT_EQ("> 915,500,8,8 3", say("get tempradio"));
  say("tempradio 433.050,7.81,12,5,3");
  EXPECT_EQ("> 433.05,7.81,12,5 3", say("get tempradio"));
}

TEST_F(TempRadioTest, TimeSurvivesTheWrapOfMillis) {
  now = 0xFFFFFFFFu - 1000;                                  // wraps before it is applied
  say("tempradio 869.618,62.5,8,8,10080");
  EXPECT_EQ(Step::None, after(1500));
  EXPECT_EQ(Step::Apply, after(500));
  EXPECT_EQ(Step::None, after(10080 * MINUTE - 1));
  EXPECT_EQ("> 869.618,62.5,8,8 1", say("get tempradio"));
  EXPECT_EQ(Step::Restore, after(1));

  now = 0xFFFFFFFFu - 30000;                                 // and while it is in use
  start("869.618,62.5,8,8,1");
  EXPECT_EQ(Step::None, after(MINUTE - 1));
  EXPECT_EQ(Step::Restore, after(1));
}

TEST_F(TempRadioTest, OffGoesBackAtOnce) {
  EXPECT_EQ("OK", say("tempradio off"));                     // nothing to end
  EXPECT_EQ(Step::None, after(1));

  start("869.618,62.5,8,8,60");
  EXPECT_EQ("OK", say("tempradio off"));
  EXPECT_EQ("> off", say("get tempradio"));
  EXPECT_EQ(Step::None, after(0, true));
  EXPECT_EQ(Step::Restore, after(0));
  EXPECT_EQ(Step::None, after(3000));

  say("tempradio 869.618,62.5,8,8,60");                      // before it was applied
  EXPECT_EQ("OK", say("tempradio off"));
  EXPECT_EQ("> off", say("get tempradio"));
  EXPECT_EQ(Step::None, after(3000));
}

TEST_F(TempRadioTest, SecondCommandReplacesTheFirst) {
  start("868.1,125,7,5,1");
  after(MINUTE - 1000);
  say("tempradio 869.618,62.5,8,8,5");
  EXPECT_EQ("> 869.618,62.5,8,8 5", say("get tempradio"));
  EXPECT_FLOAT_EQ(868.1f, radio.inUse()->freq);              // until the new one is applied
  EXPECT_EQ(Step::None, after(1500));                        // no short visit to the saved settings
  EXPECT_EQ(Step::Apply, after(500));
  EXPECT_FLOAT_EQ(869.618f, radio.inUse()->freq);
  EXPECT_EQ(Step::None, after(5 * MINUTE - 1));
  EXPECT_EQ(Step::Restore, after(1));

  start("868.1,125,7,5,1");
  say("tempradio 869.618,62.5,8,8,5");
  say("tempradio off");                                      // ends both
  EXPECT_EQ(Step::Restore, after(0));
  EXPECT_EQ(Step::None, after(3000));
}

TEST_F(TempRadioTest, SavingNewSettingsEndsIt) {
  start("869.618,62.5,8,8,60");
  radio.stop();                                              // what command 11 and `set radio` call
  EXPECT_EQ("> off", say("get tempradio"));
  EXPECT_EQ(Step::Restore, after(0));
  radio.stop();
  EXPECT_EQ(Step::None, after(0));

  EXPECT_TRUE(CompanionTempRadio::savesRadio("set radio 869.618,62.5,8,8", "OK - reboot to apply"));
  EXPECT_FALSE(CompanionTempRadio::savesRadio("set radio 1,2,3", "Error, invalid radio params"));
  EXPECT_FALSE(CompanionTempRadio::savesRadio("set radio.rxgain on", "OK"));
  EXPECT_FALSE(CompanionTempRadio::savesRadio("set tx 10", "OK"));
}

// ---- the places in the companion, which is not compiled here ---------------------

static std::string readSource(const char* path) {
  std::ifstream file(path);
  EXPECT_TRUE(file.is_open()) << "cannot read " << path;
  std::stringstream s;
  s << file.rdbuf();
  std::string text = std::regex_replace(s.str(), std::regex("//[^\n]*"), "");
  return std::regex_replace(text, std::regex("\\s+"), " ");
}

static int count(const std::string& in, const std::string& what) {
  int n = 0;
  for (size_t at = 0; (at = in.find(what, at)) != std::string::npos; at++) n++;
  return n;
}

TEST(TempRadioHook, HooksAreInTheirPlaces) {
  const std::string mesh = readSource("examples/companion_radio/MyMesh.cpp");
  EXPECT_NE(std::string::npos, mesh.find("BaseChatMesh::loop(); dmcTempRadioLoop();"));
  EXPECT_NE(std::string::npos, mesh.find("if (_temp_radio.handleCommand(command, millis(), reply)) return true;"));
  EXPECT_NE(std::string::npos, mesh.find("getEffectiveAirtimeFactor(_prefs.dutycycle_auto, _prefs.airtime_factor, dmcRadioFreq());"));
  EXPECT_NE(std::string::npos, mesh.find("return _prefs.isRepeatEn() && dmcMayRepeat();"));
}

// Whoever puts the saved settings on the radio has to end the temporary ones.
TEST(TempRadioHook, SavedSettingsEndTheTemporaryOnes) {
  const std::string mesh = readSource("examples/companion_radio/MyMesh.cpp");
  const std::string set = "radio_driver.setParams(_prefs.freq, _prefs.bw, _prefs.sf, _prefs.cr);";
  EXPECT_EQ(2, count(mesh, "radio_driver.setParams("));      // begin() and command 11
  EXPECT_EQ(1, count(mesh, set + " _temp_radio.stop();"));
  EXPECT_NE(std::string::npos, mesh.find("if (CompanionTempRadio::savesRadio(command, reply)) _temp_radio.stop();"));
}

// They are never written to the settings, so a restart always gives the normal ones.
TEST(TempRadioHook, NothingIsSaved) {
  const std::string hook = readSource("examples/companion_radio/CompanionTempRadioHook.cpp");
  EXPECT_EQ(0, count(hook, "savePrefs"));
  EXPECT_FALSE(std::regex_search(hook, std::regex("_prefs\\.\\w+ = ")));
}

int main(int argc, char** argv) {
  ::testing::InitGoogleTest(&argc, argv);
  return RUN_ALL_TESTS();
}
