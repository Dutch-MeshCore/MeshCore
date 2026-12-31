#include <gtest/gtest.h>
#include <string>

#include <helpers/MQTTReceptionTime.h>
// The firmware builds it with this flag. env:native has no other user of the file.
#define WITH_MQTT_BRIDGE
#include "../../src/helpers/MQTTMessageBuilder.cpp"

static const long NOON = 1798545600;   // 2026-12-29 12:00:00 UTC

static struct timeval at(long sec, long usec) {
  struct timeval tv;
  tv.tv_sec = sec;
  tv.tv_usec = usec;
  return tv;
}

static void expectTime(long sec, long usec, struct timeval got) {
  EXPECT_EQ(sec, (long)got.tv_sec);
  EXPECT_EQ(usec, (long)got.tv_usec);
}

TEST(ReceptionTime, IsNowForAPacketThatDidNotWait) {
  expectTime(NOON, 250000, mqttReceptionTime(at(NOON, 250000), 5000, 5000));
}

TEST(ReceptionTime, GoesBackByTheTimeInTheQueue) {
  expectTime(NOON - 1, 750000, mqttReceptionTime(at(NOON, 250000), 5500, 5000));
  expectTime(NOON - 2, 250000, mqttReceptionTime(at(NOON, 250000), 7000, 5000));
  // The queue waits up to 5 minutes for a broker.
  expectTime(NOON - 300, 0, mqttReceptionTime(at(NOON, 0), 305000, 5000));
}

TEST(ReceptionTime, KeepsCountingWhenMillisStartsAgain) {
  expectTime(NOON - 2, 0, mqttReceptionTime(at(NOON, 0), 500, 0xFFFFFFFFu - 1499));
  // 0 is a time as any other, not "unknown"
  expectTime(NOON - 3, 0, mqttReceptionTime(at(NOON, 0), 3000, 0));
}

// Heard before the first NTP answer, sent after it: the clock of now is the right one to count from.
TEST(ReceptionTime, IsRightForAPacketFromBeforeTheClockWasSet) {
  const uint32_t heard_ms = 8000, sent_ms = 20000;
  expectTime(NOON - 12, 0, mqttReceptionTime(at(NOON, 0), sent_ms, heard_ms));
}

// A clock that was never set starts at 1970. A time before that has no meaning, and no text.
TEST(ReceptionTime, NeverGoesBefore1970) {
  expectTime(3, 100000, mqttReceptionTime(at(3, 100000), 9000, 1000));
  expectTime(0, 0, mqttReceptionTime(at(8, 0), 9000, 1000));
}

// ---- in the messages

class ReceptionTimeJson : public ::testing::Test {
protected:
  mesh::Packet packet;
  JsonDocument doc;
  char out[2048];
  const uint8_t raw[4] = { 0x15, 0x00, 0xD9, 0x01 };
  const struct timeval heard = at(NOON - 1, 750000);

  void SetUp() override { ASSERT_TRUE(packet.readFrom(raw, sizeof(raw))); }

  void expectHeard(int len) {
    ASSERT_GT(len, 0);
    JsonDocument msg;
    ASSERT_FALSE(deserializeJson(msg, out));
    EXPECT_STREQ("2026-12-29T11:59:59.750000+00:00", msg["timestamp"]);
    if (msg["type"] == "RAW") return;
    EXPECT_STREQ("11:59:59", msg["time"]);
    EXPECT_STREQ("29/12/2026", msg["date"]);
  }
};

TEST_F(ReceptionTimeJson, IsInThePacketMessage) {
  expectHeard(MQTTMessageBuilder::buildPacketJSONFromRaw(doc, raw, sizeof(raw), &packet, false, "n", "ID", heard,
                                                         5.0f, -90.0f, 0.5f, nullptr, out, sizeof(out)));
}

TEST_F(ReceptionTimeJson, IsInThePacketMessageWithoutRadioBytes) {
  expectHeard(MQTTMessageBuilder::buildPacketJSON(doc, &packet, false, "n", "ID", heard, nullptr, out, sizeof(out)));
}

TEST_F(ReceptionTimeJson, IsInTheRawMessage) {
  expectHeard(MQTTMessageBuilder::buildRawJSON(doc, &packet, "n", "ID", heard, nullptr, out, sizeof(out)));
}

int main(int argc, char** argv) {
  ::testing::InitGoogleTest(&argc, argv);
  return RUN_ALL_TESTS();
}
