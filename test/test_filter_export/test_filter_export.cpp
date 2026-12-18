#include <gtest/gtest.h>

#include <ArduinoJson.h>
#include <string>

// The mapping from the repeater Filter into the observer exports: the MQTT
// `filter` topic view (and its JSON) and the SNMP filter group. Drives a real
// Filter through its CLI and packets, then checks what the exports say.
#include "../../examples/simple_repeater/FilterExport.h"
#include <helpers/MQTTFilterStatsJson.h>

// src/Identity.cpp needs the ed25519 library, which the native env does not
// build. ClientACL only needs the default constructor.
mesh::Identity::Identity() { memset(pub_key, 0, sizeof(pub_key)); }

namespace {

const uint32_t NOW = 1780000000;   // a set clock (after MessageAge::CLOCK_SET_AFTER)

class FixedClock : public mesh::RTCClock {
  uint32_t _now = NOW;
public:
  uint32_t getCurrentTime() override { return _now; }
  void setCurrentTime(uint32_t time) override { _now = time; }
};

mesh::Packet makePacket(uint8_t route, uint8_t type, uint8_t hops, uint8_t hash_size = 1) {
  mesh::Packet p;
  p.header = route | (type << PH_TYPE_SHIFT);
  p.setPathHashSizeAndCount(hash_size, hops);
  p.transport_codes[0] = 0;
  p.transport_codes[1] = 0;
  memset(p.path, 0, sizeof(p.path));
  memset(p.payload, 0, sizeof(p.payload));
  p.payload_len = 20;
  return p;
}

mesh::Packet flood(uint8_t type, uint8_t hops) { return makePacket(ROUTE_TYPE_FLOOD, type, hops); }

// A flood whose 2-byte path names the same repeater twice.
mesh::Packet looped(uint8_t type) {
  mesh::Packet p = makePacket(ROUTE_TYPE_FLOOD, type, 3, 2);
  const uint8_t path[] = { 0xA1, 0xB2, 0xC3, 0xD4, 0xA1, 0xB2 };
  memcpy(p.path, path, sizeof(path));
  return p;
}

mesh::Packet advert(uint8_t key_byte, uint32_t ts) {
  mesh::Packet p = flood(PAYLOAD_TYPE_ADVERT, 0);
  memset(p.payload, key_byte, ADVTIME_KEY_LEN);
  memcpy(&p.payload[ADVTIME_KEY_LEN], &ts, 4);
  p.payload_len = ADVTIME_KEY_LEN + 4 + 64;
  return p;
}

struct ExportTest : ::testing::Test {
  ClientACL acl;
  FixedClock clock;
  FsMock fs{true};
  Filter filter{acl, clock};

  void SetUp() override {
    g_mock_millis = 1000;
    ASSERT_TRUE(filter.load(&fs));
  }

  void run(const char* cmd) {
    char buf[160];
    char reply[FILTER_REPLY_SIZE] = "";
    strncpy(buf, cmd, sizeof(buf) - 1);
    buf[sizeof(buf) - 1] = '\0';
    filter.handleCommand(&fs, buf, reply);
  }

  MQTTFilterStatsView view() {
    MQTTFilterStatsView v;
    FilterExport::fillRules(v, filter, g_mock_millis);
    return v;
  }

  SNMPFilterTotals snmp() {
    SNMPFilterTotals t;
    FilterExport::fillSnmp(t, filter, g_mock_millis);
    return t;
  }

  std::string json() {
    MQTTFilterStatsView v = view();
    JsonDocument doc;
    JsonObject root = doc.to<JsonObject>();
    MQTTFilterStatsJson::fill(root, v);
    std::string out;
    serializeJson(root, out);
    return out;
  }
};

}  // namespace

TEST_F(ExportTest, DefaultsAreOffWithNothingCounted) {
  MQTTFilterStatsView v = view();
  EXPECT_FALSE(v.loop_enabled);
  EXPECT_FALSE(v.whitelist_enabled);
  EXPECT_EQ(0, v.whitelist_channels);
  EXPECT_FALSE(v.multipart_enabled);
  EXPECT_FALSE(v.advert_time_enabled);
  EXPECT_EQ(ADVTIME_SKEW_DEFAULT, v.advert_skew_mins);
  EXPECT_FALSE(v.flow_enabled);
  EXPECT_FALSE(v.flow_direct);
  EXPECT_EQ(FLOW_ACL_DEFAULT, v.flow_acl_mult);
  EXPECT_EQ(FLOW_SLOTS, v.flow_slots);
  EXPECT_EQ(0, v.flow_tracked);
  for (int i = 0; i < MQTTFilterStatsView::TYPE_COUNT; i++) {
    EXPECT_EQ(MQTTFilterStatsView::UNSCOPED_OFF, v.unscoped_max[i]) << i;
    EXPECT_EQ(0u, v.loop_type[i]);
  }
  // the class rules are the shipped defaults, so the limits are readable when flow is switched on
  EXPECT_EQ(3, v.flow_class[0].burst);
  EXPECT_EQ(60, v.flow_class[0].secs);
  EXPECT_EQ(10, v.flow_class[2].burst);
  EXPECT_EQ(150, v.flow_class[3].secs);

  SNMPFilterTotals t = snmp();
  EXPECT_FALSE(t.loop_enabled);
  EXPECT_EQ(0u, t.loop);
  EXPECT_EQ(FLOW_SLOTS, t.flow_slots);
}

TEST_F(ExportTest, SettingsFollowTheCli) {
  run("filter on");
  run("filter loop on");
  run("filter whitelist add Public");
  run("filter whitelist add 5A");
  run("filter whitelist on");
  run("filter hops unscoped 4 2");
  run("filter hops unscoped 5 0");
  run("filter multipart on");
  run("filter advert time on");
  run("filter advert time 90");
  run("filter flow on");
  run("filter flow direct on");
  run("filter flow acl 8");

  MQTTFilterStatsView v = view();
  EXPECT_TRUE(v.loop_enabled);
  EXPECT_TRUE(v.whitelist_enabled);
  EXPECT_EQ(2, v.whitelist_channels);
  EXPECT_EQ(2, v.unscoped_max[4]);
  EXPECT_EQ(0, v.unscoped_max[5]) << "0 is a real limit";
  EXPECT_EQ(MQTTFilterStatsView::UNSCOPED_OFF, v.unscoped_max[6]);
  EXPECT_TRUE(v.multipart_enabled);
  EXPECT_TRUE(v.advert_time_enabled);
  EXPECT_EQ(90, v.advert_skew_mins);
  EXPECT_TRUE(v.flow_enabled);
  EXPECT_TRUE(v.flow_direct);
  EXPECT_EQ(8, v.flow_acl_mult);

  SNMPFilterTotals t = snmp();
  EXPECT_TRUE(t.loop_enabled);
  EXPECT_TRUE(t.whitelist_enabled);
  EXPECT_EQ(2, t.whitelist_channels);
  EXPECT_TRUE(t.multipart_enabled);
  EXPECT_TRUE(t.advert_time_enabled);
  EXPECT_EQ(90, t.advert_skew_mins);
  EXPECT_TRUE(t.flow_enabled);
  EXPECT_TRUE(t.flow_direct);
  EXPECT_EQ(8, t.flow_acl_mult);
}

TEST_F(ExportTest, LoopDropsAreCountedPerPayloadType) {
  run("filter on");
  run("filter loop on");
  mesh::Packet a = looped(PAYLOAD_TYPE_TXT_MSG);
  mesh::Packet b = looped(PAYLOAD_TYPE_GRP_TXT);
  EXPECT_FALSE(filter.allowPacketForward(&a));
  EXPECT_FALSE(filter.allowPacketForward(&a));
  EXPECT_FALSE(filter.allowPacketForward(&b));

  MQTTFilterStatsView v = view();
  EXPECT_EQ(3u, v.loop_total);
  EXPECT_EQ(2u, v.loop_type[PAYLOAD_TYPE_TXT_MSG]);
  EXPECT_EQ(1u, v.loop_type[PAYLOAD_TYPE_GRP_TXT]);
  EXPECT_EQ(3u, snmp().loop);

  JsonDocument doc;
  deserializeJson(doc, json());
  EXPECT_EQ(3u, doc["totals"]["loop"].as<uint32_t>());
  EXPECT_EQ(2u, doc["loop"]["types"]["02"].as<uint32_t>());
  EXPECT_EQ(1u, doc["loop"]["types"]["05"].as<uint32_t>());
}

TEST_F(ExportTest, WhitelistDropsAreCounted) {
  run("filter on");
  run("filter whitelist add 5A");
  run("filter whitelist on");
  mesh::Packet other = flood(PAYLOAD_TYPE_GRP_TXT, 0);
  other.payload[0] = 0x11;   // a channel that is not listed
  EXPECT_FALSE(filter.allowPacketForward(&other));
  mesh::Packet listed = flood(PAYLOAD_TYPE_GRP_TXT, 0);
  listed.payload[0] = 0x5A;
  EXPECT_TRUE(filter.allowPacketForward(&listed));

  EXPECT_EQ(1u, view().whitelist_total);
  EXPECT_EQ(1u, snmp().whitelist);
  EXPECT_EQ(1, view().whitelist_channels);
}

TEST_F(ExportTest, UnscopedAndMultipartDropsAreSummedOverTypes) {
  run("filter on");
  run("filter hops unscoped 2 1");
  run("filter hops unscoped 3 1");
  mesh::Packet a = flood(PAYLOAD_TYPE_TXT_MSG, 1);
  mesh::Packet b = flood(PAYLOAD_TYPE_ACK, 1);
  EXPECT_FALSE(filter.allowPacketForward(&a));
  EXPECT_FALSE(filter.allowPacketForward(&a));
  EXPECT_FALSE(filter.allowPacketForward(&b));

  MQTTFilterStatsView v = view();
  EXPECT_EQ(2u, v.unscoped_drops[PAYLOAD_TYPE_TXT_MSG]);
  EXPECT_EQ(1u, v.unscoped_drops[PAYLOAD_TYPE_ACK]);
  EXPECT_EQ(3u, v.unscoped_total);
  EXPECT_EQ(3u, snmp().unscoped);

  // MULTIPART carrying a TXT_MSG that is over its un-scoped limit
  run("filter multipart on");
  mesh::Packet m = flood(PAYLOAD_TYPE_MULTIPART, 1);
  m.payload[0] = (uint8_t)((2 << 4) | PAYLOAD_TYPE_TXT_MSG);
  m.payload_len = 8;
  filter.allowPacketForward(&m);
  EXPECT_EQ(v.multipart_total + 1, view().multipart_total) << "counted whether or not the router would relay it";
}

TEST_F(ExportTest, AdvertTimeReplayAndFutureAreCounted) {
  run("filter on");
  run("filter advert time on");
  mesh::Packet fresh = advert(7, NOW - 100);
  EXPECT_TRUE(filter.allowPacketForward(&fresh));
  mesh::Packet replay = advert(7, NOW - 100);
  EXPECT_FALSE(filter.allowPacketForward(&replay));
  mesh::Packet future = advert(9, NOW + 3 * 24 * 3600);
  EXPECT_FALSE(filter.allowPacketForward(&future));

  MQTTFilterStatsView v = view();
  EXPECT_EQ(1u, v.advert_replay);
  EXPECT_EQ(1u, v.advert_future);
  SNMPFilterTotals t = snmp();
  EXPECT_EQ(1u, t.advert_replay);
  EXPECT_EQ(1u, t.advert_future);

  JsonDocument doc;
  deserializeJson(doc, json());
  EXPECT_EQ(2u, doc["totals"]["advert_time"].as<uint32_t>());
  EXPECT_EQ(1u, doc["advert"]["time"]["replay"].as<uint32_t>());
}

TEST_F(ExportTest, FlowDropsTableUseAndDirectDropsAreExported) {
  run("filter on");
  run("filter rate 0 0 0");   // no shared REQ limit, so only the flow limiter drops
  run("filter rate 2 0 0");
  run("filter flow on");

  mesh::Packet req = makePacket(ROUTE_TYPE_FLOOD, PAYLOAD_TYPE_REQ, 0);
  req.payload[0] = 1;
  req.payload[1] = 2;
  int passed = 0;
  for (int i = 0; i < 10; i++) passed += filter.allowPacketForward(&req) ? 1 : 0;
  EXPECT_EQ(3, passed);   // the default req burst

  MQTTFilterStatsView v = view();
  EXPECT_EQ(7u, v.flow_class[0].drops);
  EXPECT_EQ(0u, v.flow_class[1].drops);
  EXPECT_EQ(0u, v.flow_direct_drops);
  EXPECT_EQ(1, v.flow_tracked);
  EXPECT_EQ(FLOW_SLOTS, v.flow_slots);

  SNMPFilterTotals t = snmp();
  EXPECT_EQ(7u, t.flow_drops[0]);
  EXPECT_EQ(1, t.flow_tracked);

  JsonDocument doc;
  deserializeJson(doc, json());
  EXPECT_EQ(7u, doc["totals"]["flow"].as<uint32_t>());
  EXPECT_EQ(7u, doc["flow"]["classes"]["req"]["drops"].as<uint32_t>());
  EXPECT_EQ(1, doc["flow"]["table"]["tracked"].as<int>());

  filter.resetStats();   // what `stats reset` calls
  EXPECT_EQ(0u, view().flow_class[0].drops) << "a stats reset clears the flow drops too";
  EXPECT_EQ(0u, snmp().loop);
}

int main(int argc, char** argv) {
  ::testing::InitGoogleTest(&argc, argv);
  return RUN_ALL_TESTS();
}
