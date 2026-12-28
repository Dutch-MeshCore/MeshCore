#include <gtest/gtest.h>
#include <string>
#include "../../src/helpers/esp32/WebPortHandover.h"

// Port 80 as `ota start` finds it.
struct FakePort {
  uint32_t free_after = 0;    // ms
  int refusals = 0;           // of open(), before it works
  uint32_t now = 0;
  int opened_while_busy = 0;
  bool free() { return now >= free_after; }
  bool open() {
    if (!free()) opened_while_busy++;
    return refusals-- <= 0;
  }
  void wait(uint32_t ms) { now += ms; }
};

TEST(OpenWebPort, AFreePortOpensAtOnce) {
  FakePort port;
  EXPECT_TRUE(openWebPort(port, 500));
  EXPECT_EQ(0u, port.now);
}

TEST(OpenWebPort, WaitsForTheOldListener) {
  FakePort port;
  port.free_after = 200;
  EXPECT_TRUE(openWebPort(port, 500));
  EXPECT_EQ(200u, port.now);
  EXPECT_EQ(0, port.opened_while_busy);
}

TEST(OpenWebPort, TriesAgainWhenOpeningFails) {
  FakePort port;
  port.refusals = 3;
  EXPECT_TRUE(openWebPort(port, 500));
}

TEST(OpenWebPort, GivesUpWhenThePortStaysBusy) {
  FakePort busy;
  busy.free_after = 100000;
  EXPECT_FALSE(openWebPort(busy, 500));
  EXPECT_EQ(500u, busy.now);
  EXPECT_EQ(0, busy.opened_while_busy);

  FakePort refuses;
  refuses.refusals = 1000;
  EXPECT_FALSE(openWebPort(refuses, 500));
  EXPECT_EQ(500u, refuses.now);
}

TEST(WebPortHold, AFailedDownloadDoesNotOpenThePortUnderTheUpdatePage) {
  WebPortHold hold;
  EXPECT_FALSE(hold.any());
  hold.add(WebPortHold::UpdatePage);
  hold.add(WebPortHold::Download);
  hold.remove(WebPortHold::Download);
  EXPECT_TRUE(hold.any());
  hold.remove(WebPortHold::UpdatePage);
  EXPECT_FALSE(hold.any());
}

TEST(WebPortHold, SaysWhatHoldsThePort) {
  WebPortHold hold;
  hold.add(WebPortHold::Download);
  EXPECT_EQ("closed for an update", std::string(hold.text()));
  hold.add(WebPortHold::UpdatePage);   // stays after the download
  EXPECT_EQ("closed, update page open until a restart", std::string(hold.text()));
}

int main(int argc, char** argv) { ::testing::InitGoogleTest(&argc, argv); return RUN_ALL_TESTS(); }
