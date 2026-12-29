#pragma once

#include <ArduinoJson.h>
#include <stdio.h>

#include "MQTTFilterStatsView.h"

// Shapes the observer `filter` topic message from a populated view. Header-only
// and dependent on ArduinoJson alone, so the payload contract and its size are
// unit-tested on `native` (test_mqtt_filter_stats_json). The caller serializes
// `root` into the bridge's FILTER_JSON_BUFFER_SIZE buffer; a message that does
// not fit is dropped whole, which is why the worst-case payload test exists.
namespace MQTTFilterStatsJson {

  inline uint32_t satAdd(uint32_t a, uint32_t b) {   // counters saturate, so sums do too
    return a > 0xFFFFFFFFu - b ? 0xFFFFFFFFu : a + b;
  }

  inline void addRules(JsonArray arr, const MQTTFilterStatsView::Rule* rules, int count) {
    for (int i = 0; i < count; i++) {
      JsonObject e = arr.add<JsonObject>();
      e["pattern"] = rules[i].pattern;   // persists in filter prefs
      e["secs"] = rules[i].secs;
      e["prob"] = rules[i].prob;
      e["drops"] = rules[i].drops;
      e["pass"] = rules[i].pass;
    }
  }

  // {"NN": n, ...} for the non-zero entries of a per-payload-type array.
  inline void addTypeCounts(JsonObject obj, const uint32_t* per_type) {
    char key[4];
    for (int i = 0; i < MQTTFilterStatsView::TYPE_COUNT; i++) {
      if (per_type[i] == 0) continue;
      snprintf(key, sizeof(key), "%02d", i);
      obj[key] = per_type[i];
    }
  }

  // --- repeater filter rules added after the first release: one function each,
  // called from fill(). Their drop totals are in `totals`, like every other rule.

  inline void addLoop(JsonObject root, const MQTTFilterStatsView& v) {
    JsonObject o = root["loop"].to<JsonObject>();
    o["enabled"] = v.loop_enabled;
    addTypeCounts(o["types"].to<JsonObject>(), v.loop_type);   // drops by payload type
  }

  inline void addWhitelist(JsonObject root, const MQTTFilterStatsView& v) {
    JsonObject o = root["whitelist"].to<JsonObject>();
    o["enabled"] = v.whitelist_enabled;
    o["channels"] = v.whitelist_channels;                     // 0 = on but inactive
    JsonObject lim = o["limit"].to<JsonObject>();             // `filter whitelist limit`
    lim["per_day"] = v.whitelist_limit;                       // 0 = off
    lim["hour"] = v.whitelist_limit_hour;
    lim["passed"] = v.whitelist_limit_passed;
    lim["over"] = v.whitelist_limit_over;                     // already counted in totals.whitelist
    lim["checks"] = v.whitelist_limit_checks;
    lim["blocked"] = v.whitelist_limit_blocked;
  }

  inline void addUnscoped(JsonObject root, const MQTTFilterStatsView& v) {
    JsonObject o = root["unscoped"].to<JsonObject>();
    JsonObject mx = o["hops_max"].to<JsonObject>();           // only the types with a limit
    char key[4];
    for (int i = 0; i < MQTTFilterStatsView::TYPE_COUNT; i++) {
      if (v.unscoped_max[i] == MQTTFilterStatsView::UNSCOPED_OFF) continue;
      snprintf(key, sizeof(key), "%02d", i);
      mx[key] = v.unscoped_max[i];
    }
    addTypeCounts(o["drops"].to<JsonObject>(), v.unscoped_drops);
  }

  inline void addMultipart(JsonObject root, const MQTTFilterStatsView& v) {
    root["multipart"].to<JsonObject>()["enabled"] = v.multipart_enabled;
  }

  // advert time lives with the per-origin advert window.
  inline void addAdvertTime(JsonObject advert, const MQTTFilterStatsView& v) {
    JsonObject o = advert["time"].to<JsonObject>();
    o["enabled"] = v.advert_time_enabled;
    o["skew_mins"] = v.advert_skew_mins;
    o["replay"] = v.advert_replay;
    o["future"] = v.advert_future;
  }

  inline void addPathFirst(JsonObject root, const MQTTFilterStatsView& v) {
    JsonObject o = root["path_first"].to<JsonObject>();
    o["hops"] = v.path_first;                                 // 0 = a blocked prefix counts on any hop
    o["later"] = v.path_later;
  }

  inline void addForged(JsonObject root, const MQTTFilterStatsView& v) {
    JsonObject o = root["forged"].to<JsonObject>();
    o["listed"] = v.forged_listed;                            // 0 = inactive
    o["run"] = v.forged_run;
    o["dm"] = v.forged_dm;                                    // direct messages too, counted in totals.forged_dm
  }

  inline void addAirGate(JsonObject root, const MQTTFilterStatsView& v) {
    JsonObject o = root["air_gate"].to<JsonObject>();
    o["enabled"] = v.air_gate_enabled;
    if (v.air_gate_limit > 0) o["limit"] = v.air_gate_limit / 10.0;   // percent of an hour
    else o["limit"] = nullptr;                                // no legal limit known: nothing is dropped
    o["over"] = v.air_gate_over;
  }

  // Full-key rules, omitted when none are set (like `paths`); drops are in totals.key.
  inline void addKeys(JsonObject root, const MQTTFilterStatsView& v) {
    if (v.key_count <= 0) return;
    JsonArray arr = root["keys"].to<JsonArray>();
    for (int i = 0; i < v.key_count; i++) {
      JsonObject e = arr.add<JsonObject>();
      e["prefix"] = v.keys[i].prefix;                         // persists in the view
      e["secs"] = v.keys[i].secs;                             // 0 = block
      e["drops"] = v.keys[i].drops;
    }
  }

  inline void addFlow(JsonObject root, const MQTTFilterStatsView& v) {
    static const char* const names[MQTTFilterStatsView::FLOW_CLASSES] = { "req", "conv", "group", "anon" };
    JsonObject o = root["flow"].to<JsonObject>();
    o["enabled"] = v.flow_enabled;
    o["direct"] = v.flow_direct;
    o["acl_mult"] = v.flow_acl_mult;
    JsonObject cls = o["classes"].to<JsonObject>();
    for (int i = 0; i < MQTTFilterStatsView::FLOW_CLASSES; i++) {
      JsonObject c = cls[names[i]].to<JsonObject>();          // static literal keys
      c["burst"] = v.flow_class[i].burst;                     // 0 = class not limited
      c["secs"] = v.flow_class[i].secs;
      c["drops"] = v.flow_class[i].drops;
    }
    o["direct_drops"] = v.flow_direct_drops;
    o["evicted"] = v.flow_evicted;
    JsonObject tbl = o["table"].to<JsonObject>();
    tbl["tracked"] = v.flow_tracked;
    tbl["slots"] = v.flow_slots;
    tbl["machine"] = v.flow_machine;
    JsonObject sw = o["sweep"].to<JsonObject>();
    sw["targets"] = v.sweep_targets;                          // 0 = off
    sw["mins"] = v.sweep_mins;
    sw["drops"] = v.sweep_drops;
    sw["tracked"] = v.sweep_tracked;
    JsonObject dd = o["dead"].to<JsonObject>();
    dd["requests"] = v.dead_requests;                         // 0 = off
    dd["mins"] = v.dead_mins;
    dd["drops"] = v.dead_drops;
    dd["revived"] = v.dead_revived;
    dd["tracked"] = v.dead_tracked;
    dd["held"] = v.dead_held;
  }

  inline void fill(JsonObject root, const MQTTFilterStatsView& v) {
    root["timestamp"] = v.timestamp;
    root["origin"] = v.origin;
    root["origin_id"] = v.origin_id;
    root["uptime_secs"] = v.uptime_secs;
    root["boot_id"] = v.boot_id;
    root["enabled"] = v.enabled;
    root["dryrun"] = v.dryrun;

    uint32_t hops_total = 0, rate_total = 0;
    for (int i = 0; i < MQTTFilterStatsView::TYPE_COUNT; i++) {
      hops_total += v.hops[i];
      rate_total += v.rate[i];
    }
    JsonObject totals = root["totals"].to<JsonObject>();
    totals["hops"] = hops_total;
    totals["rate"] = rate_total;
    totals["channel"] = v.channel_total;
    totals["hash"] = v.hash_total;
    totals["malformed"] = v.malformed_total;
    totals["advert"] = v.advert_total;
    totals["path"] = v.path_total;
    totals["sender"] = v.sender_total;
    totals["text"] = v.text_total;
    totals["age"] = v.age_total;
    totals["snr"] = v.snr_total;
    totals["allow"] = v.allow_total;
    totals["loop"] = v.loop_total;
    totals["whitelist"] = v.whitelist_total;
    totals["unscoped"] = v.unscoped_total;
    totals["multipart"] = v.multipart_total;
    totals["advert_time"] = satAdd(v.advert_replay, v.advert_future);
    uint32_t flow_total = 0;
    for (int i = 0; i < MQTTFilterStatsView::FLOW_CLASSES; i++) flow_total = satAdd(flow_total, v.flow_class[i].drops);
    totals["flow"] = flow_total;
    totals["key"] = v.key_total;
    totals["sweep"] = v.sweep_drops;
    totals["dead"] = v.dead_drops;
    totals["forged"] = v.forged_total;
    totals["forged_dm"] = v.forged_dm_total;
    totals["air_gate"] = v.air_gate_total;
    root["air_ms"] = v.air_ms;

    char key[4];  // two-digit type id, mutable so ArduinoJson copies it

    JsonObject hops = root["hops"].to<JsonObject>();
    for (int i = 0; i < MQTTFilterStatsView::TYPE_COUNT; i++) {
      if (v.hops[i] == 0) continue;
      snprintf(key, sizeof(key), "%02d", i);
      hops[key] = v.hops[i];
    }
    JsonObject rate = root["rate"].to<JsonObject>();
    for (int i = 0; i < MQTTFilterStatsView::TYPE_COUNT; i++) {
      if (v.rate[i] == 0) continue;
      snprintf(key, sizeof(key), "%02d", i);
      rate[key] = v.rate[i];
    }

    JsonObject hash = root["hash"].to<JsonObject>();
    JsonObject hsz = hash["size"].to<JsonObject>();
    hsz["1B"] = v.hash_size[0];
    hsz["2B"] = v.hash_size[1];
    hsz["3B"] = v.hash_size[2];
    if (v.hash_size[3] > 0) hsz["4B"] = v.hash_size[3];
    if (v.hash_top_count > 0) {
      JsonObject htt = hash["top_types"].to<JsonObject>();
      for (int i = 0; i < v.hash_top_count; i++) {
        snprintf(key, sizeof(key), "%02d", v.hash_top_types[i].type);
        htt[key] = v.hash_top_types[i].drops;
      }
    }

    JsonObject mal = root["malformed"].to<JsonObject>();
    mal["short"] = v.malformed_reason[0];
    mal["time"] = v.malformed_reason[1];
    mal["empty"] = v.malformed_reason[2];
    mal["utf8"] = v.malformed_reason[3];

    if (v.channel_count > 0) {
      JsonArray chs = root["channels"].to<JsonArray>();
      char hh[3];
      for (int i = 0; i < v.channel_count; i++) {
        JsonObject e = chs.add<JsonObject>();
        snprintf(hh, sizeof(hh), "%02x", v.channels[i].hash);
        e["hash"] = hh;                       // mutable char[] -> copied
        e["name"] = v.channels[i].name;       // persists in filter prefs
        e["drops"] = v.channels[i].drops;
      }
    }

    if (v.top_count > 0) {
      JsonArray top = root["top_sources"].to<JsonArray>();
      char hh[3];
      for (int i = 0; i < v.top_count; i++) {
        JsonObject e = top.add<JsonObject>();
        snprintf(hh, sizeof(hh), "%02x", v.top_sources[i].hash);
        e["hash"] = hh;
        e["drops"] = v.top_sources[i].drops;
      }
    }

    // Per-origin advert window: config plus live cache fill.
    JsonObject adv = root["advert"].to<JsonObject>();
    adv["window_h"] = v.advert_window_h;
    adv["cache"] = v.advert_cache;
    adv["cache_size"] = v.advert_cache_size;
    addAdvertTime(adv, v);

    // Message age limit; clock_set false means it is inactive until the clock is set.
    JsonObject age = root["age"].to<JsonObject>();
    age["max_mins"] = v.age_max_mins;
    age["clock_set"] = v.age_clock_set;

    // Blocked path prefixes with their drops; omitted entirely when none are set.
    if (v.path_count > 0) {
      JsonArray paths = root["paths"].to<JsonArray>();
      for (int i = 0; i < v.path_count; i++) {
        JsonObject e = paths.add<JsonObject>();
        e["prefix"] = v.paths[i].prefix;      // persists in the caller's buffer
        e["drops"] = v.paths[i].drops;
      }
    }

    // Sender / text rules with their drops and throttle passes; each list is
    // omitted when empty, as is the watch list.
    if (v.sender_count > 0) addRules(root["senders"].to<JsonArray>(), v.senders, v.sender_count);
    if (v.text_count > 0) addRules(root["texts"].to<JsonArray>(), v.texts, v.text_count);
    if (v.senders_max > 0) {   // how many there are in all: the lists above show at most 8
      JsonObject rules = root["rules"].to<JsonObject>();
      rules["senders"] = v.senders_set;
      rules["senders_max"] = v.senders_max;
      rules["texts"] = v.texts_set;
      rules["texts_max"] = v.texts_max;
      rules["cut"] = v.rules_cut;
    }
    if (v.watch_count > 0) {
      JsonArray watch = root["watch"].to<JsonArray>();
      for (int i = 0; i < v.watch_count; i++) watch.add(v.watch[i]);   // persists in prefs
      // Private watch channels (a stored key) by name; the key itself is never published.
      bool any_private = false;
      for (int i = 0; i < v.watch_count; i++) any_private |= v.watch_private[i];
      if (any_private) {
        JsonArray priv = root["watch_private"].to<JsonArray>();
        for (int i = 0; i < v.watch_count; i++) {
          if (v.watch_private[i]) priv.add(v.watch[i]);
        }
      }
    }

    // Allow exceptions with how often each let a message past the rules; omitted when none.
    if (v.allow_count > 0) {
      JsonArray allow = root["allow"].to<JsonArray>();
      char hh[3];
      for (int i = 0; i < v.allow_count; i++) {
        JsonObject e = allow.add<JsonObject>();
        e["pattern"] = v.allow[i].pattern;    // persists in filter prefs
        if (v.allow[i].channel) e["channel"] = v.allow[i].channel;
        else e["channel"] = nullptr;          // channel no longer on the watch list
        if (v.allow[i].hash >= 0) {
          snprintf(hh, sizeof(hh), "%02x", (unsigned)v.allow[i].hash);
          e["hash"] = hh;
        }
        e["hits"] = v.allow[i].hits;
      }
    }

    // Minimum SNR for relaying flood packets; min_db null = off (drops: totals.snr).
    JsonObject snr = root["snr"].to<JsonObject>();
    if (v.snr_min_q == -128) snr["min_db"] = nullptr;
    else snr["min_db"] = v.snr_min_q / 4.0f;

    addLoop(root, v);
    addWhitelist(root, v);
    addUnscoped(root, v);
    addMultipart(root, v);
    addPathFirst(root, v);
    addForged(root, v);
    addAirGate(root, v);
    addKeys(root, v);
    addFlow(root, v);

    JsonObject cfg = root["config"].to<JsonObject>();
    for (int i = 0; i < MQTTFilterStatsView::TYPE_COUNT; i++) {
      snprintf(key, sizeof(key), "%02d", i);
      JsonObject c = cfg[key].to<JsonObject>();
      c["limit"] = v.cfg_limit[i];
      c["secs"] = v.cfg_secs[i];
      c["soft"] = v.cfg_soft[i];
      c["hops_max"] = v.cfg_hops_max[i];
    }

    // Duty-cycle region gating: live shed state so the observer can map which
    // repeaters are gating inter-region traffic, and how hard, mesh-wide.
    JsonObject rg = root["region_gate"].to<JsonObject>();
    rg["enabled"] = v.dc_gate_enabled;
    rg["duty"] = v.dc_gate_duty;              // live TX duty cycle %
    rg["level"] = v.dc_gate_level;            // outer layers currently gated
    rg["max_level"] = v.dc_gate_max_level;    // highest gate level this tree allows
    rg["threshold"] = v.dc_gate_threshold;    // config: gate above this %
    rg["hysteresis"] = v.dc_gate_hysteresis;  // config: recover below (threshold - hysteresis)

    // Battery gate: which repeaters have stopped relaying on a low battery.
    JsonObject bg = root["battery_gate"].to<JsonObject>();
    bg["enabled"] = v.bat_gate_enabled;
    bg["state"] = v.bat_gate_suspended ? "suspended" : "forwarding";
    if (v.bat_gate_has_reading) bg["mv"] = v.bat_gate_mv;
    else bg["mv"] = nullptr;                  // board has no battery reading: never suspends
    bg["cut_mv"] = v.bat_gate_cut_mv;
    bg["resume_mv"] = v.bat_gate_resume_mv;
    bg["secs_in_state"] = v.bat_gate_secs;
    bg["suspends"] = v.bat_gate_suspends;
    bg["held"] = v.bat_gate_held;             // packets not relayed while suspended

    // Mesh clock sync: whether this repeater took its time from the mesh.
    JsonObject cm = root["clock_mesh"].to<JsonObject>();
    cm["enabled"] = v.clock_mesh_enabled;
    cm["state"] = v.clock_mesh_state;         // static string
    if (v.clock_mesh_source) cm["source"] = v.clock_mesh_source;   // standby only
    cm["sources"] = v.clock_mesh_sources;
    cm["quorum"] = v.clock_mesh_quorum;
    cm["syncs"] = v.clock_mesh_syncs;
    if (v.clock_mesh_last_sync) cm["last_sync"] = v.clock_mesh_last_sync;
    else cm["last_sync"] = nullptr;           // never synced from the mesh
    cm["last_step_s"] = v.clock_mesh_last_step;
    cm["refused"] = v.clock_mesh_refused;
    cm["rejected"] = v.clock_mesh_rejected;

    // radio2: second LoRa preset, schedule state and per-preset traffic.
    JsonObject r2 = root["radio2"].to<JsonObject>();
    r2["enabled"] = v.radio2_enabled;
    r2["state"] = v.radio2_state;             // static string
    r2["queue"] = v.radio2_queue;
    r2["queue_size"] = v.radio2_queue_size;
    JsonArray r2rx = r2["rx"].to<JsonArray>();
    JsonArray r2tx = r2["tx"].to<JsonArray>();
    JsonArray r2air = r2["air_s"].to<JsonArray>();
    for (int i = 0; i < 2; i++) {             // [home, alt]
      r2rx.add(v.radio2_rx[i]);
      r2tx.add(v.radio2_tx[i]);
      r2air.add(v.radio2_air_s[i]);
    }
    r2["cross_in"] = v.radio2_cross_in;
    r2["cross_out"] = v.radio2_cross_out;
    JsonObject r2w = r2["windows"].to<JsonObject>();
    r2w["run"] = v.radio2_windows_run;
    r2w["skipped"] = v.radio2_windows_skipped;
    r2w["cut"] = v.radio2_windows_cut;
    JsonObject r2d = r2["drops"].to<JsonObject>();
    r2d["full"] = v.radio2_drop_full;
    r2d["expired"] = v.radio2_drop_expired;
    r2d["listen"] = v.radio2_drop_listen;
    r2d["pool"] = v.radio2_drop_pool;

    // Fleet jobs: signed CLI scripts received over the fleet channel.
    JsonObject fl = root["fleet"].to<JsonObject>();
    fl["enabled"] = v.fleet_enabled;
    fl["busy"] = v.fleet_busy;
    fl["rx"] = v.fleet_rx;
    fl["run"] = v.fleet_run;
    fl["failed"] = v.fleet_failed;
    fl["bad"] = v.fleet_bad;
    fl["untargeted"] = v.fleet_untargeted;
    fl["dup"] = v.fleet_dup;
    fl["stale"] = v.fleet_stale;
    fl["bad_sig"] = v.fleet_bad_sig;
    fl["denied"] = v.fleet_denied;
    fl["expired"] = v.fleet_expired;
    fl["rate_limited"] = v.fleet_rate_limited;
    fl["busy_refused"] = v.fleet_busy_refused;
    fl["acks"] = v.fleet_acks;
    fl["ack_suppressed"] = v.fleet_ack_suppressed;
  }
}
