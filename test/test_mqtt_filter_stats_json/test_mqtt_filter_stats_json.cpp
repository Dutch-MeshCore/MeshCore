#include <gtest/gtest.h>

#include <ArduinoJson.h>
#include <cstring>
#include <string>

// Header-only JSON shaping of the observer `filter` topic. It depends only on
// ArduinoJson and the POD view struct, so the exact payload contract (and its
// size against the 8 KB publish buffer) is verified on `native`.
#include "helpers/MQTTFilterStatsJson.h"

static const size_t PUBLISH_BUFFER = 12288;   // MQTTBridge::FILTER_JSON_BUFFER_SIZE
// Room kept free for the rules still to be exported (key rules, sweep/dead, ...).
static const size_t SPARE_MARGIN = 1024;

static void envelope(MQTTFilterStatsView& v) {
  v.origin = "repeater-1";
  v.origin_id = "0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef";
  v.timestamp = "2026-09-25T12:00:00.000Z";
  v.uptime_secs = 86400;
  v.boot_id = 4711;
  v.enabled = true;
}

static std::string render(const MQTTFilterStatsView& v, size_t* len_out = nullptr) {
  JsonDocument doc;
  JsonObject root = doc.to<JsonObject>();
  MQTTFilterStatsJson::fill(root, v);
  std::string out;
  serializeJson(root, out);
  if (len_out) *len_out = out.size();
  return out;
}

TEST(MQTTFilterStatsJson, KeepsTheEstablishedTopLevelContract) {
  MQTTFilterStatsView v;
  envelope(v);

  JsonDocument doc;
  deserializeJson(doc, render(v));

  EXPECT_STREQ("repeater-1", doc["origin"]);
  EXPECT_EQ(4711, doc["boot_id"].as<int>());
  EXPECT_TRUE(doc["enabled"].as<bool>());
  EXPECT_TRUE(doc["totals"].is<JsonObject>());
  EXPECT_TRUE(doc["config"]["05"].is<JsonObject>());
  EXPECT_TRUE(doc["region_gate"].is<JsonObject>());
}

TEST(MQTTFilterStatsJson, PublishesDryRunAndTheNewDropTotals) {
  MQTTFilterStatsView v;
  envelope(v);
  v.dryrun = true;
  v.advert_total = 132;
  v.path_total = 412;
  v.air_ms = 214500;

  JsonDocument doc;
  deserializeJson(doc, render(v));

  EXPECT_TRUE(doc["dryrun"].as<bool>());
  EXPECT_EQ(132u, doc["totals"]["advert"].as<uint32_t>());
  EXPECT_EQ(412u, doc["totals"]["path"].as<uint32_t>());
  EXPECT_EQ(214500u, doc["air_ms"].as<uint32_t>());
}

TEST(MQTTFilterStatsJson, PublishesTheAdvertWindowState) {
  MQTTFilterStatsView v;
  envelope(v);
  v.advert_window_h = 48;
  v.advert_cache = 87;
  v.advert_cache_size = 256;

  JsonDocument doc;
  deserializeJson(doc, render(v));

  EXPECT_EQ(48, doc["advert"]["window_h"].as<int>());
  EXPECT_EQ(87, doc["advert"]["cache"].as<int>());
  EXPECT_EQ(256, doc["advert"]["cache_size"].as<int>());
}

TEST(MQTTFilterStatsJson, PublishesTheMessageAgeLimit) {
  MQTTFilterStatsView v;
  envelope(v);
  v.age_total = 37;
  v.age_max_mins = 60;
  v.age_clock_set = true;

  JsonDocument doc;
  deserializeJson(doc, render(v));

  EXPECT_EQ(37u, doc["totals"]["age"].as<uint32_t>());
  EXPECT_EQ(60, doc["age"]["max_mins"].as<int>());
  EXPECT_TRUE(doc["age"]["clock_set"].as<bool>());
}

TEST(MQTTFilterStatsJson, AgeLimitOffStillReportsTheClockState) {
  MQTTFilterStatsView v;
  envelope(v);

  JsonDocument doc;
  deserializeJson(doc, render(v));

  EXPECT_EQ(0, doc["age"]["max_mins"].as<int>());
  EXPECT_FALSE(doc["age"]["clock_set"].as<bool>());
  EXPECT_EQ(0u, doc["totals"]["age"].as<uint32_t>());
}

TEST(MQTTFilterStatsJson, PublishesBlockedPathPrefixesWithDropsOnlyWhenConfigured) {
  MQTTFilterStatsView v;
  envelope(v);

  JsonDocument none;
  deserializeJson(none, render(v));
  EXPECT_FALSE(none["paths"].is<JsonArray>()) << "no paths block when nothing is blocked";

  v.paths[0].prefix = "A1B2";
  v.paths[0].drops = 5;
  v.paths[1].prefix = "C3";
  v.paths[1].drops = 0;
  v.path_count = 2;

  JsonDocument doc;
  deserializeJson(doc, render(v));
  ASSERT_EQ(2u, doc["paths"].size());
  EXPECT_STREQ("A1B2", doc["paths"][0]["prefix"]);
  EXPECT_EQ(5u, doc["paths"][0]["drops"].as<uint32_t>());
  EXPECT_STREQ("C3", doc["paths"][1]["prefix"]);
}

TEST(MQTTFilterStatsJson, PublishesSenderAndTextRulesWithTheirCountsOnlyWhenSet) {
  MQTTFilterStatsView v;
  envelope(v);

  JsonDocument none;
  deserializeJson(none, render(v));
  EXPECT_FALSE(none["senders"].is<JsonArray>());
  EXPECT_FALSE(none["texts"].is<JsonArray>());
  EXPECT_FALSE(none["watch"].is<JsonArray>());

  v.sender_total = 15;
  v.text_total = 7;
  v.senders[0] = { "Bob", 60, 100, 12, 3 };
  v.senders[1] = { "Bot*", 0, 50, 3, 0 };
  v.sender_count = 2;
  v.texts[0] = { "^BEACON", 0, 100, 7, 0 };
  v.text_count = 1;
  v.watch[0] = "#bots";
  v.watch_count = 1;

  JsonDocument doc;
  deserializeJson(doc, render(v));

  EXPECT_EQ(15u, doc["totals"]["sender"].as<uint32_t>());
  EXPECT_EQ(7u, doc["totals"]["text"].as<uint32_t>());
  ASSERT_EQ(2u, doc["senders"].size());
  EXPECT_STREQ("Bob", doc["senders"][0]["pattern"]);
  EXPECT_EQ(60, doc["senders"][0]["secs"].as<int>());
  EXPECT_EQ(100, doc["senders"][0]["prob"].as<int>());
  EXPECT_EQ(12u, doc["senders"][0]["drops"].as<uint32_t>());
  EXPECT_EQ(3u, doc["senders"][0]["pass"].as<uint32_t>());
  EXPECT_EQ(50, doc["senders"][1]["prob"].as<int>());
  ASSERT_EQ(1u, doc["texts"].size());
  EXPECT_STREQ("^BEACON", doc["texts"][0]["pattern"]);
  ASSERT_EQ(1u, doc["watch"].size());
  EXPECT_STREQ("#bots", doc["watch"][0]);
}

// A busy repeater with every feature in use must still fit the publish buffer,
// otherwise the message is silently skipped (buildFilterStatsMessage returns 0).
// Battery gate: live relay state so the observer can see which repeaters have
// stopped relaying on a low battery. Always present; `enabled` says whether it
// means anything. No usable reading publishes mv as null.
TEST(MQTTFilterStatsJson, PublishesTheBatteryGateState) {
  MQTTFilterStatsView v;
  envelope(v);
  JsonDocument doc;
  deserializeJson(doc, render(v));
  ASSERT_TRUE(doc["battery_gate"].is<JsonObject>());
  EXPECT_FALSE(doc["battery_gate"]["enabled"].as<bool>());

  v.bat_gate_enabled = true;
  v.bat_gate_suspended = true;
  v.bat_gate_has_reading = true;
  v.bat_gate_mv = 3381;
  v.bat_gate_cut_mv = 3400;
  v.bat_gate_resume_mv = 3600;
  v.bat_gate_secs = 1260;
  v.bat_gate_suspends = 2;
  v.bat_gate_held = 412;
  JsonDocument on;
  deserializeJson(on, render(v));
  JsonObject bg = on["battery_gate"];
  EXPECT_TRUE(bg["enabled"].as<bool>());
  EXPECT_STREQ("suspended", bg["state"]);
  EXPECT_EQ(3381, bg["mv"].as<int>());
  EXPECT_EQ(3400, bg["cut_mv"].as<int>());
  EXPECT_EQ(3600, bg["resume_mv"].as<int>());
  EXPECT_EQ(1260u, bg["secs_in_state"].as<uint32_t>());
  EXPECT_EQ(2u, bg["suspends"].as<uint32_t>());
  EXPECT_EQ(412u, bg["held"].as<uint32_t>());

  v.bat_gate_suspended = false;
  v.bat_gate_has_reading = false;
  JsonDocument none;
  deserializeJson(none, render(v));
  EXPECT_STREQ("forwarding", none["battery_gate"]["state"]);
  EXPECT_TRUE(none["battery_gate"]["mv"].isNull());
}

TEST(MQTTFilterStatsJson, PublishesAllowSnrAndPrivateWatchChannelsWithoutKeys) {
  MQTTFilterStatsView v;
  envelope(v);
  JsonDocument off;
  deserializeJson(off, render(v));
  EXPECT_TRUE(off["snr"]["min_db"].isNull());
  EXPECT_FALSE(off["allow"].is<JsonArray>());
  EXPECT_FALSE(off["watch_private"].is<JsonArray>());
  EXPECT_EQ(0u, off["totals"]["snr"].as<uint32_t>());
  EXPECT_EQ(0u, off["totals"]["allow"].as<uint32_t>());

  v.snr_total = 17;
  v.allow_total = 5;
  v.snr_min_q = -30;   // -7.5 dB
  v.watch[0] = "#local";
  v.watch[1] = "Club";
  v.watch_private[1] = true;
  v.watch_count = 2;
  v.allow[0] = { "Alice", "Public", 0x11, 3 };
  v.allow[1] = { "Bot*", "any", -1, 2 };
  v.allow[2] = { "Carol", nullptr, 0xab, 0 };
  v.allow_count = 3;
  JsonDocument doc;
  deserializeJson(doc, render(v));
  EXPECT_EQ(17u, doc["totals"]["snr"].as<uint32_t>());
  EXPECT_EQ(5u, doc["totals"]["allow"].as<uint32_t>());
  EXPECT_FLOAT_EQ(-7.5f, doc["snr"]["min_db"].as<float>());
  ASSERT_EQ(2u, doc["watch"].size());
  ASSERT_EQ(1u, doc["watch_private"].size());
  EXPECT_STREQ("Club", doc["watch_private"][0]);
  ASSERT_EQ(3u, doc["allow"].size());
  EXPECT_STREQ("Alice", doc["allow"][0]["pattern"]);
  EXPECT_STREQ("Public", doc["allow"][0]["channel"]);
  EXPECT_STREQ("11", doc["allow"][0]["hash"]);
  EXPECT_EQ(3u, doc["allow"][0]["hits"].as<uint32_t>());
  EXPECT_STREQ("any", doc["allow"][1]["channel"]);
  EXPECT_FALSE(doc["allow"][1]["hash"].is<const char*>());
  EXPECT_TRUE(doc["allow"][2]["channel"].isNull());
  EXPECT_STREQ("ab", doc["allow"][2]["hash"]);
}

TEST(MQTTFilterStatsJson, PublishesMeshClockRadio2AndFleet) {
  MQTTFilterStatsView v;
  envelope(v);
  JsonDocument off;
  deserializeJson(off, render(v));
  EXPECT_STREQ("off", off["clock_mesh"]["state"]);
  EXPECT_TRUE(off["clock_mesh"]["last_sync"].isNull());
  EXPECT_FALSE(off["clock_mesh"]["source"].is<const char*>());
  EXPECT_STREQ("off", off["radio2"]["state"]);
  EXPECT_FALSE(off["fleet"]["enabled"].as<bool>());

  v.clock_mesh_enabled = true;
  v.clock_mesh_state = "standby";
  v.clock_mesh_source = "NTP";
  v.clock_mesh_sources = 3;
  v.clock_mesh_quorum = 5;
  v.clock_mesh_syncs = 1;
  v.clock_mesh_last_sync = 1796400000u;
  v.clock_mesh_last_step = -42;
  v.radio2_enabled = true;
  v.radio2_state = "alt";
  v.radio2_queue = 2;
  v.radio2_queue_size = 8;
  v.radio2_rx[0] = 100; v.radio2_rx[1] = 7;
  v.radio2_tx[1] = 4;
  v.radio2_air_s[1] = 12;
  v.radio2_windows_run = 9;
  v.radio2_drop_pool = 1;
  v.fleet_enabled = true;
  v.fleet_rx = 6; v.fleet_run = 4; v.fleet_rate_limited = 2;
  JsonDocument doc;
  deserializeJson(doc, render(v));
  JsonObject cm = doc["clock_mesh"];
  EXPECT_TRUE(cm["enabled"].as<bool>());
  EXPECT_STREQ("standby", cm["state"]);
  EXPECT_STREQ("NTP", cm["source"]);
  EXPECT_EQ(3, cm["sources"].as<int>());
  EXPECT_EQ(5, cm["quorum"].as<int>());
  EXPECT_EQ(1796400000u, cm["last_sync"].as<uint32_t>());
  EXPECT_EQ(-42, cm["last_step_s"].as<int>());
  JsonObject r2 = doc["radio2"];
  EXPECT_STREQ("alt", r2["state"]);
  EXPECT_EQ(2, r2["queue"].as<int>());
  EXPECT_EQ(100u, r2["rx"][0].as<uint32_t>());
  EXPECT_EQ(7u, r2["rx"][1].as<uint32_t>());
  EXPECT_EQ(4u, r2["tx"][1].as<uint32_t>());
  EXPECT_EQ(12u, r2["air_s"][1].as<uint32_t>());
  EXPECT_EQ(9u, r2["windows"]["run"].as<uint32_t>());
  EXPECT_EQ(1u, r2["drops"]["pool"].as<uint32_t>());
  JsonObject fl = doc["fleet"];
  EXPECT_TRUE(fl["enabled"].as<bool>());
  EXPECT_EQ(6u, fl["rx"].as<uint32_t>());
  EXPECT_EQ(4u, fl["run"].as<uint32_t>());
  EXPECT_EQ(2u, fl["rate_limited"].as<uint32_t>());
}

TEST(MQTTFilterStatsJson, RuleBlocksAreAlwaysPresentWhenNothingIsConfigured) {
  MQTTFilterStatsView v;
  envelope(v);

  JsonDocument doc;
  deserializeJson(doc, render(v));

  EXPECT_FALSE(doc["loop"]["enabled"].as<bool>());
  EXPECT_EQ(0u, doc["loop"]["types"].size());
  EXPECT_FALSE(doc["whitelist"]["enabled"].as<bool>());
  EXPECT_EQ(0, doc["whitelist"]["channels"].as<int>());
  EXPECT_EQ(0u, doc["unscoped"]["hops_max"].size()) << "no type has an un-scoped limit by default";
  EXPECT_EQ(0u, doc["unscoped"]["drops"].size());
  EXPECT_FALSE(doc["multipart"]["enabled"].as<bool>());
  EXPECT_FALSE(doc["advert"]["time"]["enabled"].as<bool>());
  EXPECT_FALSE(doc["flow"]["enabled"].as<bool>());
  EXPECT_EQ(0, doc["whitelist"]["limit"]["per_day"].as<int>());
  EXPECT_EQ(0, doc["path_first"]["hops"].as<int>());
  EXPECT_EQ(0, doc["flow"]["sweep"]["targets"].as<int>());
  EXPECT_EQ(0, doc["flow"]["dead"]["requests"].as<int>());
  EXPECT_FALSE(doc["keys"].is<JsonArray>()) << "key rules are listed only when set";
  EXPECT_EQ(0, doc["forged"]["listed"] | -1) << "always present, 0 = inactive";
  EXPECT_TRUE(doc["forged"]["dm"].is<bool>());
  EXPECT_FALSE(doc["forged"]["dm"].as<bool>());
  for (const char* k : { "loop", "whitelist", "unscoped", "multipart", "advert_time", "flow", "key", "sweep", "dead", "forged", "forged_dm", "air_gate" }) {
    EXPECT_EQ(0u, doc["totals"][k].as<uint32_t>()) << k;
  }
}

TEST(MQTTFilterStatsJson, AirGateLimitIsInPercent) {
  MQTTFilterStatsView v;
  envelope(v);
  v.air_gate_limit = 1;   // the legal 0.1% sub-band
  EXPECT_NE(std::string::npos, render(v).find("\"air_gate\":{\"enabled\":false,\"limit\":0.1,\"over\":0}"));
  v.air_gate_limit = 100;
  EXPECT_NE(std::string::npos, render(v).find("\"limit\":10,"));
  v.air_gate_limit = 0;
  EXPECT_NE(std::string::npos, render(v).find("\"limit\":null,"));
}

TEST(MQTTFilterStatsJson, PublishesLoopWhitelistUnscopedMultipartAndAdvertTime) {
  MQTTFilterStatsView v;
  envelope(v);
  v.loop_enabled = true;
  v.loop_total = 30;
  v.loop_type[4] = 20;
  v.loop_type[5] = 10;
  v.whitelist_enabled = true;
  v.whitelist_channels = 3;
  v.whitelist_total = 44;
  v.unscoped_max[4] = 2;
  v.unscoped_max[5] = 0;
  v.unscoped_drops[4] = 9;
  v.unscoped_total = 9;
  v.multipart_enabled = true;
  v.multipart_total = 6;
  v.advert_time_enabled = true;
  v.advert_skew_mins = 90;
  v.advert_replay = 11;
  v.advert_future = 4;

  JsonDocument doc;
  deserializeJson(doc, render(v));

  EXPECT_EQ(30u, doc["totals"]["loop"].as<uint32_t>());
  EXPECT_EQ(44u, doc["totals"]["whitelist"].as<uint32_t>());
  EXPECT_EQ(9u, doc["totals"]["unscoped"].as<uint32_t>());
  EXPECT_EQ(6u, doc["totals"]["multipart"].as<uint32_t>());
  EXPECT_EQ(15u, doc["totals"]["advert_time"].as<uint32_t>()) << "replay + future";

  EXPECT_TRUE(doc["loop"]["enabled"].as<bool>());
  EXPECT_EQ(2u, doc["loop"]["types"].size()) << "zero types are left out";
  EXPECT_EQ(20u, doc["loop"]["types"]["04"].as<uint32_t>());
  EXPECT_EQ(10u, doc["loop"]["types"]["05"].as<uint32_t>());

  EXPECT_TRUE(doc["whitelist"]["enabled"].as<bool>());
  EXPECT_EQ(3, doc["whitelist"]["channels"].as<int>());

  ASSERT_EQ(2u, doc["unscoped"]["hops_max"].size());
  EXPECT_EQ(2, doc["unscoped"]["hops_max"]["04"].as<int>());
  EXPECT_EQ(0, doc["unscoped"]["hops_max"]["05"].as<int>()) << "0 is a real limit, not off";
  EXPECT_EQ(9u, doc["unscoped"]["drops"]["04"].as<uint32_t>());

  EXPECT_TRUE(doc["multipart"]["enabled"].as<bool>());

  JsonObject t = doc["advert"]["time"];
  EXPECT_TRUE(t["enabled"].as<bool>());
  EXPECT_EQ(90, t["skew_mins"].as<int>());
  EXPECT_EQ(11u, t["replay"].as<uint32_t>());
  EXPECT_EQ(4u, t["future"].as<uint32_t>());
}

TEST(MQTTFilterStatsJson, PublishesTheFlowLimiter) {
  MQTTFilterStatsView v;
  envelope(v);
  v.flow_enabled = true;
  v.flow_direct = true;
  v.flow_acl_mult = 4;
  v.flow_class[0] = { 3, 60, 100 };
  v.flow_class[1] = { 6, 20, 200 };
  v.flow_class[2] = { 0, 12, 0 };      // group: not limited
  v.flow_class[3] = { 4, 150, 7 };
  v.flow_direct_drops = 25;
  v.flow_evicted = 2;
  v.flow_tracked = 18;
  v.flow_slots = 32;
  v.flow_machine = 5;

  JsonDocument doc;
  deserializeJson(doc, render(v));

  EXPECT_EQ(307u, doc["totals"]["flow"].as<uint32_t>()) << "sum over the classes";
  JsonObject f = doc["flow"];
  EXPECT_TRUE(f["enabled"].as<bool>());
  EXPECT_TRUE(f["direct"].as<bool>());
  EXPECT_EQ(4, f["acl_mult"].as<int>());
  EXPECT_EQ(3, f["classes"]["req"]["burst"].as<int>());
  EXPECT_EQ(60, f["classes"]["req"]["secs"].as<int>());
  EXPECT_EQ(100u, f["classes"]["req"]["drops"].as<uint32_t>());
  EXPECT_EQ(200u, f["classes"]["conv"]["drops"].as<uint32_t>());
  EXPECT_EQ(0, f["classes"]["group"]["burst"].as<int>());
  EXPECT_EQ(7u, f["classes"]["anon"]["drops"].as<uint32_t>());
  EXPECT_EQ(25u, f["direct_drops"].as<uint32_t>());
  EXPECT_EQ(2u, f["evicted"].as<uint32_t>());
  EXPECT_EQ(18, f["table"]["tracked"].as<int>());
  EXPECT_EQ(32, f["table"]["slots"].as<int>());
  EXPECT_EQ(5, f["table"]["machine"].as<int>());
}

TEST(MQTTFilterStatsJson, SummedTotalsSaturateInsteadOfWrapping) {
  MQTTFilterStatsView v;
  envelope(v);
  v.advert_replay = 4294967295u;
  v.advert_future = 5;
  v.flow_class[0].drops = 4294967295u;
  v.flow_class[1].drops = 1;

  JsonDocument doc;
  deserializeJson(doc, render(v));

  EXPECT_EQ(4294967295u, doc["totals"]["advert_time"].as<uint32_t>());
  EXPECT_EQ(4294967295u, doc["totals"]["flow"].as<uint32_t>());
}

TEST(MQTTFilterStatsJson, HeavyRealisticPayloadFitsThePublishBuffer) {
  MQTTFilterStatsView v;
  envelope(v);
  v.dryrun = true;
  for (int i = 0; i < MQTTFilterStatsView::TYPE_COUNT; i++) {
    v.hops[i] = 4294967295u;
    v.rate[i] = 4294967295u;
    v.cfg_limit[i] = 20;
    v.cfg_secs[i] = 60;
    v.cfg_soft[i] = 15;
    v.cfg_hops_max[i] = 32;
  }
  v.channel_total = 4294967295u;
  v.hash_total = 4294967295u;
  v.malformed_total = 4294967295u;
  v.advert_total = 4294967295u;
  v.path_total = 4294967295u;
  v.age_total = 4294967295u;
  v.age_max_mins = 10080;
  v.age_clock_set = true;
  v.air_ms = 4294967295u;
  for (int j = 0; j < 4; j++) { v.hash_size[j] = 4294967295u; v.malformed_reason[j] = 4294967295u; }
  // filter_channels at their full 31-char names, all 16 slots
  static char names[16][32];
  for (int i = 0; i < 16; i++) {
    snprintf(names[i], sizeof(names[i]), "#blocked-channel-name-number-%02d", i);
    v.channels[i].hash = 0xa0 + i; v.channels[i].name = names[i]; v.channels[i].drops = 4294967295u;
  }
  v.channel_count = 16;
  for (int i = 0; i < 8; i++) { v.top_sources[i].hash = i; v.top_sources[i].drops = 4294967295u; }
  v.top_count = 8;
  for (int i = 0; i < 3; i++) { v.hash_top_types[i].type = i; v.hash_top_types[i].drops = 4294967295u; }
  v.hash_top_count = 3;
  v.advert_window_h = 720;
  v.advert_cache = 256;
  v.advert_cache_size = 256;
  static const char* prefixes[] = { "A1B2C3D4", "B2C3D4E5", "C3D4E5F6", "D4E5F6A7", "E5F6A7B8", "F6A7B8C9", "A7B8C9D0", "B8C9D0E1" };
  for (int i = 0; i < 8; i++) { v.paths[i].prefix = prefixes[i]; v.paths[i].drops = 4294967295u; }
  v.path_count = 8;
  v.sender_total = 4294967295u;
  v.text_total = 4294967295u;
  // worst case: every pattern at its full length (sender 15, text 23 chars)
  static const char* snames[] = { "SpamBot12345678", "Bot*[a-z]{2,9}$", "Alice|Bob|Caro", "Dave[0-9]{1,4}x",
                                  "Erin.{2,8}abcde", "Frank\\|Bot1234", "Grace[^a-z]xyzw", "Heidi{2,3}abcde" };
  static const char* tpats[] = { "^BEACON[0-9]{2,8}abcdef", "RX_in_place_report_1234", "spam|eggs|ham|bacon|sp",
                                 "buy.{2,9}now_now_now_n", "sell[^a-z]{3}cheap_che", "crypto|nft|token|coins",
                                 "^ID:[0-9a-f]{8}xxxxxxxx", "test_test_test_test_tes" };
  for (int i = 0; i < 8; i++) {
    v.senders[i] = { snames[i], 65535, 100, 4294967295u, 4294967295u };
    v.texts[i] = { tpats[i], 65535, 100, 4294967295u, 4294967295u };
  }
  v.sender_count = 8;
  v.text_count = 8;
  // channel names at their full 31 chars
  static const char* wnames[] = { "#wardriving-long-name-here-1234", "#memes-memes-memes-memes-memes1",
                                  "#weather-weather-weather-weath2", "#local-local-local-local-local3" };
  for (int i = 0; i < 4; i++) { v.watch[i] = wnames[i]; v.watch_private[i] = true; }
  v.watch_count = 4;
  v.snr_total = 4294967295u;
  v.allow_total = 4294967295u;
  v.snr_min_q = -119;   // -29.75 dB
  for (int i = 0; i < 8; i++) v.allow[i] = { snames[i], wnames[i & 3], 0xa0 + i, 4294967295u };
  v.allow_count = 8;
  v.clock_mesh_enabled = true; v.clock_mesh_state = "standby"; v.clock_mesh_source = "clock already set";
  v.clock_mesh_sources = 16; v.clock_mesh_quorum = 16; v.clock_mesh_syncs = 4294967295u;
  v.clock_mesh_last_sync = 4294967295u; v.clock_mesh_last_step = -2147483647 - 1;
  v.clock_mesh_refused = 4294967295u; v.clock_mesh_rejected = 4294967295u;
  v.radio2_enabled = true; v.radio2_state = "waiting"; v.radio2_queue = 8; v.radio2_queue_size = 8;
  for (int i = 0; i < 2; i++) { v.radio2_rx[i] = v.radio2_tx[i] = v.radio2_air_s[i] = 4294967295u; }
  v.radio2_cross_in = v.radio2_cross_out = 4294967295u;
  v.radio2_windows_run = v.radio2_windows_skipped = v.radio2_windows_cut = 4294967295u;
  v.radio2_drop_full = v.radio2_drop_expired = v.radio2_drop_listen = v.radio2_drop_pool = 4294967295u;
  v.fleet_enabled = true; v.fleet_busy = true;
  v.fleet_rx = v.fleet_run = v.fleet_failed = v.fleet_bad = v.fleet_untargeted = v.fleet_dup = 4294967295u;
  v.fleet_stale = v.fleet_bad_sig = v.fleet_denied = v.fleet_expired = 4294967295u;
  v.fleet_rate_limited = v.fleet_busy_refused = v.fleet_acks = v.fleet_ack_suppressed = 4294967295u;
  v.dc_gate_enabled = true;
  v.dc_gate_duty = 100; v.dc_gate_level = 4; v.dc_gate_max_level = 4;
  v.dc_gate_threshold = 70; v.dc_gate_hysteresis = 10;
  v.bat_gate_enabled = true; v.bat_gate_suspended = true; v.bat_gate_has_reading = true;
  v.bat_gate_mv = 29999; v.bat_gate_cut_mv = 29998; v.bat_gate_resume_mv = 30000;
  v.bat_gate_secs = 4294967295u; v.bat_gate_suspends = 4294967295u; v.bat_gate_held = 4294967295u;

  // repeater rules added after the first release, every counter at its maximum
  v.loop_enabled = true; v.loop_total = 4294967295u;
  v.whitelist_enabled = true; v.whitelist_channels = 255; v.whitelist_total = 4294967295u;
  v.multipart_enabled = true; v.multipart_total = 4294967295u;
  v.unscoped_total = 4294967295u;
  for (int i = 0; i < MQTTFilterStatsView::TYPE_COUNT; i++) {
    v.loop_type[i] = 4294967295u;
    v.unscoped_max[i] = 64;
    v.unscoped_drops[i] = 4294967295u;
  }
  v.advert_time_enabled = true; v.advert_skew_mins = 65535;
  v.advert_replay = v.advert_future = 4294967295u;
  v.flow_enabled = true; v.flow_direct = true; v.flow_acl_mult = 16;
  for (int i = 0; i < MQTTFilterStatsView::FLOW_CLASSES; i++) v.flow_class[i] = { 255, 3600, 4294967295u };
  v.flow_direct_drops = v.flow_evicted = 4294967295u;
  v.flow_tracked = v.flow_slots = v.flow_machine = 255;
  v.sweep_targets = 8; v.sweep_mins = 1440; v.sweep_drops = 4294967295u; v.sweep_tracked = 16;
  v.dead_requests = 50; v.dead_mins = 1440; v.dead_drops = v.dead_revived = 4294967295u;
  v.dead_tracked = v.dead_held = 32;
  v.whitelist_limit = 9999; v.whitelist_limit_hour = 23;
  v.whitelist_limit_passed = v.whitelist_limit_over = v.whitelist_limit_checks = 4294967295u;
  v.whitelist_limit_blocked = 256;
  v.path_first = 3; v.path_later = 4294967295u;
  v.forged_listed = 128; v.forged_run = 8; v.forged_total = 4294967295u;
  v.forged_dm = false; v.forged_dm_total = 4294967295u;   // "false" is the longer word
  v.air_gate_enabled = true; v.air_gate_limit = 1000; v.air_gate_over = 32; v.air_gate_total = 4294967295u;
  v.key_total = 4294967295u;
  for (int i = 0; i < MQTTFilterStatsView::KEY_RULES; i++) {
    snprintf(v.keys[i].prefix, sizeof(v.keys[i].prefix), "%016X", 0x0102030405060708ULL + i);   // the longest prefix
    v.keys[i].secs = 65535;
    v.keys[i].drops = 4294967295u;
  }
  v.key_count = MQTTFilterStatsView::KEY_RULES;

  size_t len = 0;
  render(v, &len);

  printf("worst-case filter payload: %u bytes (buffer %u)\n", (unsigned)len, (unsigned)PUBLISH_BUFFER);
  EXPECT_LT(len, PUBLISH_BUFFER) << "payload of " << len << " bytes would be dropped by the bridge";
  EXPECT_LT(len + SPARE_MARGIN, PUBLISH_BUFFER) << "worst case leaves under " << SPARE_MARGIN << " bytes of margin";
}

int main(int argc, char** argv) {
  ::testing::InitGoogleTest(&argc, argv);
  return RUN_ALL_TESTS();
}
