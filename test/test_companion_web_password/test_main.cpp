// The password file and the web commands of a build with the web client. The password cases are ported from
// agessaman/MeshCore (https://github.com/agessaman/MeshCore), branch observer-firmware-dev, commit 28a57bb2,
// MIT license (test/test_companion_web_auth/password.cpp).

#include <gtest/gtest.h>
#include <map>
#include <set>
#include <stdlib.h>
#include <string>
#include "../../examples/companion_radio/CompanionWebCommands.h"
#include "../../examples/companion_radio/CompanionWebPassword.h"
#define WITH_COMPANION_WEB 1

using std::string;

// A file system in memory that fails at one call, or at every call of a kind. Like SPIFFS, it refuses to rename onto
// an existing file.
struct Disk {
  std::map<string, string> files;
  std::set<string> unreadable;   // these files cannot be read, wherever a rename takes them
  int calls = 0;
  int fail_at = 0;         // the call that fails, counted from 1. 0: none
  bool power_cut = false;  // every later call fails too
  int left = 0;            // what a failing write leaves: 0 nothing, 1 all but the last byte, 2 all of it
  bool no_rename = false;  // no rename works for as long as this is set
  bool no_remove = false;  // no file that is there can be removed
  int damaged_write = 0;   // a write reports success but stores: 1 less, 2 a wrong byte, 3 another flag
  int damaged_rename = 0;  // the same happens to the temp file while it is renamed

  bool fails() {
    ++calls;
    return fail_at && (calls == fail_at || (power_cut && calls > fail_at));
  }
};

static std::string damaged(std::string data, int how) {
  if (how == 1) data.pop_back();
  if (how == 2) data.back() ^= 1;
  if (how == 3) data[0] ^= 3;   // flag 1 <-> 2
  return data;
}

struct FakeFiles {
  Disk* disk;

  int read(const char* path, uint8_t* data, size_t size) const {
    if (disk->fails() || disk->unreadable.count(path)) return -2;
    const auto file = disk->files.find(path);
    if (file == disk->files.end()) return -1;
    return (int)file->second.copy((char*)data, size);
  }
  bool write(const char* path, const uint8_t* data, size_t size) const {
    if (disk->fails()) {
      if (disk->calls == disk->fail_at) disk->files[path] = string((const char*)data, disk->left == 2 ? size : disk->left ? size - 1 : 0);
      return false;
    }
    disk->files[path] = damaged(string((const char*)data, size), disk->damaged_write);
    disk->unreadable.erase(path);
    return true;
  }
  bool rename(const char* from, const char* to) const {
    if (disk->fails() || disk->no_rename || !disk->files.count(from) || disk->files.count(to)) return false;
    const bool temp = string(from).find(".tmp") != string::npos;
    disk->files[to] = damaged(disk->files[from], temp ? disk->damaged_rename : 0);
    disk->files.erase(from);
    if (disk->unreadable.erase(from)) disk->unreadable.insert(to);
    return true;
  }
  bool remove(const char* path) const {
    if (disk->fails() || (disk->no_remove && disk->files.count(path))) return false;
    disk->files.erase(path);
    disk->unreadable.erase(path);
    return true;
  }
};

using Store = BasicCompanionWebPassword<FakeFiles>;
using Load = Store::Load;

static const char PATH[] = "/web_auth";
static const char TEMP[] = "/web_auth.tmp";
static const char BACKUP[] = "/web_auth.bak";

static Store openStore(Disk& disk) { return Store(PATH, TEMP, BACKUP, FakeFiles{&disk}); }
static string record(char flag, const string& password) { return flag + password; }

TEST(WebPassword, AnnounceOnlyNewGeneratedPasswordsUntilRecorded) {
  Disk disk;
  auto store = openStore(disk);
  EXPECT_EQ(Load::Missing, store.load());
  ASSERT_TRUE(store.save("ABCDE2345678", true));
  EXPECT_EQ(Load::Ready, store.load());
  EXPECT_TRUE(store.announce());
  ASSERT_TRUE(store.save(store.value(), false));
  EXPECT_EQ(Load::Ready, store.load());
  EXPECT_STREQ("ABCDE2345678", store.value());
  EXPECT_FALSE(store.announce());
  const string longest(64, 'x');
  ASSERT_TRUE(store.save(longest.c_str(), false));
  EXPECT_EQ(Load::Ready, store.load());
  EXPECT_STREQ(longest.c_str(), store.value());
  EXPECT_FALSE(store.announce());
  disk.files[PATH] = record(0, "ABCDE2345678");
  EXPECT_EQ(Load::Ready, store.load());
  EXPECT_FALSE(store.announce());
  EXPECT_EQ(1u, disk.files.size());   // no temp file and no backup stay behind
}

TEST(WebPassword, TakesEightToSixtyFourBytesAndAnnouncesOnlyTwelve) {
  Disk disk;
  auto store = openStore(disk);
  EXPECT_FALSE(store.save(string(7, 'x').c_str(), false));
  EXPECT_FALSE(store.save(string(65, 'x').c_str(), false));
  EXPECT_FALSE(store.save(string(11, 'x').c_str(), true));
  EXPECT_FALSE(store.save(string(13, 'x').c_str(), true));
  EXPECT_TRUE(disk.files.empty());
  EXPECT_TRUE(store.save(string(8, 'x').c_str(), false));
  EXPECT_TRUE(store.save(string(64, 'x').c_str(), false));
  EXPECT_TRUE(store.save(string(12, 'x').c_str(), true));
}

TEST(WebPassword, RecoversBackupAndFailsClosedOnCorruptOrUnreadableRecords) {
  Disk disk;
  auto store = openStore(disk);
  disk.files[BACKUP] = record(1, "previous");
  EXPECT_EQ(Load::Ready, store.load());
  EXPECT_STREQ("previous", store.value());
  EXPECT_EQ(1u, disk.files.count(PATH));
  for (const auto& bytes : {string("short"), string(66, 'x'), string(12, 0), string(13, 3), string(12, 2),
                            string("\1pass\0word", 10)}) {
    disk.files[PATH] = bytes;
    EXPECT_EQ(Load::Error, store.load());
    EXPECT_STREQ("", store.value());
    EXPECT_FALSE(store.announce());
  }
  disk.unreadable.insert(PATH);
  disk.files[BACKUP] = record(1, "previous");
  EXPECT_EQ(Load::Error, store.load());
  EXPECT_STREQ("", store.value());
  EXPECT_FALSE(store.save("new password", false));   // nothing is moved while the file cannot be read
  EXPECT_EQ(record(1, "previous"), disk.files[BACKUP]);
}

TEST(WebPassword, OnlyADeliberateChangeReplacesAFileThatCannotBeRead) {
  for (const bool announce : {false, true}) {   // set web.password, web.password reset
    Disk disk;
    disk.files[PATH] = record(1, "old password");
    disk.unreadable.insert(PATH);
    auto store = openStore(disk);
    EXPECT_EQ(Load::Error, store.load());
    EXPECT_FALSE(store.save("ABCDE2345678", announce));
    EXPECT_EQ(record(1, "old password"), disk.files[PATH]);

    EXPECT_TRUE(store.save("ABCDE2345678", announce, true));
    EXPECT_STREQ("ABCDE2345678", store.value());
    EXPECT_EQ(announce, store.announce());
    EXPECT_EQ(Load::Ready, store.load());
    EXPECT_STREQ("ABCDE2345678", store.value());
    EXPECT_EQ(1u, disk.files.size());
  }
}

// load() says Error for it, so save() must not treat it as a file that may go.
TEST(WebPassword, OnlyADeliberateChangeReplacesACorruptRecord) {
  for (const char* where : {PATH, BACKUP}) {
    for (const auto& bytes : {string("short"), string(66, 'x'), string("\1pass\0word", 10)}) {
      SCOPED_TRACE(string(where) + ", " + std::to_string(bytes.size()) + " bytes");
      Disk disk;
      disk.files[where] = bytes;
      auto store = openStore(disk);
      ASSERT_EQ(Load::Error, store.load());
      EXPECT_FALSE(store.save("ABCDE2345678", true));
      EXPECT_STREQ("", store.value());
      EXPECT_EQ(bytes, disk.files[where]);
      EXPECT_EQ(Load::Error, store.load());

      EXPECT_TRUE(store.save("ABCDE2345678", true, true));
      EXPECT_EQ(Load::Ready, store.load());
      EXPECT_STREQ("ABCDE2345678", store.value());
    }
  }
}

// A first start would make a password by itself, so a fault must not leave the disk looking like one.
TEST(WebPassword, AFaultWhileAnUnreadableFileIsReplacedIsNeverAFirstStart) {
  for (const bool power_cut : {false, true}) {
    for (int left = 0; left < 3; ++left) {
      int step = 1;
      for (;; ++step) {
        SCOPED_TRACE(std::to_string(power_cut) + ", step " + std::to_string(step) + ", left " + std::to_string(left));
        ASSERT_LT(step, 50);
        Disk disk;
        disk.files[PATH] = record(1, "old password");
        disk.unreadable.insert(PATH);
        disk.fail_at = step;
        disk.power_cut = power_cut;
        disk.left = left;
        const bool saved = openStore(disk).save("new password", false, true);
        const bool reached = disk.calls >= step;
        disk.fail_at = 0;

        auto after = openStore(disk);
        const Load result = after.load();
        if (saved || result == Load::Ready) {
          EXPECT_EQ(Load::Ready, result);
          EXPECT_STREQ("new password", after.value());
        } else {
          EXPECT_EQ(Load::Error, result);
        }
        if (!reached) break;
      }
      EXPECT_GT(step, 4);
    }
  }
}

TEST(WebPassword, FailedWriteDisablesLoginAndKeepsLastRecord) {
  Disk disk;
  auto store = openStore(disk);
  ASSERT_TRUE(store.save("generated123", true));
  disk.fail_at = disk.calls + 1;   // the write of the temp file
  EXPECT_FALSE(store.save(store.value(), false));
  EXPECT_STREQ("", store.value());
  EXPECT_FALSE(store.announce());
  disk.fail_at = 0;
  EXPECT_EQ(Load::Ready, store.load());
  EXPECT_STREQ("generated123", store.value());
  EXPECT_TRUE(store.announce());
}

TEST(WebPassword, ANewPasswordCountsThoughTheOldOneCannotBeRemoved) {
  Disk disk;
  auto store = openStore(disk);
  ASSERT_TRUE(store.save("old password", false));
  disk.no_remove = true;
  EXPECT_TRUE(store.save("new password", false));
  EXPECT_STREQ("new password", store.value());
  EXPECT_EQ(1u, disk.files.count(BACKUP));
  EXPECT_EQ(Load::Ready, store.load());
  EXPECT_STREQ("new password", store.value());

  EXPECT_FALSE(store.save("third password", false));   // the leftover is in the way for as long as it stays
  EXPECT_EQ(Load::Ready, store.load());
  EXPECT_STREQ("new password", store.value());

  disk.no_remove = false;
  EXPECT_TRUE(store.save("third password", false));    // the next save removes it
  EXPECT_EQ(1u, disk.files.size());
}

TEST(WebPassword, ABackupThatCannotBeRenamedStillLoads) {
  Disk disk;
  auto store = openStore(disk);
  disk.files[BACKUP] = record(2, "ABCDE2345678");
  disk.no_rename = true;
  for (int start = 0; start < 2; ++start) {
    EXPECT_EQ(Load::Ready, store.load());
    EXPECT_STREQ("ABCDE2345678", store.value());
    EXPECT_TRUE(store.announce());
    EXPECT_EQ(0u, disk.files.count(PATH));
  }
  EXPECT_FALSE(store.save("new password", false));
  EXPECT_EQ(Load::Ready, store.load());
  EXPECT_STREQ("ABCDE2345678", store.value());

  disk.no_rename = false;
  EXPECT_EQ(Load::Ready, store.load());                // a later load puts it in its place
  EXPECT_STREQ("ABCDE2345678", store.value());
  EXPECT_EQ(1u, disk.files.count(PATH));
  EXPECT_EQ(0u, disk.files.count(BACKUP));
}

// What is on the disk before the save.
struct Start {
  const char* name;
  std::map<string, string> files;
  string old;   // the password that loads from it, empty if none
};

static const Start STARTS[] = {
    {"nothing", {}, ""},
    {"a password", {{PATH, record(1, "old password")}}, "old password"},
    {"a backup only", {{BACKUP, record(1, "old password")}}, "old password"},
    {"a password and a stale backup", {{PATH, record(1, "old password")}, {BACKUP, record(1, "older password")}},
     "old password"},
    {"a password and half a temp file", {{PATH, record(1, "old password")}, {TEMP, record(1, "ha")}}, "old password"},
};

// Fails a save at its first call, then at its second and so on, and then loads as after a restart.
static void failEveryStep(bool power_cut, int left) {
  const string fresh = "new password";
  for (const auto& start : STARTS) {
    int step = 1;
    for (;; ++step) {
      SCOPED_TRACE(string(start.name) + ", step " + std::to_string(step) + ", left " + std::to_string(left));
      ASSERT_LT(step, 50);
      Disk disk;
      disk.files = start.files;
      disk.fail_at = step;
      disk.power_cut = power_cut;
      disk.left = left;
      const bool saved = openStore(disk).save(fresh.c_str(), false);
      const bool reached = disk.calls >= step;
      disk.fail_at = 0;

      auto after = openStore(disk);
      const Load result = after.load();
      if (saved) {
        EXPECT_EQ(Load::Ready, result);
        EXPECT_EQ(fresh, after.value());
      } else if (result == Load::Ready) {
        EXPECT_TRUE(after.value() == fresh || (!start.old.empty() && after.value() == start.old)) << after.value();
      } else {
        EXPECT_EQ(Load::Missing, result);   // never an error: a new password could not be generated
        EXPECT_TRUE(start.old.empty());
      }
      if (!reached) break;
    }
    EXPECT_GT(step, 4) << start.name;
  }
}

TEST(WebPassword, AFailureAtAnyStepKeepsAPasswordThatLoads) {
  for (int left = 0; left < 3; ++left) failEveryStep(false, left);
}

TEST(WebPassword, APowerCutAtAnyStepKeepsAPasswordThatLoads) {
  for (int left = 0; left < 3; ++left) failEveryStep(true, left);
}

// The writes and renames report success, only reading back shows what went wrong.
TEST(WebPassword, ASaveThatStoresSomethingElseDoesNotCount) {
  for (const auto& start : STARTS) {
    for (int how = 1; how <= 3; ++how) {
      for (const bool at_rename : {false, true}) {
        SCOPED_TRACE(string(start.name) + (at_rename ? ", rename " : ", write ") + std::to_string(how));
        Disk disk;
        disk.files = start.files;
        (at_rename ? disk.damaged_rename : disk.damaged_write) = how;
        auto store = openStore(disk);
        EXPECT_FALSE(store.save("new password", false));   // 12 bytes, so a flag 2 reads as a valid record
        EXPECT_STREQ("", store.value());

        if (start.old.empty()) {
          EXPECT_EQ(Load::Missing, store.load());
        } else {
          EXPECT_EQ(Load::Ready, store.load());
          EXPECT_EQ(start.old, store.value());
          EXPECT_FALSE(store.announce());
        }
      }
    }
  }
}

TEST(WebPassword, APowerCutWhileTheBackupIsRecoveredKeepsIt) {
  for (int step = 1; step < 5; ++step) {
    Disk disk;
    disk.files[BACKUP] = record(1, "old password");
    disk.fail_at = step;
    disk.power_cut = true;
    openStore(disk).load();
    disk.fail_at = 0;
    auto after = openStore(disk);
    EXPECT_EQ(Load::Ready, after.load()) << step;
    EXPECT_STREQ("old password", after.value()) << step;
  }
}

// No std::filesystem and no mkdtemp: not every host has them.
TEST(WebPassword, WorksOnRealFiles) {
  const char* tmp = getenv("TMPDIR");
  if (!tmp) tmp = getenv("TEMP");
  const string path = string(tmp ? tmp : "/tmp") + "/meshcore-web-password-test";
  const string temp = path + ".tmp", backup = path + ".bak";
  for (const auto& file : {path, temp, backup}) remove(file.c_str());

  CompanionWebPassword store(path.c_str(), temp.c_str(), backup.c_str());
  using L = CompanionWebPassword::Load;
  const CompanionWebStdio files;
  uint8_t byte;
  EXPECT_EQ(L::Missing, store.load());
  EXPECT_TRUE(store.save("first password", false));
  EXPECT_TRUE(store.save("second password", false));   // replaces an existing file
  EXPECT_EQ(L::Ready, store.load());
  EXPECT_STREQ("second password", store.value());
  EXPECT_EQ(-1, files.read(temp.c_str(), &byte, 1));
  EXPECT_EQ(-1, files.read(backup.c_str(), &byte, 1));
  ASSERT_TRUE(files.rename(path.c_str(), backup.c_str()));
  EXPECT_EQ(L::Ready, store.load());
  EXPECT_STREQ("second password", store.value());
  EXPECT_EQ(1, files.read(path.c_str(), &byte, 1));
  EXPECT_EQ(-2, files.read(".", &byte, 1));   // a directory cannot be read, which is not "no such file"
  EXPECT_TRUE(files.remove(path.c_str()));
  EXPECT_TRUE(files.remove(path.c_str()));    // removing nothing is no failure
}

static uint32_t next_random;
static uint32_t countingRandom() { return next_random++; }
static uint32_t highestRandom() { return 0xFFFFFFFF; }

TEST(WebPassword, GeneratesFromTheGivenRandomWithoutBias) {
  const string alphabet = "ABCDEFGHJKLMNPQRSTUVWXYZ23456789";
  char password[13];
  next_random = 0;
  std::map<char, int> seen;
  for (int i = 0; i < 8; ++i) {   // 96 numbers in a row: every character three times
    CompanionWebPassword::generate(password, countingRandom);
    ASSERT_EQ(12u, strlen(password));
    for (const char* p = password; *p; ++p) ++seen[*p];
  }
  ASSERT_EQ(alphabet.size(), seen.size());
  for (const char c : alphabet) EXPECT_EQ(3, seen[c]) << c;
  CompanionWebPassword::generate(password, highestRandom);
  EXPECT_STREQ("999999999999", password);
}

static const CliOrigin ORIGINS[] = {CliOrigin::Usb, CliOrigin::Ble, CliOrigin::Tcp, CliOrigin::Browser,
                                    CliOrigin::Screen};

TEST(WebCommands, ParsesEveryCommand) {
  const struct { const char* text; WebCommand cmd; } cases[] = {
      {"get web.password", WebCommand::GetPassword},
      {"  GET  Web.Password  ", WebCommand::GetPassword},
      {"web.password reset", WebCommand::ResetPassword},
      {"\tWEB.PASSWORD\tRESET ", WebCommand::ResetPassword},
      {"get web.enabled", WebCommand::GetEnabled},
      {"get web.status", WebCommand::GetStatus},
  };
  for (const auto& c : cases) EXPECT_EQ(c.cmd, parseWebCommand(c.text).cmd) << c.text;
}

TEST(WebCommands, LeavesOtherCommandsAlone) {
  for (const char* text : {"", "get", "set", "web", "help", "get radio", "set name web.password", "get ws.auth",
                           "set ws.auth open", "get web.passwords", "set web.passwords 12345678",
                           "set web.password=12345678", "get web.enabledx", "set web.status 1", "web.passwordreset",
                           "reset web.password", "getweb.password"}) {
    EXPECT_EQ(WebCommand::None, parseWebCommand(text).cmd) << text;
  }
}

static void expectPassword(const string& password) {
  const string text = "set web.password " + password;
  const WebCommandParsed parsed = parseWebCommand(text.c_str());
  ASSERT_EQ(WebCommand::SetPassword, parsed.cmd) << text;
  EXPECT_EQ(password, parsed.arg);
}

static void expectInvalid(const string& text, const char* reply, WebCommand cmd = WebCommand::InvalidPassword) {
  const WebCommandParsed parsed = parseWebCommand(text.c_str());
  ASSERT_EQ(cmd, parsed.cmd) << text;
  EXPECT_STREQ(reply, parsed.arg) << text;
}

static const char LENGTH[] = "ERR: password must be 8 to 64 bytes";
static const char BLANK[] = "ERR: password must not start or end with a blank";
static const char CONTROL[] = "ERR: password has a control character";

TEST(WebCommands, ThePasswordHasEightToSixtyFourBytes) {
  expectInvalid("set web.password " + string(7, 'x'), LENGTH);
  expectPassword(string(8, 'x'));
  expectPassword(string(64, 'x'));
  expectInvalid("set web.password " + string(65, 'x'), LENGTH);
  expectPassword("\xc3\xa4\xc3\xa4\xc3\xa4\xc3\xa4");   // four characters, eight bytes
}

TEST(WebCommands, ThePasswordKeepsItsCaseAndBlanksInside) {
  expectPassword("Ab  cd  EF");
  const WebCommandParsed parsed = parseWebCommand("SET  Web.Password\tSecret Words");
  EXPECT_EQ(WebCommand::SetPassword, parsed.cmd);
  EXPECT_STREQ("Secret Words", parsed.arg);
}

TEST(WebCommands, APasswordDoesNotStartOrEndWithABlank) {
  for (const char* password : {"password ", " password", "  password  "}) {
    expectInvalid(string("set web.password ") + password, BLANK);
  }
}

TEST(WebCommands, RefusesControlCharactersAnywhere) {
  std::string bytes = "\x7f";
  for (char byte = 1; byte < 0x20; ++byte) bytes += byte;
  for (const char byte : bytes) {
    SCOPED_TRACE((int)byte);
    expectInvalid(string("set web.password secret123") + byte, CONTROL);
    expectInvalid(string("set web.password secret") + byte + "123", CONTROL);
    if (byte != '\t') expectInvalid(string("set web.password ") + byte + "secret123", CONTROL);
  }
  expectInvalid("set web.password \tsecret123", CONTROL);   // one blank or tab separates, the next one does not
  expectInvalid("set web.password secret123\r\n", CONTROL);
  expectPassword("!~ \x80\xff pass");                       // the bytes next to the refused ones, and UTF-8
}

TEST(WebCommands, AnswersWhatIsWrong) {
  for (const char* text : {"set web.password", "set web.password ", "set web.password    "}) {
    expectInvalid(text, "ERR: use set web.password <new password>");
  }
  for (const char* text : {"web.password", "web.password now", "web.password reset now", "web.password resetx"}) {
    expectInvalid(text, "ERR: use web.password reset");
  }
  for (const char* text : {"set web.enabled", "set web.enabled 2", "set web.enabled 10", "set web.enabled onn",
                           "set web.enabled 1 0", "set web.enabled on off"}) {
    expectInvalid(text, "ERR: use 0, 1, on or off", WebCommand::Invalid);
  }
}

TEST(WebCommands, EnablesAndDisables) {
  const WebCommandParsed off = parseWebCommand("set web.enabled 0");
  EXPECT_EQ(WebCommand::SetEnabled, off.cmd);
  EXPECT_FALSE(off.on);
  const WebCommandParsed on = parseWebCommand(" Set  Web.Enabled  1 ");
  EXPECT_EQ(WebCommand::SetEnabled, on.cmd);
  EXPECT_TRUE(on.on);
  EXPECT_EQ(WebCommand::SetEnabled, parseWebCommand("set web.enabled on").cmd);
  EXPECT_TRUE(parseWebCommand("set web.enabled ON").on);
  EXPECT_EQ(WebCommand::SetEnabled, parseWebCommand("set web.enabled off").cmd);
  EXPECT_FALSE(parseWebCommand("set web.enabled off").on);
}

TEST(WebCommands, AMalformedPasswordCommandNeedsPermissionFirst) {
  for (const char* text : {"set web.password", "set web.password short", "set web.password  blank first",
                           "set web.password secret123\n", "web.password", "web.password now"}) {
    for (const CliOrigin origin : ORIGINS) {
      const bool allowed = origin == CliOrigin::Usb || origin == CliOrigin::Ble || origin == CliOrigin::Browser;
      EXPECT_EQ(allowed, webCommandAllowed(parseWebCommand(text).cmd, origin)) << text << " " << (int)origin;
    }
  }
  for (const CliOrigin origin : ORIGINS) {
    EXPECT_TRUE(webCommandAllowed(parseWebCommand("set web.enabled 2").cmd, origin)) << (int)origin;
  }
}

TEST(WebCommands, OnlyThePasswordCommandsAreKeptOutOfLogs) {
  for (const char* text : {"get web.password", "set web.password 12345678", "SET  web.password 1", "web.password reset",
                           "web.password my secret"}) {
    EXPECT_TRUE(isWebPasswordCommand(parseWebCommand(text).cmd)) << text;
  }
  for (const char* text : {"get web.status", "set web.enabled 2", "set web.enabled 0", "ver"}) {
    EXPECT_FALSE(isWebPasswordCommand(parseWebCommand(text).cmd)) << text;
  }
}

// A line that was cut off must not become a password. The command may follow a prefix that handleCommand() takes off.
TEST(WebCommands, FindsThePasswordCommandAnywhereInALine) {
  for (const char* text : {"set web.password 12345678", "xx|set web.password 12345678", "  xx|SET  Web.Password\t1",
                           "web.password", "aweb.password"}) {
    EXPECT_TRUE(mentionsWebPassword(text)) << text;
  }
  for (const char* text : {"", "web.passwor", "set web.enabled 1", "xx|set wifi.pwd 12345678"}) {
    EXPECT_FALSE(mentionsWebPassword(text)) << text;
  }
}

TEST(WebCommands, WhoMayRunWhat) {
  const WebCommand all[] = {WebCommand::None,       WebCommand::GetPassword, WebCommand::SetPassword,
                            WebCommand::ResetPassword, WebCommand::GetEnabled, WebCommand::SetEnabled,
                            WebCommand::GetStatus,  WebCommand::Invalid,     WebCommand::InvalidPassword,
                            WebCommand::GetLogin,   WebCommand::SetLogin};
  for (const WebCommand cmd : all) {
    for (const CliOrigin origin : {CliOrigin::Usb, CliOrigin::Ble, CliOrigin::Tcp, CliOrigin::Browser, CliOrigin::Screen}) {
      const bool local = origin == CliOrigin::Usb || origin == CliOrigin::Ble;
      // A page that is open may set a password, so that a phone is enough. It never reads one.
      const bool page = origin == CliOrigin::Browser && (cmd == WebCommand::SetPassword || cmd == WebCommand::SetLogin ||
                                                         cmd == WebCommand::InvalidPassword);
      const bool guarded = cmd == WebCommand::GetPassword || cmd == WebCommand::SetPassword || cmd == WebCommand::SetLogin ||
                           cmd == WebCommand::ResetPassword || cmd == WebCommand::InvalidPassword;
      EXPECT_EQ(cmd != WebCommand::None && (!guarded || local || page), webCommandAllowed(cmd, origin))
          << (int)cmd << " " << (int)origin;
    }
  }
}

TEST(WebCommands, TurnsTheLoginOnAndOff) {
  EXPECT_EQ(WebCommand::GetLogin, parseWebCommand("get web.login").cmd);
  EXPECT_EQ(WebCommand::SetLogin, parseWebCommand("set web.login 1").cmd);
  EXPECT_TRUE(parseWebCommand("set web.login on").on);
  EXPECT_EQ(WebCommand::SetLogin, parseWebCommand("set web.login off").cmd);
  EXPECT_FALSE(parseWebCommand("set web.login 0").on);
  expectInvalid("set web.login", "ERR: use 0, 1, on or off", WebCommand::Invalid);
  expectInvalid("set web.login 2", "ERR: use 0, 1, on or off", WebCommand::Invalid);
  EXPECT_FALSE(isWebPasswordCommand(WebCommand::SetLogin));
}

TEST(WebPasswordNotice, RepeatsOnceAfterAWhile) {
  WebPasswordNotice notice;
  EXPECT_FALSE(notice.due(1000000, true));   // nothing was shown
  const uint32_t shown = 0xFFFFFF00u;        // the clock wraps
  notice.shown(shown);
  EXPECT_FALSE(notice.due(shown, true));
  EXPECT_FALSE(notice.due(shown + WebPasswordNotice::RepeatMillis - 1, true));
  EXPECT_TRUE(notice.due(shown + WebPasswordNotice::RepeatMillis, true));
  EXPECT_FALSE(notice.due(shown + WebPasswordNotice::RepeatMillis, true));
}

TEST(WebPasswordNotice, NeverBetweenTheFramesOfAnApp) {
  WebPasswordNotice notice;
  notice.shown(0);
  EXPECT_FALSE(notice.due(WebPasswordNotice::RepeatMillis, false));
  EXPECT_FALSE(notice.due(10 * WebPasswordNotice::RepeatMillis, false));
}

TEST(WebPasswordNotice, NotAfterALoginOrANewPassword) {
  WebPasswordNotice notice;
  notice.shown(0);
  notice.cancel();
  EXPECT_FALSE(notice.due(WebPasswordNotice::RepeatMillis, true));
}

int main(int argc, char** argv) {
  ::testing::InitGoogleTest(&argc, argv);
  return RUN_ALL_TESTS();
}
