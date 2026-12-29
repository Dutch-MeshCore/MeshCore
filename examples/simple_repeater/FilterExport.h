#pragma once

#include <helpers/MQTTFilterStatsView.h>
#include <helpers/SNMPFilterTotals.h>

#include "Filter.h"

// Copies the repeater filter's counters and settings into the two export
// structs: the MQTT `filter` topic view and the SNMP filter group. Header-only
// and free of firmware globals, so the mapping is tested on `native` against a
// real Filter (test_filter_export).
//
// Adding the counters of another rule: give Filter a getter if it has none,
// add a field block to MQTTFilterStatsView and SNMPFilterTotals, one step to
// each fill function below, one add*() to MQTTFilterStatsJson.h, and (SNMP) the
// next free .7.x OIDs in SNMPAgent.cpp. Nothing else in MyMesh.cpp changes.
namespace FilterExport {

  inline uint32_t satAdd(uint32_t a, uint32_t b) {
    return a > 0xFFFFFFFFu - b ? 0xFFFFFFFFu : a + b;
  }

  inline uint32_t sumTypes(const uint32_t* per_type) {
    uint32_t sum = 0;
    for (int i = 0; i < PAYLOAD_TYPE_COUNT; i++) sum = satAdd(sum, per_type[i]);
    return sum;
  }

  // The rules in use, in the order the filter tries them. When there are more than
  // `cap`, those with the most drops (on equal counts the first ones). Returns how
  // many are in `out`; `*used` is the number of rules in all.
  template <typename Rule>
  inline int pickRules(MQTTFilterStatsView::Rule* out, int cap, const Rule* rules, int count,
                       const uint32_t* drops, const uint32_t* passes, uint8_t* used) {
    int n = 0;
    *used = 0;
    for (int i = 0; i < count; i++) {
      if (FilterRules::patternOf(rules[i])[0] == '\0') continue;
      (*used)++;
      if (n == cap) {   // full: the last one with the fewest drops makes room
        int least = 0;
        for (int j = 1; j < n; j++) {
          if (out[j].drops <= out[least].drops) least = j;
        }
        if (drops[i] <= out[least].drops) continue;
        for (int j = least + 1; j < n; j++) out[j - 1] = out[j];
        n--;
      }
      out[n++] = { FilterRules::patternOf(rules[i]), rules[i].secs, rules[i].prob, drops[i], passes[i] };
    }
    return n;
  }

  // `now_ms`: the clock of the flow table and the airtime meter (millis()).
  inline void fillRules(MQTTFilterStatsView& v, Filter& f, uint32_t now_ms) {
    static_assert(MQTTFilterStatsView::TYPE_COUNT == PAYLOAD_TYPE_COUNT, "view and filter cover the same payload types");
    static_assert(MQTTFilterStatsView::FLOW_CLASSES == FLOW_CLASS_COUNT, "view and limiter have the same flow classes");
    static_assert(MQTTFilterStatsView::KEY_RULES == FILTER_KEY_COUNT, "view and filter hold the same number of key rules");
    static_assert(MQTTFilterStatsView::KEY_PREFIX_CHARS == 2 * FILTER_KEY_MAX_LEN + 1, "view fits the longest key prefix as hex");

    const Counters& c = f.getCounters();
    const FilterChecks::CheckCounters& k = f.getCheckCounters();
    const FilterPrefs& p = f.getPrefs();

    // sender and text rules (the pattern strings stay in the filter)
    const int SHOWN = sizeof(v.senders) / sizeof(v.senders[0]);
    static_assert(sizeof(v.senders) == sizeof(v.texts), "both lists show the same number of rules");
    v.sender_count = pickRules(v.senders, SHOWN, f.getSenderRules(), FILTER_SENDER_RULES, c.sender_slot, c.sender_pass, &v.senders_set);
    v.text_count = pickRules(v.texts, SHOWN, f.getTextRules(), FILTER_TEXT_RULES, c.text_slot, c.text_pass, &v.texts_set);
    v.senders_max = FILTER_SENDER_RULES;
    v.texts_max = FILTER_TEXT_RULES;
#ifndef DMC_NO_FILTER_BIG_RULES
    v.rules_cut = c.rules_cut;
#endif

    // loop check
    v.loop_enabled = p.loop_check != 0;
    v.loop_total = c.loop;
    for (int i = 0; i < PAYLOAD_TYPE_COUNT; i++) v.loop_type[i] = c.loop_type[i];

    // channel whitelist
    v.whitelist_enabled = p.whitelist_enabled != 0;
    v.whitelist_channels = (uint8_t)f.whitelistCount();
    v.whitelist_total = c.whitelist;

    // un-scoped hop limits
    for (int i = 0; i < PAYLOAD_TYPE_COUNT; i++) {
      v.unscoped_max[i] = p.unscoped_hops[i] == FILTER_HOPS_OFF ? MQTTFilterStatsView::UNSCOPED_OFF : p.unscoped_hops[i];
      v.unscoped_drops[i] = k.unscoped[i];
    }
    v.unscoped_total = sumTypes(k.unscoped);

    // multipart
    v.multipart_enabled = p.multipart_check != 0;
    v.multipart_total = sumTypes(k.multipart);

    // advert time
    v.advert_time_enabled = p.advert_time != 0;
    v.advert_skew_mins = p.advert_skew_mins;
    v.advert_replay = k.adv_replay;
    v.advert_future = k.adv_future;

#ifndef DMC_NO_FILTER_FLOW
    // per-flow limiter
    const FlowLimiter& fl = f.getFlow();
    v.flow_enabled = p.flow.enabled != 0;
    v.flow_direct = p.flow.direct != 0;
    v.flow_acl_mult = p.flow.acl_mult;
    for (int i = 0; i < FLOW_CLASS_COUNT; i++) {
      v.flow_class[i].burst = p.flow.rules[i].burst;
      v.flow_class[i].secs = p.flow.rules[i].secs;
      v.flow_class[i].drops = fl.drops(i);
    }
    v.flow_direct_drops = fl.directDrops();
    v.flow_evicted = fl.evicted();
    v.flow_tracked = (uint8_t)fl.tracked(now_ms);
    v.flow_slots = (uint8_t)fl.capacitySlots();
    v.flow_machine = (uint8_t)fl.machineCount(now_ms);

    // login sweep and dead-target hold
    const FlowGuard& g = f.getGuard();
    const FlowGuardPrefs& gp = p.guard;
    v.sweep_targets = gp.sweep_targets;
    v.sweep_mins = gp.sweep_mins;
    v.sweep_drops = g.sweepDrops();
    v.sweep_tracked = (uint8_t)g.sweepTracked(gp.sweep_mins, now_ms);
    v.dead_requests = gp.dead_requests;
    v.dead_mins = gp.dead_mins;
    v.dead_drops = g.deadDrops();
    v.dead_revived = g.deadCleared();
    v.dead_tracked = (uint8_t)g.deadTracked(now_ms);
    v.dead_held = (uint8_t)g.deadHeld(now_ms);
#endif

#ifndef DMC_NO_FILTER_WHITELIST
    // daily limit for unlisted channels
    const ChannelBudget& b = f.getBudget();
    v.whitelist_limit = p.whitelist_limit;
    v.whitelist_limit_hour = p.whitelist_limit_hour;
    v.whitelist_limit_passed = b.stats().passed;
    v.whitelist_limit_over = b.stats().over;
    v.whitelist_limit_checks = b.stats().checks;
    v.whitelist_limit_blocked = p.whitelist_limit > 0 ? (uint16_t)b.blockedCount(p.whitelist_limit) : 0;
#endif

#ifndef DMC_NO_FILTER_PATH_FIRST
    v.path_first = p.path_first;
    v.path_later = c.path_later;
#endif

#ifndef DMC_NO_FILTER_FORGED
    v.forged_listed = (uint8_t)FilterForged::count(p.forged);
    v.forged_run = p.forged.run;
    v.forged_total = c.forged;
    v.forged_dm = p.forged_dm != 0;
    v.forged_dm_total = f.getForgedDmDrops();
#endif

#ifndef DMC_NO_FILTER_AIR
    v.air_gate_enabled = p.air.gate != 0;
    v.air_gate_limit = (uint16_t)f.getAirLimit();
    v.air_gate_over = (uint8_t)f.airOverLimit(now_ms);
    v.air_gate_total = f.getAirDrops();
#endif

#ifndef DMC_NO_FILTER_KEY
    // full-key rules, in slot order
    const KeyRuleState& ks = f.getKeys();
    int nk = 0;
    for (int i = 0; i < FILTER_KEY_COUNT && nk < MQTTFilterStatsView::KEY_RULES; i++) {
      const KeyRule& r = p.key_rules[i];
      if (r.len == 0) continue;
      FilterKeys::format(v.keys[nk].prefix, sizeof(v.keys[nk].prefix), r);
      v.keys[nk].secs = r.secs;
      v.keys[nk].drops = ks.drops(i);
      nk++;
    }
    v.key_count = nk;
    v.key_total = ks.total();
#endif
  }

  // Same rules for the SNMP filter group (.7.14 and up). A rule compiled out of the
  // build (DMC_NO_FILTER_*) leaves its fields at zero.
  inline void fillSnmp(SNMPFilterTotals& t, Filter& f, uint32_t now_ms) {
    const Counters& c = f.getCounters();
    const FilterChecks::CheckCounters& k = f.getCheckCounters();
    const FilterPrefs& p = f.getPrefs();

    t.loop_enabled = p.loop_check != 0;
    t.loop = c.loop;

    t.whitelist_enabled = p.whitelist_enabled != 0;
    t.whitelist_channels = (uint8_t)f.whitelistCount();
    t.whitelist = c.whitelist;

    t.unscoped = sumTypes(k.unscoped);

    t.multipart_enabled = p.multipart_check != 0;
    t.multipart = sumTypes(k.multipart);

    t.advert_time_enabled = p.advert_time != 0;
    t.advert_skew_mins = p.advert_skew_mins;
    t.advert_replay = k.adv_replay;
    t.advert_future = k.adv_future;

#ifndef DMC_NO_FILTER_FLOW
    const FlowLimiter& fl = f.getFlow();
    t.flow_enabled = p.flow.enabled != 0;
    t.flow_direct = p.flow.direct != 0;
    t.flow_acl_mult = p.flow.acl_mult;
    for (int i = 0; i < FLOW_CLASS_COUNT; i++) t.flow_drops[i] = fl.drops(i);
    t.flow_direct_drops = fl.directDrops();
    t.flow_tracked = (uint8_t)fl.tracked(now_ms);
    t.flow_slots = (uint8_t)fl.capacitySlots();
    t.flow_machine = (uint8_t)fl.machineCount(now_ms);
    t.flow_evicted = fl.evicted();

    const FlowGuard& g = f.getGuard();
    const FlowGuardPrefs& gp = p.guard;
    t.sweep_targets = gp.sweep_targets;
    t.sweep_mins = gp.sweep_mins;
    t.sweep_drops = g.sweepDrops();
    t.sweep_tracked = (uint8_t)g.sweepTracked(gp.sweep_mins, now_ms);
    t.dead_requests = gp.dead_requests;
    t.dead_mins = gp.dead_mins;
    t.dead_drops = g.deadDrops();
    t.dead_revived = g.deadCleared();
    t.dead_tracked = (uint8_t)g.deadTracked(now_ms);
    t.dead_held = (uint8_t)g.deadHeld(now_ms);
#endif

#ifndef DMC_NO_FILTER_WHITELIST
    const ChannelBudget& b = f.getBudget();
    t.whitelist_limit = p.whitelist_limit;
    t.whitelist_limit_hour = p.whitelist_limit_hour;
    t.whitelist_limit_passed = b.stats().passed;
    t.whitelist_limit_over = b.stats().over;
    t.whitelist_limit_blocked = p.whitelist_limit > 0 ? (uint16_t)b.blockedCount(p.whitelist_limit) : 0;
#endif

#ifndef DMC_NO_FILTER_PATH_FIRST
    t.path_first = p.path_first;
    t.path_later = c.path_later;
#endif

    t.sender_rules = (uint8_t)FilterRules::countRules(f.getSenderRules(), FILTER_SENDER_RULES);
    t.text_rules = (uint8_t)FilterRules::countRules(f.getTextRules(), FILTER_TEXT_RULES);
#ifndef DMC_NO_FILTER_BIG_RULES
    t.rules_cut = c.rules_cut;
#endif

#ifndef DMC_NO_FILTER_FORGED
    t.forged_listed = (uint8_t)FilterForged::count(p.forged);
    t.forged_run = p.forged.run;
    t.forged = c.forged;
    t.forged_dm = p.forged_dm != 0;
    t.forged_dm_drops = f.getForgedDmDrops();
#endif

#ifndef DMC_NO_FILTER_AIR
    t.air_gate_enabled = p.air.gate != 0;
    t.air_gate_limit = (uint16_t)f.getAirLimit();
    t.air_gate_over = (uint8_t)f.airOverLimit(now_ms);
    t.air_gate = f.getAirDrops();
#endif

#ifndef DMC_NO_FILTER_KEY
    const KeyRuleState& ks = f.getKeys();
    int nk = 0;
    for (int i = 0; i < FILTER_KEY_COUNT; i++) {
      if (p.key_rules[i].len != 0) nk++;
    }
    t.key_rules = (uint8_t)nk;
    t.key = ks.total();
#endif
  }
}
