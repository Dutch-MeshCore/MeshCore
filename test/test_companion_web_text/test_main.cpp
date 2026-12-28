#include <gtest/gtest.h>
#include <string>
#include "../../examples/companion_radio/CompanionWebMemory.h"
#include "../../examples/companion_radio/CompanionWebText.h"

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
}

int main(int argc, char** argv) {
  ::testing::InitGoogleTest(&argc, argv);
  return RUN_ALL_TESTS();
}
