// Taken from Elektr0Vodka/meshcomod, commit d07ed8d7, MIT license
#include <gtest/gtest.h>
#include <helpers/CompanionConnectionCounter.h>

TEST(CompanionConnectionCounter, NoIdBeforeTheFirstConnection) {
  CompanionConnectionCounter c;
  EXPECT_EQ(0u, c.id(false));
  c.update(false);
  EXPECT_EQ(0u, c.id(false));
}
TEST(CompanionConnectionCounter, IdStaysTheSameWhileConnected) {
  CompanionConnectionCounter c;
  c.update(true);
  uint32_t first = c.id(true);
  EXPECT_NE(0u, first);
  c.update(true);
  EXPECT_EQ(first, c.id(true));
}
TEST(CompanionConnectionCounter, NextConnectionGetsANewId) {
  CompanionConnectionCounter c;
  c.update(true);
  uint32_t first = c.id(true);
  c.update(false);
  EXPECT_EQ(0u, c.id(false));
  EXPECT_EQ(0u, c.id(true));   // connected again, but update() has not seen it yet
  c.update(true);
  EXPECT_NE(0u, c.id(true));
  EXPECT_NE(first, c.id(true));
}
TEST(CompanionConnectionCounter, NoIdAsSoonAsTheConnectionIsGone) {
  CompanionConnectionCounter c;
  c.update(true);
  EXPECT_EQ(0u, c.id(false));
}
TEST(CompanionConnectionCounter, WrapSkipsZero) {
  CompanionConnectionCounter c(0xFFFFFFFF);
  c.update(true);
  EXPECT_EQ(1u, c.id(true));
}

int main(int argc, char** argv) { ::testing::InitGoogleTest(&argc, argv); return RUN_ALL_TESTS(); }
