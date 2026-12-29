#ifdef WITH_SNMP

#include "SNMPAgent.h"
#include "NetworkLink.h"
#include <esp_heap_caps.h>
#include <climits>
#include <cmath>
#include <new>

#define SNMP_PORT 161

MeshSNMPAgent::MeshSNMPAgent()
  : _running(false),
    _repeater_groups(false),
    _uptime_secs(0),
    _battery_mv(0),
    _mcu_temp_c(SNMP_TEMP_UNAVAILABLE),
    _reset_reason(0),
    _packets_recv(0), _packets_sent(0), _recv_errors(0),
    _noise_floor(0), _last_rssi(0), _last_snr(0),
    _sent_flood(0), _sent_direct(0), _recv_flood(0), _recv_direct(0),
    _total_air_time_secs(0),
    _tx_queue_len(0), _flood_dups(0), _direct_dups(0), _rx_air_time_secs(0),
    _tx_duty_percent(0), _err_flags(0),
    _mqtt_connected_slots(0), _mqtt_queue_depth(0), _mqtt_skipped_publishes(0), _ntp_synced(0),
    _free_heap(0), _max_alloc(0), _internal_free(0), _psram_free(0), _min_free_heap(0),
    _wifi_rssi(-127),
    _dc_gate_enabled(0), _dc_gate_level(0), _dc_gate_max_level(0),
    _dc_gate_threshold(0), _dc_gate_hysteresis(0),
    _filter_enabled(0), _filter_dryrun(0),
    _filter_hops(0), _filter_rate(0), _filter_channel(0), _filter_hash(0),
    _filter_malformed(0), _filter_advert(0), _filter_path(0), _filter_sender(0),
    _filter_text(0), _filter_age(0), _filter_air_ms(0),
    _filter_loop_enabled(0), _filter_loop(0),
    _filter_whitelist_enabled(0), _filter_whitelist_channels(0), _filter_whitelist(0),
    _filter_unscoped(0), _filter_multipart_enabled(0), _filter_multipart(0),
    _filter_advert_time_enabled(0), _filter_advert_skew_mins(0),
    _filter_advert_replay(0), _filter_advert_future(0),
    _filter_flow_enabled(0), _filter_flow_direct(0), _filter_flow_acl_mult(0),
    _filter_flow_drops{0, 0, 0, 0}, _filter_flow_direct_drops(0),
    _filter_flow_tracked(0), _filter_flow_slots(0), _filter_flow_machine(0), _filter_flow_evicted(0),
    _filter_whitelist_limit(0),
    _filter_whitelist_limit_hour(0),
    _filter_whitelist_limit_passed(0),
    _filter_whitelist_limit_over(0),
    _filter_whitelist_limit_blocked(0),
    _filter_path_first(0),
    _filter_path_later(0),
    _filter_key_rules(0),
    _filter_key(0),
    _filter_sweep_targets(0),
    _filter_sweep_mins(0),
    _filter_sweep_drops(0),
    _filter_sweep_tracked(0),
    _filter_dead_requests(0),
    _filter_dead_mins(0),
    _filter_dead_drops(0),
    _filter_dead_revived(0),
    _filter_dead_tracked(0),
    _filter_dead_held(0),
    _filter_forged_listed(0),
    _filter_forged_run(0),
    _filter_forged(0),
    _filter_air_gate_enabled(0),
    _filter_air_gate_limit(0),
    _filter_air_gate(0),
    _filter_air_gate_over(0),
    _filter_forged_dm(0),
    _filter_forged_dm_drops(0),
    _filter_sender_rules(0),
    _filter_text_rules(0),
    _filter_rules_cut(0),
    _bat_gate_enabled(0), _bat_gate_suspended(0), _bat_gate_mv(0), _bat_gate_cut_mv(0),
    _bat_gate_resume_mv(0), _bat_gate_suspends(0), _bat_gate_held(0),
    _neighbour_count(0)
{
  _firmware_version[0] = '\0';
  _node_name[0] = '\0';
  _reset_reason_text[0] = '\0';
}

MeshSNMPAgent::~MeshSNMPAgent() {
  if (_running) _snmp.~SNMPAgent();
}

void MeshSNMPAgent::begin(const char* community) {
  if (_running) return;

  // Global initialization is complete here. Register the final object, not
  // a temporary whose address the SNMP library would keep after assignment.
  new (&_snmp) SNMPAgent(community);
  _snmp.setUDP(&_udp);  // SNMP_Agent starts the listener in setUDP().

  // System group (.1.x.0)
  _snmp.addIntegerHandler(MESHCORE_OID_BASE ".1.1.0", &_uptime_secs);
  _snmp.addReadOnlyStaticStringHandler(MESHCORE_OID_BASE ".1.2.0", _firmware_version, sizeof(_firmware_version));
  _snmp.addReadOnlyStaticStringHandler(MESHCORE_OID_BASE ".1.3.0", _node_name, sizeof(_node_name));
  _snmp.addIntegerHandler(MESHCORE_OID_BASE ".1.4.0", &_battery_mv);
  _snmp.addIntegerHandler(MESHCORE_OID_BASE ".1.5.0", &_mcu_temp_c);
  _snmp.addIntegerHandler(MESHCORE_OID_BASE ".1.6.0", &_reset_reason);
  _snmp.addReadOnlyStaticStringHandler(MESHCORE_OID_BASE ".1.7.0", _reset_reason_text);

  // Radio group (.2.x.0)
  _snmp.addIntegerHandler(MESHCORE_OID_BASE ".2.1.0", &_packets_recv);
  _snmp.addIntegerHandler(MESHCORE_OID_BASE ".2.2.0", &_packets_sent);
  _snmp.addIntegerHandler(MESHCORE_OID_BASE ".2.3.0", &_recv_errors);
  _snmp.addIntegerHandler(MESHCORE_OID_BASE ".2.4.0", &_noise_floor);
  _snmp.addIntegerHandler(MESHCORE_OID_BASE ".2.5.0", &_last_rssi);
  _snmp.addIntegerHandler(MESHCORE_OID_BASE ".2.6.0", &_last_snr);
  _snmp.addIntegerHandler(MESHCORE_OID_BASE ".2.7.0", &_sent_flood);
  _snmp.addIntegerHandler(MESHCORE_OID_BASE ".2.8.0", &_sent_direct);
  _snmp.addIntegerHandler(MESHCORE_OID_BASE ".2.9.0", &_recv_flood);
  _snmp.addIntegerHandler(MESHCORE_OID_BASE ".2.10.0", &_recv_direct);
  _snmp.addIntegerHandler(MESHCORE_OID_BASE ".2.11.0", &_total_air_time_secs);
  _snmp.addIntegerHandler(MESHCORE_OID_BASE ".2.12.0", &_tx_queue_len);
  _snmp.addCounter32Handler(MESHCORE_OID_BASE ".2.13.0", &_flood_dups);
  _snmp.addCounter32Handler(MESHCORE_OID_BASE ".2.14.0", &_direct_dups);
  _snmp.addCounter32Handler(MESHCORE_OID_BASE ".2.15.0", &_rx_air_time_secs);
  _snmp.addIntegerHandler(MESHCORE_OID_BASE ".2.16.0", &_tx_duty_percent);
  _snmp.addIntegerHandler(MESHCORE_OID_BASE ".2.17.0", &_err_flags);

  // MQTT group (.3.x.0)
  _snmp.addIntegerHandler(MESHCORE_OID_BASE ".3.1.0", &_mqtt_connected_slots);
  _snmp.addIntegerHandler(MESHCORE_OID_BASE ".3.2.0", &_mqtt_queue_depth);
  _snmp.addIntegerHandler(MESHCORE_OID_BASE ".3.3.0", &_mqtt_skipped_publishes);
  _snmp.addIntegerHandler(MESHCORE_OID_BASE ".3.4.0", &_ntp_synced);

  // Memory group (.4.x.0)
  _snmp.addIntegerHandler(MESHCORE_OID_BASE ".4.1.0", &_free_heap);
  _snmp.addIntegerHandler(MESHCORE_OID_BASE ".4.2.0", &_max_alloc);
  _snmp.addIntegerHandler(MESHCORE_OID_BASE ".4.3.0", &_internal_free);
  _snmp.addIntegerHandler(MESHCORE_OID_BASE ".4.4.0", &_psram_free);
  _snmp.addIntegerHandler(MESHCORE_OID_BASE ".4.5.0", &_min_free_heap);

  // Network group (.5.x.0)
  _snmp.addIntegerHandler(MESHCORE_OID_BASE ".5.1.0", &_wifi_rssi);

  if (_repeater_groups) {
    // Duty gate group (.6.x.0)
    _snmp.addIntegerHandler(MESHCORE_OID_BASE ".6.1.0", &_dc_gate_enabled);
    _snmp.addIntegerHandler(MESHCORE_OID_BASE ".6.2.0", &_dc_gate_level);
    _snmp.addIntegerHandler(MESHCORE_OID_BASE ".6.3.0", &_dc_gate_max_level);
    _snmp.addIntegerHandler(MESHCORE_OID_BASE ".6.4.0", &_dc_gate_threshold);
    _snmp.addIntegerHandler(MESHCORE_OID_BASE ".6.5.0", &_dc_gate_hysteresis);

    // Filter group (.7.x.0)
    _snmp.addIntegerHandler(MESHCORE_OID_BASE ".7.1.0", &_filter_enabled);
    _snmp.addIntegerHandler(MESHCORE_OID_BASE ".7.2.0", &_filter_dryrun);
    _snmp.addCounter32Handler(MESHCORE_OID_BASE ".7.3.0", &_filter_hops);
    _snmp.addCounter32Handler(MESHCORE_OID_BASE ".7.4.0", &_filter_rate);
    _snmp.addCounter32Handler(MESHCORE_OID_BASE ".7.5.0", &_filter_channel);
    _snmp.addCounter32Handler(MESHCORE_OID_BASE ".7.6.0", &_filter_hash);
    _snmp.addCounter32Handler(MESHCORE_OID_BASE ".7.7.0", &_filter_malformed);
    _snmp.addCounter32Handler(MESHCORE_OID_BASE ".7.8.0", &_filter_advert);
    _snmp.addCounter32Handler(MESHCORE_OID_BASE ".7.9.0", &_filter_path);
    _snmp.addCounter32Handler(MESHCORE_OID_BASE ".7.10.0", &_filter_sender);
    _snmp.addCounter32Handler(MESHCORE_OID_BASE ".7.11.0", &_filter_text);
    _snmp.addCounter32Handler(MESHCORE_OID_BASE ".7.12.0", &_filter_age);
    _snmp.addCounter32Handler(MESHCORE_OID_BASE ".7.13.0", &_filter_air_ms);
    // Rules added after the first release. Append only; never renumber.
    _snmp.addIntegerHandler(MESHCORE_OID_BASE ".7.14.0", &_filter_loop_enabled);
    _snmp.addCounter32Handler(MESHCORE_OID_BASE ".7.15.0", &_filter_loop);
    _snmp.addIntegerHandler(MESHCORE_OID_BASE ".7.16.0", &_filter_whitelist_enabled);
    _snmp.addIntegerHandler(MESHCORE_OID_BASE ".7.17.0", &_filter_whitelist_channels);
    _snmp.addCounter32Handler(MESHCORE_OID_BASE ".7.18.0", &_filter_whitelist);
    _snmp.addCounter32Handler(MESHCORE_OID_BASE ".7.19.0", &_filter_unscoped);
    _snmp.addIntegerHandler(MESHCORE_OID_BASE ".7.20.0", &_filter_multipart_enabled);
    _snmp.addCounter32Handler(MESHCORE_OID_BASE ".7.21.0", &_filter_multipart);
    _snmp.addIntegerHandler(MESHCORE_OID_BASE ".7.22.0", &_filter_advert_time_enabled);
    _snmp.addIntegerHandler(MESHCORE_OID_BASE ".7.23.0", &_filter_advert_skew_mins);
    _snmp.addCounter32Handler(MESHCORE_OID_BASE ".7.24.0", &_filter_advert_replay);
    _snmp.addCounter32Handler(MESHCORE_OID_BASE ".7.25.0", &_filter_advert_future);
    _snmp.addIntegerHandler(MESHCORE_OID_BASE ".7.26.0", &_filter_flow_enabled);
    _snmp.addIntegerHandler(MESHCORE_OID_BASE ".7.27.0", &_filter_flow_direct);
    _snmp.addIntegerHandler(MESHCORE_OID_BASE ".7.28.0", &_filter_flow_acl_mult);
    _snmp.addCounter32Handler(MESHCORE_OID_BASE ".7.29.0", &_filter_flow_drops[0]);   // req
    _snmp.addCounter32Handler(MESHCORE_OID_BASE ".7.30.0", &_filter_flow_drops[1]);   // conv
    _snmp.addCounter32Handler(MESHCORE_OID_BASE ".7.31.0", &_filter_flow_drops[2]);   // group
    _snmp.addCounter32Handler(MESHCORE_OID_BASE ".7.32.0", &_filter_flow_drops[3]);   // anon
    _snmp.addCounter32Handler(MESHCORE_OID_BASE ".7.33.0", &_filter_flow_direct_drops);
    _snmp.addIntegerHandler(MESHCORE_OID_BASE ".7.34.0", &_filter_flow_tracked);
    _snmp.addIntegerHandler(MESHCORE_OID_BASE ".7.35.0", &_filter_flow_slots);
    _snmp.addIntegerHandler(MESHCORE_OID_BASE ".7.36.0", &_filter_flow_machine);
    _snmp.addCounter32Handler(MESHCORE_OID_BASE ".7.37.0", &_filter_flow_evicted);
    _snmp.addIntegerHandler(MESHCORE_OID_BASE ".7.38.0", &_filter_whitelist_limit);
    _snmp.addIntegerHandler(MESHCORE_OID_BASE ".7.39.0", &_filter_whitelist_limit_hour);
    _snmp.addCounter32Handler(MESHCORE_OID_BASE ".7.40.0", &_filter_whitelist_limit_passed);
    _snmp.addCounter32Handler(MESHCORE_OID_BASE ".7.41.0", &_filter_whitelist_limit_over);
    _snmp.addIntegerHandler(MESHCORE_OID_BASE ".7.42.0", &_filter_whitelist_limit_blocked);
    _snmp.addIntegerHandler(MESHCORE_OID_BASE ".7.43.0", &_filter_path_first);
    _snmp.addCounter32Handler(MESHCORE_OID_BASE ".7.44.0", &_filter_path_later);
    _snmp.addIntegerHandler(MESHCORE_OID_BASE ".7.45.0", &_filter_key_rules);
    _snmp.addCounter32Handler(MESHCORE_OID_BASE ".7.46.0", &_filter_key);
    _snmp.addIntegerHandler(MESHCORE_OID_BASE ".7.47.0", &_filter_sweep_targets);
    _snmp.addIntegerHandler(MESHCORE_OID_BASE ".7.48.0", &_filter_sweep_mins);
    _snmp.addCounter32Handler(MESHCORE_OID_BASE ".7.49.0", &_filter_sweep_drops);
    _snmp.addIntegerHandler(MESHCORE_OID_BASE ".7.50.0", &_filter_sweep_tracked);
    _snmp.addIntegerHandler(MESHCORE_OID_BASE ".7.51.0", &_filter_dead_requests);
    _snmp.addIntegerHandler(MESHCORE_OID_BASE ".7.52.0", &_filter_dead_mins);
    _snmp.addCounter32Handler(MESHCORE_OID_BASE ".7.53.0", &_filter_dead_drops);
    _snmp.addCounter32Handler(MESHCORE_OID_BASE ".7.54.0", &_filter_dead_revived);
    _snmp.addIntegerHandler(MESHCORE_OID_BASE ".7.55.0", &_filter_dead_tracked);
    _snmp.addIntegerHandler(MESHCORE_OID_BASE ".7.56.0", &_filter_dead_held);
    _snmp.addIntegerHandler(MESHCORE_OID_BASE ".7.57.0", &_filter_forged_listed);
    _snmp.addIntegerHandler(MESHCORE_OID_BASE ".7.58.0", &_filter_forged_run);
    _snmp.addCounter32Handler(MESHCORE_OID_BASE ".7.59.0", &_filter_forged);
    _snmp.addIntegerHandler(MESHCORE_OID_BASE ".7.60.0", &_filter_air_gate_enabled);
    _snmp.addIntegerHandler(MESHCORE_OID_BASE ".7.61.0", &_filter_air_gate_limit);
    _snmp.addCounter32Handler(MESHCORE_OID_BASE ".7.62.0", &_filter_air_gate);
    _snmp.addIntegerHandler(MESHCORE_OID_BASE ".7.63.0", &_filter_air_gate_over);
    _snmp.addIntegerHandler(MESHCORE_OID_BASE ".7.64.0", &_filter_forged_dm);
    _snmp.addCounter32Handler(MESHCORE_OID_BASE ".7.65.0", &_filter_forged_dm_drops);
    _snmp.addIntegerHandler(MESHCORE_OID_BASE ".7.66.0", &_filter_sender_rules);
    _snmp.addIntegerHandler(MESHCORE_OID_BASE ".7.67.0", &_filter_text_rules);
    _snmp.addCounter32Handler(MESHCORE_OID_BASE ".7.68.0", &_filter_rules_cut);

    // Battery gate group (.11.x.0). .9 and .10 are companion-only.
    _snmp.addIntegerHandler(MESHCORE_OID_BASE ".11.1.0", &_bat_gate_enabled);
    _snmp.addIntegerHandler(MESHCORE_OID_BASE ".11.2.0", &_bat_gate_suspended);
    _snmp.addIntegerHandler(MESHCORE_OID_BASE ".11.3.0", &_bat_gate_mv);
    _snmp.addIntegerHandler(MESHCORE_OID_BASE ".11.4.0", &_bat_gate_cut_mv);
    _snmp.addIntegerHandler(MESHCORE_OID_BASE ".11.5.0", &_bat_gate_resume_mv);
    _snmp.addCounter32Handler(MESHCORE_OID_BASE ".11.6.0", &_bat_gate_suspends);
    _snmp.addCounter32Handler(MESHCORE_OID_BASE ".11.7.0", &_bat_gate_held);
  }

  // Neighbour group (.8.x.0)
  _snmp.addIntegerHandler(MESHCORE_OID_BASE ".8.1.0", &_neighbour_count);

  _snmp.sortHandlers();
  _running = true;
}

void MeshSNMPAgent::loop() {
  if (!_running) return;

  // Update memory and selected-network stats locally on Core 0.
  _free_heap = (int)ESP.getFreeHeap();
  _max_alloc = (int)ESP.getMaxAllocHeap();
  _internal_free = (int)heap_caps_get_free_size(MALLOC_CAP_INTERNAL);
#ifdef BOARD_HAS_PSRAM
  _psram_free = (int)heap_caps_get_free_size(MALLOC_CAP_SPIRAM);
#else
  _psram_free = 0;
#endif
  _min_free_heap = (int)ESP.getMinFreeHeap();

  const int signal = activeNetworkLink().rssi();
  _wifi_rssi = signal == INT_MIN ? -127 : signal;

  _snmp.loop();
}

void MeshSNMPAgent::updateRadioStats(
    uint32_t packets_recv, uint32_t packets_sent, uint32_t recv_errors,
    int16_t noise_floor, int16_t last_rssi, int16_t last_snr,
    uint32_t sent_flood, uint32_t sent_direct,
    uint32_t recv_flood, uint32_t recv_direct,
    uint32_t total_air_time_secs, uint32_t uptime_secs) {
  _packets_recv = (int)packets_recv;
  _packets_sent = (int)packets_sent;
  _recv_errors = (int)recv_errors;
  _noise_floor = (int)noise_floor;
  _last_rssi = (int)last_rssi;
  _last_snr = (int)last_snr;
  _sent_flood = (int)sent_flood;
  _sent_direct = (int)sent_direct;
  _recv_flood = (int)recv_flood;
  _recv_direct = (int)recv_direct;
  _total_air_time_secs = (int)total_air_time_secs;
  _uptime_secs = (int)uptime_secs;
}

void MeshSNMPAgent::updateMeshStats(uint32_t tx_queue_len, uint32_t flood_dups, uint32_t direct_dups,
                                    uint32_t rx_air_time_secs, uint8_t tx_duty_percent, uint16_t err_flags,
                                    int neighbour_count) {
  _tx_queue_len = (int)tx_queue_len;
  _flood_dups = flood_dups;
  _direct_dups = direct_dups;
  _rx_air_time_secs = rx_air_time_secs;
  _tx_duty_percent = (int)tx_duty_percent;
  _err_flags = (int)err_flags;
  _neighbour_count = neighbour_count;
}

void MeshSNMPAgent::updateMQTTStats(int connected_slots, int queue_depth, int skipped_publishes, bool ntp_synced) {
  _mqtt_connected_slots = connected_slots;
  _mqtt_queue_depth = queue_depth;
  _mqtt_skipped_publishes = skipped_publishes;
  _ntp_synced = ntp_synced ? 1 : 0;
}

void MeshSNMPAgent::updateBattery(uint16_t battery_mv) {
  _battery_mv = (int)battery_mv;
}

void MeshSNMPAgent::updateMcuTemperature(float celsius) {
  _mcu_temp_c = std::isnan(celsius) ? SNMP_TEMP_UNAVAILABLE : (int)lroundf(celsius);
}

void MeshSNMPAgent::updateDutyGate(bool enabled, uint8_t level, uint8_t max_level, uint8_t threshold, uint8_t hysteresis) {
  _dc_gate_enabled = enabled ? 1 : 0;
  _dc_gate_level = level;
  _dc_gate_max_level = max_level;
  _dc_gate_threshold = threshold;
  _dc_gate_hysteresis = hysteresis;
}

void MeshSNMPAgent::updateBatteryGate(const SNMPBatteryGate& g) {
  _bat_gate_enabled = g.enabled ? 1 : 0;
  _bat_gate_suspended = g.suspended ? 1 : 0;
  _bat_gate_mv = g.mv;
  _bat_gate_cut_mv = g.cut_mv;
  _bat_gate_resume_mv = g.resume_mv;
  _bat_gate_suspends = g.suspends;
  _bat_gate_held = g.held;
}

void MeshSNMPAgent::updateFilterStats(const SNMPFilterTotals& t) {
  _filter_enabled = t.enabled ? 1 : 0;
  _filter_dryrun = t.dryrun ? 1 : 0;
  _filter_hops = t.hops;
  _filter_rate = t.rate;
  _filter_channel = t.channel;
  _filter_hash = t.hash;
  _filter_malformed = t.malformed;
  _filter_advert = t.advert;
  _filter_path = t.path;
  _filter_sender = t.sender;
  _filter_text = t.text;
  _filter_age = t.age;
  _filter_air_ms = t.air_ms;
  _filter_loop_enabled = t.loop_enabled ? 1 : 0;
  _filter_loop = t.loop;
  _filter_whitelist_enabled = t.whitelist_enabled ? 1 : 0;
  _filter_whitelist_channels = t.whitelist_channels;
  _filter_whitelist = t.whitelist;
  _filter_unscoped = t.unscoped;
  _filter_multipart_enabled = t.multipart_enabled ? 1 : 0;
  _filter_multipart = t.multipart;
  _filter_advert_time_enabled = t.advert_time_enabled ? 1 : 0;
  _filter_advert_skew_mins = t.advert_skew_mins;
  _filter_advert_replay = t.advert_replay;
  _filter_advert_future = t.advert_future;
  _filter_flow_enabled = t.flow_enabled ? 1 : 0;
  _filter_flow_direct = t.flow_direct ? 1 : 0;
  _filter_flow_acl_mult = t.flow_acl_mult;
  for (int i = 0; i < 4; i++) _filter_flow_drops[i] = t.flow_drops[i];
  _filter_flow_direct_drops = t.flow_direct_drops;
  _filter_flow_tracked = t.flow_tracked;
  _filter_flow_slots = t.flow_slots;
  _filter_flow_machine = t.flow_machine;
  _filter_flow_evicted = t.flow_evicted;
  _filter_whitelist_limit = t.whitelist_limit;
  _filter_whitelist_limit_hour = t.whitelist_limit_hour;
  _filter_whitelist_limit_passed = t.whitelist_limit_passed;
  _filter_whitelist_limit_over = t.whitelist_limit_over;
  _filter_whitelist_limit_blocked = t.whitelist_limit_blocked;
  _filter_path_first = t.path_first;
  _filter_path_later = t.path_later;
  _filter_key_rules = t.key_rules;
  _filter_key = t.key;
  _filter_sweep_targets = t.sweep_targets;
  _filter_sweep_mins = t.sweep_mins;
  _filter_sweep_drops = t.sweep_drops;
  _filter_sweep_tracked = t.sweep_tracked;
  _filter_dead_requests = t.dead_requests;
  _filter_dead_mins = t.dead_mins;
  _filter_dead_drops = t.dead_drops;
  _filter_dead_revived = t.dead_revived;
  _filter_dead_tracked = t.dead_tracked;
  _filter_dead_held = t.dead_held;
  _filter_forged_listed = t.forged_listed;
  _filter_forged_run = t.forged_run;
  _filter_forged = t.forged;
  _filter_air_gate_enabled = t.air_gate_enabled ? 1 : 0;
  _filter_air_gate_limit = t.air_gate_limit;
  _filter_air_gate = t.air_gate;
  _filter_air_gate_over = t.air_gate_over;
  _filter_forged_dm = t.forged_dm ? 1 : 0;
  _filter_forged_dm_drops = t.forged_dm_drops;
  _filter_sender_rules = t.sender_rules;
  _filter_text_rules = t.text_rules;
  _filter_rules_cut = t.rules_cut;
}

void MeshSNMPAgent::setNodeName(const char* name) {
  strncpy(_node_name, name, sizeof(_node_name) - 1);
  _node_name[sizeof(_node_name) - 1] = '\0';
}

void MeshSNMPAgent::setFirmwareVersion(const char* version) {
  strncpy(_firmware_version, version, sizeof(_firmware_version) - 1);
  _firmware_version[sizeof(_firmware_version) - 1] = '\0';
}

void MeshSNMPAgent::setResetReason(uint32_t code, const char* text) {
  _reset_reason = (int)code;
  strncpy(_reset_reason_text, text ? text : "", sizeof(_reset_reason_text) - 1);
  _reset_reason_text[sizeof(_reset_reason_text) - 1] = '\0';
}

#endif // WITH_SNMP
