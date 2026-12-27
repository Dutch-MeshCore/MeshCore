#include <gtest/gtest.h>
#include <list>
#include <string>
#include "helpers/WebConfigRequest.h"

using namespace WebConfigRequest;

struct Header {
  std::string n, v;
  const std::string& name() const { return n; }
  const std::string& value() const { return v; }
};
using Headers = std::list<Header>;

static Outcome get(const char* host, const char* path) { return check(Headers{{"Host", host}}, true, path); }
static Outcome post(const char* host, const char* origin) {
  Headers h{{"Host", host}};
  if (origin) h.push_back({"origin", origin});
  return check(h, false, "/api/config");
}

static const char* LOCAL[] = {
  "192.168.4.1", "192.168.1.42", "203.0.113.5:8080", "[2001:db8:42::1]", "[fe80::1]:80", "localhost:8080",
  "meshcore-node-a1b2c3", "MeshCore-Node-A1B2C3.LAN", "node.local", "node.local.", "node.home", "node.home.arpa",
  "node.internal", "node.localdomain", "node.fritz.box", "my_node.lan:8080"};
static const char* OTHER[] = {
  "", "example.com", "node.lan.example.com", "192.168.1.42.example.com", "192.168.1.256", "1.2.3", "notfritz.box",
  ".lan", "node.lan:", "node.lan:80a", "node.lan:123456", "node.lan/x", "user@node.lan", "[::1", "[]", "[::1]x"};

TEST(WebConfigRequest, EveryLocalNameWorks) {
  for (const char* h : LOCAL) {
    EXPECT_EQ(Outcome::Allow, get(h, "/")) << h;
    EXPECT_EQ(Outcome::Allow, get(h, "/api/status")) << h;
    EXPECT_EQ(Outcome::Allow, post(h, (std::string("http://") + h).c_str())) << h;
    EXPECT_EQ(Outcome::Allow, post(h, (std::string("https://") + h).c_str())) << h;
  }
}
TEST(WebConfigRequest, OtherNamesGoToTheAddressAndGetNoApi) {
  for (const char* h : OTHER) {
    EXPECT_EQ(Outcome::RedirectHome, get(h, "/")) << h;
    EXPECT_EQ(Outcome::WrongHost, get(h, "/api/status")) << h;
    EXPECT_EQ(Outcome::WrongHost, post(h, nullptr)) << h;
  }
  EXPECT_EQ(Outcome::WrongHost, check(Headers{{"Host", "example.com"}}, false, "/"));
}
// The handler for unknown paths answers these, as before.
TEST(WebConfigRequest, CaptivePortalChecksPass) {
  EXPECT_EQ(Outcome::Allow, get("connectivitycheck.gstatic.com", "/generate_204"));
  EXPECT_EQ(Outcome::Allow, get("captive.apple.com", "/hotspot-detect.html"));
  EXPECT_EQ(Outcome::Allow, get("www.msftconnecttest.com", "/connecttest.txt"));
  EXPECT_EQ(Outcome::RedirectHome, get("neverssl.com", "/"));
}
// The library gives the route "/" every path that starts with "//" too.
TEST(WebConfigRequest, DoubleSlashIsThePage) {
  for (const char* p : {"//", "//x", "//api/status"}) {
    EXPECT_EQ(Outcome::RedirectHome, get("example.com", p)) << p;
    EXPECT_EQ(Outcome::WrongHost, check(Headers{{"Host", "example.com"}}, false, p)) << p;
    EXPECT_EQ(Outcome::Allow, get("192.168.1.42", p)) << p;
    EXPECT_EQ(Outcome::Allow, get("node.lan", p)) << p;
  }
}
TEST(WebConfigRequest, ScriptsWithoutOriginWork) {
  EXPECT_EQ(Outcome::Allow, post("192.168.1.42", nullptr));
}
TEST(WebConfigRequest, OriginMustBeTheSameAddressAndPort) {
  EXPECT_EQ(Outcome::Allow, post("Node.lan", "http://node.LAN"));
  for (const char* o : {"http://example.com", "null", "", "http://192.168.1.4", "http://192.168.1.42:81",
                        "http://192.168.1.42.example.com", "http://192.168.1.42/", "192.168.1.42", "ftp://192.168.1.42"}) {
    EXPECT_EQ(Outcome::WrongOrigin, post("192.168.1.42", o)) << o;
  }
  Headers get_with_origin{{"Host", "192.168.1.42"}, {"Origin", "http://example.com"}};
  EXPECT_EQ(Outcome::Allow, check(get_with_origin, true, "/api/status"));
}
TEST(WebConfigRequest, MissingOrDoubleHeaders) {
  EXPECT_EQ(Outcome::RedirectHome, check(Headers{}, true, "/"));
  EXPECT_EQ(Outcome::WrongHost, check(Headers{}, true, "/api/status"));
  EXPECT_EQ(Outcome::WrongHost, check(Headers{{"Host", "node.lan"}, {"host", "node.lan"}}, true, "/api/status"));
  EXPECT_EQ(Outcome::WrongOrigin,
            check(Headers{{"Host", "node.lan"}, {"Origin", "http://node.lan"}, {"Origin", "http://node.lan"}}, false,
                  "/api/config"));
}

int main(int argc, char** argv) {
  ::testing::InitGoogleTest(&argc, argv);
  return RUN_ALL_TESTS();
}
