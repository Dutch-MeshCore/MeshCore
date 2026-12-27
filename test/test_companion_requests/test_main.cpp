// Taken from Elektr0Vodka/meshcomod, commit d07ed8d7, MIT license
#include <gtest/gtest.h>
#include <string.h>
#include "../../examples/companion_radio/CompanionRequests.h"

static const CompanionClientRef A{0, 1}, B{1, 2}, C{2, 3}, A2{0, 9};   // A2: the next connection on the door of A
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

TEST_F(RequestsTest, AnswerWithoutPayloadIsNotMatchedByTag) {
  q.note(A, RequestKind::Binary, 9, 7, 0);
  EXPECT_EQ(0, q.response(9, 7, false, 1).count);
  EXPECT_EQ(1, q.response(9, 7, true, 2).count);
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
  EXPECT_EQ(0, q.response(4, 43, true, 1).count);
  EXPECT_FALSE(q.discovery(41, r));
  ASSERT_TRUE(q.discovery(43, r));
  EXPECT_TRUE(sameClient(B, r));
  EXPECT_FALSE(q.discovery(43, r));
}

// As with the other kinds: the frame of its own only for the newest request of a client.
TEST_F(RequestsTest, EarlierDiscoveryIsAnsweredAsBinary) {
  q.note(A, RequestKind::PathDiscovery, 9, 5, 0);
  q.note(B, RequestKind::Status, 9, 6, 1);                  // of another client: changes nothing
  CompanionClientRef who;
  q.note(A, RequestKind::Status, 4, 7, 2);
  EXPECT_FALSE(q.discovery(5, who));
  auto m = q.response(9, 5, true, 3);
  EXPECT_EQ(RequestKind::Binary, m.kind); ASSERT_EQ(1, m.count); EXPECT_TRUE(sameClient(A, m.who[0]));
  EXPECT_EQ(0, q.response(9, 5, true, 4).count);            // and not the status of B

  q.note(A, RequestKind::PathDiscovery, 9, 8, 5);
  q.note(A, RequestKind::Status, 4, 9, 6);
  q.note(B, RequestKind::PathDiscovery, 9, 8, 7);
  EXPECT_FALSE(q.discovery(8, who));                        // two clients: nobody
  EXPECT_EQ(0, q.response(9, 8, true, 8).count);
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
  auto m = q.response(9, 2, true, at + LIMIT + 1);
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
  EXPECT_EQ(RequestKind::Binary, q.response(9, 78, true, 3).kind);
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

TEST_F(RequestsTest, MoreRequestsThanPlaces) {
  q.note(B, RequestKind::Binary, 9, 100, 0);
  for (uint32_t tag = 1; tag <= 9; tag++) q.note(A, RequestKind::Binary, 9, tag, 0);
  for (uint32_t tag = 1; tag <= 9; tag++) EXPECT_EQ(1, q.response(9, tag, true, 1).count) << tag;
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

TEST_F(RequestsTest, AnswerToADroppedRequestGoesToItsAskerOnly) {
  q.note(B, RequestKind::Status, 9, 50, 0);
  for (uint32_t tag = 1; tag <= 9; tag++) q.note(A, RequestKind::Binary, 9, tag, tag);
  auto m = q.response(9, 1, true, 20);
  EXPECT_EQ(RequestKind::Binary, m.kind); ASSERT_EQ(1, m.count); EXPECT_TRUE(sameClient(A, m.who[0]));
  m = q.response(9, 50, true, 21);                    // B still gets its own answer
  EXPECT_EQ(RequestKind::Status, m.kind); ASSERT_EQ(1, m.count); EXPECT_TRUE(sameClient(B, m.who[0]));
}
TEST_F(RequestsTest, DroppedRequestDoesNotEndAnotherClientsLogin) {
  q.note(B, RequestKind::Login, 9, 0, 0);
  for (uint32_t tag = 1; tag <= 9; tag++) q.note(A, RequestKind::Binary, 9, tag, tag);
  auto m = q.response(9, 1, true, 20);
  EXPECT_EQ(RequestKind::Binary, m.kind); ASSERT_EQ(1, m.count); EXPECT_TRUE(sameClient(A, m.who[0]));
  m = q.response(9, 12345, true, 21);
  EXPECT_EQ(RequestKind::Login, m.kind); ASSERT_EQ(1, m.count); EXPECT_TRUE(sameClient(B, m.who[0]));
}
TEST_F(RequestsTest, LaterRequestOfAnotherDoorCountsAlsoIfOld) {
  q.note(A, RequestKind::Status, 9, 50, 0);
  q.note(B, RequestKind::Binary, 9, 51, 1);
  EXPECT_EQ(0, q.response(9, 77, true, 2 * 60 * 1000 + 10).count);
}
// A login result shows only a few flags, so a table that ran over does not hold it back.
TEST_F(RequestsTest, ManyRequestsOfAnotherClientDoNotHoldBackALogin) {
  for (uint32_t tag = 1; tag <= 60; tag++) q.note(B, RequestKind::Binary, 100 + tag, tag, tag);
  q.note(A, RequestKind::Login, 9, 0, 100);
  auto m = q.response(9, 12345, true, 200);
  EXPECT_EQ(RequestKind::Login, m.kind); ASSERT_EQ(1, m.count); EXPECT_TRUE(sameClient(A, m.who[0]));

  q.note(A, RequestKind::Status, 9, 70, 300);              // the bytes of a status go out as they are
  EXPECT_EQ(0, q.response(9, 12346, true, 400).count);
}
TEST_F(RequestsTest, AnswerToADroppedRequestIsNoLoginResult) {
  q.note(B, RequestKind::Binary, 9, 1, 0);
  for (uint32_t tag = 2; tag <= 12; tag++) q.note(B, RequestKind::Binary, 100 + tag, tag, tag);
  q.note(A, RequestKind::Login, 9, 0, 100);
  auto m = q.response(9, 1, true, 200);
  EXPECT_EQ(RequestKind::Binary, m.kind); ASSERT_EQ(1, m.count); EXPECT_TRUE(sameClient(B, m.who[0]));
  EXPECT_EQ(RequestKind::Login, q.response(9, 12345, true, 300).kind);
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
// The same answer can come twice. Old repeaters and logins carry their own clock as the tag.
TEST_F(RequestsTest, SecondCopyOfAnAnswerByNodeGoesToNobody) {
  q.note(A, RequestKind::Status, 9, 4, 0);
  EXPECT_EQ(1, q.response(9, 777, true, 1).count);
  q.note(B, RequestKind::Status, 9, 5, 2);
  EXPECT_EQ(0, q.response(9, 777, true, 3).count);
  auto m = q.response(9, 779, true, 4);                       // B's own answer
  ASSERT_EQ(1, m.count); EXPECT_TRUE(sameClient(B, m.who[0]));
}
TEST_F(RequestsTest, SecondCopyOfALoginAnswerGoesToNobody) {
  q.note(A, RequestKind::Login, 9, 0, 0);
  EXPECT_EQ(1, q.response(9, 778, true, 1).count);
  q.note(B, RequestKind::Status, 9, 5, 2);
  EXPECT_EQ(0, q.response(9, 778, true, 3).count);
  q.note(B, RequestKind::Login, 9, 0, 4);
  EXPECT_EQ(0, q.response(9, 778, true, 5).count);
  EXPECT_EQ(1, q.response(9, 780, true, 6).count);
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
  EXPECT_TRUE(d.ownDoor(A, 7));
  EXPECT_FALSE(d.ownDoor(B, 7));
  EXPECT_FALSE(d.other(B, 7, 0, false, 120001));            // two minutes after it was asked
}

TEST(Dropped, OverflowOfTwoConnectionsBlocksBoth) {
  CompanionDropped<1> d;
  d.add(A, 1, 0, 0, 0); d.add(B, 2, 0, 10, 10); d.add(B, 3, 0, 20, 20);
  EXPECT_TRUE(d.other(A, 7, 0, true, 30));
  EXPECT_TRUE(d.other(B, 7, 0, true, 30));
  EXPECT_TRUE(d.otherDoor(A, 7, 0, true, 30));
  EXPECT_TRUE(d.ownDoor(A, 7));
  EXPECT_FALSE(d.other(B, 7, 0, true, 120011));             // the later of the two counts
}

TEST(Dropped, EarlierConnectionIsTheSameDoor) {
  CompanionDropped<1> d;
  d.add(A, 1, 0, 0, 0);
  EXPECT_TRUE(d.other(A2, 1, 0, false, 1));
  EXPECT_FALSE(d.otherDoor(A2, 1, 0, false, 1));
  EXPECT_TRUE(d.otherDoor(B, 1, 0, false, 1));
  EXPECT_TRUE(d.ownDoor(A2, 1));
  d.add(A2, 2, 0, 2, 2); d.add(A2, 3, 0, 3, 3);             // both connections in the one for every node
  EXPECT_FALSE(d.otherDoor(A2, 7, 0, false, 4));
  EXPECT_TRUE(d.other(A2, 7, 0, false, 4));
  EXPECT_TRUE(d.otherDoor(B, 7, 0, false, 4));
}

// ---- a later connection on the same door ------------------------------------

TEST_F(RequestsTest, StatusWithoutTagIsForTheLaterConnection) {
  for (RequestKind k : {RequestKind::Login, RequestKind::Status, RequestKind::Telemetry, RequestKind::Binary}) {
    CompanionRequests<4> r;
    r.note(A, k, 9, 4, 0);
    r.note(A2, RequestKind::Status, 9, 5, 1);
    auto m = r.response(9, 77, true, 2);
    EXPECT_EQ(RequestKind::Status, m.kind); ASSERT_EQ(1, m.count); EXPECT_TRUE(sameClient(A2, m.who[0]));

    CompanionRequests<4> s;                                 // the same from another door
    s.note(B, k, 9, 4, 0);
    s.note(A2, RequestKind::Status, 9, 5, 1);
    m = s.response(9, 77, true, 2);
    if (k == RequestKind::Telemetry || k == RequestKind::Binary) { EXPECT_EQ(0, m.count); }
    if (k == RequestKind::Login) { EXPECT_EQ(RequestKind::Login, m.kind); }
  }
}
TEST_F(RequestsTest, DroppedRequestOfAnEarlierConnection) {
  q.note(A, RequestKind::Binary, 9, 1, 0);
  for (uint32_t tag = 2; tag <= 8; tag++) q.note(A, RequestKind::Binary, 4, tag, tag);
  q.note(A2, RequestKind::Status, 9, 50, 10);
  auto m = q.response(9, 1, true, 19);              // surely the answer to the dropped one
  EXPECT_EQ(RequestKind::Binary, m.kind); ASSERT_EQ(1, m.count); EXPECT_TRUE(sameClient(A, m.who[0]));
  EXPECT_EQ(1, q.response(9, 77, true, 20).count);
}
TEST_F(RequestsTest, BinaryAnswerStaysWithItsConnection) {
  q.note(A, RequestKind::Binary, 9, 4, 0);
  q.note(A2, RequestKind::Status, 9, 5, 1);
  auto m = q.response(9, 4, true, 2);
  EXPECT_EQ(RequestKind::Binary, m.kind); ASSERT_EQ(1, m.count); EXPECT_TRUE(sameClient(A, m.who[0]));
  EXPECT_EQ(0, q.response(9, 4, true, 3).count);            // nor does a second copy become a status
  EXPECT_EQ(RequestKind::Status, q.response(9, 77, true, 4).kind);
}

// ---- status is the newest request ---------------------------------------------

TEST_F(RequestsTest, StatusAfterALoginWithoutAnswer) {
  q.note(A, RequestKind::Login, 9, 0, 0);
  q.note(A, RequestKind::Status, 9, 5, 1);
  auto m = q.response(9, 77, true, 2);
  EXPECT_EQ(RequestKind::Status, m.kind); ASSERT_EQ(1, m.count); EXPECT_TRUE(sameClient(A, m.who[0]));
  EXPECT_EQ(1, q.response(9, 78, false, 3).count);          // the login still waits
}
TEST_F(RequestsTest, OldLoginOfAnotherDoorIsNoDoubt) {
  q.note(B, RequestKind::Login, 9, 0, 0);
  q.note(A, RequestKind::Login, 9, 0, LIMIT);
  q.note(A, RequestKind::Status, 9, 5, LIMIT + 1);
  auto m = q.response(9, 77, true, LIMIT + 2);
  EXPECT_EQ(RequestKind::Status, m.kind); ASSERT_EQ(1, m.count); EXPECT_TRUE(sameClient(A, m.who[0]));
}
// An app that asks again gets the first answer as a status, and the second one with its tag.
TEST_F(RequestsTest, StatusAskedTwice) {
  for (const CompanionClientRef& second : {A, A2}) {
    CompanionRequests<4> r;
    r.note(A, RequestKind::Status, 9, 4, 0);
    r.note(second, RequestKind::Status, 9, 5, 1);
    EXPECT_EQ(RequestKind::Status, r.response(9, 4, true, 2).kind);
    auto m = r.response(9, 5, true, 3);
    EXPECT_EQ(RequestKind::Binary, m.kind); ASSERT_EQ(1, m.count); EXPECT_TRUE(sameClient(second, m.who[0]));
  }
}
// The answer of an earlier login took the place of the status; its own answer still comes.
TEST_F(RequestsTest, StatusStillGetsItsAnswerByTag) {
  q.note(A, RequestKind::Status, 9, 5, 0);
  EXPECT_EQ(RequestKind::Status, q.response(9, 77, true, 1).kind);
  EXPECT_EQ(0, q.response(9, 78, true, 2).count);
  auto m = q.response(9, 5, true, 3);
  EXPECT_EQ(RequestKind::Binary, m.kind); ASSERT_EQ(1, m.count); EXPECT_TRUE(sameClient(A, m.who[0]));
}
TEST_F(RequestsTest, AnsweredStatusIsNoDoubtForAnother) {
  q.note(A, RequestKind::Status, 9, 5, 0);
  q.response(9, 77, true, 1);
  q.note(B, RequestKind::Login, 9, 0, 2); q.note(B, RequestKind::Binary, 4, 6, 2);
  EXPECT_EQ(1, q.response(9, 78, true, 3).count);
}

// ---- pushed telemetry ------------------------------------------------------

struct PushTest : RequestsTest {
  // command 50 to node 9: subscribe (type 8) or unsubscribe (type 9)
  void command(const CompanionClientRef& who, uint32_t push_tag, uint32_t now, uint16_t secs = 3600,
               uint8_t type = 8, uint32_t node = 9, uint8_t deltas = 3, size_t len = 45) {
    uint8_t f[64] = {50};
    memcpy(&f[1], &node, 4);
    f[33] = type;
    memcpy(&f[34], &push_tag, 4);
    memcpy(&f[38], &secs, 2);
    f[41] = deltas;
    q.noteSubscription(who, f, len, now);
  }
  bool goesTo(const CompanionClientRef& who, uint32_t tag, uint32_t now, uint32_t node = 9) {
    auto m = q.response(node, tag, true, now);
    return m.kind == RequestKind::Binary && m.count == 1 && sameClient(who, m.who[0]);
  }
  int count(uint32_t tag, uint32_t now, uint32_t node = 9) { return q.response(node, tag, true, now).count; }
};

TEST_F(PushTest, SubscriberKeepsGettingItsPushes) {
  q.note(A, RequestKind::Binary, 9, 5, 0);
  command(A, 700, 0);
  EXPECT_TRUE(goesTo(A, 5, 1));                               // the reply to the request itself
  for (uint32_t t = 1000; t <= 3600000; t += 599000) EXPECT_TRUE(goesTo(A, 700, t)) << t;
  EXPECT_TRUE(goesTo(A, 700, 3600000));
  EXPECT_EQ(0, count(700, 3600000, 4));                       // another node
}

// A sensor does not cap the time the app asks for.
TEST_F(PushTest, LastsAsLongAsTheAppAsked) {
  command(A, 700, 0, 7200);
  EXPECT_TRUE(goesTo(A, 700, 7200000 + LIMIT));               // margin for the way to the node and back
  EXPECT_EQ(0, count(700, 7200000 + LIMIT + 1));
}

TEST_F(PushTest, EndedSubscriptionStaysEnded) {
  command(A, 700, 0, 60);
  EXPECT_EQ(0, count(700, 60000 + LIMIT + 1));
  EXPECT_EQ(0, count(700, 10));                               // one rollover later
}

TEST_F(PushTest, TimeWorksAcrossTheClockRollover) {
  const uint32_t at = 0xFFFFFF00u;
  command(A, 700, at, 60);
  EXPECT_TRUE(goesTo(A, 700, at + 30000));
}

TEST_F(PushTest, OnlyTheSubscriberGetsThem) {
  command(A, 700, 0);
  q.note(B, RequestKind::Status, 9, 50, 1);
  EXPECT_TRUE(goesTo(A, 700, 2));
  q.note(B, RequestKind::Login, 9, 0, 3);
  EXPECT_TRUE(goesTo(A, 700, 4));
  auto m = q.response(9, 12345, true, 5);                     // B still gets its login and status
  EXPECT_EQ(RequestKind::Login, m.kind); ASSERT_EQ(1, m.count); EXPECT_TRUE(sameClient(B, m.who[0]));
  m = q.response(9, 50, true, 6);
  ASSERT_EQ(1, m.count); EXPECT_TRUE(sameClient(B, m.who[0]));
}

// A push goes to the door, so it survives a short drop of the link. Other binary answers do not.
TEST_F(PushTest, OnlyAPushGoesToTheDoor) {
  q.note(A, RequestKind::Binary, 9, 5, 0);
  command(A, 700, 0);
  auto m = q.response(9, 5, true, 1);                         // the reply to the request
  EXPECT_EQ(1, m.count); EXPECT_FALSE(m.push);
  m = q.response(9, 700, true, 2);
  EXPECT_EQ(RequestKind::Binary, m.kind); EXPECT_TRUE(m.push);
  ASSERT_EQ(1, m.count); EXPECT_EQ(A.target, m.who[0].target);
  EXPECT_FALSE(q.response(9, 701, true, 3).push);             // not the tag of the subscription
  EXPECT_FALSE(q.response(4, 700, true, 4).push);             // not the node
  q.note(B, RequestKind::Login, 9, 0, 5);
  EXPECT_FALSE(q.response(9, 12345, true, 6).push);
}

// The answer names the connection that subscribed. A push is for whoever is on that door now.
TEST_F(PushTest, PushAfterTheSubscriberLeftIsForNoOtherClient) {
  const CompanionClientRef again{0, 9};
  command(A, 700, 0);
  q.note(B, RequestKind::Status, 9, 50, 1);
  q.note(again, RequestKind::Status, 9, 51, 1);
  EXPECT_TRUE(goesTo(A, 700, 2));
}

TEST_F(PushTest, RenewalExtends) {
  command(A, 700, 0, 60);
  command(A, 700, 50000, 60);
  EXPECT_TRUE(goesTo(A, 700, 50000 + 60000 + LIMIT));
}

// The node keeps the old tag when a renewal is lost or refused.
TEST_F(PushTest, OldTagStillWorksAfterARenewal) {
  command(A, 700, 0);
  command(A, 701, 10);
  EXPECT_TRUE(goesTo(A, 700, 20));
  EXPECT_TRUE(goesTo(A, 701, 21));
}

TEST_F(PushTest, LaterSubscriberWithTheSameTagTakesOver) {
  command(A, 700, 0);
  command(B, 700, 10);
  EXPECT_TRUE(goesTo(B, 700, 20));
}

TEST_F(PushTest, AfterUnsubscribeStillNobodyElseGetsThem) {
  command(A, 700, 0);
  command(B, 0, 1, 0, 9, 9, 0, 34);                           // the node has one subscription per radio
  q.note(B, RequestKind::Status, 9, 50, 2);
  EXPECT_TRUE(goesTo(A, 700, 3));                             // the unsubscribe can be lost
}

TEST_F(PushTest, WhatTheNodeRefusesIsNotNoted) {
  command(A, 700, 0, 60, 8, 9, 2);
  command(A, 701, 0, 60, 8, 9, 15);
  command(A, 702, 0, 60, 8, 9, 3, 41);
  command(A, 703, 0, 60, 7);
  uint8_t other[45] = {57};
  q.noteSubscription(A, other, sizeof(other), 0);
  q.noteSubscription(A, other, 0, 0);
  for (uint32_t tag : {700, 701, 702, 703, 0}) EXPECT_EQ(0, count(tag, 1, tag ? 9 : 0)) << tag;
  command(A, 704, 0, 60, 8, 9, 14, 42);
  EXPECT_TRUE(goesTo(A, 704, 1));
}

// Room for 16. Ended ones go first, then ones with a newer one for the node, then the oldest.
TEST_F(PushTest, FullTable) {
  command(A, 1, 0, 3600, 8, 1);
  command(A, 2, 0, 3600, 8, 2);
  command(A, 3, 0, 3600, 8, 3);
  command(A, 4, 0, 3600, 8, 3);                               // node 3 again
  command(A, 0, 0, 0, 9, 2, 0, 34);                           // node 2 unsubscribed
  for (uint32_t n = 5; n <= 16; n++) command(A, n, 0, 3600, 8, n);
  command(A, 17, 0, 3600, 8, 17);
  EXPECT_EQ(0, count(2, 1, 2));
  command(A, 18, 0, 3600, 8, 18);
  EXPECT_EQ(0, count(3, 1, 3));
  command(A, 19, 0, 3600, 8, 19);
  EXPECT_EQ(0, count(1, 1, 1));
  EXPECT_TRUE(goesTo(A, 4, 1, 3));
  for (uint32_t n = 5; n <= 19; n++) EXPECT_TRUE(goesTo(A, n, 1, n)) << n;
}

// ---- a push with the tag of a request: its answer may not go out as a push ----

typedef PushTest SameTagTest;

TEST_F(SameTagTest, PushTakesTheRequestThenTheRealAnswerComes) {
  q.note(A, RequestKind::Binary, 9, 500, 0);
  command(B, 500, 1);
  q.response(9, 500, true, 3);
  EXPECT_EQ(0, q.response(9, 500, true, 4).count);
}

TEST_F(SameTagTest, DroppedRequestOfAnother) {
  q.note(A, RequestKind::Binary, 9, 500, 0);
  command(B, 500, 1);
  for (int i = 0; i < 8; i++) q.note(A, RequestKind::Binary, 9, 600 + i, 2 + i);
  EXPECT_EQ(0, q.response(9, 500, true, 20).count);
}

TEST_F(SameTagTest, SecondCopyAfterUnsubscribe) {
  command(A, 500, 0);
  command(A, 0, 1, 3600, 9);
  q.note(B, RequestKind::Binary, 9, 500, 2);
  auto m = q.response(9, 500, true, 3);
  ASSERT_EQ(1, m.count); EXPECT_TRUE(sameClient(B, m.who[0]));
  EXPECT_EQ(0, q.response(9, 500, true, 4).count);
}

TEST_F(SameTagTest, OwnRequestOnlyToTheConnection) {
  q.note(A, RequestKind::Binary, 9, 500, 0);
  command(A, 500, 1);
  q.response(9, 500, true, 2);
  auto m = q.response(9, 500, true, 3);
  ASSERT_EQ(1, m.count); EXPECT_FALSE(m.push);
  m = q.response(9, 500, true, 200000);
  ASSERT_EQ(1, m.count); EXPECT_TRUE(m.push);
}

TEST_F(SameTagTest, EarlierConnectionOnTheSameDoor) {
  q.note(A, RequestKind::Binary, 9, 500, 0);
  q.response(9, 500, true, 1);
  command(A2, 500, 2);
  EXPECT_EQ(0, q.response(9, 500, true, 3).count);
}

TEST_F(SameTagTest, ExpiredRecord) {
  command(A, 500, 0);
  EXPECT_EQ(0, q.response(9, 500, true, 3600000u + 120001u).count);
}

TEST_F(SameTagTest, NormalPush) {
  q.note(A, RequestKind::Binary, 9, 7, 0);
  command(A, 500, 0);
  q.response(9, 7, true, 1);
  for (int i = 0; i < 40; i++) {
    auto m = q.response(9, 500, true, 60000 * (i + 1));
    ASSERT_EQ(1, m.count); EXPECT_TRUE(m.push);
  }
}

int main(int argc, char** argv) {
  ::testing::InitGoogleTest(&argc, argv);
  return RUN_ALL_TESTS();
}
