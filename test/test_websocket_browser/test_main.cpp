#include <gtest/gtest.h>
#include <string>
#include <vector>
#include "helpers/esp32/WebSocketFrames.h"
#include "helpers/esp32/WebSocketSendQueue.h"
#include "helpers/esp32/WebSocketSlots.h"

using Bytes = std::vector<uint8_t>;
using Reader = WsBrowserReader<176>;
using Queue = WsSendQueue<8, 176>;
using E = WsEvent;
using P = WsPush;

// First header bytes: FIN bit and opcode.
static const uint8_t FIN = 0x80, CONT = 0x0, TEXT = 0x1, BINARY = 0x2, CLOSE = 0x8, PING = 0x9, PONG = 0xA;

static Bytes pattern(size_t n, uint8_t seed = 1) {
  Bytes out(n);
  for (size_t i = 0; i < n; ++i) out[i] = static_cast<uint8_t>(seed + i * 7);
  return out;
}

static Bytes join(std::initializer_list<Bytes> parts) {
  Bytes out;
  for (const Bytes& p : parts) out.insert(out.end(), p.begin(), p.end());
  return out;
}

// A frame as a browser sends it. `bits` forces the length field: 7, 16 or 64 (0: shortest).
static Bytes client(uint8_t first, const Bytes& payload, int bits = 0, bool masked = true) {
  const uint8_t mask[4] = {0x37, 0xfa, 0x21, 0x3d};
  const uint8_t mask_bit = masked ? 0x80 : 0;
  const size_t n = payload.size();
  if (!bits) bits = n < 126 ? 7 : (n <= 0xFFFF ? 16 : 64);
  Bytes out = {first};
  if (bits == 7) {
    out.push_back(mask_bit | static_cast<uint8_t>(n));
  } else {
    out.push_back(mask_bit | (bits == 16 ? 126 : 127));
    for (int shift = bits - 8; shift >= 0; shift -= 8) {
      out.push_back(static_cast<uint8_t>(static_cast<uint64_t>(n) >> shift));
    }
  }
  if (masked) out.insert(out.end(), mask, mask + 4);
  for (size_t i = 0; i < n; ++i) out.push_back(masked ? payload[i] ^ mask[i & 3] : payload[i]);
  return out;
}

static Bytes closeFrame(uint16_t code, const std::string& reason = "") {
  Bytes payload = {static_cast<uint8_t>(code >> 8), static_cast<uint8_t>(code & 0xFF)};
  payload.insert(payload.end(), reason.begin(), reason.end());
  return client(FIN | CLOSE, payload);
}

// --- reader ---

struct Seen {
  E event;
  Bytes data;    // Frame and Ping
  uint16_t code; // Fail and Closed
  bool operator==(const Seen& o) const { return event == o.event && data == o.data && code == o.code; }
};

static void PrintTo(const Seen& s, std::ostream* os) {
  *os << "{event " << static_cast<int>(s.event) << ", " << s.data.size() << " bytes, code " << s.code << "}";
}

static Seen frameOf(const Bytes& data) { return {E::Frame, data, 0}; }
static Seen pingOf(const Bytes& data) { return {E::Ping, data, 0}; }
static Seen closedWith(uint16_t code) { return {E::Closed, {}, code}; }
static Seen failWith(uint16_t code) { return {E::Fail, {}, code}; }

static void feed(Reader& reader, const Bytes& in, size_t from, size_t to, std::vector<Seen>& seen) {
  for (size_t i = from; i < to; ++i) {
    const E event = reader.feed(in[i]);
    if (event == E::None) continue;
    Seen s = {event, {}, 0};
    if (event == E::Frame || event == E::Ping) s.data.assign(reader.data(), reader.data() + reader.len());
    if (event == E::Fail || event == E::Closed) s.code = reader.closeCode();
    seen.push_back(s);
  }
}

// Gives the input in two pieces, cut at every byte.
static void expectEvents(const Bytes& in, const std::vector<Seen>& want) {
  for (size_t cut = 0; cut <= in.size(); ++cut) {
    Reader reader;
    std::vector<Seen> seen;
    feed(reader, in, 0, cut, seen);
    ASSERT_LE(seen.size(), want.size()) << "cut " << cut;
    for (size_t i = 0; i < seen.size(); ++i) ASSERT_EQ(want[i], seen[i]) << "cut " << cut;
    feed(reader, in, cut, in.size(), seen);
    ASSERT_EQ(want, seen) << "cut " << cut;
  }
}

// The index of the byte that gave the first event, or -1.
static int firstEventAt(Reader& reader, const Bytes& in) {
  for (size_t i = 0; i < in.size(); ++i) {
    if (reader.feed(in[i]) != E::None) return static_cast<int>(i);
  }
  return -1;
}

TEST(WsReader, ReadsMaskedBinaryFrames) {
  for (size_t n : {1u, 125u, 126u, 176u}) {
    SCOPED_TRACE(n);
    expectEvents(client(FIN | BINARY, pattern(n)), {frameOf(pattern(n))});
  }
}

TEST(WsReader, ReadsFramesOneAfterAnother) {
  expectEvents(join({client(FIN | BINARY, pattern(176)), client(FIN | BINARY, pattern(1, 9)),
                     client(FIN | BINARY, pattern(130, 3))}),
               {frameOf(pattern(176)), frameOf(pattern(1, 9)), frameOf(pattern(130, 3))});
}

TEST(WsReader, AcceptsAShortLengthInSixteenBits) {
  expectEvents(client(FIN | BINARY, pattern(5), 16), {frameOf(pattern(5))});
}

TEST(WsReader, RefusesATooLongFrameAtTheLength) {
  const Bytes in = client(FIN | BINARY, pattern(177));
  expectEvents(in, {failWith(1009)});
  Reader reader;
  EXPECT_EQ(3, firstEventAt(reader, in)); // the second length byte
  EXPECT_EQ(1009, reader.closeCode());
}

TEST(WsReader, RefusesASixtyFourBitLength) {
  for (size_t n : {5u, 176u, 70000u}) {
    SCOPED_TRACE(n);
    const Bytes in = client(FIN | BINARY, pattern(n), 64);
    Reader reader;
    EXPECT_EQ(1, firstEventAt(reader, in));
    EXPECT_EQ(1009, reader.closeCode());
  }
  expectEvents(client(FIN | BINARY, pattern(5), 64), {failWith(1009)});
}

TEST(WsReader, JoinsParts) {
  const Bytes all = pattern(150);
  const Bytes a(all.begin(), all.begin() + 60), b(all.begin() + 60, all.begin() + 61);
  const Bytes c(all.begin() + 61, all.end());
  expectEvents(join({client(BINARY, a), client(CONT, b), client(FIN | CONT, c)}), {frameOf(all)});
}

TEST(WsReader, JoinsUpToTheLongestFrame) {
  const Bytes all = pattern(176);
  const Bytes a(all.begin(), all.begin() + 100), b(all.begin() + 100, all.end());
  expectEvents(join({client(BINARY, a), client(FIN | CONT, b)}), {frameOf(all)});
}

TEST(WsReader, JoinsAroundEmptyParts) {
  expectEvents(join({client(BINARY, {}), client(CONT, pattern(3)), client(FIN | CONT, {})}),
               {frameOf(pattern(3))});
}

TEST(WsReader, RefusesPartsThatAreTooLongTogether) {
  const Bytes in = join({client(BINARY, pattern(100)), client(FIN | CONT, pattern(77))});
  expectEvents(in, {failWith(1009)});
  Reader reader;
  // At the length of the second part.
  EXPECT_EQ(static_cast<int>(client(BINARY, pattern(100)).size()) + 1, firstEventAt(reader, in));
}

TEST(WsReader, AnswersAPingBetweenParts) {
  const Bytes all = pattern(20);
  const Bytes a(all.begin(), all.begin() + 10), b(all.begin() + 10, all.end());
  const Bytes hello = {'h', 'e', 'l', 'l', 'o'};
  expectEvents(join({client(BINARY, a), client(FIN | PING, hello), client(CONT, b),
                     client(FIN | PING, pattern(125, 5)), client(FIN | CONT, {})}),
               {pingOf(hello), pingOf(pattern(125, 5)), frameOf(all)});
}

TEST(WsReader, AnswersAnEmptyPing) {
  expectEvents(join({client(FIN | PING, {}), client(FIN | BINARY, pattern(2))}),
               {pingOf({}), frameOf(pattern(2))});
}

TEST(WsReader, IgnoresPongs) {
  const Bytes all = pattern(20);
  const Bytes a(all.begin(), all.begin() + 10), b(all.begin() + 10, all.end());
  expectEvents(join({client(FIN | PONG, pattern(4)), client(BINARY, a), client(FIN | PONG, {}),
                     client(FIN | PONG, pattern(125)), client(FIN | CONT, b)}),
               {frameOf(all)});
}

TEST(WsReader, RefusesProtocolErrors) {
  const Bytes data = pattern(3);
  const struct {
    const char* what;
    Bytes in;
  } cases[] = {
    {"no mask", client(FIN | BINARY, data, 0, false)},
    {"no mask on a ping", client(FIN | PING, data, 0, false)},
    {"reserved bit 1", client(FIN | 0x40 | BINARY, data)},
    {"reserved bit 2", client(FIN | 0x20 | BINARY, data)},
    {"reserved bit 3", client(FIN | 0x10 | BINARY, data)},
    {"continuation without a start", client(FIN | CONT, data)},
    {"open continuation without a start", client(CONT, data)},
    {"ping that is split", client(PING, data)},
    {"close that is split", client(CLOSE, {0x03, 0xE8})},
    {"pong that is split", client(PONG, data)},
    {"ping longer than 125", client(FIN | PING, pattern(126))},
    {"pong longer than 125", client(FIN | PONG, pattern(126))},
    {"close longer than 125", client(FIN | CLOSE, pattern(126))},
    {"ping with a 64 bit length", client(FIN | PING, data, 64)},
  };
  for (const auto& c : cases) {
    SCOPED_TRACE(c.what);
    expectEvents(c.in, {failWith(1002)});
  }
}

TEST(WsReader, RefusesUnknownOpcodes) {
  for (uint8_t opcode : {0x3, 0x4, 0x5, 0x6, 0x7, 0xB, 0xC, 0xD, 0xE, 0xF}) {
    SCOPED_TRACE(static_cast<int>(opcode));
    expectEvents(client(FIN | opcode, pattern(3)), {failWith(1002)});
  }
}

TEST(WsReader, RefusesANewFrameInsideASplitOne) {
  expectEvents(join({client(BINARY, pattern(3)), client(FIN | BINARY, pattern(3))}), {failWith(1002)});
  expectEvents(join({client(BINARY, pattern(3)), client(BINARY, pattern(3))}), {failWith(1002)});
}

TEST(WsReader, RefusesAContinuationAfterTheEnd) {
  expectEvents(join({client(BINARY, pattern(3)), client(FIN | CONT, {}), client(FIN | CONT, pattern(3))}),
               {frameOf(pattern(3)), failWith(1002)});
}

TEST(WsReader, RefusesTextAndEmptyMessages) {
  expectEvents(client(FIN | TEXT, pattern(3)), {failWith(1003)});
  expectEvents(client(TEXT, pattern(3)), {failWith(1003)});
  expectEvents(client(FIN | BINARY, {}), {failWith(1003)});
  expectEvents(join({client(BINARY, {}), client(FIN | CONT, {})}), {failWith(1003)});
}

TEST(WsReader, ReadsCloseFrames) {
  expectEvents(closeFrame(1000), {closedWith(1000)});
  expectEvents(client(FIN | CLOSE, {}), {closedWith(1000)});
  expectEvents(closeFrame(1001, "going away"), {closedWith(1001)});
  expectEvents(join({client(BINARY, pattern(3)), closeFrame(1000)}), {closedWith(1000)});
  for (uint16_t code :
       {1000, 1001, 1002, 1003, 1007, 1008, 1009, 1010, 1011, 1012, 1013, 1014, 3000, 3999, 4000, 4999}) {
    SCOPED_TRACE(code);
    expectEvents(closeFrame(code), {closedWith(code)});
  }
}

TEST(WsReader, RefusesBadCloseFrames) {
  expectEvents(client(FIN | CLOSE, {0x03}), {failWith(1002)});
  for (uint16_t code : {0, 999, 1004, 1005, 1006, 1015, 1016, 2000, 2999, 5000, 65535}) {
    SCOPED_TRACE(code);
    expectEvents(closeFrame(code), {failWith(1002)});
  }
}

TEST(WsReader, SaysNothingMoreUntilReset) {
  const Bytes good = client(FIN | BINARY, pattern(3));
  for (const Bytes& last : {closeFrame(1000), client(FIN | TEXT, pattern(3))}) {
    Reader reader;
    std::vector<Seen> seen;
    feed(reader, last, 0, last.size(), seen);
    feed(reader, good, 0, good.size(), seen);
    feed(reader, closeFrame(1001), 0, closeFrame(1001).size(), seen);
    ASSERT_EQ(1u, seen.size());

    reader.reset();
    EXPECT_EQ(0, reader.closeCode());
    seen.clear();
    feed(reader, good, 0, good.size(), seen);
    EXPECT_EQ(std::vector<Seen>{frameOf(pattern(3))}, seen);
  }
}

TEST(WsReader, ForgetsAHalfReadMessageOnReset) {
  Reader reader;
  std::vector<Seen> seen;
  const Bytes half = join({client(BINARY, pattern(100)), Bytes{FIN | CONT}});
  feed(reader, half, 0, half.size(), seen);
  reader.reset();
  const Bytes good = client(FIN | BINARY, pattern(176));
  feed(reader, good, 0, good.size(), seen);
  EXPECT_EQ(std::vector<Seen>{frameOf(pattern(176))}, seen);
}

// --- send queue ---

// A frame as the radio sends it.
static Bytes server(uint8_t first, const Bytes& payload) {
  Bytes out = {first};
  if (payload.size() < 126) {
    out.push_back(static_cast<uint8_t>(payload.size()));
  } else {
    out.push_back(126);
    out.push_back(static_cast<uint8_t>(payload.size() >> 8));
    out.push_back(static_cast<uint8_t>(payload.size() & 0xFF));
  }
  return join({out, payload});
}

static Bytes wire(const Bytes& payload) { return server(FIN | BINARY, payload); }

static const Bytes CLOSE_BUSY = {0x0F, 0xA1, 'b', 'u', 's', 'y'};

static P push(Queue& q, const Bytes& frame) { return q.push(frame.data(), frame.size()); }
static P pong(Queue& q, const Bytes& data) { return q.pushControl(PONG, data.data(), data.size()); }
static P close(Queue& q, const Bytes& data) { return q.pushControl(CLOSE, data.data(), data.size()); }

// A socket that takes `step` bytes at a time and `room` bytes in all.
struct Socket {
  size_t step = 4096;
  size_t room = static_cast<size_t>(-1);
  Bytes out;

  bool flush(Queue& q) {
    return q.flush([this](const uint8_t* data, size_t len) {
      size_t n = len < step ? len : step;
      if (n > room) n = room;
      out.insert(out.end(), data, data + n);
      room -= n;
      return static_cast<int>(n);
    });
  }
};

static Bytes drain(Queue& q, size_t step = 4096) {
  Socket s;
  s.step = step;
  EXPECT_TRUE(s.flush(q));
  return s.out;
}

TEST(WsQueue, SendsNothingWhenEmpty) {
  Queue q;
  EXPECT_TRUE(q.flush([](const uint8_t*, size_t) {
    ADD_FAILURE() << "nothing to send";
    return -1;
  }));
}

TEST(WsQueue, TakesEightFramesAndSendsThemInOrder) {
  Queue q;
  Bytes want;
  for (int i = 0; i < 8; ++i) {
    const Bytes frame = pattern(i % 2 ? 126 : 125, static_cast<uint8_t>(10 + i));
    EXPECT_EQ(P::Queued, push(q, frame)) << i;
    want = join({want, wire(frame)});
  }
  EXPECT_EQ(P::Overflow, push(q, pattern(3)));
  const Bytes got = drain(q);
  EXPECT_EQ(want, got);
  EXPECT_EQ(Bytes({0x82, 125}), Bytes(got.begin(), got.begin() + 2));
  EXPECT_EQ(Bytes({0x82, 126, 0, 126}), Bytes(got.begin() + 127, got.begin() + 131));
  EXPECT_TRUE(drain(q).empty());
}

TEST(WsQueue, KeepsTheOrderAfterGoingRound) {
  Queue q;
  for (int i = 0; i < 6; ++i) EXPECT_EQ(P::Queued, push(q, pattern(4)));
  drain(q);
  Bytes want;
  for (int i = 0; i < 8; ++i) {
    const Bytes frame = pattern(176, static_cast<uint8_t>(i));
    EXPECT_EQ(P::Queued, push(q, frame)) << i;
    want = join({want, wire(frame)});
  }
  EXPECT_EQ(want, drain(q));
}

TEST(WsQueue, DropsEmptyAndTooLongFrames) {
  Queue q;
  EXPECT_EQ(P::Dropped, push(q, pattern(177)));
  const Bytes one = pattern(1);
  EXPECT_EQ(P::Dropped, q.push(one.data(), 0));
  EXPECT_TRUE(drain(q).empty());
}

TEST(WsQueue, DropsLogFramesWhenHalfFull) {
  for (const Bytes& log : {Bytes{0x88, 1, 2, 3}, Bytes{0xD1, 1, 2, 3}, Bytes{0xD2, 1, 2, 3}, Bytes{0xD3, 1, 2, 3}}) {   // also those of CompanionRxLog.h
    for (int waiting = 0; waiting <= 8; ++waiting) {
      Queue q;
      for (int i = 0; i < waiting; ++i) ASSERT_EQ(P::Queued, push(q, pattern(4)));
      EXPECT_EQ(waiting < 4 ? P::Queued : P::Dropped, push(q, log)) << waiting;
    }
  }
}

TEST(WsQueue, SaysWhenItIsNearlyFull) {
  Queue q;
  EXPECT_FALSE(q.nearlyFull());
  for (int i = 0; i < 4; ++i) push(q, pattern(4));
  EXPECT_FALSE(q.nearlyFull());
  push(q, pattern(4));
  EXPECT_TRUE(q.nearlyFull());

  Socket s;
  s.room = wire(pattern(4)).size() - 1; // the first frame has not left yet
  s.flush(q);
  EXPECT_TRUE(q.nearlyFull());
  s.room = 1;
  s.flush(q);
  EXPECT_FALSE(q.nearlyFull());
}

TEST(WsQueue, GivesTheSameStreamForShortWrites) {
  const Bytes a = pattern(176), b = pattern(125, 2), c = pattern(1, 3);
  const Bytes want = join({wire(a), wire(b), wire(c)});
  for (size_t step : {1u, 3u, 200u}) {
    Queue q;
    push(q, a);
    push(q, b);
    push(q, c);
    EXPECT_EQ(want, drain(q, step)) << step;
  }
}

TEST(WsQueue, GoesOnWhereItStopped) {
  const Bytes a = pattern(176), b = pattern(3, 2);
  const Bytes want = join({wire(a), wire(b)});
  for (size_t step : {1u, 3u, 200u}) {
    for (size_t cut = 0; cut <= want.size(); ++cut) {
      Queue q;
      push(q, a);
      push(q, b);
      Socket s;
      s.step = step;
      s.room = cut;
      ASSERT_TRUE(s.flush(q));
      ASSERT_EQ(cut, s.out.size());
      s.room = static_cast<size_t>(-1);
      ASSERT_TRUE(s.flush(q));
      ASSERT_EQ(want, s.out) << step << " " << cut;
    }
  }
}

TEST(WsQueue, SendsAPongBetweenFrames) {
  const Bytes a = pattern(130), b = pattern(20, 2), ping = {'p', 'i'};
  const Bytes first = wire(a), second = wire(b), answer = server(FIN | PONG, ping);
  for (size_t cut = 0; cut <= first.size() + second.size(); ++cut) {
    Queue q;
    push(q, a);
    push(q, b);
    Socket s;
    s.room = cut;
    s.flush(q);
    EXPECT_EQ(P::Queued, pong(q, ping));
    s.room = static_cast<size_t>(-1);
    s.flush(q);

    const Bytes want = cut == 0              ? join({answer, first, second})
                       : cut <= first.size() ? join({first, answer, second})
                                             : join({first, second, answer});
    ASSERT_EQ(want, s.out) << cut;
  }
}

TEST(WsQueue, KeepsItsOwnPlaceForControlFrames) {
  Queue q;
  EXPECT_EQ(P::Queued, pong(q, {}));
  Bytes want = server(FIN | PONG, {});
  for (int i = 0; i < 8; ++i) {
    EXPECT_EQ(P::Queued, push(q, pattern(4)));
    want = join({want, wire(pattern(4))});
  }
  EXPECT_EQ(want, drain(q));
}

TEST(WsQueue, ReplacesAWaitingPong) {
  Queue q;
  EXPECT_EQ(P::Queued, pong(q, {'o', 'l', 'd'}));
  EXPECT_EQ(P::Queued, pong(q, pattern(125)));
  EXPECT_EQ(server(FIN | PONG, pattern(125)), drain(q));
}

TEST(WsQueue, DoesNotReplaceAPartlySentPong) {
  Queue q;
  pong(q, {'o', 'l', 'd'});
  Socket s;
  s.room = 2;
  s.flush(q);
  EXPECT_EQ(P::Dropped, pong(q, {'n', 'e', 'w'}));
  s.room = static_cast<size_t>(-1);
  s.flush(q);
  EXPECT_EQ(server(FIN | PONG, {'o', 'l', 'd'}), s.out);
}

TEST(WsQueue, DropsATooLongControlFrame) {
  Queue q;
  EXPECT_EQ(P::Dropped, pong(q, pattern(126)));
  EXPECT_EQ(P::Dropped, close(q, pattern(126)));
  EXPECT_EQ(P::Queued, push(q, pattern(3)));
  EXPECT_EQ(wire(pattern(3)), drain(q));
}

TEST(WsQueue, SendsNothingAfterAClose) {
  Queue q;
  push(q, pattern(4));
  push(q, pattern(4));
  pong(q, {'p'});
  EXPECT_EQ(P::Queued, close(q, CLOSE_BUSY));
  EXPECT_EQ(P::Dropped, push(q, pattern(4)));
  EXPECT_EQ(P::Dropped, pong(q, {'p'}));
  EXPECT_FALSE(q.nearlyFull());
  EXPECT_EQ(server(FIN | CLOSE, CLOSE_BUSY), drain(q));
  // Also not after it has left.
  EXPECT_EQ(P::Dropped, push(q, pattern(4)));
  EXPECT_EQ(P::Dropped, pong(q, {'p'}));
  EXPECT_EQ(P::Dropped, close(q, CLOSE_BUSY));
  EXPECT_TRUE(drain(q).empty());
}

TEST(WsQueue, ReplacesAWaitingClose) {
  Queue q;
  close(q, {0x03, 0xE8});
  EXPECT_EQ(P::Queued, close(q, CLOSE_BUSY));
  EXPECT_EQ(server(FIN | CLOSE, CLOSE_BUSY), drain(q));
}

TEST(WsQueue, DoesNotReplaceAPartlySentClose) {
  Queue q;
  close(q, CLOSE_BUSY);
  Socket s;
  s.room = 3;
  s.flush(q);
  EXPECT_EQ(P::Dropped, close(q, {0x03, 0xE8}));
  s.room = static_cast<size_t>(-1);
  s.flush(q);
  EXPECT_EQ(server(FIN | CLOSE, CLOSE_BUSY), s.out);
}

TEST(WsQueue, ClosesAFullQueue) {
  Queue q;
  for (int i = 0; i < 8; ++i) push(q, pattern(4));
  EXPECT_EQ(P::Queued, close(q, CLOSE_BUSY));
  EXPECT_EQ(server(FIN | CLOSE, CLOSE_BUSY), drain(q));
}

TEST(WsQueue, ClosesAfterThePartlySentFrame) {
  const Bytes a = pattern(130), b = pattern(20, 2);
  const Bytes first = wire(a), end = server(FIN | CLOSE, CLOSE_BUSY);
  for (size_t cut = 1; cut < first.size(); ++cut) {
    Queue q;
    push(q, a);
    push(q, b);
    Socket s;
    s.room = cut;
    s.flush(q);
    pong(q, {'p'});
    close(q, {0x03, 0xE8});
    EXPECT_EQ(P::Queued, close(q, CLOSE_BUSY));
    EXPECT_EQ(P::Dropped, push(q, b));
    s.room = static_cast<size_t>(-1);
    s.flush(q);
    ASSERT_EQ(join({first, end}), s.out) << cut;
  }
}

TEST(WsQueue, ClosesAfterThePartlySentPong) {
  // The longest of both.
  const Bytes answer = server(FIN | PONG, pattern(125));
  Bytes reason = pattern(125, 9);
  reason[0] = 0x0F;
  reason[1] = 0xA1;
  const Bytes end = server(FIN | CLOSE, reason);
  for (size_t cut = 1; cut < answer.size(); ++cut) {
    Queue q;
    pong(q, pattern(125));
    Socket s;
    s.room = cut;
    s.flush(q);
    for (int i = 0; i < 8; ++i) ASSERT_EQ(P::Queued, push(q, pattern(176)));
    EXPECT_EQ(P::Queued, close(q, CLOSE_BUSY));
    EXPECT_EQ(P::Queued, close(q, reason));
    EXPECT_EQ(P::Dropped, push(q, pattern(4)));
    s.room = static_cast<size_t>(-1);
    s.flush(q);
    ASSERT_EQ(join({answer, end}), s.out) << cut;
    EXPECT_EQ(P::Dropped, close(q, CLOSE_BUSY));
  }
}

TEST(WsQueue, ReplacesACloseThatWaitsBehindASentPong) {
  Queue q;
  const Bytes answer = server(FIN | PONG, {'p', 'o'});
  pong(q, {'p', 'o'});
  Socket s;
  s.room = 1;
  s.flush(q);
  close(q, {0x03, 0xE8});
  s.room = answer.size() - 1; // the pong leaves, the close has not started
  s.flush(q);
  ASSERT_EQ(answer, s.out);
  EXPECT_EQ(P::Queued, close(q, CLOSE_BUSY));
  s.room = static_cast<size_t>(-1);
  s.flush(q);
  EXPECT_EQ(join({answer, server(FIN | CLOSE, CLOSE_BUSY)}), s.out);
}

TEST(WsQueue, ReportsABrokenSocket) {
  Queue q;
  push(q, pattern(4));
  EXPECT_FALSE(q.flush([](const uint8_t*, size_t) { return -1; }));
  EXPECT_FALSE(q.flush([](const uint8_t*, size_t len) { return static_cast<int>(len) + 1; }));
}

TEST(WsQueue, IsEmptyAfterReset) {
  Queue q;
  for (int i = 0; i < 5; ++i) push(q, pattern(4));
  Socket s;
  s.room = 2;
  s.flush(q);
  close(q, CLOSE_BUSY);
  q.reset();
  EXPECT_FALSE(q.nearlyFull());
  EXPECT_TRUE(drain(q).empty());
  EXPECT_EQ(P::Queued, push(q, pattern(3)));
  EXPECT_EQ(wire(pattern(3)), drain(q));
}

TEST(WsQueue, SaysWhenNothingIsLeftToSend) {
  Queue q;
  EXPECT_TRUE(q.empty());
  push(q, pattern(4));
  EXPECT_FALSE(q.empty());
  drain(q);
  EXPECT_TRUE(q.empty());

  // A close counts until its last byte is sent.
  close(q, CLOSE_BUSY);
  size_t sent = 0;
  while (!q.empty() && sent < 100) {
    Socket s;
    s.room = 1;
    s.flush(q);
    sent += s.out.size();
  }
  EXPECT_EQ(server(FIN | CLOSE, CLOSE_BUSY).size(), sent);
}

// --- places ---

TEST(WsSlots, GivesALegacyClientAFreePlaceFirst) {
  const WsSlotView one_free[] = {{true, 10}, {false, 0}};
  EXPECT_EQ(1, wsLegacySlot(one_free, 2, 5000));
  const WsSlotView both_free[] = {{false, 900}, {false, 0}};
  EXPECT_EQ(0, wsLegacySlot(both_free, 2, 5000));
}

TEST(WsSlots, GivesALegacyClientTheOldestPlace) {
  const WsSlotView second_older[] = {{true, 2000}, {true, 1000}};
  EXPECT_EQ(1, wsLegacySlot(second_older, 2, 5000));
  const WsSlotView first_older[] = {{true, 1000}, {true, 2000}};
  EXPECT_EQ(0, wsLegacySlot(first_older, 2, 5000));
  const WsSlotView same[] = {{true, 1000}, {true, 1000}};
  EXPECT_EQ(0, wsLegacySlot(same, 2, 1000));
}

TEST(WsSlots, FindsTheOldestPlaceAfterMillisRollsOver) {
  // The first one was accepted before the counter started again.
  const WsSlotView s[] = {{true, 100}, {true, 0xFFFFFF00u}};
  EXPECT_EQ(1, wsLegacySlot(s, 2, 200));
  const WsSlotView t[] = {{true, 0xFFFFFF00u}, {true, 100}};
  EXPECT_EQ(0, wsLegacySlot(t, 2, 200));
}

TEST(WsSlots, PushesNoBrowserOut) {
  const WsSlotView one_free[] = {{true, 10}, {false, 0}};
  EXPECT_EQ(1, wsBrowserSlot(one_free, 2));
  const WsSlotView both_free[] = {{false, 0}, {false, 0}};
  EXPECT_EQ(0, wsBrowserSlot(both_free, 2));
  const WsSlotView taken[] = {{true, 10}, {true, 20}};
  EXPECT_EQ(-1, wsBrowserSlot(taken, 2));
}

int main(int argc, char** argv) {
  ::testing::InitGoogleTest(&argc, argv);
  return RUN_ALL_TESTS();
}
