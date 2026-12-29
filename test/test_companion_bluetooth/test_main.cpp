#include <gtest/gtest.h>
#include <string>
#include "../../examples/companion_radio/CompanionBluetooth.h"

// Like the real one, it may not be used before it was started.
static bool s_begun, s_memory;
static int s_starts;
class FakeLink : public BaseSerialInterface {
public:
  bool on = false, connected = false;
  int loops = 0;
  void need() const { EXPECT_TRUE(s_begun) << "used before the start"; }
  void enable() override { need(); on = true; }
  void disable() override { need(); on = connected = false; }
  bool isEnabled() const override { need(); return on; }
  bool isConnected() const override { need(); return connected; }
  void loop() override { need(); loops++; }
  bool isWriteBusy() const override { need(); return true; }
  size_t writeFrame(const uint8_t*, size_t len) override { need(); return len; }
  size_t checkRecvFrame(uint8_t*) override { need(); return 7; }
};
static bool start() { s_starts++; return s_begun = s_memory; }

class BluetoothTest : public ::testing::Test {
protected:
  FakeLink link;
  CompanionBluetooth ble{link, start};
  uint8_t frame[MAX_FRAME_SIZE] = {};
  void SetUp() override { s_begun = false; s_memory = true; s_starts = 0; }
};

TEST_F(BluetoothTest, OffIsNeverStarted) {
  ble.setWanted(false);
  ble.enable();   // as at boot, together with the other interfaces
  ble.loop();
  EXPECT_FALSE(ble.isEnabled());
  EXPECT_FALSE(ble.isConnected());
  EXPECT_FALSE(ble.isWriteBusy());
  EXPECT_EQ(0u, ble.writeFrame(frame, 5));
  EXPECT_EQ(0u, ble.checkRecvFrame(frame));
  ble.disable();
  EXPECT_TRUE(ble.turn(false));
  EXPECT_EQ(0, s_starts);
}

TEST_F(BluetoothTest, TheSavedChoiceStartsItAtBoot) {
  ble.setWanted(true);
  EXPECT_EQ(0, s_starts);
  ble.enable();
  EXPECT_TRUE(ble.isEnabled());
  link.connected = true;
  EXPECT_TRUE(ble.isConnected());
  EXPECT_TRUE(ble.isWriteBusy());
  EXPECT_EQ(5u, ble.writeFrame(frame, 5));
  EXPECT_EQ(7u, ble.checkRecvFrame(frame));
  ble.loop();
  EXPECT_EQ(1, link.loops);
}

TEST_F(BluetoothTest, SwitchedWhileItRuns) {
  ble.enable();
  EXPECT_TRUE(ble.turn(true));
  EXPECT_TRUE(ble.isEnabled());
  link.connected = true;
  EXPECT_TRUE(ble.turn(false));
  EXPECT_FALSE(ble.isEnabled());
  EXPECT_FALSE(link.on);
  EXPECT_EQ(0u, ble.checkRecvFrame(frame));
  EXPECT_TRUE(ble.turn(true));
  EXPECT_TRUE(ble.isEnabled());
  EXPECT_EQ(1, s_starts);   // it starts once
}

TEST_F(BluetoothTest, WithoutMemoryItStaysOff) {
  s_memory = false;
  EXPECT_FALSE(ble.turn(true));
  EXPECT_FALSE(ble.isEnabled());
  ble.enable();
  EXPECT_EQ(1, s_starts);   // not again by itself
  s_memory = true;
  EXPECT_TRUE(ble.turn(true));
}

TEST_F(BluetoothTest, Commands) {
  typedef CompanionBluetooth::Command C;
  EXPECT_EQ(C::Get, CompanionBluetooth::parse("get ble.enabled"));
  for (const char* c : {"set ble.enabled 1", "set ble.enabled on"}) EXPECT_EQ(C::On, CompanionBluetooth::parse(c));
  for (const char* c : {"set ble.enabled 0", "set ble.enabled off"}) EXPECT_EQ(C::Off, CompanionBluetooth::parse(c));
  for (const char* c : {"set ble.enabled", "set ble.enabled ", "set ble.enabled 2", "set ble.enabled onn"}) EXPECT_EQ(C::Invalid, CompanionBluetooth::parse(c)) << c;
  for (const char* c : {"get ble.name", "set ble.name x", "get ble.enabledx", "set ble.enabledx 1", ""}) EXPECT_EQ(C::None, CompanionBluetooth::parse(c)) << c;
}

TEST_F(BluetoothTest, RoomForThePage) {
  EXPECT_TRUE(CompanionBluetooth::fits(220 * 1024, 110 * 1024));   // a V4 with the page
  EXPECT_TRUE(CompanionBluetooth::fits(100 * 1024, 86 * 1024));    // a Wireless Tracker V1 with the page
  EXPECT_FALSE(CompanionBluetooth::fits(80 * 1024, 70 * 1024));
  EXPECT_FALSE(CompanionBluetooth::fits(220 * 1024, 30 * 1024));
}

int main(int argc, char** argv) {
  ::testing::InitGoogleTest(&argc, argv);
  return RUN_ALL_TESTS();
}
