#include <gtest/gtest.h>
#include <fstream>
#include <regex>
#include <sstream>
#include <string>
#include <vector>

// CompanionClientHook.cpp needs the whole companion, so it is not compiled here. These tests read its
// source, to see that no field and no hook gets lost. The paths are from the project folder.

typedef std::vector<std::string> Lines;

// The file without comments, and with one space for each run of white space.
static std::string readSource(const char* path) {
  std::ifstream file(path);
  EXPECT_TRUE(file.is_open()) << "cannot read " << path;
  std::stringstream s;
  s << file.rdbuf();
  std::string text = std::regex_replace(s.str(), std::regex("//[^\n]*"), "");
  return std::regex_replace(text, std::regex("\\s+"), " ");
}

// What stands between the braces after `head`.
static std::string bodyOf(const std::string& source, const std::string& head) {
  size_t at = source.find(head);
  if (at == std::string::npos) return "";
  size_t open = source.find('{', at), end = open;
  for (int depth = 0; end < source.size(); end++) {
    if (source[end] == '{') depth++;
    if (source[end] == '}' && --depth == 0) break;
  }
  return source.substr(open + 1, end - open - 1);
}

static std::string missing(const std::string& body, const Lines& lines) {
  std::string r;
  for (const std::string& l : lines) if (body.find(l) == std::string::npos) r += l + "\n";
  return r;
}

static const char* HOOK = "examples/companion_radio/CompanionClientHook.cpp";
static const char* CLIENTS = "examples/companion_radio/CompanionClients.h";
static const char* MESH = "examples/companion_radio/MyMesh.cpp";

TEST(CompanionHook, LoadPutsEveryFieldInTheCompanion) {
  EXPECT_EQ("", missing(bodyOf(readSource(HOOK), "void load("), {
    "mesh.clearPendingReqs();",
    "mesh.app_target_ver = s.app_ver;",
    "mesh._iter = ContactsIterator(MAX_ANON_CONTACTS + s.list_steps);",
    "mesh._iter_started = s.listing;",
    "mesh._iter_filter_since = s.list_since;",
    "mesh._most_recent_lastmod = s.list_lastmod;",
    "mesh.sign_data = s.sign_data;",
    "mesh.sign_data_len = s.sign_len;",
    "memcpy(mesh.send_scope.key, s.scope, sizeof(mesh.send_scope.key));",
    "mesh.send_unscoped = s.unscoped;",
    "mesh.send_path_hash = s.path_hash;",
    "mesh.rx_log_wants = s.rx_log;",
  }));
}

TEST(CompanionHook, StoreTakesEveryFieldOutAgain) {
  EXPECT_EQ("", missing(bodyOf(readSource(HOOK), "void store("), {
    "s.app_ver = mesh.app_target_ver;",
    "s.listing = mesh._iter_started;",
    "s.list_since = mesh._iter_filter_since;",
    "s.list_lastmod = mesh._most_recent_lastmod;",
    "s.sign_data = mesh.sign_data;",
    "s.sign_len = mesh.sign_data_len;",
    "memcpy(s.scope, mesh.send_scope.key, sizeof(s.scope));",
    "s.unscoped = mesh.send_unscoped;",
    "s.path_hash = mesh.send_path_hash;",
    "s.rx_log = mesh.rx_log_wants;",
  }));
}

// A new field of a client has to be in both.
TEST(CompanionHook, NoFieldOfAClientIsForgotten) {
  const std::string hook = readSource(HOOK), state = bodyOf(readSource(CLIENTS), "struct CompanionClientState");
  const std::string load = bodyOf(hook, "void load("), store = bodyOf(hook, "void store(");
  const std::regex field("(\\w+)(\\[\\w+\\])?;");
  int fields = 0;
  for (std::sregex_iterator i(state.begin(), state.end(), field), end; i != end; ++i, fields++) {
    const std::regex used("\\bs\\." + (*i)[1].str() + "\\b");
    EXPECT_TRUE(std::regex_search(load, used)) << (*i)[1] << " is not in load()";
    EXPECT_TRUE((*i)[1] == "list_steps" || std::regex_search(store, used)) << (*i)[1] << " is not in store()";
  }
  EXPECT_EQ(11, fields);
}

// The list goes on where startContactsIterator() of the companion begins.
TEST(CompanionHook, ContactListStartsAsInTheCompanion) {
  const std::string source = readSource("src/helpers/BaseChatMesh.cpp");
  EXPECT_NE(std::string::npos, bodyOf(source, "BaseChatMesh::startContactsIterator()").find("ContactsIterator(MAX_ANON_CONTACTS)"));
}

TEST(CompanionHook, HooksAreInTheirPlaces) {
  const std::string source = readSource(MESH);
  EXPECT_EQ(0u, bodyOf(source, "void MyMesh::checkSerialInterface()").find(" if (dmcServeClients()) return;"));
  EXPECT_EQ(0u, bodyOf(source, "void MyMesh::addToOfflineQueue(").find(" if (dmcStoreMessage(frame, len)) return;"));
  EXPECT_EQ(0u, bodyOf(source, "int MyMesh::getFromOfflineQueue(").find(" #ifdef DMC_COMPANION_CLIENTS return dmcTakeMessage(frame);"));
  EXPECT_EQ(0u, bodyOf(source, "bool MyMesh::onContactPathRecv(").find(" dmcMatchDiscovery(extra_type, extra, extra_len);"));

  // after the tag was read, before anything looks at a pending request
  const std::string response = bodyOf(source, "void MyMesh::onContactResponse(");
  const size_t hook = response.find("memcpy(&tag, data, 4); dmcMatchResponse(contact, tag, len);");
  EXPECT_NE(std::string::npos, hook);
  EXPECT_LT(hook, response.find("pending_"));
}

// Each flood of the companion asks for the size of the client that is served.
TEST(CompanionHook, EveryFloodUsesThePathHashSizeOfTheClient) {
  const std::string source = readSource(MESH);
  EXPECT_EQ(std::string::npos, source.find("path_hash_mode + 1"));
  int floods = 0, sized = 0;
  for (size_t at = 0; (at = source.find(" sendFlood(", at)) != std::string::npos; at++) {
    floods++;
    const std::string call = source.substr(at, source.find(';', at) - at);
    if (call.find("dmcPathHashSize())") != std::string::npos) sized++;
  }
  EXPECT_EQ(4, floods);
  EXPECT_EQ(floods, sized);
  EXPECT_NE(std::string::npos, source.find("} else if (dmcSetPathHash(len)) {"));

  // only in RAM, and only for sub command 1
  const std::string set = bodyOf(readSource(HOOK), "bool MyMesh::dmcSetPathHash(");
  EXPECT_NE(std::string::npos, set.find("if (len < 3 || cmd_frame[0] != 61 || cmd_frame[1] != 1) return false;"));
  EXPECT_EQ(std::string::npos, set.find("refs"));
}

// Every pending request of the companion is decided by the layer.
TEST(CompanionHook, AnswersSetEveryPendingRequest) {
  const std::string hook = readSource(HOOK);
  EXPECT_EQ("", missing(bodyOf(hook, "void MyMesh::dmcMatchResponse("), {
    "pending_login = pending.login;", "pending_status = pending.status;",
    "pending_telemetry = pending.telemetry;", "pending_req = pending.req;",
  }));
  EXPECT_EQ("", missing(bodyOf(hook, "void MyMesh::dmcMatchDiscovery("), { "pending_discovery = " }));

  const std::string clear = bodyOf(readSource("examples/companion_radio/MyMesh.h"), "void clearPendingReqs()");
  int pending = 0;
  for (size_t at = 0; (at = clear.find("pending_", at)) != std::string::npos; at++) pending++;
  EXPECT_EQ(5, pending) << "a new kind of request: the layer has to know who asked";
}

int main(int argc, char** argv) {
  ::testing::InitGoogleTest(&argc, argv);
  return RUN_ALL_TESTS();
}
