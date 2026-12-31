#pragma once

#include <stdint.h>

// Repeater packet-filter values pushed into the SNMP filter group (.7.x.0).
// A plain struct with no network dependencies, so the repeater's mapping into it
// (FilterExport::fillSnmp) can be unit-tested on `native`. See SNMPAgent.h for
// the OID layout; new fields get new OIDs at the end, existing numbers never move.
struct SNMPFilterTotals {
  bool enabled = false;
  bool dryrun = false;
  uint32_t hops = 0;       // hop-limit drops, all payload types
  uint32_t rate = 0;       // rate-limit drops, all payload types
  uint32_t channel = 0;
  uint32_t hash = 0;
  uint32_t malformed = 0;
  uint32_t advert = 0;
  uint32_t path = 0;
  uint32_t sender = 0;
  uint32_t text = 0;
  uint32_t age = 0;
  uint32_t air_ms = 0;     // estimated TX airtime the drops saved

  // .14 - .56, the rules added after the first release
  bool loop_enabled = false;
  uint32_t loop = 0;                // `filter loop` drops
  bool whitelist_enabled = false;
  uint8_t whitelist_channels = 0;
  uint32_t whitelist = 0;           // `filter whitelist` drops
  uint32_t unscoped = 0;            // `filter hops unscoped` drops, all payload types
  bool multipart_enabled = false;
  uint32_t multipart = 0;           // `filter multipart` drops
  bool advert_time_enabled = false;
  uint16_t advert_skew_mins = 0;
  uint32_t advert_replay = 0;
  uint32_t advert_future = 0;
  bool flow_enabled = false;
  bool flow_direct = false;
  uint8_t flow_acl_mult = 0;
  uint32_t flow_drops[4] = {};      // per class: req, conv, group, anon
  uint32_t flow_direct_drops = 0;
  uint8_t flow_tracked = 0;
  uint8_t flow_slots = 0;
  uint8_t flow_machine = 0;
  uint32_t flow_evicted = 0;

  // .38 - .56: whitelist daily limit, path first, key rules, login sweep, dead target
  uint16_t whitelist_limit = 0;            // per hash byte per day; 0 = off
  uint8_t whitelist_limit_hour = 0;
  uint32_t whitelist_limit_passed = 0;
  uint32_t whitelist_limit_over = 0;
  uint16_t whitelist_limit_blocked = 0;
  uint8_t path_first = 0;                  // 0 = any hop
  uint32_t path_later = 0;
  uint8_t key_rules = 0;                   // rules set
  uint32_t key = 0;                        // drops by key rules
  uint8_t sweep_targets = 0;               // 0 = off
  uint16_t sweep_mins = 0;
  uint32_t sweep_drops = 0;
  uint8_t sweep_tracked = 0;
  uint8_t dead_requests = 0;               // 0 = off
  uint16_t dead_mins = 0;
  uint32_t dead_drops = 0;
  uint32_t dead_revived = 0;
  uint8_t dead_tracked = 0;
  uint8_t dead_held = 0;

  // .57 - .63: made-up hops, airtime gate
  uint8_t forged_listed = 0;               // hashes on the list; 0 = inactive
  uint8_t forged_run = 0;
  uint32_t forged = 0;                     // `filter forged` drops, channel floods only
  bool air_gate_enabled = false;
  uint16_t air_gate_limit = 0;             // tenths of a percent of an hour; 0 = no limit
  uint8_t air_gate_over = 0;               // neighbours at the limit now
  uint32_t air_gate = 0;                   // `filter air gate` drops

  // .64 - .65: made-up hops, direct messages
  bool forged_dm = false;                  // `filter forged dm`
  uint32_t forged_dm_drops = 0;

  // .66 - .68: sender and text rules
  uint8_t sender_rules = 0;                // rules set
  uint8_t text_rules = 0;
  uint32_t rules_cut = 0;                  // messages on which not every pattern could be tried
};
