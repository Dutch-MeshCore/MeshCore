#include <gtest/gtest.h>
#include <string>
#include "../../examples/companion_radio/CompanionWebMemory.h"
#include "../../examples/companion_radio/CompanionWebText.h"
#include "../../examples/companion_radio/CompanionSetupNet.h"

static std::string json(const char* text) {
  std::string out;
  CompanionWebText::appendJson(out, text);
  return out;
}

TEST(WebText, JsonStrings) {
  EXPECT_EQ("\"\"", json(""));
  EXPECT_EQ("\"Zwolle \xC3\xA9\xF0\x9F\x93\xA1\"", json("Zwolle \xC3\xA9\xF0\x9F\x93\xA1"));
  EXPECT_EQ("\"a\\\"b\\\\c\"", json("a\"b\\c"));
  EXPECT_EQ("\"x\\u000ay\\u0001\"", json("x\ny\x01"));
  EXPECT_EQ("\"</script>\"", json("</script>"));   // the page reads it with JSON.parse()
}

template <size_t N>
static std::string plain(const char* text) {
  char out[N];
  CompanionWebText::plain(text, out);
  return out;
}

TEST(WebText, PlainNames) {
  EXPECT_EQ("abc", plain<8>("a\nb\x7F" "c"));
  EXPECT_EQ("abc", plain<4>("abcd"));
  EXPECT_EQ("abc", plain<4>("abc"));
  EXPECT_EQ("ab", plain<4>("ab\xC3\xA9"));          // does not fit
  EXPECT_EQ("ab\xC3\xA9", plain<5>("ab\xC3\xA9z"));
  EXPECT_EQ("a", plain<4>("a\xF0\x9F\x93\xA1"));
  EXPECT_EQ("", plain<1>("abc"));
}

TEST(WebMemory, LeavesRoomForTheRadio) {
  using namespace CompanionWebMemory;
  EXPECT_TRUE(serverFits(SERVER + TASK + LEFT, TASK, false));
  EXPECT_FALSE(serverFits(SERVER + TASK + LEFT - 1, TASK, false));
  EXPECT_FALSE(serverFits(200000, TASK - 1, false));
  EXPECT_TRUE(serverFits(SERVER + LEFT, TASK, true));   // the task is there already
  EXPECT_TRUE(nameFits(NAME + SERVER + LEFT, NAME + TASK));
  EXPECT_FALSE(nameFits(NAME + SERVER + LEFT - 1, NAME + TASK));
  EXPECT_FALSE(nameFits(200000, NAME + TASK - 1));
  EXPECT_FALSE(nameFits(100, 100));
  EXPECT_TRUE(pageFits(PAGE + LEFT, 0));
  EXPECT_FALSE(pageFits(PAGE + LEFT - 1, 0));
  EXPECT_TRUE(pageFits(56 * 1024, 0));    // Bluetooth on, no PSRAM
  EXPECT_FALSE(pageFits(56 * 1024, 1));
  EXPECT_TRUE(pageFits(110 * 1024, 1));   // Bluetooth off
}

TEST(SetupNet, OnlyWithoutANetwork) {
  using namespace CompanionSetupNet;
  EXPECT_TRUE(wanted(true, true, ""));
  EXPECT_FALSE(wanted(true, true, "Home"));
  EXPECT_FALSE(wanted(false, true, ""));   // Wi-Fi switched off
  EXPECT_FALSE(wanted(true, false, ""));   // no page to set it with
}

TEST(SetupNet, Name) {
  const uint8_t mac[6] = {0x8C, 0xFD, 0x49, 0xB7, 0x0C, 0x80};
  char name[CompanionSetupNet::NameSize];
  CompanionSetupNet::name(mac, name);
  EXPECT_STREQ("DMC-0C80", name);
}

// Never an open network: without a password that WPA2 takes there is none.
TEST(SetupNet, Password) {
  using CompanionSetupNet::passwordFits;
  EXPECT_TRUE(passwordFits("12345678"));
  EXPECT_TRUE(passwordFits(std::string(63, 'a').c_str()));
  EXPECT_FALSE(passwordFits(""));
  EXPECT_FALSE(passwordFits("1234567"));
  EXPECT_FALSE(passwordFits(std::string(64, 'a').c_str()));
  EXPECT_FALSE(passwordFits("wachtwo\xC3\xB6rd"));
}

TEST(SetupNet, PasswordOnTheScreen) {
  char line[22];
  CompanionSetupNet::passwordLine("abcdefghijkl", line);
  EXPECT_STREQ("Pwd: abcdefghijkl", line);
  CompanionSetupNet::passwordLine("abcdefghijklmnop", line);
  EXPECT_STREQ("Pwd: abcdefghijklmnop", line);
  CompanionSetupNet::passwordLine("abcdefghijklmnopq", line);   // half a password is no password
  EXPECT_STREQ("Pwd: web password", line);
}

int main(int argc, char** argv) {
  ::testing::InitGoogleTest(&argc, argv);
  return RUN_ALL_TESTS();
}
