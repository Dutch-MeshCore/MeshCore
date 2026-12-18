#include <gtest/gtest.h>

#include <set>
#include <string>
#include <vector>

// `filter help` and its groups: every name a group lists must be a command the
// filter answers, and every stats topic it lists must have its own stats reply,
// so the help cannot drift from the command set as rules are added.
#include "../../examples/simple_repeater/Filter.h"

// src/Identity.cpp needs the ed25519 library, which the native env does not
// build. ClientACL only needs the default constructor.
mesh::Identity::Identity() { memset(pub_key, 0, sizeof(pub_key)); }

namespace {

class FixedClock : public mesh::RTCClock {
  uint32_t _now = 1700000000;
public:
  uint32_t getCurrentTime() override { return _now; }
  void setCurrentTime(uint32_t time) override { _now = time; }
};

const char* const GROUPS[] = { "limits", "route", "channels", "content" };

// The names between the brackets of the line that starts with `prefix`.
std::vector<std::string> listed(const std::string& reply, const std::string& prefix) {
  std::vector<std::string> out;
  size_t at = 0;
  while (at < reply.size()) {
    size_t end = reply.find('\n', at);
    if (end == std::string::npos) end = reply.size();
    std::string line = reply.substr(at, end - at);
    at = end + 1;
    if (line.compare(0, prefix.size(), prefix) != 0) continue;
    size_t open = line.find('['), close = line.find(']');
    if (open == std::string::npos || close == std::string::npos) continue;
    std::string names = line.substr(open + 1, close - open - 1);
    size_t p = 0;
    while (p <= names.size()) {
      size_t bar = names.find('|', p);
      if (bar == std::string::npos) bar = names.size();
      out.push_back(names.substr(p, bar - p));
      p = bar + 1;
    }
  }
  return out;
}

struct HelpTest : ::testing::Test {
  ClientACL acl;
  FixedClock clock;
  FsMock fs{true};
  Filter filter{acl, clock};

  void SetUp() override { ASSERT_TRUE(filter.load(&fs)); }

  std::string run(const std::string& cmd) {
    char buf[96];
    char reply[FILTER_REPLY_SIZE] = "";
    strncpy(buf, cmd.c_str(), sizeof(buf) - 1);
    buf[sizeof(buf) - 1] = '\0';
    filter.handleCommand(&fs, buf, reply);
    return reply;
  }
};

}  // namespace

TEST_F(HelpTest, TopLevelListsCoreCommandsAndGroups) {
  std::string help = run("filter help");
  EXPECT_EQ(0u, help.rfind("> filter [help|", 0));   // first line keeps its old shape
  std::vector<std::string> groups = listed(help, "> filter help [");
  EXPECT_EQ(std::vector<std::string>(std::begin(GROUPS), std::end(GROUPS)), groups);
}

TEST_F(HelpTest, UnknownGroupGetsTheTopLevelHelp) {
  EXPECT_EQ(run("filter help"), run("filter help nosuchgroup"));
}

TEST_F(HelpTest, EachGroupHasItsOwnReply) {
  std::set<std::string> seen;
  for (const char* g : GROUPS) {
    std::string reply = run(std::string("filter help ") + g);
    EXPECT_NE(run("filter help"), reply) << g;
    EXPECT_FALSE(listed(reply, "> filter [").empty()) << g;
    EXPECT_TRUE(seen.insert(reply).second) << g;
  }
}

// A listed command answers with something other than a command error.
TEST_F(HelpTest, EveryListedCommandExists) {
  for (const char* g : GROUPS) {
    for (const std::string& name : listed(run(std::string("filter help ") + g), "> filter [")) {
      EXPECT_NE("> Filter: command error", run("filter " + name)) << g << ": " << name;
    }
  }
  for (const std::string& name : listed(run("filter help"), "> filter [")) {
    if (name == "reset" || name == "on" || name == "off") continue;   // change state
    EXPECT_NE("> Filter: command error", run("filter " + name)) << name;
  }
}

// A listed stats topic has its own reply, not the stats help an unknown topic gets.
TEST_F(HelpTest, EveryListedStatsTopicExists) {
  const std::string stats_help = run("filter stats");
  for (const char* g : GROUPS) {
    std::vector<std::string> topics = listed(run(std::string("filter help ") + g), "> filter stats [");
    EXPECT_FALSE(topics.empty()) << g;
    for (const std::string& t : topics) {
      EXPECT_NE(stats_help, run("filter stats " + t)) << g << ": " << t;
    }
  }
  for (const char* t : { "top", "air" }) EXPECT_NE(stats_help, run(std::string("filter stats ") + t)) << t;
  EXPECT_EQ(stats_help, run("filter stats nosuchtopic"));
}

// The Toolbox maps each name to one group: no command or stats topic is listed
// by two groups.
TEST_F(HelpTest, EveryNameIsInExactlyOneGroup) {
  std::set<std::string> cmds, topics;
  for (const char* g : GROUPS) {
    std::string reply = run(std::string("filter help ") + g);
    for (const std::string& n : listed(reply, "> filter [")) EXPECT_TRUE(cmds.insert(n).second) << g << ": " << n;
    for (const std::string& t : listed(reply, "> filter stats [")) EXPECT_TRUE(topics.insert(t).second) << g << ": " << t;
  }
}

// Every subcommand of the old flat `filter help` line is still in a group,
// unless this build left it out (FilterFeatures.h), when it says so.
TEST_F(HelpTest, NoCommandLostFromTheOldFlatList) {
  std::set<std::string> all;
  for (const std::string& n : listed(run("filter help"), "> filter [")) all.insert(n);
  for (const char* g : GROUPS) {
    for (const std::string& n : listed(run(std::string("filter help ") + g), "> filter [")) all.insert(n);
  }
  for (const char* n : { "help", "on", "off", "reset", "dryrun", "types", "count", "stats", "hops", "rate",
                         "channel", "hash", "malformed", "advert", "path", "sender", "text", "watch", "allow",
                         "age", "snr", "loop", "whitelist", "multipart", "flow" }) {
    if (all.count(n)) continue;
    EXPECT_NE(std::string::npos, run(std::string("filter ") + n).find("not supported on this board")) << n;
  }
}

// Each help reply fits the remote CLI reply buffer with its terminator.
TEST_F(HelpTest, EveryReplyFits) {
  EXPECT_LT(run("filter help").size(), (size_t)FILTER_REPLY_SIZE);
  EXPECT_LT(run("filter stats").size(), (size_t)FILTER_REPLY_SIZE);
  for (const char* g : GROUPS) EXPECT_LT(run(std::string("filter help ") + g).size(), (size_t)FILTER_REPLY_SIZE) << g;
}

int main(int argc, char** argv) {
  ::testing::InitGoogleTest(&argc, argv);
  return RUN_ALL_TESTS();
}
