#pragma once

#include <stdint.h>

// Plain snapshot of the repeater packet-filter counters + configuration for the
// observer `filter` topic. The repeater (examples/simple_repeater) owns the
// Filter/FilterStats types and populates this; keeping the view a POD with no
// Arduino/mesh dependencies lets the JSON shaping (MQTTFilterStatsJson.h) stay
// in the src/helpers layer and be unit-tested on `native`.
struct MQTTFilterStatsView {
  static const int TYPE_COUNT = 12;
  const char* origin = nullptr;
  const char* origin_id = nullptr;
  const char* timestamp = nullptr;
  uint32_t uptime_secs = 0;
  uint16_t boot_id = 0;
  bool enabled = false;
  bool dryrun = false;                   // drops are counted but still forwarded

  uint32_t hops[TYPE_COUNT] = {};        // per-type hop-limit drops
  uint32_t rate[TYPE_COUNT] = {};        // per-type rate-limit drops
  uint32_t channel_total = 0;
  uint32_t hash_total = 0;
  uint32_t malformed_total = 0;
  uint32_t advert_total = 0;             // drops by the per-origin advert window
  uint32_t path_total = 0;               // drops by the path-prefix block list
  uint32_t air_ms = 0;                   // estimated TX airtime the drops saved
  uint32_t sender_total = 0;             // drops by sender rules
  uint32_t text_total = 0;               // drops by text rules
  uint32_t age_total = 0;                // group texts dropped by the message age limit
  uint32_t snr_total = 0;                // flood packets heard below the minimum SNR
  uint32_t allow_total = 0;              // group texts an allow exception kept from the rules
  uint32_t hash_size[4] = {};            // drops by path-hash size 1B..4B
  uint32_t malformed_reason[4] = {};     // short/time/empty/utf8

  // per-type rate/hop configuration (so an analyzer can read drops in context)
  uint16_t cfg_limit[TYPE_COUNT] = {};
  uint32_t cfg_secs[TYPE_COUNT] = {};
  uint16_t cfg_soft[TYPE_COUNT] = {};
  uint8_t  cfg_hops_max[TYPE_COUNT] = {};

  struct Channel { uint8_t hash; const char* name; uint32_t drops; };
  Channel channels[16] = {};
  int channel_count = 0;

  struct Src { uint8_t hash; uint32_t drops; };
  Src top_sources[8] = {};
  int top_count = 0;

  struct HashType { uint8_t type; uint32_t drops; };
  HashType hash_top_types[3] = {};
  int hash_top_count = 0;

  // per-origin advert window (config + live cache fill)
  uint16_t advert_window_h = 0;          // 0 = off
  int advert_cache = 0;                  // origins currently remembered
  int advert_cache_size = 0;             // cache capacity

  // message age limit (config + whether the clock is trusted, i.e. the limit is live)
  uint16_t age_max_mins = 0;             // 0 = off
  bool age_clock_set = false;            // false: the limit is inactive

  // blocked path prefixes with their drops (prefix strings persist in the caller)
  struct Path { const char* prefix; uint32_t drops; };
  Path paths[8] = {};
  int path_count = 0;

  // sender / text rules in evaluation order (pattern strings persist in prefs)
  struct Rule { const char* pattern; uint16_t secs; uint8_t prob; uint32_t drops; uint32_t pass; };
  Rule senders[8] = {};
  int sender_count = 0;
  Rule texts[8] = {};
  int text_count = 0;

  // The lists above show at most 8 rules, those with the most drops.
  uint8_t senders_set = 0;               // sender rules in use
  uint8_t senders_max = 0;               // how many this board holds; 0 = the repeater did not say
  uint8_t texts_set = 0;
  uint8_t texts_max = 0;
  uint32_t rules_cut = 0;                // messages on which not every pattern could be tried

  // channels the rules may read besides Public
  const char* watch[4] = {};
  bool watch_private[4] = {};            // per watch[] entry: a stored channel key (the key is never published)
  int watch_count = 0;

  // allow exceptions: senders the sender/text rules let through
  // (channel: "any", "Public", a watched channel's name, or nullptr when unknown;
  //  hash: the channel hash byte, -1 for "any")
  struct Allow { const char* pattern; const char* channel; int16_t hash; uint32_t hits; };
  Allow allow[8] = {};
  int allow_count = 0;

  // minimum SNR for relaying flood packets, quarter dB; -128 = off
  int8_t snr_min_q = -128;

  // --- repeater filter rules added after the first release ---
  // Each block is filled by FilterExport::fill() (examples/simple_repeater/FilterExport.h)
  // and shaped by one add*() function in MQTTFilterStatsJson.h. A new rule adds its
  // block here, one fill step and one add*() step; nothing else changes.

  // loop check (`filter loop`): floods whose 2-/3-byte path repeats a hash
  bool     loop_enabled = false;
  uint32_t loop_total = 0;
  uint32_t loop_type[TYPE_COUNT] = {};           // drops by payload type

  // channel whitelist (`filter whitelist`); inactive while empty
  bool     whitelist_enabled = false;
  uint8_t  whitelist_channels = 0;               // entries on the list
  uint32_t whitelist_total = 0;                  // group texts on a channel not listed

  // hop limit for un-scoped floods (`filter hops unscoped`); 0xFF = no limit
  static constexpr uint8_t UNSCOPED_OFF = 0xFF;
  static_assert(TYPE_COUNT == 12, "unscoped_max below lists one UNSCOPED_OFF per payload type");
  uint8_t  unscoped_max[TYPE_COUNT] = { 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF };
  uint32_t unscoped_drops[TYPE_COUNT] = {};
  uint32_t unscoped_total = 0;

  // MULTIPART carrying a type that is over its own hop limits (`filter multipart`)
  bool     multipart_enabled = false;
  uint32_t multipart_total = 0;

  // advert time check (`filter advert time`): replayed / future-stamped adverts
  bool     advert_time_enabled = false;
  uint16_t advert_skew_mins = 0;
  uint32_t advert_replay = 0;
  uint32_t advert_future = 0;

  // per-flow limiter (`filter flow`)
  static constexpr int FLOW_CLASSES = 4;             // req, conv, group, anon (FlowLimiter.h)
  bool     flow_enabled = false;
  bool     flow_direct = false;                  // direct-routed packets are limited too
  uint8_t  flow_acl_mult = 0;                    // bucket multiplier for access-list flows
  struct FlowClass { uint8_t burst; uint16_t secs; uint32_t drops; };   // burst 0 = class not limited
  FlowClass flow_class[FLOW_CLASSES] = {};
  uint32_t flow_direct_drops = 0;                // of the class drops, those on direct packets
  uint32_t flow_evicted = 0;                     // live flows pushed out by a full table
  uint8_t  flow_tracked = 0;                     // flows in the table that still hold state
  uint8_t  flow_slots = 0;                       // table capacity
  uint8_t  flow_machine = 0;                     // tracked flows judged machine-made

  // login sweep and dead-target hold (`filter flow sweep|dead`), part of the flow rules
  uint8_t  sweep_targets = 0;                    // 0 = off
  uint16_t sweep_mins = 0;
  uint32_t sweep_drops = 0;
  uint8_t  sweep_tracked = 0;                    // login keys inside a live window
  uint8_t  dead_requests = 0;                    // 0 = off
  uint16_t dead_mins = 0;
  uint32_t dead_drops = 0;
  uint32_t dead_revived = 0;                     // held flows a reply brought back
  uint8_t  dead_tracked = 0;
  uint8_t  dead_held = 0;

  // daily limit for unlisted channels (`filter whitelist limit`)
  uint16_t whitelist_limit = 0;                  // group packets per hash byte per day; 0 = off
  uint8_t  whitelist_limit_hour = 0;             // UTC hour of the daily check
  uint32_t whitelist_limit_passed = 0;           // relayed within the budget
  uint32_t whitelist_limit_over = 0;             // dropped as over budget or blocked (also in whitelist_total)
  uint32_t whitelist_limit_checks = 0;           // daily checks since boot
  uint16_t whitelist_limit_blocked = 0;          // hash bytes blocked right now

  // `filter path first`: match a blocked prefix only on the first N hops; 0 = any hop
  uint8_t  path_first = 0;
  uint32_t path_later = 0;                       // relayed although a blocked prefix sits further on

  // made-up hops (`filter forged`); inactive while the list is empty
  uint8_t  forged_listed = 0;                    // hashes on the list
  uint8_t  forged_run = 0;                       // hops from the start that must all be listed
  uint32_t forged_total = 0;                     // channel floods only
  bool     forged_dm = false;                    // `filter forged dm`: direct messages too
  uint32_t forged_dm_total = 0;                  // direct messages only

  // airtime gate (`filter air gate`)
  bool     air_gate_enabled = false;
  uint16_t air_gate_limit = 0;                   // tenths of a percent of an hour; 0 = no limit
  uint8_t  air_gate_over = 0;                    // neighbours at the limit now, with the gate off too
  uint32_t air_gate_total = 0;

  // full-key rules (`filter key`), drops in key_total
  static constexpr int KEY_RULES = 16;
  static constexpr int KEY_PREFIX_CHARS = 17;    // 8 bytes as hex, and the terminator
  struct KeyEntry { char prefix[KEY_PREFIX_CHARS]; uint16_t secs; uint32_t drops; };   // secs 0 = block
  KeyEntry keys[KEY_RULES] = {};
  int      key_count = 0;
  uint32_t key_total = 0;

  // --- duty-cycle region gating (transient runtime state; see RegionMap::applyDutyGate) ---
  bool    dc_gate_enabled = false;   // feature opt-in flag
  uint8_t dc_gate_duty = 0;          // live TX duty cycle, 0..100 %
  uint8_t dc_gate_level = 0;         // outer layers currently gated (0 = none)
  uint8_t dc_gate_max_level = 0;     // highest gate level this repeater's region tree allows
  uint8_t dc_gate_threshold = 0;     // config: gate above this TX duty %
  uint8_t dc_gate_hysteresis = 0;    // config: recover below (threshold - hysteresis)

  // --- battery gate (relaying suspended on a low battery) ---
  bool     bat_gate_enabled = false;      // feature opt-in flag
  bool     bat_gate_suspended = false;    // true while relaying is suspended
  bool     bat_gate_has_reading = false;  // false: board has no usable battery reading
  uint16_t bat_gate_mv = 0;               // last reading (meaningful only with has_reading)
  uint16_t bat_gate_cut_mv = 0;           // config: suspend below
  uint16_t bat_gate_resume_mv = 0;        // config: resume at or above
  uint32_t bat_gate_secs = 0;             // seconds in the current state
  uint32_t bat_gate_suspends = 0;         // times relaying was suspended
  uint32_t bat_gate_held = 0;             // packets not relayed while suspended

  // --- mesh clock sync (`clock mesh`) ---
  bool     clock_mesh_enabled = false;
  const char* clock_mesh_state = "off";   // off | waiting | synced | standby
  const char* clock_mesh_source = nullptr; // standby: who owns the clock (nullptr otherwise)
  uint8_t  clock_mesh_sources = 0;        // distinct origins in the current batch
  uint8_t  clock_mesh_quorum = 0;
  uint32_t clock_mesh_syncs = 0;          // times the mesh set the clock
  uint32_t clock_mesh_last_sync = 0;      // RTC time right after the last sync, 0 = never
  int32_t  clock_mesh_last_step = 0;      // seconds, clamped to int32
  uint32_t clock_mesh_refused = 0;        // re-syncs refused as too large a step
  uint32_t clock_mesh_rejected = 0;       // implausible samples ignored

  // --- radio2 (second LoRa preset) ---
  bool     radio2_enabled = false;
  const char* radio2_state = "off";       // off | home | waiting | alt
  uint8_t  radio2_queue = 0;
  uint8_t  radio2_queue_size = 0;
  uint32_t radio2_rx[2] = {};             // per preset: home, alt
  uint32_t radio2_tx[2] = {};
  uint32_t radio2_air_s[2] = {};          // TX airtime seconds per preset
  uint32_t radio2_cross_in = 0;           // alt -> home
  uint32_t radio2_cross_out = 0;          // home -> alt
  uint32_t radio2_windows_run = 0, radio2_windows_skipped = 0, radio2_windows_cut = 0;
  uint32_t radio2_drop_full = 0, radio2_drop_expired = 0, radio2_drop_listen = 0, radio2_drop_pool = 0;

  // --- fleet jobs ---
  bool     fleet_enabled = false;
  bool     fleet_busy = false;            // a job is running or scheduled
  uint32_t fleet_rx = 0, fleet_run = 0, fleet_failed = 0;
  uint32_t fleet_bad = 0, fleet_untargeted = 0, fleet_dup = 0, fleet_stale = 0;
  uint32_t fleet_bad_sig = 0, fleet_denied = 0, fleet_expired = 0;
  uint32_t fleet_rate_limited = 0, fleet_busy_refused = 0;
  uint32_t fleet_acks = 0, fleet_ack_suppressed = 0;
};
