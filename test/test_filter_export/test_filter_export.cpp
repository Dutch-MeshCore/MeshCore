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

// ---- whitelist daily limit, path first, key rules, login sweep, dead target ----

TEST_F(ExportTest, NewRulesAreOffByDefault) {
  MQTTFilterStatsView v = view();
  EXPECT_EQ(0, v.whitelist_limit);
  EXPECT_EQ(0u, v.whitelist_limit_passed);
  EXPECT_EQ(0, v.path_first);
  EXPECT_EQ(0, v.key_count);
  EXPECT_EQ(0u, v.key_total);
  EXPECT_EQ(0, v.sweep_targets);
  EXPECT_EQ(0, v.dead_requests);

  JsonDocument doc;
  deserializeJson(doc, json());
  EXPECT_EQ(0, doc["whitelist"]["limit"]["per_day"].as<int>());
  EXPECT_EQ(0, doc["path_first"]["hops"].as<int>());
  EXPECT_FALSE(doc["keys"].is<JsonArray>()) << "no rules, no list";
  EXPECT_EQ(0u, doc["totals"]["key"].as<uint32_t>());
  EXPECT_EQ(0, doc["flow"]["sweep"]["targets"].as<int>());
  EXPECT_EQ(0, doc["flow"]["dead"]["requests"].as<int>());
}

TEST_F(ExportTest, WhitelistLimitCountsPassedAndOverPerPacket) {
  run("filter on");
  run("filter whitelist add 5A");
  run("filter whitelist on");
  run("filter whitelist limit 2");
  run("filter whitelist limit hour 6");

  mesh::Packet other = flood(PAYLOAD_TYPE_GRP_TXT, 0);
  other.payload[0] = 0x11;   // an unlisted channel
  int passed = 0;
  for (int i = 0; i < 5; i++) passed += filter.allowPacketForward(&other) ? 1 : 0;
  EXPECT_EQ(2, passed);

  MQTTFilterStatsView v = view();
  EXPECT_EQ(2, v.whitelist_limit);
  EXPECT_EQ(6, v.whitelist_limit_hour);
  EXPECT_EQ(2u, v.whitelist_limit_passed);
  EXPECT_EQ(3u, v.whitelist_limit_over);
  EXPECT_EQ(1, v.whitelist_limit_blocked) << "hash byte 11 is over its budget";
  EXPECT_EQ(3u, v.whitelist_total) << "over-budget packets are whitelist drops too";

  SNMPFilterTotals t = snmp();
  EXPECT_EQ(2, t.whitelist_limit);
  EXPECT_EQ(6, t.whitelist_limit_hour);
  EXPECT_EQ(2u, t.whitelist_limit_passed);
  EXPECT_EQ(3u, t.whitelist_limit_over);
  EXPECT_EQ(1, t.whitelist_limit_blocked);

  JsonDocument doc;
  deserializeJson(doc, json());
  JsonObject lim = doc["whitelist"]["limit"];
  EXPECT_EQ(2, lim["per_day"].as<int>());
  EXPECT_EQ(6, lim["hour"].as<int>());
  EXPECT_EQ(2u, lim["passed"].as<uint32_t>());
  EXPECT_EQ(3u, lim["over"].as<uint32_t>());
  EXPECT_EQ(1, lim["blocked"].as<int>());

  filter.resetStats();
  EXPECT_EQ(0u, view().whitelist_limit_passed);
  EXPECT_EQ(0u, snmp().whitelist_limit_over);
}

TEST_F(ExportTest, PathFirstExportsTheSettingAndTheRelayedWithMatchFurtherOn) {
  run("filter on");
  run("filter path add A1");
  run("filter path first 1");

  mesh::Packet later = makePacket(ROUTE_TYPE_FLOOD, PAYLOAD_TYPE_GRP_TXT, 3);
  later.path[0] = 0x10;
  later.path[1] = 0x11;
  later.path[2] = 0xA1;   // the blocked repeater is the third hop, not the first
  EXPECT_TRUE(filter.allowPacketForward(&later));
  mesh::Packet first = makePacket(ROUTE_TYPE_FLOOD, PAYLOAD_TYPE_GRP_TXT, 2);
  first.path[0] = 0xA1;
  first.path[1] = 0x11;
  EXPECT_FALSE(filter.allowPacketForward(&first));

  MQTTFilterStatsView v = view();
  EXPECT_EQ(1, v.path_first);
  EXPECT_EQ(1u, v.path_later);
  EXPECT_EQ(1u, filter.getCounters().path);

  SNMPFilterTotals t = snmp();
  EXPECT_EQ(1, t.path_first);
  EXPECT_EQ(1u, t.path_later);

  JsonDocument doc;
  deserializeJson(doc, json());
  EXPECT_EQ(1, doc["path_first"]["hops"].as<int>());
  EXPECT_EQ(1u, doc["path_first"]["later"].as<uint32_t>());
}

TEST_F(ExportTest, KeyRulesExportPrefixSecsAndDrops) {
  run("filter on");
  run("filter key add A1B2C3D4");
  run("filter key add 0102030405060708 30");

  uint8_t key[PUB_KEY_SIZE];
  memset(key, 0x55, sizeof(key));
  key[0] = 0xA1; key[1] = 0xB2; key[2] = 0xC3; key[3] = 0xD4;
  mesh::Packet adv = flood(PAYLOAD_TYPE_ADVERT, 0);
  memcpy(adv.payload, key, sizeof(key));
  adv.payload_len = PUB_KEY_SIZE + 4 + 64;
  for (int i = 0; i < 3; i++) EXPECT_FALSE(filter.allowPacketForward(&adv));

  MQTTFilterStatsView v = view();
  ASSERT_EQ(2, v.key_count);
  EXPECT_STREQ("A1B2C3D4", v.keys[0].prefix);
  EXPECT_EQ(0, v.keys[0].secs);
  EXPECT_EQ(3u, v.keys[0].drops);
  EXPECT_STREQ("0102030405060708", v.keys[1].prefix);
  EXPECT_EQ(30, v.keys[1].secs);
  EXPECT_EQ(0u, v.keys[1].drops);
  EXPECT_EQ(3u, v.key_total);

  EXPECT_EQ(2, snmp().key_rules);
  EXPECT_EQ(3u, snmp().key);

  JsonDocument doc;
  deserializeJson(doc, json());
  EXPECT_EQ(3u, doc["totals"]["key"].as<uint32_t>());
  ASSERT_EQ(2u, doc["keys"].size());
  EXPECT_STREQ("A1B2C3D4", doc["keys"][0]["prefix"]);
  EXPECT_EQ(3u, doc["keys"][0]["drops"].as<uint32_t>());
  EXPECT_EQ(30, doc["keys"][1]["secs"].as<int>());

  run("filter key clear");
  EXPECT_EQ(0, view().key_count);
}

TEST_F(ExportTest, LoginSweepAndDeadTargetAreExported) {
  run("filter on");
  run("filter rate 0 0 0");
  run("filter flow on");
  run("filter flow sweep 1 30");
  run("filter flow dead 2 15");

  MQTTFilterStatsView v = view();
  EXPECT_EQ(1, v.sweep_targets);
  EXPECT_EQ(30, v.sweep_mins);
  EXPECT_EQ(2, v.dead_requests);
  EXPECT_EQ(15, v.dead_mins);

  // one login key, a second target: over the sweep budget
  uint8_t key[PUB_KEY_SIZE];
  memset(key, 0x77, sizeof(key));
  mesh::Packet login = flood(PAYLOAD_TYPE_ANON_REQ, 0);
  login.payload[0] = 0x21;
  memcpy(&login.payload[1], key, sizeof(key));
  login.payload_len = 1 + PUB_KEY_SIZE + 20;
  EXPECT_TRUE(filter.allowPacketForward(&login));
  login.payload[0] = 0x22;
  EXPECT_FALSE(filter.allowPacketForward(&login));

  // a request nobody answers: the third one is held
  mesh::Packet req = flood(PAYLOAD_TYPE_REQ, 0);
  req.payload[0] = 0x31;
  req.payload[1] = 0x32;
  EXPECT_TRUE(filter.allowPacketForward(&req));
  EXPECT_TRUE(filter.allowPacketForward(&req));
  EXPECT_FALSE(filter.allowPacketForward(&req));

  v = view();
  EXPECT_EQ(1u, v.sweep_drops);
  EXPECT_EQ(1, v.sweep_tracked);
  EXPECT_EQ(1u, v.dead_drops);
  EXPECT_EQ(1, v.dead_held);
  EXPECT_GE(v.dead_tracked, 1);
  EXPECT_EQ(0u, v.dead_revived);

  // a reply from the target clears the held flow
  mesh::Packet reply = flood(PAYLOAD_TYPE_RESPONSE, 0);
  reply.payload[0] = 0x32;   // to the requester
  reply.payload[1] = 0x31;   // from the target
  filter.allowPacketForward(&reply);
  EXPECT_EQ(1u, view().dead_revived);
  EXPECT_EQ(0, view().dead_held);

  SNMPFilterTotals t = snmp();
  EXPECT_EQ(1, t.sweep_targets);
  EXPECT_EQ(1u, t.sweep_drops);
  EXPECT_EQ(2, t.dead_requests);
  EXPECT_EQ(1u, t.dead_drops);
  EXPECT_EQ(1u, t.dead_revived);

  JsonDocument doc;
  deserializeJson(doc, json());
  EXPECT_EQ(1u, doc["totals"]["sweep"].as<uint32_t>());
  EXPECT_EQ(1u, doc["totals"]["dead"].as<uint32_t>());
  EXPECT_EQ(1, doc["flow"]["sweep"]["targets"].as<int>());
  EXPECT_EQ(30, doc["flow"]["sweep"]["mins"].as<int>());
  EXPECT_EQ(1u, doc["flow"]["sweep"]["drops"].as<uint32_t>());
  EXPECT_EQ(2, doc["flow"]["dead"]["requests"].as<int>());
  EXPECT_EQ(1u, doc["flow"]["dead"]["revived"].as<uint32_t>());

  filter.resetStats();
  EXPECT_EQ(0u, view().sweep_drops);
  EXPECT_EQ(0u, view().dead_drops);
}

// ---- made-up hops (`filter forged`) ----

TEST_F(ExportTest, ForgedIsInactiveByDefault) {
  MQTTFilterStatsView v = view();
  EXPECT_EQ(0, v.forged_listed);
  EXPECT_EQ(FILTER_FORGED_RUN_DEFAULT, v.forged_run);
  EXPECT_EQ(0u, v.forged_total);
}

TEST_F(ExportTest, ForgedDropsAreExported) {
  run("filter on");
  run("filter forged add 011e,01c8,0490,aabbcc");
  run("filter forged run 2");

  // starts with two listed hops: dropped; only the first one listed: relayed
  mesh::Packet p = makePacket(ROUTE_TYPE_FLOOD, PAYLOAD_TYPE_GRP_TXT, 3, 2);
  const uint8_t forged[] = { 0x01, 0x1E, 0x04, 0x90, 0xA1, 0xB2 };
  memcpy(p.path, forged, sizeof(forged));
  EXPECT_FALSE(filter.allowPacketForward(&p));
  EXPECT_FALSE(filter.allowPacketForward(&p));
  mesh::Packet ok = makePacket(ROUTE_TYPE_FLOOD, PAYLOAD_TYPE_GRP_TXT, 3, 2);
  const uint8_t real[] = { 0x01, 0x1E, 0xA1, 0xB2, 0xC3, 0xD4 };
  memcpy(ok.path, real, sizeof(real));
  EXPECT_TRUE(filter.allowPacketForward(&ok));

  MQTTFilterStatsView v = view();
  EXPECT_EQ(4, v.forged_listed) << "2-byte and 3-byte hashes together";
  EXPECT_EQ(2, v.forged_run);
  EXPECT_EQ(2u, v.forged_total);

  SNMPFilterTotals t = snmp();
  EXPECT_EQ(4, t.forged_listed);
  EXPECT_EQ(2, t.forged_run);
  EXPECT_EQ(2u, t.forged);

  JsonDocument doc;
  deserializeJson(doc, json());
  EXPECT_EQ(2u, doc["totals"]["forged"].as<uint32_t>());
  EXPECT_EQ(4, doc["forged"]["listed"].as<int>());
  EXPECT_EQ(2, doc["forged"]["run"].as<int>());

  filter.resetStats();
  EXPECT_EQ(0u, view().forged_total);
  EXPECT_EQ(0u, snmp().forged);
  EXPECT_EQ(4, view().forged_listed) << "clearing the counters keeps the list";
}

// Up to 8 rules per kind are published, as ever. When there are more, those that
// dropped the most, still in the order the filter tries them.
TEST_F(ExportTest, ManyRulesArePublishedByTheMostDrops) {
  run("filter on");
  run("filter rate 5 0 60");
  for (int i = 0; i < 20; i++) run(("filter text add t" + std::to_string(10 + i) + " 60 90").c_str());
  run("filter sender add averylongsendername");
  Counters& c = const_cast<Counters&>(filter.getCounters());
  c.text_slot[3] = 5;
  c.text_slot[17] = 9;
  c.text_pass[17] = 2;
  c.rules_cut = 6;

  MQTTFilterStatsView v = view();
  ASSERT_EQ(8, v.text_count);
  std::string got;
  for (int i = 0; i < 8; i++) got += std::string(v.texts[i].pattern) + " ";
  EXPECT_EQ("t10 t11 t12 t13 t14 t15 t16 t27 ", got) << "equal counts: the first ones";
  EXPECT_EQ(5u, v.texts[3].drops);
  EXPECT_EQ(9u, v.texts[7].drops);
  EXPECT_EQ(2u, v.texts[7].pass);
  EXPECT_EQ(60, v.texts[7].secs);
  EXPECT_EQ(90, v.texts[7].prob);
  ASSERT_EQ(1, v.sender_count);
  EXPECT_STREQ("averylongsendername", v.senders[0].pattern);

  JsonDocument doc;
  deserializeJson(doc, json());
  EXPECT_EQ(8u, doc["texts"].size());
  EXPECT_EQ(1, doc["rules"]["senders"] | -1);
  EXPECT_EQ(FILTER_SENDER_RULES, doc["rules"]["senders_max"] | -1);
  EXPECT_EQ(20, doc["rules"]["texts"] | -1);
  EXPECT_EQ(FILTER_TEXT_RULES, doc["rules"]["texts_max"] | -1);
  EXPECT_EQ(6, doc["rules"]["cut"] | -1);

  EXPECT_EQ(1, snmp().sender_rules);
  EXPECT_EQ(20, snmp().text_rules);
  EXPECT_EQ(6u, snmp().rules_cut);
}

TEST_F(ExportTest, AFewRulesArePublishedInOrder) {
  run("filter text add b");
  run("filter text add a");
  const_cast<Counters&>(filter.getCounters()).text_slot[1] = 3;
  MQTTFilterStatsView v = view();
  ASSERT_EQ(2, v.text_count);
  EXPECT_STREQ("b", v.texts[0].pattern);
  EXPECT_STREQ("a", v.texts[1].pattern);
  EXPECT_EQ(0, v.sender_count);
}

// `filter forged dm`: a switch and a counter of its own. `forged` stays what it
// was, channel floods only.
TEST_F(ExportTest, ForgedDmIsExportedApartFromChannelDrops) {
  run("filter on");
  run("filter forged add 011e,0490,a1b2");
  mesh::Packet dm = makePacket(ROUTE_TYPE_FLOOD, PAYLOAD_TYPE_TXT_MSG, 3, 2);
  mesh::Packet chan = makePacket(ROUTE_TYPE_FLOOD, PAYLOAD_TYPE_GRP_TXT, 3, 2);
  const uint8_t listed[] = { 0x01, 0x1E, 0x04, 0x90, 0xA1, 0xB2 };
  memcpy(dm.path, listed, sizeof(listed));
  memcpy(chan.path, listed, sizeof(listed));

  EXPECT_TRUE(filter.allowPacketForward(&dm));
  EXPECT_FALSE(filter.allowPacketForward(&chan));
  EXPECT_FALSE(view().forged_dm) << "off by default";
  EXPECT_FALSE(snmp().forged_dm);
  JsonDocument off;
  deserializeJson(off, json());
  ASSERT_TRUE(off["forged"]["dm"].is<bool>()) << "present with the option off";
  EXPECT_FALSE(off["forged"]["dm"].as<bool>());
  EXPECT_EQ(0, off["totals"]["forged_dm"] | -1);
  EXPECT_EQ(1, off["totals"]["forged"] | -1);

  run("filter forged dm on");
  EXPECT_FALSE(filter.allowPacketForward(&dm));
  EXPECT_FALSE(filter.allowPacketForward(&dm));
  EXPECT_TRUE(view().forged_dm);
  EXPECT_EQ(2u, view().forged_dm_total);
  EXPECT_EQ(1u, view().forged_total);
  EXPECT_TRUE(snmp().forged_dm);
  EXPECT_EQ(2u, snmp().forged_dm_drops);
  EXPECT_EQ(1u, snmp().forged);
  JsonDocument on;
  deserializeJson(on, json());
  EXPECT_TRUE(on["forged"]["dm"].as<bool>());
  EXPECT_EQ(2, on["totals"]["forged_dm"] | -1);
  EXPECT_EQ(1, on["totals"]["forged"] | -1);

  filter.resetStats();
  EXPECT_EQ(0u, view().forged_dm_total);
  EXPECT_TRUE(view().forged_dm) << "clearing the counters keeps the switch";
}

// ---- airtime gate (`filter air gate`) ----

TEST_F(ExportTest, AirGateIsOffByDefaultAndShowsTheLegalLimit) {
  EXPECT_EQ(0, snmp().air_gate_limit) << "no frequency known: no limit";
  JsonDocument doc;
  deserializeJson(doc, json());
  EXPECT_TRUE(doc["air_gate"]["limit"].isNull());

  float freq = 869.618f;
  filter.setFrequency(&freq);
  MQTTFilterStatsView v = view();
  EXPECT_FALSE(v.air_gate_enabled);
  EXPECT_EQ(100, v.air_gate_limit) << "10%, in tenths of a percent";
  EXPECT_EQ(0, v.air_gate_over);
  EXPECT_EQ(0u, v.air_gate_total);
}

TEST_F(ExportTest, AirGateDropsAreExported) {
  float freq = 869.618f;
  filter.setFrequency(&freq);
  run("filter on");
  run("filter air limit 5");

  // heard from A1B2 for over 5% of the hour, and a little from D4E5
  mesh::Packet busy = makePacket(ROUTE_TYPE_FLOOD, PAYLOAD_TYPE_GRP_TXT, 2, 2);
  const uint8_t busy_path[] = { 0xC3, 0x37, 0xA1, 0xB2 };
  memcpy(busy.path, busy_path, sizeof(busy_path));
  mesh::Packet quiet = makePacket(ROUTE_TYPE_FLOOD, PAYLOAD_TYPE_GRP_TXT, 2, 2);
  const uint8_t quiet_path[] = { 0xC3, 0x37, 0xD4, 0xE5 };
  memcpy(quiet.path, quiet_path, sizeof(quiet_path));
  filter.recordHeard(&busy, 200000);
  filter.recordHeard(&quiet, 1000);

  EXPECT_EQ(1, view().air_gate_over) << "counted with the gate off too";
  EXPECT_TRUE(filter.allowPacketForward(&busy));

  run("filter air gate on");
  EXPECT_FALSE(filter.allowPacketForward(&busy));
  EXPECT_FALSE(filter.allowPacketForward(&busy));
  EXPECT_TRUE(filter.allowPacketForward(&quiet));

  MQTTFilterStatsView v = view();
  EXPECT_TRUE(v.air_gate_enabled);
  EXPECT_EQ(50, v.air_gate_limit);
  EXPECT_EQ(1, v.air_gate_over);
  EXPECT_EQ(2u, v.air_gate_total);

  SNMPFilterTotals t = snmp();
  EXPECT_TRUE(t.air_gate_enabled);
  EXPECT_EQ(50, t.air_gate_limit);
  EXPECT_EQ(1, t.air_gate_over);
  EXPECT_EQ(2u, t.air_gate);

  JsonDocument doc;
  deserializeJson(doc, json());
  EXPECT_EQ(2u, doc["totals"]["air_gate"].as<uint32_t>());
  EXPECT_TRUE(doc["air_gate"]["enabled"].as<bool>());
  EXPECT_EQ(5.0, doc["air_gate"]["limit"].as<double>());
  EXPECT_EQ(1, doc["air_gate"]["over"].as<int>());

  // an hour later the neighbour is under the limit again; the drops stay
  g_mock_millis += AIR_HOUR_MS + AIR_BIN_MS;
  EXPECT_EQ(0, view().air_gate_over);
  EXPECT_EQ(2u, view().air_gate_total);

  filter.resetStats();
  EXPECT_EQ(0u, view().air_gate_total);
  EXPECT_EQ(0u, snmp().air_gate);
}

int main(int argc, char** argv) {
  ::testing::InitGoogleTest(&argc, argv);
  return RUN_ALL_TESTS();
}
