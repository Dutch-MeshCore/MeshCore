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

  // `now_ms`: the flow table's clock (millis()).
  inline void fillRules(MQTTFilterStatsView& v, const Filter& f, uint32_t now_ms) {
    static_assert(MQTTFilterStatsView::TYPE_COUNT == PAYLOAD_TYPE_COUNT, "view and filter cover the same payload types");
    static_assert(MQTTFilterStatsView::FLOW_CLASSES == FLOW_CLASS_COUNT, "view and limiter have the same flow classes");

    const Counters& c = f.getCounters();
    const FilterChecks::CheckCounters& k = f.getCheckCounters();
    const FilterPrefs& p = f.getPrefs();
    const FlowLimiter& fl = f.getFlow();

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

    // per-flow limiter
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
  }

  // Same rules for the SNMP filter group (.7.14 and up).
  inline void fillSnmp(SNMPFilterTotals& t, const Filter& f, uint32_t now_ms) {
    const Counters& c = f.getCounters();
    const FilterChecks::CheckCounters& k = f.getCheckCounters();
    const FilterPrefs& p = f.getPrefs();
    const FlowLimiter& fl = f.getFlow();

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

    t.flow_enabled = p.flow.enabled != 0;
    t.flow_direct = p.flow.direct != 0;
    t.flow_acl_mult = p.flow.acl_mult;
    for (int i = 0; i < FLOW_CLASS_COUNT; i++) t.flow_drops[i] = fl.drops(i);
    t.flow_direct_drops = fl.directDrops();
    t.flow_tracked = (uint8_t)fl.tracked(now_ms);
    t.flow_slots = (uint8_t)fl.capacitySlots();
    t.flow_machine = (uint8_t)fl.machineCount(now_ms);
    t.flow_evicted = fl.evicted();
  }
}
