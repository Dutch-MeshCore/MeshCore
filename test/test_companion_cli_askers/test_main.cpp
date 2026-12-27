#include <gtest/gtest.h>
#include "../../examples/companion_radio/CompanionCliAskers.h"

static const CompanionClientRef A{0, 1}, B{1, 2}, A2{0, 9};   // A2: the next connection on the door of A
static const uint32_t MAX_AGE = CompanionCliAskers<>::COMPANION_CLI_ANSWER_MAX_AGE;

struct CliAskersTest : ::testing::Test {
  CompanionCliAskers<> a;
  uint8_t node[6] = {1, 2, 3, 4, 5, 6};
  void fill(CompanionClientRef w, uint32_t now) {   // 32 questions to other nodes
    for (int i = 0; i < 32; i++) { uint8_t n[6] = {(uint8_t)(20 + i)}; a.note(w, n, "ver", now); }
  }
};

TEST_F(CliAskersTest, PrefixFindsTheAsker) {
  a.note(A, node, "01|get name", 0); a.note(B, node, "02|ver", 0);
  EXPECT_TRUE(sameClient(B, a.owner(node, "02|v1", 1)));
  EXPECT_TRUE(sameClient(A, a.owner(node, "01|x", 1)));
  EXPECT_EQ(0u, a.owner(node, "01|x", 1).conn);        // answered already
}
TEST_F(CliAskersTest, AmbiguousAnswerGoesToNobody) {
  a.note(A, node, "get name", 0); a.note(B, node, "ver", 0);
  EXPECT_EQ(0u, a.owner(node, "> x", 1).conn);
  EXPECT_EQ(0u, a.owner(node, "> y", 1).conn);         // and stays so for the next one
}
TEST_F(CliAskersTest, FullTableKeepsTheOtherClientsQuestion) {
  a.note(A, node, "ver", 0);
  for (int i = 0; i < 20; i++) a.note(B, node, "ver", 1);
  EXPECT_EQ(0u, a.owner(node, "v1", 2).conn);
}
TEST_F(CliAskersTest, OldQuestionHasNoOwner) {
  a.note(A, node, "ver", 0);
  EXPECT_EQ(0u, a.owner(node, "v1", MAX_AGE + 1).conn);
}
TEST_F(CliAskersTest, OneAskerNeedsNoPrefix) {
  a.note(A, node, "ver", 0); a.note(A, node, "get name", 0);
  EXPECT_TRUE(sameClient(A, a.owner(node, "v1", 1)));
  EXPECT_TRUE(sameClient(A, a.owner(node, "> x", 1)));
}

TEST_F(CliAskersTest, OpenAndDroppedQuestionsAreKnown) {
  uint8_t other[6] = {7};
  EXPECT_FALSE(a.isAsked(node, 0));
  a.note(A, node, "ver", 0);
  EXPECT_TRUE(a.isAsked(node, 1)); EXPECT_FALSE(a.isAsked(other, 1));
  fill(A, 2);
  EXPECT_TRUE(a.isAsked(node, 3));                       // it lost its place
  EXPECT_FALSE(a.isAsked(node, MAX_AGE + 1));
}

TEST_F(CliAskersTest, TwoAskersWithTheSamePrefix) {
  a.note(A, node, "01|get password", 0); a.note(B, node, "01|ver", 0);
  EXPECT_EQ(0u, a.owner(node, "01|x", 1).conn);
  EXPECT_EQ(0u, a.owner(node, "01|y", 1).conn);
}
TEST_F(CliAskersTest, SamePrefixTwiceFromOneClient) {
  a.note(A, node, "01|ver", 0); a.note(A, node, "01|get name", 0);
  EXPECT_TRUE(sameClient(A, a.owner(node, "01|x", 1)));
  EXPECT_TRUE(sameClient(A, a.owner(node, "01|y", 1)));
  EXPECT_EQ(0u, a.owner(node, "01|z", 1).conn);
}
// A text can look like it has a prefix: the name "|NL| North" comes as "> |NL| North".
TEST_F(CliAskersTest, PrefixThatNobodyAskedWithIsNone) {
  a.note(B, node, "get name", 0);
  EXPECT_TRUE(sameClient(B, a.owner(node, "> |", 1)));
  a.note(A, node, "ver", 2); a.note(B, node, "get name", 2);
  EXPECT_EQ(0u, a.owner(node, "> |", 3).conn);
}
TEST_F(CliAskersTest, PrefixOfADroppedQuestionIsOne) {
  a.note(A, node, "07|get password", 0); fill(A, 1); a.note(B, node, "ver", 2);
  EXPECT_EQ(0u, a.owner(node, "07|secret", 3).conn);
  a.note(B, node, "get name", MAX_AGE + 9);
  EXPECT_TRUE(sameClient(B, a.owner(node, "07|x", MAX_AGE + 10)));   // forgotten by then
}
TEST_F(CliAskersTest, PrefixOfADroppedQuestionOfAnEarlierConnection) {
  a.note(A, node, "07|get password", 0); fill(A, 1); a.note(A2, node, "ver", 2);
  EXPECT_EQ(0u, a.owner(node, "07|secret", 3).conn);
}
TEST_F(CliAskersTest, RemembersThirtyTwoQuestions) {
  a.note(A, node, "ver", 0);
  for (int i = 0; i < 31; i++) { uint8_t n[6] = {(uint8_t)(20 + i)}; a.note(A, n, "ver", 0); }
  EXPECT_TRUE(sameClient(A, a.owner(node, "v1", 1)));
}
TEST_F(CliAskersTest, AnswerWithoutPrefixConsidersEveryOpenQuestion) {
  a.note(A, node, "01|ver", 0); a.note(B, node, "ver", 0);
  EXPECT_EQ(0u, a.owner(node, "v1", 1).conn);
  EXPECT_TRUE(sameClient(A, a.owner(node, "01|v1", 1)));
  EXPECT_TRUE(sameClient(B, a.owner(node, "v1", 1)));
}
TEST_F(CliAskersTest, OtherNodeDoesNotCount) {
  uint8_t other[6] = {1, 2, 3, 4, 5, 7};
  a.note(A, node, "ver", 0); a.note(B, other, "ver", 0);
  EXPECT_TRUE(sameClient(A, a.owner(node, "v1", 1)));
  EXPECT_EQ(0u, a.owner(node, "v1", 1).conn);
  EXPECT_TRUE(sameClient(B, a.owner(other, "v1", 1)));
}
TEST_F(CliAskersTest, LaterConnectionOfTheSameDoorGetsTheAnswer) {
  a.note(A, node, "ver", 0); a.note(A2, node, "ver", 1);
  EXPECT_TRUE(sameClient(A2, a.owner(node, "v1", 2)));
  EXPECT_TRUE(sameClient(A2, a.owner(node, "v1", 3)));   // the first can have been for A
  EXPECT_EQ(0u, a.owner(node, "v1", 4).conn);
}
TEST_F(CliAskersTest, LaterConnectionNeedsAQuestionThatFits) {
  uint8_t other[6] = {7};
  a.note(A, node, "01|get password", 0); a.note(A2, other, "ver", 1); a.note(A2, node, "02|ver", 1);
  EXPECT_TRUE(sameClient(A, a.owner(node, "01|x", 2)));
  a.note(A, node, "get password", 3);
  EXPECT_TRUE(sameClient(A, a.owner(node, "> x", 4)));   // A2 asked with a prefix only
  a.note(A, node, "03|ver", 5);
  EXPECT_TRUE(sameClient(A, a.owner(node, "x", 6)));
}
TEST_F(CliAskersTest, AnotherDoorKeepsItInDoubt) {
  a.note(A, node, "ver", 0); a.note(B, node, "ver", 0); a.note(A2, node, "ver", 1);
  EXPECT_EQ(0u, a.owner(node, "v1", 2).conn);
}
TEST_F(CliAskersTest, DroppedQuestionOfAnEarlierConnection) {
  a.note(A, node, "ver", 0); fill(A, 1); a.note(A2, node, "ver", 2);
  EXPECT_TRUE(sameClient(A2, a.owner(node, "v1", 3)));
  EXPECT_TRUE(sameClient(A2, a.owner(node, "v1", 4)));   // the first can have been for A
  a.note(B, node, "ver", 5);
  EXPECT_EQ(0u, a.owner(node, "v1", 6).conn);
}
TEST_F(CliAskersTest, QuestionOfADepartedClientStillCounts) {
  a.note({0, 0}, node, "get password", 0); a.note(B, node, "ver", 0);
  EXPECT_EQ(0u, a.owner(node, "> x", 1).conn);
}
TEST_F(CliAskersTest, ShortTextsHaveNoPrefix) {
  a.note(A, node, "", 0); a.note(A, node, "a", 0); a.note(A, node, "ab", 0);
  EXPECT_TRUE(sameClient(A, a.owner(node, "", 1)));
  EXPECT_TRUE(sameClient(A, a.owner(node, "|", 1)));
}
TEST_F(CliAskersTest, LimitAndClockRollover) {
  const uint32_t at = 0xFFFFFF00u;
  a.note(A, node, "ver", at); a.note(A, node, "ver", at);
  EXPECT_TRUE(sameClient(A, a.owner(node, "v1", at + 500)));    // after the rollover
  EXPECT_TRUE(sameClient(A, a.owner(node, "v1", at + MAX_AGE)));
  a.note(A, node, "ver", at);
  EXPECT_EQ(0u, a.owner(node, "v1", at + MAX_AGE + 1).conn);
  EXPECT_EQ(0u, a.owner(node, "v1", at + 1).conn);              // gone for good
}

TEST(CliAskersFull, ClientWithTheMostLosesItsOldest) {
  CompanionCliAskers<4> a;
  uint8_t n1[6] = {1}, n2[6] = {2}, n3[6] = {3}, n4[6] = {4}, n5[6] = {5};
  a.note(A, n1, "ver", 0); a.note(B, n2, "ver", 0); a.note(B, n3, "ver", 0); a.note(B, n4, "ver", 0);
  a.note(A, n5, "ver", 0);                                  // B has the most
  EXPECT_EQ(0u, a.owner(n2, "v1", 1).conn);
  EXPECT_TRUE(sameClient(A, a.owner(n1, "v1", 1)));
  EXPECT_TRUE(sameClient(B, a.owner(n3, "v1", 1)));
}

// A question that is too old takes no place, so nobody else loses one for it.
TEST(CliAskersFull, OldQuestionsMakeRoomFirst) {
  CompanionCliAskers<2> a;
  uint8_t n1[6] = {1}, n2[6] = {2}, n3[6] = {3};
  a.note(B, n1, "ver", 0);
  a.note(A, n2, "ver", MAX_AGE + 1); a.note(A, n3, "ver", MAX_AGE + 1);
  EXPECT_TRUE(sameClient(A, a.owner(n2, "v1", MAX_AGE + 2)));
}

TEST(CliAskersFull, EqualShareLosesItsOwn) {
  CompanionCliAskers<4> a;
  uint8_t n1[6] = {1}, n2[6] = {2}, n3[6] = {3}, n4[6] = {4}, n5[6] = {5};
  a.note(A, n1, "ver", 0); a.note(A, n2, "ver", 0); a.note(B, n3, "ver", 0); a.note(B, n4, "ver", 0);
  a.note(B, n5, "ver", 0);
  EXPECT_EQ(0u, a.owner(n3, "v1", 1).conn);
  EXPECT_TRUE(sameClient(A, a.owner(n1, "v1", 1)));
}

// The leftovers of earlier connections go before the questions of the present one.
TEST(CliAskersFull, DoorLosesItsOldest) {
  CompanionCliAskers<3> a;
  uint8_t n1[6] = {1}, n2[6] = {2}, n3[6] = {3}, n4[6] = {4};
  a.note(A, n1, "ver", 0); a.note(A2, n2, "ver", 0); a.note(A2, n3, "ver", 0); a.note(A2, n4, "ver", 0);
  EXPECT_TRUE(sameClient(A2, a.owner(n2, "v1", 1)));
}

TEST_F(CliAskersTest, AnswerToADroppedQuestionGoesToNobody) {
  a.note(A, node, "01|get guest.password", 0); a.note(B, node, "01|ver", 1);
  fill(A, 2);
  EXPECT_EQ(0u, a.owner(node, "01|> secret", 3).conn);
}
TEST_F(CliAskersTest, AnswerWithoutPrefixAfterADropGoesToNobody) {
  a.note(A, node, "get guest.password", 0); a.note(B, node, "ver", 1);
  fill(A, 2);
  EXPECT_EQ(0u, a.owner(node, "> secret", 3).conn);
  EXPECT_TRUE(sameClient(B, a.owner(node, "v1", MAX_AGE + 1)));   // the dropped one no longer counts
}
TEST_F(CliAskersTest, OwnDroppedQuestionChangesNothing) {
  a.note(A, node, "ver", 0); fill(A, 1); a.note(A, node, "get name", 2);
  EXPECT_TRUE(sameClient(A, a.owner(node, "v1", 3)));
}
TEST_F(CliAskersTest, AnswerToAnOwnDroppedQuestionDoesNotFreeTheNextOne) {
  a.note(A, node, "ver", 0); fill(A, 1); a.note(A, node, "get guest.password", 60000);
  EXPECT_TRUE(sameClient(A, a.owner(node, "v1", 60001)));
  a.note(B, node, "ver", 125000);
  EXPECT_EQ(0u, a.owner(node, "> secret", 125001).conn);
}
TEST_F(CliAskersTest, SpacesBeforeThePrefixAreSkipped) {
  a.note(A, node, " 01|get guest.password", 0); a.note(B, node, "01|ver", 0);
  EXPECT_EQ(0u, a.owner(node, "01|> secret", 1).conn);
}
TEST_F(CliAskersTest, AnswerWithoutPrefixIsForTheQuestionWithoutOne) {
  a.note(A, node, "01|ver", 0); a.note(A, node, "ver", 0);
  EXPECT_TRUE(sameClient(A, a.owner(node, "v1", 1)));
  EXPECT_TRUE(sameClient(A, a.owner(node, "01|v1", 1)));
}

int main(int argc, char** argv) {
  ::testing::InitGoogleTest(&argc, argv);
  return RUN_ALL_TESTS();
}
