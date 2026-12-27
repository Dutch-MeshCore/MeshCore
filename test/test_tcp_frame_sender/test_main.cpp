#include <gtest/gtest.h>
#include <deque>
#include <string>
#include <vector>
#include <helpers/TcpFrameSender.h>

typedef std::string Bytes;
typedef TcpFrameSender::Result Result;

// A connection with room for so many bytes.
struct Socket {
  size_t room = 1000;
  bool gone = false;
  int calls = 0;
  Bytes got;
  int operator()(const uint8_t* src, size_t len) {
    calls++;
    if (gone) return -1;
    size_t n = len < room ? len : room;
    got.append((const char*)src, n);
    room -= n;
    return n;
  }
};

struct SenderTest : ::testing::Test {
  TcpFrameSender sender;
  Socket socket;
  Result send(const Bytes& f, uint32_t now) { return sender.send(socket, (const uint8_t*)f.data(), f.size(), now); }
  static Bytes framed(const Bytes& f) { return Bytes(">") + Bytes(1, (char)f.size()) + Bytes(1, '\0') + f; }
};

TEST_F(SenderTest, FrameGoesOutAtOnce) {
  EXPECT_EQ(Result::Sent, send("hello", 1));
  EXPECT_EQ(framed("hello"), socket.got); EXPECT_EQ(1, socket.calls);
  EXPECT_FALSE(sender.isWaiting()); EXPECT_FALSE(sender.isPartSent());
}

TEST_F(SenderTest, LargestFrame) {
  const Bytes f(MAX_FRAME_SIZE, 'x');
  EXPECT_EQ(Result::Sent, send(f, 1));
  EXPECT_EQ(framed(f), socket.got);
}

TEST_F(SenderTest, WaitsWithoutRoomAndGoesOnLater) {
  socket.room = 0;
  EXPECT_EQ(Result::Wait, send("hello", 1));
  EXPECT_EQ(1, socket.calls);                              // one try, it does not stay here
  EXPECT_TRUE(sender.isWaiting()); EXPECT_FALSE(sender.isPartSent());
  socket.room = 100;
  EXPECT_EQ(Result::Sent, send("hello", 2));
  EXPECT_EQ(framed("hello"), socket.got); EXPECT_FALSE(sender.isWaiting());
}

// The app reads a stream of bytes, so the rest has to follow, once.
TEST_F(SenderTest, FrameInPieces) {
  uint32_t now = 1;
  for (int i = 0; i < 7; i++) {
    socket.room = 1;
    EXPECT_EQ(Result::Wait, send("hello", now++));
    EXPECT_TRUE(sender.isPartSent()); EXPECT_TRUE(sender.isWaiting());
  }
  socket.room = 100;
  EXPECT_EQ(Result::Sent, send("hello", now));
  EXPECT_FALSE(sender.isPartSent());
  EXPECT_EQ(Result::Sent, send("next", now));
  EXPECT_EQ(framed("hello") + framed("next"), socket.got);
}

TEST_F(SenderTest, GivesUpAfterThirtySecondsWithoutRoom) {
  socket.room = 0;
  EXPECT_EQ(Result::Wait, send("hello", 1000));
  EXPECT_EQ(Result::Wait, send("hello", 30999));
  EXPECT_EQ(Result::Close, send("hello", 31000));
}

TEST_F(SenderTest, EachByteThatGoesStartsTheTimeAgain) {
  socket.room = 0;
  EXPECT_EQ(Result::Wait, send("hello", 1000));
  socket.room = 1;
  EXPECT_EQ(Result::Wait, send("hello", 30000));
  EXPECT_EQ(Result::Wait, send("hello", 59999));
  EXPECT_EQ(Result::Close, send("hello", 60000));
}

// A quiet connection is not a stuck one, however long ago the last frame went.
TEST_F(SenderTest, TimeCountsFromTheFirstTryThatFails) {
  EXPECT_EQ(Result::Sent, send("hello", 1000));
  socket.room = 0;
  EXPECT_EQ(Result::Wait, send("next", 500000));
  EXPECT_EQ(Result::Wait, send("next", 529999));
  EXPECT_EQ(Result::Close, send("next", 530000));
}

TEST_F(SenderTest, ClockRollover) {
  socket.room = 0;
  EXPECT_EQ(Result::Wait, send("hello", 0xFFFFFF00u));
  EXPECT_EQ(Result::Wait, send("hello", 0xFFFFFF00u + 29999));
  EXPECT_EQ(Result::Close, send("hello", 0xFFFFFF00u + 30000));
}

TEST_F(SenderTest, ClosesWhenTheConnectionIsGone) {
  socket.gone = true;
  EXPECT_EQ(Result::Close, send("hello", 1));
}

TEST_F(SenderTest, ANewConnectionStartsClean) {
  socket.room = 4;
  EXPECT_EQ(Result::Wait, send("hello", 1000));
  sender.reset();
  EXPECT_FALSE(sender.isWaiting()); EXPECT_FALSE(sender.isPartSent());
  socket = Socket();
  EXPECT_EQ(Result::Sent, send("new", 40000));
  EXPECT_EQ(framed("new"), socket.got);
}

int main(int argc, char** argv) {
  ::testing::InitGoogleTest(&argc, argv);
  return RUN_ALL_TESTS();
}
