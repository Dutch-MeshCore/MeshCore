#include <gtest/gtest.h>
#include <string>
#include <vector>
#include "helpers/esp32/WebSocketHandshake.h"

using V = WsVerdict;

static const char TICKET[] = "0123456789abcdef0123456789abcdef";
static const char KEY[] = "dGhlIHNhbXBsZSBub25jZQ==";

// Request texts written after what each client sends.
static const std::string CHROME =
  "GET /companion?t=0123456789abcdef0123456789abcdef HTTP/1.1\r\n"
  "Host: 192.168.1.50:8765\r\n"
  "Connection: Upgrade\r\n"
  "Pragma: no-cache\r\n"
  "Cache-Control: no-cache\r\n"
  "User-Agent: Mozilla/5.0 (Windows NT 10.0; Win64; x64) AppleWebKit/537.36 (KHTML, like Gecko) Chrome/143.0.0.0 Safari/537.36\r\n"
  "Upgrade: websocket\r\n"
  "Origin: http://192.168.1.50\r\n"
  "Sec-WebSocket-Version: 13\r\n"
  "Accept-Encoding: gzip, deflate\r\n"
  "Accept-Language: en-US,en;q=0.9\r\n"
  "Sec-WebSocket-Key: dGhlIHNhbXBsZSBub25jZQ==\r\n"
  "Sec-WebSocket-Extensions: permessage-deflate; client_max_window_bits\r\n"
  "Sec-WebSocket-Protocol: meshcore-companion-v1\r\n"
  "\r\n";

static const std::string FIREFOX =
  "GET /companion?t=0123456789abcdef0123456789abcdef HTTP/1.1\r\n"
  "Host: 192.168.1.50:8765\r\n"
  "User-Agent: Mozilla/5.0 (Windows NT 10.0; Win64; x64; rv:146.0) Gecko/20100101 Firefox/146.0\r\n"
  "Accept: */*\r\n"
  "Accept-Language: en-US,en;q=0.5\r\n"
  "Accept-Encoding: gzip, deflate\r\n"
  "Sec-WebSocket-Version: 13\r\n"
  "Origin: http://192.168.1.50\r\n"
  "Sec-WebSocket-Protocol: meshcore-companion-v1\r\n"
  "Sec-WebSocket-Extensions: permessage-deflate\r\n"
  "Sec-WebSocket-Key: dGhlIHNhbXBsZSBub25jZQ==\r\n"
  "Connection: keep-alive, Upgrade\r\n"
  "Pragma: no-cache\r\n"
  "Cache-Control: no-cache\r\n"
  "Upgrade: websocket\r\n"
  "\r\n";

// Home Assistant connects with aiohttp: no Origin, no protocol.
static const std::string HOME_ASSISTANT =
  "GET / HTTP/1.1\r\n"
  "Host: 192.168.1.50:8765\r\n"
  "Upgrade: websocket\r\n"
  "Connection: Upgrade\r\n"
  "Sec-WebSocket-Version: 13\r\n"
  "Sec-WebSocket-Key: dGhlIHNhbXBsZSBub25jZQ==\r\n"
  "Accept: */*\r\n"
  "Accept-Encoding: gzip, deflate\r\n"
  "User-Agent: Python/3.13 aiohttp/3.13.0\r\n"
  "\r\n";

static const std::string PLAIN_GET =
  "GET / HTTP/1.1\r\n"
  "Host: 192.168.1.50:8765\r\n"
  "User-Agent: Mozilla/5.0\r\n"
  "Accept: text/html\r\n"
  "\r\n";

static std::string replaced(std::string text, const std::string& from, const std::string& to) {
  const size_t at = text.find(from);
  EXPECT_NE(std::string::npos, at) << from;
  if (at != std::string::npos) text.replace(at, from.size(), to);
  return text;
}

static std::string without(const std::string& text, const std::string& line) {
  return replaced(text, line + "\r\n", "");
}

static std::string withLine(const std::string& text, const std::string& line) {
  return replaced(text, "\r\n\r\n", "\r\n" + line + "\r\n\r\n");
}

static WsRequest parse(const std::string& text) {
  // An exact-size buffer, without a terminator.
  std::vector<char> buf(text.begin(), text.end());
  WsRequest r;
  wsParseRequest(buf.data(), buf.size(), r);
  return r;
}

static void expectVerdict(const std::string& text, bool require_ticket, bool web_build, bool gate, V verdict,
                          int gate_calls) {
  SCOPED_TRACE(std::string("require_ticket=") + (require_ticket ? "1" : "0") +
               " web_build=" + (web_build ? "1" : "0") + "\n" + text);
  int calls = 0;
  const V got = wsDecide(parse(text), require_ticket, web_build, [&]() {
    ++calls;
    return gate;
  });
  EXPECT_EQ(static_cast<int>(verdict), static_cast<int>(got));
  EXPECT_EQ(gate_calls, calls);
}

// The same verdict with and without require_ticket.
static void expectBoth(const std::string& text, bool gate, V verdict, int gate_calls) {
  expectVerdict(text, false, true, gate, verdict, gate_calls);
  expectVerdict(text, true, true, gate, verdict, gate_calls);
}

// An upgrade that does not offer the browser protocol.
static void expectLegacyClient(const std::string& text) {
  expectVerdict(text, false, true, true, V::Legacy, 0);
  expectVerdict(text, true, true, true, V::Unauthorized, 0);
}

TEST(WsParse, ReadsTheBrowserRequests) {
  for (const std::string& text : {CHROME, FIREFOX}) {
    const WsRequest r = parse(text);
    EXPECT_TRUE(r.complete);
    EXPECT_TRUE(r.valid);
    EXPECT_TRUE(r.upgrade);
    EXPECT_TRUE(r.offers_browser);
    EXPECT_TRUE(r.exact_protocol);
    EXPECT_STREQ(KEY, r.key);
    EXPECT_STREQ("13", r.version);
    EXPECT_STREQ("192.168.1.50:8765", r.host);
    EXPECT_STREQ("http://192.168.1.50", r.origin);
    EXPECT_STREQ(TICKET, r.ticket);
  }
}

TEST(WsParse, ReadsTheHomeAssistantRequest) {
  const WsRequest r = parse(HOME_ASSISTANT);
  EXPECT_TRUE(r.complete);
  EXPECT_TRUE(r.valid);
  EXPECT_TRUE(r.upgrade);
  EXPECT_FALSE(r.offers_browser);
  EXPECT_FALSE(r.exact_protocol);
  EXPECT_STREQ(KEY, r.key);
  EXPECT_STREQ("", r.origin);
  EXPECT_STREQ("", r.ticket);
}

TEST(WsDecide, PlainGetGetsTheInfoPage) {
  expectBoth(PLAIN_GET, true, V::InfoPage, 0);
  expectVerdict(PLAIN_GET, false, false, true, V::InfoPage, 0);
  expectVerdict(PLAIN_GET, true, false, true, V::InfoPage, 0);
}

TEST(WsDecide, UpgradeWithoutProtocolIsLegacyUnlessATicketIsRequired) {
  expectLegacyClient(HOME_ASSISTANT);
  expectLegacyClient(without(CHROME, "Sec-WebSocket-Protocol: meshcore-companion-v1"));
}

TEST(WsDecide, UpgradeWithAnUnknownProtocolIsLegacyUnlessATicketIsRequired) {
  expectLegacyClient(withLine(HOME_ASSISTANT, "Sec-WebSocket-Protocol: chat"));
}

TEST(WsDecide, ARightBrowserRequestIsBrowser) {
  expectBoth(CHROME, true, V::Browser, 1);
  expectBoth(FIREFOX, true, V::Browser, 1);
}

TEST(WsDecide, TheGateCanSayNo) {
  expectBoth(CHROME, false, V::Unauthorized, 1);
  expectBoth(FIREFOX, false, V::Unauthorized, 1);
}

TEST(WsDecide, AMissingOrWrongPartDoesNotReachTheGate) {
  const std::string path = std::string("/companion?t=") + TICKET;
  const std::string cases[] = {
    without(CHROME, "Origin: http://192.168.1.50"),
    without(CHROME, "Host: 192.168.1.50:8765"),
    without(CHROME, "Sec-WebSocket-Version: 13"),
    replaced(CHROME, "Version: 13", "Version: 8"),
    replaced(CHROME, path, "/companion"),
    replaced(CHROME, path, "/"),
    replaced(CHROME, "/companion?", "/other?"),
    replaced(CHROME, "/companion?", "/Companion?"),
    replaced(CHROME, path, path.substr(0, path.size() - 1)),
    replaced(CHROME, path, path + "0"),
    replaced(CHROME, path, path + "&x=1"),
    replaced(CHROME, path, path.substr(0, path.size() - 1) + "g"),
    replaced(CHROME, "GET ", "POST "),
    replaced(CHROME, "HTTP/1.1", "HTTP/1.0"),
    replaced(CHROME, "GET ", "GET  "),
  };
  for (const std::string& text : cases) expectBoth(text, true, V::Unauthorized, 0);
}

TEST(WsDecide, AnyOtherProtocolOfferIsRefused) {
  const std::string line = "Sec-WebSocket-Protocol: meshcore-companion-v1";
  const std::string cases[] = {
    replaced(CHROME, line, line + ", chat"),
    replaced(CHROME, line, "Sec-WebSocket-Protocol: chat, meshcore-companion-v1"),
    replaced(CHROME, line, line + "x"),
    replaced(CHROME, line, line + "\r\n" + line),
    replaced(CHROME, line, line + "\r\nSec-WebSocket-Protocol: chat"),
    replaced(CHROME, line, "Sec-WebSocket-Protocol: chat\r\n" + line),
    replaced(CHROME, line, line + "\r\n , chat"),
    replaced(CHROME, line, "Sec-WebSocket-Protocol: chat,\r\n\tmeshcore-companion-v1"),
    replaced(CHROME, line, line + std::string("\0x", 2)),
  };
  for (const std::string& text : cases) {
    expectBoth(text, true, V::Unauthorized, 0);
    EXPECT_TRUE(parse(text).offers_browser) << text;
    EXPECT_FALSE(parse(text).exact_protocol && parse(text).valid) << text;
  }
}

TEST(WsDecide, ABuildWithoutTheWebClientDecidesAsBefore) {
  for (const std::string& text : {CHROME, FIREFOX, HOME_ASSISTANT, replaced(CHROME, "Version: 13", "Version: 8"),
                                  withLine(CHROME, "Host: other")}) {
    expectVerdict(text, false, false, true, V::Legacy, 0);
    expectVerdict(text, true, false, true, V::Legacy, 0);
  }
}

TEST(WsDecide, AnOddUpgradeWithoutTheBrowserProtocolIsStillAClient) {
  const std::string cases[] = {
    replaced(HOME_ASSISTANT, "GET ", "POST "),
    replaced(HOME_ASSISTANT, "HTTP/1.1", "HTTP/1.0"),
    replaced(HOME_ASSISTANT, "Version: 13", "Version: 8"),
    withLine(HOME_ASSISTANT, "Host: other"),
    "nonsense\r\nSec-WebSocket-Key: k\r\n\r\n",
  };
  // Odd requests must not be a way around require_ticket.
  for (const std::string& text : cases) expectLegacyClient(text);
}

TEST(WsParse, TakesHeaderNamesInAnyCaseAndSkipsSpaces) {
  std::string text = replaced(CHROME, "Host: ", "hOsT:\t \t");
  text = replaced(text, "Origin: ", "ORIGIN:");
  text = replaced(text, "Sec-WebSocket-Version: ", "sec-websocket-version:    ");
  text = replaced(text, "Sec-WebSocket-Key: ", "SEC-WEBSOCKET-KEY:\t\t");
  text = replaced(text, "Sec-WebSocket-Protocol: ", "sec-WebSocket-protocol:  ");
  text = replaced(text, "companion-v1\r\n", "companion-v1 \t\r\n");
  expectBoth(text, true, V::Browser, 1);
  const WsRequest r = parse(text);
  EXPECT_STREQ(KEY, r.key);
  EXPECT_STREQ("192.168.1.50:8765", r.host);
}

TEST(WsParse, MatchesOnlyAWholeHeaderNameAtTheStartOfALine) {
  const std::string key = std::string("Sec-WebSocket-Key: ") + KEY;
  for (const std::string& line : {"X-" + key, " " + key, "X-Note: " + key, replaced(key, "Key:", "Key2:"),
                                  replaced(key, "Key:", "Key :"), replaced(key, "Key:", "Ke:")}) {
    const std::string text = replaced(HOME_ASSISTANT, key, line);
    EXPECT_FALSE(parse(text).upgrade) << line;
    expectBoth(text, true, V::InfoPage, 0);
  }
  const std::string text = withLine(PLAIN_GET, "X-Note: Sec-WebSocket-Protocol: meshcore-companion-v1");
  EXPECT_FALSE(parse(text).offers_browser);
}

TEST(WsParse, AKeyHas1To128Characters) {
  EXPECT_TRUE(parse(replaced(HOME_ASSISTANT, KEY, "k")).upgrade);
  const std::string longest(128, 'k');
  EXPECT_STREQ(longest.c_str(), parse(replaced(HOME_ASSISTANT, KEY, longest)).key);
  for (const std::string& key : {std::string(), std::string("  "), longest + "k"}) {
    const WsRequest r = parse(replaced(HOME_ASSISTANT, KEY, key));
    EXPECT_FALSE(r.upgrade);
    EXPECT_STREQ("", r.key);
  }
  // Only the first key header counts, as before.
  EXPECT_FALSE(parse(replaced(HOME_ASSISTANT, KEY, "\r\nSec-WebSocket-Key: k")).upgrade);
  EXPECT_STREQ(KEY, parse(withLine(HOME_ASSISTANT, "Sec-WebSocket-Key: k")).key);
}

TEST(WsParse, AKeyEndsAtTheFirstNulOrCarriageReturn) {
  const std::string with_nul("abc \0def", 8);
  for (const std::string& key : {with_nul, std::string("abc\rdef"), std::string("abc\r\rdef")}) {
    const std::string text = replaced(HOME_ASSISTANT, KEY, key);
    EXPECT_STREQ("abc", parse(text).key);
    expectLegacyClient(text);
  }
  for (const std::string& key : {std::string("\0abc", 4), std::string("\rabc")}) {
    EXPECT_FALSE(parse(replaced(HOME_ASSISTANT, KEY, key)).upgrade);
  }
  // Only the part before it has to fit.
  const std::string longest(128, 'k');
  EXPECT_STREQ(longest.c_str(), parse(replaced(HOME_ASSISTANT, KEY, longest + "\rk")).key);
}

TEST(WsParse, AProtocolHeaderWithBlanksBeforeTheColonIsNotValid) {
  const std::string name = "Sec-WebSocket-Protocol:";
  for (const std::string& odd : {std::string("Sec-WebSocket-Protocol :"), std::string("Sec-WebSocket-Protocol \t:")}) {
    const std::string text = replaced(CHROME, name, odd);
    const WsRequest r = parse(text);
    EXPECT_FALSE(r.valid);
    EXPECT_TRUE(r.offers_browser);
    EXPECT_FALSE(r.exact_protocol);
    expectBoth(text, true, V::Unauthorized, 0);
    // Also next to a right one, and with the protocol on a folded line.
    expectBoth(withLine(CHROME, odd + " chat"), true, V::Unauthorized, 0);
    expectBoth(withLine(HOME_ASSISTANT, odd + " chat,\r\n meshcore-companion-v1"), true, V::Unauthorized, 0);
    // Any other protocol is accepted as before.
    EXPECT_FALSE(parse(withLine(HOME_ASSISTANT, odd + " chat")).offers_browser);
    expectLegacyClient(withLine(HOME_ASSISTANT, odd + " chat"));
  }
}

TEST(WsParse, AValueThatDoesNotFitCountsAsMissing) {
  const std::string host(63, 'h');
  EXPECT_STREQ(host.c_str(), parse(replaced(CHROME, "192.168.1.50:8765", host)).host);
  EXPECT_STREQ("", parse(replaced(CHROME, "192.168.1.50:8765", host + "h")).host);
  const std::string origin(79, 'o');
  EXPECT_STREQ(origin.c_str(), parse(replaced(CHROME, "http://192.168.1.50", origin)).origin);
  EXPECT_STREQ("", parse(replaced(CHROME, "http://192.168.1.50", origin + "o")).origin);
  EXPECT_STREQ("", parse(replaced(CHROME, "Version: 13", "Version: 1300")).version);
  // A NUL would cut the string that is checked later.
  EXPECT_STREQ("", parse(replaced(CHROME, "http://192.168.1.50", std::string("http://a\0b", 10))).origin);
}

TEST(WsParse, ARepeatedUniqueHeaderIsNotValid) {
  for (const std::string& line : {std::string("Host: 192.168.1.50:8765"), std::string("Origin: http://192.168.1.50"),
                                  std::string("Sec-WebSocket-Version: 13"),
                                  std::string("sec-websocket-key: k")}) {
    const std::string text = withLine(CHROME, line);
    EXPECT_FALSE(parse(text).valid) << line;
    expectBoth(text, true, V::Unauthorized, 0);
  }
  EXPECT_TRUE(parse(withLine(CHROME, "Accept: */*\r\nAccept: */*")).valid);
}

TEST(WsParse, ACutRequestIsNeverComplete) {
  for (size_t len = 0; len < CHROME.size(); ++len) {
    // The rest of the request follows in memory: reading past len would find the empty line.
    WsRequest r;
    wsParseRequest(CHROME.data(), len, r);
    EXPECT_FALSE(r.complete) << len;
    EXPECT_FALSE(r.upgrade) << len;
    EXPECT_FALSE(r.offers_browser) << len;

    const std::string cut = CHROME.substr(0, len);
    EXPECT_FALSE(parse(cut).complete) << len;
    expectBoth(cut, true, V::InfoPage, 0);
  }
  EXPECT_TRUE(parse(CHROME).complete);
}

TEST(WsParse, IgnoresWhatFollowsTheEmptyLine) {
  expectBoth(PLAIN_GET + "Sec-WebSocket-Key: k\r\n\r\n", true, V::InfoPage, 0);
}

TEST(WsParse, ReadsTheLongestRequest) {
  // The server's buffer holds 1535 bytes and a terminator.
  const std::string pad = "Cookie: ";
  const std::string text =
    replaced(CHROME, "Host:", pad + std::string(1535 - CHROME.size() - pad.size() - 2, 'c') + "\r\nHost:");
  ASSERT_EQ(1535u, text.size());
  EXPECT_TRUE(parse(text).complete);
  expectBoth(text, true, V::Browser, 1);
}

int main(int argc, char** argv) {
  ::testing::InitGoogleTest(&argc, argv);
  return RUN_ALL_TESTS();
}
