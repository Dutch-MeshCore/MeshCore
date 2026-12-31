#include <gtest/gtest.h>
#include <fstream>
#include <regex>
#include <sstream>
#include <string>

// The firmware builds these with this flag.
#define WITH_MQTT_BRIDGE
#include <helpers/MQTTFrequencyError.h>
#include "../../src/helpers/MQTTMessageBuilder.cpp"

class FrequencyError : public ::testing::Test {
protected:
  mesh::Packet packet;
  JsonDocument doc;
  char out[2048];
  const uint8_t raw[4] = { 0x15, 0x00, 0xD9, 0x01 };
  size_t len = 0;

  void SetUp() override {
    ASSERT_TRUE(packet.readFrom(raw, sizeof(raw)));
    struct timeval heard = { 1798545600, 0 };
    len = MQTTMessageBuilder::buildPacketJSONFromRaw(doc, raw, sizeof(raw), &packet, false, "n", "ID", heard,
                                                     5.0f, -90.0f, 0.5f, nullptr, out, sizeof(out));
    ASSERT_GT(len, 0u);
  }
};

TEST_F(FrequencyError, IsAddedToAPacketMessage) {
  for (int32_t hz : { 0, 7, -112, 31250, -2147483647 }) {
    SetUp();
    const std::string before(out, len);
    const size_t now = mqttAddFrequencyError(out, len, sizeof(out), hz);
    EXPECT_EQ(strlen(out), now);
    JsonDocument old_msg, msg;
    ASSERT_FALSE(deserializeJson(old_msg, before));
    ASSERT_FALSE(deserializeJson(msg, out));
    EXPECT_EQ(std::to_string(hz), msg["freq_error"].as<std::string>());
    EXPECT_TRUE(old_msg["freq_error"].isNull());
    msg.remove("freq_error");
    EXPECT_EQ(old_msg, msg);             // and nothing else changed
  }
}

TEST_F(FrequencyError, AMessageStaysWholeWithoutAValueOrRoom) {
  const std::string before(out, len);
  EXPECT_EQ(len, mqttAddFrequencyError(out, len, sizeof(out), MQTT_FREQ_ERROR_UNKNOWN));
  EXPECT_EQ(before, out);
  for (size_t room = 0; room < 30; room++) {
    SetUp();
    std::string small(out, len);
    small.resize(len + room + 1, '#');   // one past the buffer
    const size_t now = mqttAddFrequencyError(&small[0], len, len + room, -112);
    EXPECT_EQ('#', small[len + room]) << room;
    JsonDocument msg;
    ASSERT_FALSE(deserializeJson(msg, small.data(), now)) << room;
    EXPECT_EQ(now > len, !msg["freq_error"].isNull()) << room;
  }
  char none[8] = "";
  EXPECT_EQ(0u, mqttAddFrequencyError(none, 0, sizeof(none), 5));
}

// Auto: our own brokers, and nobody else without a word of the operator.
TEST(FrequencyErrorBrokers, AutoIsOnlyForOurOwn) {
  for (const char* yes : { "dutchmeshcore-1", "dutchmeshcore-2", "meshcore-analyzer-eu" })
    EXPECT_TRUE(mqttFrequencyErrorForPreset(yes)) << yes;
  for (const char* no : { "", "none", "custom", "analyzer-us", "analyzer-eu", "meshrank", "letsmesh" })
    EXPECT_FALSE(mqttFrequencyErrorForPreset(no)) << no;
  EXPECT_FALSE(mqttFrequencyErrorForPreset(nullptr));
}

TEST(FrequencyErrorBrokers, TheSettingOfASlotDecides) {
  MQTTPrefs prefs;
  memset(&prefs, 0, sizeof(prefs));
  const char* presets[6] = { "dutchmeshcore-1", "dutchmeshcore-2", "custom", "analyzer-us", "meshrank", "dutchmeshcore-1" };
  for (int i = 0; i < 6; i++) strcpy(prefs.mqtt_slot_preset[i], presets[i]);
  EXPECT_EQ(0x23, mqttFrequencyErrorSlots(&prefs, 6));
  EXPECT_EQ(0x03, mqttFrequencyErrorSlots(&prefs, 3));    // a board with fewer slots
  EXPECT_EQ(0x23, mqttFrequencyErrorSlots(&prefs, 99));
  prefs.mqtt_slot_freq_error[0] = MQTT_FREQ_ERROR_OFF;
  prefs.mqtt_slot_freq_error[2] = MQTT_FREQ_ERROR_ON;
  prefs.mqtt_slot_freq_error[3] = MQTT_FREQ_ERROR_ON;
  prefs.mqtt_slot_freq_error[5] = 9;                      // damaged: not sent
  EXPECT_EQ(0x0E, mqttFrequencyErrorSlots(&prefs, 6));
  EXPECT_EQ(0, mqttFrequencyErrorSlots(nullptr, 6));
}

// ---- the bridge and the radio need a board, so these read their source

static std::string readSource(const char* path) {
  std::ifstream file(path);
  EXPECT_TRUE(file.is_open()) << "cannot read " << path;
  std::stringstream s;
  s << file.rdbuf();
  std::string text = std::regex_replace(s.str(), std::regex("//[^\n]*"), "");
  return std::regex_replace(text, std::regex("\\s+"), " ");
}

static std::string between(const std::string& text, const char* from, const char* to) {
  const size_t a = text.find(from), b = text.find(to, a == std::string::npos ? 0 : a + 1);
  EXPECT_NE(std::string::npos, a) << from;
  EXPECT_NE(std::string::npos, b) << to;
  return a == std::string::npos || b == std::string::npos ? "" : text.substr(a, b - a);
}

// The radio overwrites it with that of the next packet.
TEST(FrequencyErrorHooks, IsReadBeforeTheRadioListensAgain) {
  const std::string recv = between(readSource("src/helpers/radiolib/RadioLibWrappers.cpp"), "int RadioLibWrapper::recvRaw(", " return len; }");
  const size_t read = recv.find("_freq_error_ok = err == RADIOLIB_ERR_NONE && readFrequencyError(_freq_error);");
  ASSERT_NE(std::string::npos, read);
  EXPECT_LT(recv.find("_radio->readData(bytes, len);"), read);
  EXPECT_LT(read, recv.find("tryStartRxDuty()"));
}

// Other brokers first, with the message as it always was.
TEST(FrequencyErrorHooks, OtherBrokersGetTheMessageBeforeItIsAdded) {
  const std::string send = between(readSource("src/helpers/bridges/MQTTBridge.cpp"), "bool MQTTBridge::publishPacket(", "bool MQTTBridge::publishRaw(");
  EXPECT_NE(std::string::npos, send.find("for (int with_error = 0; with_error < 2; with_error++) { if (with_error) { if (!error_slots) break; len = mqttAddFrequencyError("));
  EXPECT_NE(std::string::npos, send.find("if (((error_slots >> i) & 1) != with_error) continue;"));
  EXPECT_NE(std::string::npos, send.find("mqttFrequencyErrorSlots(_obs, RUNTIME_MQTT_SLOTS)"));
}

// 0 Hz is a real value, so an item of the queue starts as unknown.
TEST(FrequencyErrorHooks, AQueuedPacketStartsWithoutAValue) {
  const std::string queue = between(readSource("src/helpers/bridges/MQTTBridge.cpp"), "void MQTTBridge::queuePacket(", "void MQTTBridge::dequeuePacket(");
  const std::regex start("queued\\.rssi = 0\\.0f; queued\\.freq_error = MQTT_FREQ_ERROR_UNKNOWN;");
  EXPECT_EQ(2, std::distance(std::sregex_iterator(queue.begin(), queue.end(), start), std::sregex_iterator()));
}

int main(int argc, char** argv) {
  ::testing::InitGoogleTest(&argc, argv);
  return RUN_ALL_TESTS();
}
