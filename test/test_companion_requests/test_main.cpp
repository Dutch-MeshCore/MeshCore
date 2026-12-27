// Taken from Elektr0Vodka/meshcomod, commit d07ed8d7, MIT license
#include <gtest/gtest.h>
#include "../../examples/companion_radio/CompanionRequests.h"

static const CompanionClientRef A{0, 1}, B{1, 2}, C{2, 3};
static const uint32_t LIMIT = CompanionRequests<4>::COMPANION_NODE_MATCH_MAX_AGE;

struct RequestsTest : ::testing::Test {
  CompanionRequests<4> q;
};

TEST_F(RequestsTest, ReplyGoesToTheClientThatAsked) {
  q.note(B, RequestKind::Binary, 9, 7, 0);
  q.note(A, RequestKind::Binary, 4, 8, 0);
  auto m = q.response(9, 7, true, 1);
  EXPECT_EQ(RequestKind::Binary, m.kind); ASSERT_EQ(1, m.count); EXPECT_TRUE(sameClient(B, m.who[0]));
  EXPECT_EQ(0, q.response(9, 7, true, 2).count);
  EXPECT_EQ(1, q.response(4, 8, true, 3).count);
}

TEST_F(RequestsTest, StatusIsNotTakenForALogin) {
  q.note(A, RequestKind::Login, 9, 0, 0);
  q.note(B, RequestKind::Status, 9, 5, 10);
  auto m = q.response(9, 5, true, 20);
  EXPECT_EQ(RequestKind::Status, m.kind); ASSERT_EQ(1, m.count); EXPECT_TRUE(sameClient(B, m.who[0]));
  m = q.response(9, 12345, true, 30);
  EXPECT_EQ(RequestKind::Login, m.kind); ASSERT_EQ(1, m.count); EXPECT_TRUE(sameClient(A, m.who[0]));
}

TEST_F(RequestsTest, LoginReachesEveryClientLoggingInToThatNode) {
  q.note(A, RequestKind::Login, 9, 0, 0);
  q.note(B, RequestKind::Login, 9, 0, 0);
  q.note(C, RequestKind::Login, 4, 0, 0);
  auto m = q.response(9, 1234, false, 1);
  EXPECT_EQ(RequestKind::Login, m.kind); ASSERT_EQ(2, m.count);
  EXPECT_TRUE(sameClient(A, m.who[0])); EXPECT_TRUE(sameClient(B, m.who[1]));
  EXPECT_EQ(0, q.response(9, 1234, true, 2).count);
  EXPECT_EQ(1, q.response(4, 1234, true, 3).count);
}

TEST_F(RequestsTest, StatusWithoutTagStillMatchesByNode) {
  q.note(A, RequestKind::Status, 9, 5, 0);
  EXPECT_EQ(0, q.response(9, 77, false, 1).count);
  auto m = q.response(9, 77, true, 2);
  EXPECT_EQ(RequestKind::Status, m.kind); EXPECT_EQ(1, m.count);
}

TEST_F(RequestsTest, SameTagFromAnotherNodeDoesNotMatch) {
  q.note(A, RequestKind::Binary, 9, 7, 0);
  auto m = q.response(4, 7, true, 1);
  EXPECT_EQ(0, m.count); EXPECT_EQ(RequestKind::None, m.kind);
}

TEST_F(RequestsTest, DiscoveryNeedsKindAndTag) {
  CompanionClientRef r{};
  q.note(A, RequestKind::Binary, 9, 42, 0);
  EXPECT_FALSE(q.discovery(42, r));
  q.note(B, RequestKind::PathDiscovery, 9, 43, 0);
  EXPECT_EQ(0, q.response(9, 43, true, 1).count);
  EXPECT_FALSE(q.discovery(41, r));
  ASSERT_TRUE(q.discovery(43, r));
  EXPECT_TRUE(sameClient(B, r));
  EXPECT_FALSE(q.discovery(43, r));
}

TEST_F(RequestsTest, OldLoginStillMatchesWhenAlone) {
  q.note(A, RequestKind::Login, 9, 0, 0);
  EXPECT_EQ(1, q.response(9, 77, true, 500000).count);
}

TEST_F(RequestsTest, OldLoginYieldsToANewStatus) {
  q.note(A, RequestKind::Login, 9, 0, 0);
  q.note(B, RequestKind::Status, 9, 5, 130000);
  auto m = q.response(9, 77, true, 130001);
  EXPECT_EQ(RequestKind::Status, m.kind); EXPECT_TRUE(sameClient(B, m.who[0]));
  EXPECT_EQ(0, q.response(9, 78, true, 130002).count);   // the old login is gone
}

// A status cannot fit an answer without payload, so the old login does not lose to it.
TEST_F(RequestsTest, OldLoginStaysWhenTheNewerOneDoesNotFit) {
  q.note(A, RequestKind::Login, 9, 0, 0);
  q.note(B, RequestKind::Status, 9, 5, 130000);
  auto m = q.response(9, 77, false, 130001);
  EXPECT_EQ(RequestKind::Login, m.kind); ASSERT_EQ(1, m.count); EXPECT_TRUE(sameClient(A, m.who[0]));
}

TEST_F(RequestsTest, OldLoginYieldsToANewLogin) {
  q.note(A, RequestKind::Login, 9, 0, 0);
  q.note(B, RequestKind::Login, 9, 0, 130000);
  auto m = q.response(9, 77, true, 130001);
  ASSERT_EQ(1, m.count); EXPECT_TRUE(sameClient(B, m.who[0]));
  EXPECT_EQ(0, q.response(9, 78, true, 130002).count);
}

TEST_F(RequestsTest, OldStatusKeepsItsTag) {
  q.note(A, RequestKind::Status, 9, 4, 0);
  q.note(B, RequestKind::Status, 9, 5, 130000);
  auto m = q.response(9, 77, true, 130001);
  ASSERT_EQ(1, m.count); EXPECT_TRUE(sameClient(B, m.who[0]));
  EXPECT_EQ(0, q.response(9, 78, true, 130002).count);   // no longer by node
  m = q.response(9, 4, true, 130003);
  ASSERT_EQ(1, m.count); EXPECT_TRUE(sameClient(A, m.who[0]));
}

TEST_F(RequestsTest, LimitItselfIsNotOld) {
  q.note(A, RequestKind::Login, 9, 0, 1000);
  q.note(B, RequestKind::Login, 9, 0, 1000 + LIMIT);
  EXPECT_EQ(2, q.response(9, 1, true, 1000 + LIMIT).count);
}

TEST_F(RequestsTest, AgeWorksAcrossTheClockRollover) {
  const uint32_t at = 0xFFFFFF00u;
  q.note(A, RequestKind::Login, 9, 0, at);
  q.note(B, RequestKind::Login, 9, 0, at + 300);          // after the rollover
  EXPECT_EQ(2, q.response(9, 1, true, at + 500).count);
  q.note(A, RequestKind::Login, 9, 0, at);
  q.note(B, RequestKind::Login, 9, 0, at + LIMIT);
  auto m = q.response(9, 1, true, at + LIMIT + 1);
  ASSERT_EQ(1, m.count); EXPECT_TRUE(sameClient(B, m.who[0]));
}

// Once seen as old, a request does not look new again when the clock comes round.
TEST_F(RequestsTest, OldStaysOld) {
  q.note(A, RequestKind::Login, 9, 0, 0);
  q.response(4, 1, true, LIMIT + 1);
  q.note(B, RequestKind::Login, 9, 0, 5);                 // one rollover later
  auto m = q.response(9, 1, true, 6);
  ASSERT_EQ(1, m.count); EXPECT_TRUE(sameClient(B, m.who[0]));
}

TEST_F(RequestsTest, EarlierRequestKeepsItsOwner) {
  q.note(A, RequestKind::Telemetry, 9, 1, 0);
  q.note(A, RequestKind::Status, 9, 2, 0);
  auto m = q.response(9, 1, true, 1);
  EXPECT_EQ(RequestKind::Binary, m.kind); EXPECT_TRUE(sameClient(A, m.who[0]));
}

TEST_F(RequestsTest, EarlierRequestIsNotLiveAfterTheNewerAnswer) {
  q.note(A, RequestKind::Telemetry, 9, 1, 0);
  q.note(A, RequestKind::Status, 9, 2, 0);
  EXPECT_EQ(RequestKind::Status, q.response(9, 2, true, 1).kind);
  EXPECT_EQ(RequestKind::Binary, q.response(9, 1, true, 2).kind);
}

TEST_F(RequestsTest, LoginIsLiveWhenItIsLiveForOneOfThem) {
  q.note(A, RequestKind::Login, 9, 0, 0);
  q.note(B, RequestKind::Login, 9, 0, 0);
  q.note(A, RequestKind::Binary, 4, 1, 0);
  auto m = q.response(9, 77, true, 1);
  EXPECT_EQ(RequestKind::Login, m.kind); EXPECT_EQ(2, m.count);
  q.note(A, RequestKind::Login, 9, 0, 2);
  q.note(A, RequestKind::Binary, 4, 3, 2);
  EXPECT_EQ(RequestKind::Binary, q.response(9, 77, true, 3).kind);
}

TEST_F(RequestsTest, SameTagFromTwoClientsGoesToNobody) {
  q.note(A, RequestKind::Binary, 9, 7, 0);
  q.note(B, RequestKind::Binary, 9, 7, 0);
  EXPECT_EQ(0, q.response(9, 7, true, 1).count);
  CompanionClientRef r{};
  q.note(A, RequestKind::PathDiscovery, 9, 8, 0);
  q.note(B, RequestKind::PathDiscovery, 4, 8, 0);
  EXPECT_FALSE(q.discovery(8, r));
}

// The answer names the connection that asked; what a later one on that door gets is up to the caller.
TEST_F(RequestsTest, ReconnectedClientDoesNotChangeTheOwner) {
  const CompanionClientRef again{0, 9};
  q.note(A, RequestKind::Binary, 9, 1, 0);
  q.note(again, RequestKind::Binary, 9, 2, 0);
  auto m = q.response(9, 1, true, 1);
  ASSERT_EQ(1, m.count); EXPECT_TRUE(sameClient(A, m.who[0]));
  q.note(A, RequestKind::Login, 4, 0, 0);
  q.note(again, RequestKind::Login, 4, 0, 0);
  m = q.response(4, 5, true, 1);
  ASSERT_EQ(1, m.count); EXPECT_TRUE(sameClient(again, m.who[0]));
}

TEST_F(RequestsTest, ClientLosesOnlyItsOwnOldest) {
  q.note(B, RequestKind::Binary, 9, 100, 0);
  for (uint32_t tag = 1; tag <= 9; tag++) q.note(A, RequestKind::Binary, 9, tag, 0);
  EXPECT_EQ(0, q.response(9, 1, true, 1).count);
  for (uint32_t tag = 2; tag <= 9; tag++) EXPECT_EQ(1, q.response(9, tag, true, 1).count) << tag;
  EXPECT_EQ(1, q.response(9, 100, true, 1).count);
}

TEST_F(RequestsTest, OtherKindsAndUnknownClientsAreNotNoted) {
  q.note({-1, 1}, RequestKind::Binary, 9, 1, 0);
  q.note({4, 1}, RequestKind::Binary, 9, 1, 0);
  q.note(A, RequestKind::Binary, 9, 2, 0);
  for (RequestKind k : {RequestKind::None, RequestKind::Trace, RequestKind::Message, RequestKind::RemoteCli})
    q.note(A, k, 9, 3, 0);
  EXPECT_EQ(0, q.response(9, 1, true, 1).count);
  EXPECT_EQ(0, q.response(9, 3, true, 1).count);
  EXPECT_EQ(RequestKind::Binary, q.response(9, 2, true, 1).kind);
}

TEST_F(RequestsTest, AnswerToADroppedRequestGoesToNobody) {
  q.note(B, RequestKind::Status, 9, 50, 0);
  for (uint32_t tag = 1; tag <= 9; tag++) q.note(A, RequestKind::Binary, 9, tag, tag);
  EXPECT_EQ(0, q.response(9, 1, true, 20).count);
  auto m = q.response(9, 50, true, 21);                    // B still gets its own answer
  EXPECT_EQ(RequestKind::Status, m.kind); ASSERT_EQ(1, m.count); EXPECT_TRUE(sameClient(B, m.who[0]));
}
TEST_F(RequestsTest, DroppedRequestDoesNotEndAnotherClientsLogin) {
  q.note(B, RequestKind::Login, 9, 0, 0);
  for (uint32_t tag = 1; tag <= 9; tag++) q.note(A, RequestKind::Binary, 9, tag, tag);
  EXPECT_EQ(0, q.response(9, 1, true, 20).count);
  auto m = q.response(9, 12345, true, 21);
  EXPECT_EQ(RequestKind::Login, m.kind); ASSERT_EQ(1, m.count); EXPECT_TRUE(sameClient(B, m.who[0]));
}
TEST_F(RequestsTest, OwnDroppedRequestChangesNothing) {
  q.note(A, RequestKind::Binary, 9, 1, 0);
  for (uint32_t tag = 2; tag <= 8; tag++) q.note(A, RequestKind::Binary, 4, tag, tag);
  q.note(A, RequestKind::Status, 9, 50, 10);
  auto m = q.response(9, 77, true, 20);
  EXPECT_EQ(RequestKind::Status, m.kind); EXPECT_EQ(1, m.count);
}
TEST_F(RequestsTest, DropCountsForTwoMinutesAfterTheQuestion) {
  for (uint32_t tag = 1; tag <= 9; tag++) q.note(A, RequestKind::Binary, tag == 1 ? 9 : 4, tag, tag == 1 ? 0 : 1000);
  q.note(B, RequestKind::Status, 9, 50, 119000);
  EXPECT_EQ(0, q.response(9, 77, true, 120000).count);
  EXPECT_EQ(1, q.response(9, 77, true, 120001).count);
}
TEST_F(RequestsTest, StatusWithoutTagIsUncertainWhileAnotherClientWaits) {
  q.note(A, RequestKind::Status, 9, 4, 0);
  q.note(B, RequestKind::Binary, 9, 7, 130000);
  EXPECT_EQ(0, q.response(9, 6, true, 130001).count);
  EXPECT_EQ(1, q.response(9, 7, true, 130002).count);
  EXPECT_EQ(1, q.response(9, 4, true, 130003).count);
}
TEST_F(RequestsTest, LoginThatIsNotLiveGetsNoOtherClientsBytes) {
  q.note(A, RequestKind::Login, 9, 0, 0);
  q.note(A, RequestKind::Binary, 4, 1, 1);
  q.note(B, RequestKind::Binary, 9, 7, 2);
  EXPECT_EQ(0, q.response(9, 6, true, 3).count);
}
TEST_F(RequestsTest, SecondCopyOfAnAnswerGoesToNobody) {
  q.note(A, RequestKind::Binary, 9, 5, 0);
  EXPECT_EQ(1, q.response(9, 5, true, 1).count);
  q.note(B, RequestKind::Status, 9, 6, 2);
  EXPECT_EQ(0, q.response(9, 5, true, 3).count);
}
TEST_F(RequestsTest, ReusedPlaceMatchesByNodeAgain) {      // tag_only is reset
  q.note(A, RequestKind::Status, 9, 4, 0);
  q.note(A, RequestKind::Status, 9, 5, 130000);
  q.response(9, 77, true, 130001); q.response(9, 4, true, 130002);
  q.note(A, RequestKind::Status, 9, 6, 130003);
  EXPECT_EQ(1, q.response(9, 78, true, 130004).count);
}

// More dropped questions than are kept: the oldest then counts for every node.
TEST(Dropped, OverflowCountsForEveryNode) {
  CompanionDropped<2> d;
  d.add(A, 1, 0, 0, 0); d.add(B, 2, 0, 10, 10); d.add(B, 3, 0, 20, 20);
  EXPECT_TRUE(d.other(B, 7, 0, false, 30));                 // A's, node unknown by now
  EXPECT_FALSE(d.other(A, 7, 0, false, 30));
  EXPECT_TRUE(d.own(A, 7));
  EXPECT_FALSE(d.own(B, 7));
  EXPECT_FALSE(d.other(B, 7, 0, false, 120001));            // two minutes after it was asked
}

TEST(Dropped, OverflowOfTwoConnectionsBlocksBoth) {
  CompanionDropped<1> d;
  d.add(A, 1, 0, 0, 0); d.add(B, 2, 0, 10, 10); d.add(B, 3, 0, 20, 20);
  EXPECT_TRUE(d.other(A, 7, 0, true, 30));
  EXPECT_TRUE(d.other(B, 7, 0, true, 30));
  EXPECT_TRUE(d.own(A, 7));
  EXPECT_FALSE(d.other(B, 7, 0, true, 120011));             // the later of the two counts
}

int main(int argc, char** argv) {
  ::testing::InitGoogleTest(&argc, argv);
  return RUN_ALL_TESTS();
}
