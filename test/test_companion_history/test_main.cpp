#include <gtest/gtest.h>
#include <string.h>
#include "../../examples/companion_radio/CompanionHistory.h"

struct Frame {
  uint8_t len;
  uint8_t buf[64];
  bool isChannelMsg() const { return buf[0] == 8 || buf[0] == 17 || buf[0] == 27; }
};

struct HistoryTest : ::testing::Test {
  Frame frames[4] = {};
  CompanionHistory<Frame, 4> h{frames};
  uint8_t b[64];

  // 'd' direct or 'c' channel message in the newest format, the id in the last byte
  void add(char kind, uint8_t id, int only = -1) {
    uint8_t f[6] = {(uint8_t)(kind == 'c' ? 17 : 16), 0, 0, 0, 0, id};
    h.add(f, sizeof(f), only);
  }
  void channel(uint8_t code, uint8_t slot, uint8_t id) {
    uint8_t f[6] = {code, 0, 0, 0, slot, id};
    if (code == 8) { f[1] = slot; f[4] = 0xEE; }   // the old format has the slot in byte 1
    h.add(f, sizeof(f));
  }
  int get(int reader) {
    int n = h.take(reader, b);
    if (n == 0) return 0;
    h.taken(reader, true);
    return b[n - 1];
  }
};

TEST_F(HistoryTest, EveryClientReadsEveryMessageOnce) {
  add('d', 1); add('c', 2);
  EXPECT_EQ(2, h.unread());
  EXPECT_EQ(1, get(0)); EXPECT_EQ(2, get(0)); EXPECT_EQ(0, get(0));
  EXPECT_EQ(0, h.unread());
  EXPECT_EQ(1, get(1)); EXPECT_EQ(2, get(1)); EXPECT_EQ(0, get(1));
}

TEST_F(HistoryTest, AbsentClientDoesNotPushOutUnread) {
  get(0); get(1);                              // both known; client 1 never returns
  add('d', 1); add('d', 2); get(0); get(0);
  add('c', 3); add('c', 4);
  add('d', 5);                                 // full: 1 goes, not channel message 3
  EXPECT_EQ(3, get(0)); EXPECT_EQ(4, get(0)); EXPECT_EQ(5, get(0));
}

TEST_F(HistoryTest, ReadByAllGoesFirst) {
  get(0); get(1);
  add('d', 1); get(0);                         // read by one
  add('d', 2); get(0); get(1); get(1);         // now 1 and 2 are read by both
  add('d', 3); get(0); add('d', 4);
  add('d', 5); add('d', 6);                    // 1 and 2 go
  EXPECT_EQ(3, get(1)); EXPECT_EQ(4, get(1)); EXPECT_EQ(5, get(1)); EXPECT_EQ(6, get(1));
}

TEST_F(HistoryTest, ReadByOneChannelGoesBeforeDirect) {
  get(0); get(1);
  add('d', 1); add('c', 2); get(0); get(0);
  add('d', 3); add('d', 4);
  add('d', 5);
  EXPECT_EQ(1, get(1)); EXPECT_EQ(3, get(1));
}

TEST_F(HistoryTest, UnreadChannelGoesBeforeUnreadDirect) {
  add('d', 1); add('c', 2); add('d', 3); add('c', 4);
  add('d', 5);                                 // 2 goes
  add('d', 6);                                 // 4 goes
  add('d', 7);                                 // no channel message left: 1 goes
  EXPECT_EQ(4, h.count());
  EXPECT_EQ(3, get(0)); EXPECT_EQ(5, get(0)); EXPECT_EQ(6, get(0)); EXPECT_EQ(7, get(0));
}

TEST_F(HistoryTest, PrivateMessageHasOneReader) {
  add('d', 1, 0);
  EXPECT_EQ(0, get(1)); EXPECT_EQ(1, get(0)); EXPECT_EQ(0, h.count());
  add('d', 2, 0); h.forgetPrivate(0);
  EXPECT_EQ(0, get(0)); EXPECT_EQ(0, get(1));
}

TEST_F(HistoryTest, ForgetPrivateKeepsTheRest) {
  add('d', 1); add('d', 2, 0); add('d', 3, 1);
  h.forgetPrivate(0);
  EXPECT_EQ(2, h.count());
  EXPECT_EQ(1, get(0)); EXPECT_EQ(0, get(0));
  EXPECT_EQ(1, get(1)); EXPECT_EQ(3, get(1));
}

TEST_F(HistoryTest, PrivateMessageForAnUnknownReaderIsNotStored) {
  add('d', 1, 8); add('d', 2, -2);
  EXPECT_EQ(0, h.count());
}

TEST_F(HistoryTest, ReconnectedClientContinuesAndLosesItsPrivateMessages) {
  add('d', 1); EXPECT_EQ(1, get(0));
  add('d', 2, 0); add('d', 3);
  h.forgetPrivate(0);                          // a new connection on client 0
  EXPECT_EQ(3, get(0)); EXPECT_EQ(0, get(0));
}

TEST_F(HistoryTest, UnwrittenMessageIsUnreadAgain) {
  add('d', 1); h.take(0, b); h.taken(0, false);
  EXPECT_EQ(1, h.unread()); EXPECT_EQ(1, get(0));
}

TEST_F(HistoryTest, FullHistoryWhileOneClientIsReading) {
  add('d', 1); add('d', 2); add('d', 3); add('d', 4);
  get(0);                                      // 1 is read by one
  ASSERT_GT(h.take(1, b), 0); ASSERT_EQ(1, b[5]);
  add('d', 5);                                 // drops 1, the message being read
  h.taken(1, true);                            // must not mark another one
  EXPECT_EQ(2, get(1));
  ASSERT_GT(h.take(1, b), 0); ASSERT_EQ(3, b[5]);
  add('d', 6);                                 // drops 2, before the one being read
  h.taken(1, true);
  EXPECT_EQ(4, get(1));
}

TEST_F(HistoryTest, OtherClientReadsBetweenTakeAndTaken) {
  add('d', 1, 0); add('d', 2);
  ASSERT_GT(h.take(1, b), 0); ASSERT_EQ(2, b[5]);
  EXPECT_EQ(1, get(0));                        // removes the private one before it
  h.taken(1, true);
  EXPECT_EQ(0, get(1)); EXPECT_EQ(2, get(0));
}

TEST_F(HistoryTest, ForgetChannelRemovesReadMessagesOfThatSlot) {
  channel(17, 3, 1); channel(27, 3, 2); channel(17, 4, 3); channel(17, 3, 4);
  get(0); get(0); get(0);                      // 4 stays unread, only client 0 is known
  h.forgetChannel(3);
  EXPECT_EQ(2, h.count());
  EXPECT_EQ(3, get(1)); EXPECT_EQ(4, get(1));
}

TEST_F(HistoryTest, ForgetChannelKeepsWhatOneClientHasNotRead) {
  get(0); get(1);
  channel(17, 3, 1); channel(17, 3, 2);
  get(0); get(0); get(1);                      // client 1 has not read 2
  h.forgetChannel(3);
  EXPECT_EQ(1, h.count());
  EXPECT_EQ(2, get(1));
  h.forgetChannel(3);                          // now both have it
  EXPECT_EQ(0, h.count());
}

TEST_F(HistoryTest, FrameWithoutASlotByteIsNoMessageOfASlot) {
  channel(17, 0, 1); get(0); h.forgetChannel(0);
  EXPECT_EQ(0, h.count());
  const uint8_t shorter[4] = {17, 0, 0, 0};    // the place still holds slot 0 behind it
  h.add(shorter, sizeof(shorter)); get(0);
  h.forgetChannel(0);
  EXPECT_EQ(1, h.count());
}

TEST_F(HistoryTest, ForgetChannelKnowsTheOldFormatAndLeavesDirectOnes) {
  channel(8, 3, 1); add('d', 2); h.take(0, b);
  get(0); get(0);
  h.forgetChannel(3);
  h.forgetChannel(0);
  EXPECT_EQ(1, h.count());
  EXPECT_EQ(2, get(1));
}

TEST_F(HistoryTest, BadReaderAndBadLengthAreRefused) {
  uint8_t f[80] = {16};
  h.add(f, 0); h.add(f, 65);
  EXPECT_EQ(0, h.count());
  add('d', 1);
  EXPECT_EQ(0, h.take(-1, b)); EXPECT_EQ(0, h.take(8, b));
  h.taken(-1, true); h.taken(8, true); h.forgetPrivate(8);
  EXPECT_EQ(1, h.unread());
}

TEST_F(HistoryTest, ReadByAllGoesBeforeAChannelMessageOneHasNotRead) {
  get(0); get(1);
  add('d', 1); get(0); get(1);
  add('c', 2); get(0);
  add('d', 3); add('d', 4); add('d', 5);                    // 1 goes, not 2
  EXPECT_EQ(2, get(1));
}
TEST(CompanionMessage, FrameTooShortForTheOldFormatStays) {
  uint8_t f[] = {16, 40, 0};
  EXPECT_EQ(3, companionMessageForVersion(f, 3, 0));
  EXPECT_EQ(16, f[0]);
}

TEST(CompanionMessage, OldAppGetsTheOldFormat) {
  uint8_t f[] = {17, 40, 0, 0, 2, 5, 0, 1, 2, 3, 4, 'h', 'i'};
  const uint8_t old[] = {8, 2, 5, 0, 1, 2, 3, 4, 'h', 'i'};
  ASSERT_EQ(10, companionMessageForVersion(f, 13, 0));
  EXPECT_EQ(0, memcmp(old, f, 10));
}

TEST(CompanionMessage, DirectMessageBecomesCode7) {
  uint8_t f[] = {16, 40, 0, 0, 'a', 'b'};
  ASSERT_EQ(3, companionMessageForVersion(f, 6, 2));
  EXPECT_EQ(7, f[0]); EXPECT_EQ('a', f[1]); EXPECT_EQ('b', f[2]);
}

TEST(CompanionMessage, NewAppAndChannelDataStayAsStored) {
  uint8_t f[] = {17, 40, 0, 0, 2, 5};
  EXPECT_EQ(6, companionMessageForVersion(f, 6, 3));
  EXPECT_EQ(17, f[0]); EXPECT_EQ(40, f[1]);
  uint8_t data[] = {27, 40, 0, 0, 2, 5};
  EXPECT_EQ(6, companionMessageForVersion(data, 6, 0));
  EXPECT_EQ(27, data[0]); EXPECT_EQ(40, data[1]);
}

int main(int argc, char** argv) {
  ::testing::InitGoogleTest(&argc, argv);
  return RUN_ALL_TESTS();
}
