#include "MyMesh.h"
#include "FilterExport.h"
#include <algorithm>
#include <climits>
#include <stdlib.h>  // for qsort()
#include <helpers/RxReservePacketManager.h>
#include <helpers/NetworkLink.h>
#include <helpers/NetworkHostname.h>
#if defined(ESP_PLATFORM)
#include <WiFi.h>
#endif
#include <helpers/OtaChannel.h>
#if defined(WITH_MQTT_NEIGHBORS)
#include <helpers/MQTTConnectionPolicy.h>  // kSyncedClockEpoch
#include <helpers/MQTTNeighborsPolicy.h>
#endif
#ifdef WITH_MQTT_BRIDGE
#include <helpers/MQTTMessageBuilder.h>    // buildFilterStatsMessage + MQTTFilterStatsView
#endif
#ifdef WITH_REPEATER_POLL
#include <helpers/poll/PollPrefsPolicy.h>
#include <helpers/poll/PollControlClient.h>
#endif
#include <helpers/sensors/LPPDataHelpers.h>
#include <helpers/UTF8Helpers.h>
#include <SHA256.h>

/* ------------------------------ Config -------------------------------- */

#ifndef LORA_FREQ
  #define LORA_FREQ 915.0
#endif
#ifndef LORA_BW
  #define LORA_BW 250
#endif
#ifndef LORA_SF
  #define LORA_SF 10
#endif
#ifndef LORA_CR
  #define LORA_CR 5
#endif
#ifndef LORA_TX_POWER
  #define LORA_TX_POWER 20
#endif

#ifndef ADVERT_NAME
  #define ADVERT_NAME "repeater"
#endif
#ifndef ADVERT_LAT
  #define ADVERT_LAT 0.0
#endif
#ifndef ADVERT_LON
  #define ADVERT_LON 0.0
#endif

#ifndef ADMIN_PASSWORD
  #define ADMIN_PASSWORD "password"
#endif

#ifndef SERVER_RESPONSE_DELAY
  #define SERVER_RESPONSE_DELAY 300
#endif

#ifndef DC_GATE_INTERVAL_MS
  #define DC_GATE_INTERVAL_MS       10000   // how often to re-evaluate duty-cycle gating
#endif
#ifndef DC_GATE_RECOVER_JITTER_MS
  #define DC_GATE_RECOVER_JITTER_MS 30000   // extra random delay per recovery step (desync repeaters)
#endif

#ifndef TXT_ACK_DELAY
  #define TXT_ACK_DELAY 200
#endif

#ifndef SENSOR_READ_INTERVAL_SECS
  #define SENSOR_READ_INTERVAL_SECS  60
#endif

#ifndef TELEM_SUBSCRIBE_MAX_SECS
  #define TELEM_SUBSCRIBE_MAX_SECS  3600
#endif

#define FIRMWARE_VER_LEVEL       2

#define REQ_TYPE_GET_STATUS         0x01 // same as _GET_STATS
#define REQ_TYPE_KEEP_ALIVE         0x02
#define REQ_TYPE_GET_TELEMETRY_DATA 0x03
#define REQ_TYPE_GET_ACCESS_LIST    0x05
#define REQ_TYPE_GET_NEIGHBOURS     0x06
#define REQ_TYPE_GET_OWNER_INFO     0x07     // FIRMWARE_VER_LEVEL >= 2

#define REQ_TYPE_SUBSCRIBE           0x08
#define REQ_TYPE_UNSUBSCRIBE         0x09

#define RESP_SERVER_LOGIN_OK        0 // response to ANON_REQ

#define ANON_REQ_TYPE_REGIONS      0x01
#define ANON_REQ_TYPE_OWNER        0x02
#define ANON_REQ_TYPE_BASIC        0x03   // just remote clock

#define CLI_REPLY_DELAY_MILLIS      600

#define LAZY_CONTACTS_WRITE_DELAY    5000

void MyMesh::putNeighbour(const mesh::Identity &id, uint32_t timestamp, float snr) {
#if MAX_NEIGHBOURS // check if neighbours enabled
  // find existing neighbour, else use least recently updated
  uint32_t oldest_timestamp = 0xFFFFFFFF;
  NeighbourInfo *neighbour = &neighbours[0];
  for (int i = 0; i < MAX_NEIGHBOURS; i++) {
    // if neighbour already known, we should update it
    if (id.matches(neighbours[i].id)) {
      neighbour = &neighbours[i];
      break;
    }

    // otherwise we should update the least recently updated neighbour
    if (neighbours[i].heard_timestamp < oldest_timestamp) {
      neighbour = &neighbours[i];
      oldest_timestamp = neighbour->heard_timestamp;
    }
  }

  // update neighbour info
#ifdef WITH_WEBCONFIG
  if (!neighbour->id.matches(id)) NeighbourPage::clear(neighbour->details);
#endif
  neighbour->id = id;
  neighbour->advert_timestamp = timestamp;
  neighbour->heard_timestamp = getRTCClock()->getCurrentTime();
  neighbour->snr = (int8_t)(snr * 4);
#endif
}

uint8_t MyMesh::handleLoginReq(const mesh::Identity& sender, const uint8_t* secret, uint32_t sender_timestamp, const uint8_t* data, bool is_flood) {
  ClientInfo* client = NULL;
  if (data[0] == 0) {   // blank password, just check if sender is in ACL
    client = acl.getClient(sender.pub_key, PUB_KEY_SIZE);
    if (client == NULL) {
    #if MESH_DEBUG
      MESH_DEBUG_PRINTLN("Login, sender not in ACL");
    #endif
    }
  }
  if (client == NULL) {
    uint8_t perms;
    if (strcmp((char *)data, _prefs.password) == 0) { // check for valid admin password
      perms = PERM_ACL_ADMIN;
    } else if (_prefs.ro_password[0] && strcmp((char *)data, _prefs.ro_password) == 0) { // check read-only password
      perms = PERM_ACL_READ_ONLY;
    } else if (strcmp((char *)data, _prefs.guest_password) == 0) { // check guest password
      perms = PERM_ACL_GUEST;
    } else {
#if MESH_DEBUG
      MESH_DEBUG_PRINTLN("Invalid password: %s", data);
#endif
      return 0;
    }

    bool shared_pw = perms != PERM_ACL_ADMIN;
    client = acl.putClient(sender, 0, shared_pw);  // add to contacts (if not already known)
    if (client == NULL) return 0;
    if (sender_timestamp <= client->last_timestamp) {
      MESH_DEBUG_PRINTLN("Possible login replay attack!");
      return 0;  // FATAL: client table is full -OR- replay attack
    }

    MESH_DEBUG_PRINTLN("Login success!");
    client->last_timestamp = sender_timestamp;
    if (!shared_pw || client->permissions == 0 || client->shared_login) {  // shared passwords don't change saved entries
      client->permissions &= ~PERM_ACL_ROLE_MASK;
      client->permissions |= perms;
      client->shared_login = shared_pw;
    }
    memcpy(client->shared_secret, secret, PUB_KEY_SIZE);

    if (!shared_pw) {   // keep number of FS writes to a minimum
      dirty_contacts_expiry = futureMillis(LAZY_CONTACTS_WRITE_DELAY);
    }
  }
  client->last_activity = getRTCClock()->getCurrentTime();

  if (is_flood) {
    client->out_path_len = OUT_PATH_UNKNOWN;  // need to rediscover out_path
  }

  uint32_t now = getRTCClock()->getCurrentTimeUnique();
  memcpy(reply_data, &now, 4);   // response packets always prefixed with timestamp
  reply_data[4] = RESP_SERVER_LOGIN_OK;
  reply_data[5] = 0;  // Legacy: was recommended keep-alive interval (secs / 16)
  reply_data[6] = client->isAdmin() ? 1 : 0;
  reply_data[7] = client->permissions;
  getRNG()->random(&reply_data[8], 4);   // random blob to help packet-hash uniqueness
  reply_data[12] = FIRMWARE_VER_LEVEL;  // New field

  return 13;  // reply length
}

// Comparison functions for qsort() - defined at file scope to avoid heap allocations
static int cmp_neighbours_newest_to_oldest(const void* a, const void* b) {
  const NeighbourInfo* na = *(const NeighbourInfo**)a;
  const NeighbourInfo* nb = *(const NeighbourInfo**)b;
  if (nb->heard_timestamp > na->heard_timestamp) return 1;
  if (nb->heard_timestamp < na->heard_timestamp) return -1;
  return 0;
}

static int cmp_neighbours_oldest_to_newest(const void* a, const void* b) {
  const NeighbourInfo* na = *(const NeighbourInfo**)a;
  const NeighbourInfo* nb = *(const NeighbourInfo**)b;
  if (na->heard_timestamp > nb->heard_timestamp) return 1;
  if (na->heard_timestamp < nb->heard_timestamp) return -1;
  return 0;
}

static int cmp_neighbours_strongest_to_weakest(const void* a, const void* b) {
  const NeighbourInfo* na = *(const NeighbourInfo**)a;
  const NeighbourInfo* nb = *(const NeighbourInfo**)b;
  if (nb->snr > na->snr) return 1;
  if (nb->snr < na->snr) return -1;
  return 0;
}

static int cmp_neighbours_weakest_to_strongest(const void* a, const void* b) {
  const NeighbourInfo* na = *(const NeighbourInfo**)a;
  const NeighbourInfo* nb = *(const NeighbourInfo**)b;
  if (na->snr > nb->snr) return 1;
  if (na->snr < nb->snr) return -1;
  return 0;
}

uint8_t MyMesh::handleAnonRegionsReq(const mesh::Identity& sender, uint32_t sender_timestamp, const uint8_t* data) {
  if (anon_limiter.allow(rtc_clock.getCurrentTime())) {
    // request data has: {reply-path-len}{reply-path}
    reply_path_len = *data++;
    if (!mesh::Packet::isValidPathLen(reply_path_len)) return 0;  // reject - bad encoding

    mesh::Packet::writePath(reply_path, data, reply_path_len);
    // data += (uint8_t)reply_path_len * reply_path_hash_size;

    memcpy(reply_data, &sender_timestamp, 4);   // prefix with sender_timestamp, like a tag
    uint32_t now = getRTCClock()->getCurrentTime();
    memcpy(&reply_data[4], &now, 4);     // include our clock (for easy clock sync, and packet hash uniqueness)

    return 8 + region_map.exportNamesTo((char *) &reply_data[8], sizeof(reply_data) - 12, REGION_DENY_FLOOD);   // reply length
  }
  return 0;
}

uint8_t MyMesh::handleAnonOwnerReq(const mesh::Identity& sender, uint32_t sender_timestamp, const uint8_t* data) {
  if (anon_limiter.allow(rtc_clock.getCurrentTime())) {
    // request data has: {reply-path-len}{reply-path}
    reply_path_len = *data++;
    if (!mesh::Packet::isValidPathLen(reply_path_len)) return 0;  // reject - bad encoding

    mesh::Packet::writePath(reply_path, data, reply_path_len);
    // data += (uint8_t)reply_path_len * reply_path_hash_size;

    memcpy(reply_data, &sender_timestamp, 4);   // prefix with sender_timestamp, like a tag
    uint32_t now = getRTCClock()->getCurrentTime();
    memcpy(&reply_data[4], &now, 4);     // include our clock (for easy clock sync, and packet hash uniqueness)
    sprintf((char *) &reply_data[8], "%s\n%s", _prefs.node_name, _prefs.owner_info);

    return 8 + strlen((char *) &reply_data[8]);   // reply length
  }
  return 0;
}

uint8_t MyMesh::handleAnonClockReq(const mesh::Identity& sender, uint32_t sender_timestamp, const uint8_t* data) {
  if (anon_limiter.allow(rtc_clock.getCurrentTime())) {
    // request data has: {reply-path-len}{reply-path}
    reply_path_len = *data++;
    if (!mesh::Packet::isValidPathLen(reply_path_len)) return 0;  // reject - bad encoding

    mesh::Packet::writePath(reply_path, data, reply_path_len);
    // data += (uint8_t)reply_path_len * reply_path_hash_size;

    memcpy(reply_data, &sender_timestamp, 4);   // prefix with sender_timestamp, like a tag
    uint32_t now = getRTCClock()->getCurrentTime();
    memcpy(&reply_data[4], &now, 4);     // include our clock (for easy clock sync, and packet hash uniqueness)
    reply_data[8] = 0;  // features
#ifdef WITH_RS232_BRIDGE
    reply_data[8] |= 0x01;  // is bridge, type UART
#elif WITH_ESPNOW_BRIDGE
    reply_data[8] |= 0x03;  // is bridge, type ESP-NOW
#endif
    if (_prefs.disable_fwd || bat_gate.isSuspended()) {   // is this repeater currently not relaying
      reply_data[8] |= 0x80;  // is disabled
    }
    // TODO:  add some kind of moving-window utilisation metric, so can query 'how busy' is this repeater
    return 9;   // reply length
  }
  return 0;
}

/* --------------------- Cayenne LPP helpers ----------------------------*/

static float findTelemValue(const uint8_t* buf, uint8_t size, uint8_t channel, uint8_t type, float def_value) {
  uint8_t i = 0;

  while (i + 2 < size) {
    // Get channel #
    uint8_t ch = buf[i++];
    // Get data type
    uint8_t t = buf[i++];
    uint8_t sz = LPPData::getDataSize(t);

    if (ch == channel && t == type) {
      return LPPData::getFloat(&buf[i], sz, LPPData::getMultiplier(t), LPPData::isSigned(t));
    }
    i += sz;  // skip
  }
  return def_value;   // not found
}

/* ------------------ end Cayenne LPP helpers ----------------------*/

bool MyMesh::telemHasChanged(ClientInfo* c) {
  auto buf = telemetry.getBuffer();
  uint8_t size = telemetry.getSize();
  uint8_t i = 0;
  bool changed = false;

  while (i + 2 < c->extra.sensor.min_deltas_len) {
    uint8_t ch = c->extra.sensor.min_deltas[i];    // Get channel #
    uint8_t t = c->extra.sensor.min_deltas[i + 1];     // Get data type
    uint8_t sz = LPPData::getDataSize(t);
    if (i + 2 + sz > c->extra.sensor.min_deltas_len) break;   // truncated record

    float min_delta = LPPData::getFloat(&c->extra.sensor.min_deltas[i + 2], sz, LPPData::getMultiplier(t), LPPData::isSigned(t));
    float pv = LPPData::getFloat(&c->extra.sensor.prev_telem[i + 2], sz, LPPData::getMultiplier(t), LPPData::isSigned(t));

    float v = findTelemValue(buf, size, ch, t, 0.0f);
    if (abs(v - pv) > min_delta) changed = true;   // Yes, has changed

    i += 2 + sz;  // skip
  }
  if (changed) {
    // take snapshot of all _monitored_ telem values, for next cycle
    i = 0;
    while (i + 2 < c->extra.sensor.min_deltas_len) {
      uint8_t ch = c->extra.sensor.min_deltas[i];    // Get channel #
      uint8_t t = c->extra.sensor.min_deltas[i + 1];     // Get data type
      uint8_t sz = LPPData::getDataSize(t);
      if (i + 2 + sz > c->extra.sensor.min_deltas_len) break;   // truncated record

      c->extra.sensor.prev_telem[i] = ch;
      c->extra.sensor.prev_telem[i + 1] = t;

      float v = findTelemValue(buf, size, ch, t, 0.0f);
      LPPData::putFloat(&c->extra.sensor.prev_telem[i + 2], v, sz, LPPData::getMultiplier(t), LPPData::isSigned(t));

      i += 2 + sz;  // skip
    }
  }
  return changed;
}

int MyMesh::handleRequest(ClientInfo *sender, uint32_t sender_timestamp, uint8_t *payload, size_t payload_len) {
  // uint32_t now = getRTCClock()->getCurrentTimeUnique();
  // memcpy(reply_data, &now, 4);   // response packets always prefixed with timestamp
  memcpy(reply_data, &sender_timestamp, 4); // reflect sender_timestamp back in response packet (kind of like a 'tag')

  if (payload[0] == REQ_TYPE_GET_STATUS) {  // guests can also access this now
    RepeaterStats stats;
    stats.batt_milli_volts = board.getBattMilliVolts();
    stats.curr_tx_queue_len = _mgr->getOutboundCount(0xFFFFFFFF);
    stats.noise_floor = (int16_t)_radio->getNoiseFloor();
    stats.last_rssi = (int16_t)radio_driver.getLastRSSI();
    stats.n_packets_recv = radio_driver.getPacketsRecv();
    stats.n_packets_sent = radio_driver.getPacketsSent();
    stats.total_air_time_secs = getTotalAirTime() / 1000;
    stats.total_up_time_secs = uptime.getMillis() / 1000;
    stats.n_sent_flood = getNumSentFlood();
    stats.n_sent_direct = getNumSentDirect();
    stats.n_recv_flood = getNumRecvFlood();
    stats.n_recv_direct = getNumRecvDirect();
    stats.err_events = _err_flags;
#ifdef NRF52_PLATFORM
    // add error flag for watchdog reset on nrf52 boards
    if(board.getResetReason() & POWER_RESETREAS_DOG_Msk){
      stats.err_events |= ERR_EVENT_WATCHDOG_RESET;
    }
#endif
    stats.last_snr = (int16_t)(radio_driver.getLastSNR() * 4);
    stats.n_direct_dups = std::min<uint32_t>(((SimpleMeshTables *)getTables())->getNumDirectDups(), 0xFFFF);
    stats.n_flood_dups = std::min<uint32_t>(((SimpleMeshTables *)getTables())->getNumFloodDups(), 0xFFFF);
    stats.total_rx_air_time_secs = getReceiveAirTime() / 1000;
    stats.n_recv_errors = radio_driver.getPacketsRecvErrors();
    memcpy(&reply_data[4], &stats, sizeof(stats));

    return 4 + sizeof(stats); //  reply_len
  }
  if (payload[0] == REQ_TYPE_GET_TELEMETRY_DATA) {
    uint8_t perm_mask = ~(payload[1]); // NEW: first reserved byte (of 4), is now inverse mask to apply to permissions

    telemetry.reset();
    telemetry.addVoltage(TELEM_CHANNEL_SELF, (float)board.getBattMilliVolts() / 1000.0f);

    // query other sensors -- target specific
    if ((sender->permissions & PERM_ACL_ROLE_MASK) == PERM_ACL_GUEST) {
      perm_mask = 0x00;  // just base telemetry allowed
    }
    sensors.querySensors(perm_mask, telemetry);

	// This default temperature will be overridden by external sensors (if any)
    float temperature = board.getMCUTemperature();
    if(!isnan(temperature)) { // Supported boards with built-in temperature sensor. ESP32-C3 may return NAN
      telemetry.addTemperature(TELEM_CHANNEL_SELF, temperature); // Built-in MCU Temperature
    }

    uint8_t tlen = telemetry.getSize();
    memcpy(&reply_data[4], telemetry.getBuffer(), tlen);
    return 4 + tlen; // reply_len
  }
  if (payload[0] == REQ_TYPE_GET_ACCESS_LIST && sender->isAdmin()) {
    uint8_t res1 = payload[1];   // reserved for future  (extra query params)
    uint8_t res2 = payload[2];
    if (res1 == 0 && res2 == 0) {
      uint8_t ofs = 4;
      for (int i = 0; i < acl.getNumClients() && ofs + 7 <= sizeof(reply_data) - 4; i++) {
        auto c = acl.getClientByIdx(i);
        if (c->permissions == 0) continue;  // skip deleted entries
        memcpy(&reply_data[ofs], c->id.pub_key, 6); ofs += 6;  // just 6-byte pub_key prefix
        reply_data[ofs++] = c->permissions;
      }
      return ofs;
    }
  }
  if (payload[0] == REQ_TYPE_GET_NEIGHBOURS) {
    uint8_t request_version = payload[1];
    if (request_version == 0) {

      // reply data offset (after response sender_timestamp/tag)
      int reply_offset = 4;

      // get request params
      uint8_t count = payload[2]; // how many neighbours to fetch (0-255)
      uint16_t offset;
      memcpy(&offset, &payload[3], 2); // offset from start of neighbours list (0-65535)
      uint8_t order_by = payload[5]; // how to order neighbours. 0=newest_to_oldest, 1=oldest_to_newest, 2=strongest_to_weakest, 3=weakest_to_strongest
      uint8_t pubkey_prefix_length = payload[6]; // how many bytes of neighbour pub key we want
      // we also send a 4 byte random blob in payload[7...10] to help packet uniqueness

      MESH_DEBUG_PRINTLN("REQ_TYPE_GET_NEIGHBOURS count=%d, offset=%d, order_by=%d, pubkey_prefix_length=%d", count, offset, order_by, pubkey_prefix_length);

      // clamp pub key prefix length to max pub key length
      if(pubkey_prefix_length > PUB_KEY_SIZE){
        pubkey_prefix_length = PUB_KEY_SIZE;
        MESH_DEBUG_PRINTLN("REQ_TYPE_GET_NEIGHBOURS invalid pubkey_prefix_length=%d clamping to %d", pubkey_prefix_length, PUB_KEY_SIZE);
      }

      // Early exit if no neighbours to avoid unnecessary processing
      int16_t neighbours_count = 0;
#if MAX_NEIGHBOURS
      NeighbourInfo* sorted_neighbours[MAX_NEIGHBOURS];
#endif
      for (int i = 0; i < MAX_NEIGHBOURS; i++) {
        if (neighbours[i].heard_timestamp > 0) {
          neighbours_count++;
        }
      }
      
      if (neighbours_count == 0) {
        // No neighbours - return minimal response
        memcpy(&reply_data[reply_offset], &neighbours_count, 2); reply_offset += 2;
        uint16_t zero = 0;
        memcpy(&reply_data[reply_offset], &zero, 2); reply_offset += 2; // results_count = 0
        return reply_offset;
      }

      // create copy of neighbours list, skipping empty entries so we can sort it separately from main list
      int16_t sorted_idx = 0;
      for (int i = 0; i < MAX_NEIGHBOURS; i++) {
        auto neighbour = &neighbours[i];
        if (neighbour->heard_timestamp > 0) {
          sorted_neighbours[sorted_idx++] = neighbour;
        }
      }

      // Sort neighbours based on order using qsort() - standard C library function
      // qsort() doesn't allocate heap memory (uses stack-based recursion) and is O(n log n)
      // This matches the pattern used elsewhere in the codebase (e.g., BaseChatMesh)
      if (order_by == 0) {
        // sort by newest to oldest
        qsort(sorted_neighbours, neighbours_count, sizeof(NeighbourInfo*), cmp_neighbours_newest_to_oldest);
      } else if (order_by == 1) {
        // sort by oldest to newest
        qsort(sorted_neighbours, neighbours_count, sizeof(NeighbourInfo*), cmp_neighbours_oldest_to_newest);
      } else if (order_by == 2) {
        // sort by strongest to weakest
        qsort(sorted_neighbours, neighbours_count, sizeof(NeighbourInfo*), cmp_neighbours_strongest_to_weakest);
      } else if (order_by == 3) {
        // sort by weakest to strongest
        qsort(sorted_neighbours, neighbours_count, sizeof(NeighbourInfo*), cmp_neighbours_weakest_to_strongest);
      }

      // build results buffer
      int results_count = 0;
      int results_offset = 0;
      uint8_t results_buffer[130];
      for(int index = 0; index < count && index + offset < neighbours_count; index++){

        // stop if we can't fit another entry in results
        int entry_size = pubkey_prefix_length + 4 + 1;
        if(results_offset + entry_size > sizeof(results_buffer)){
          MESH_DEBUG_PRINTLN("REQ_TYPE_GET_NEIGHBOURS no more entries can fit in results buffer");
          break;
        }

#if MAX_NEIGHBOURS
        // add next neighbour to results
        auto neighbour = sorted_neighbours[index + offset];
        uint32_t heard_seconds_ago = getRTCClock()->getCurrentTime() - neighbour->heard_timestamp;
        memcpy(&results_buffer[results_offset], neighbour->id.pub_key, pubkey_prefix_length); results_offset += pubkey_prefix_length;
        memcpy(&results_buffer[results_offset], &heard_seconds_ago, 4); results_offset += 4;
        memcpy(&results_buffer[results_offset], &neighbour->snr, 1); results_offset += 1;
        results_count++;
#endif

      }

      // build reply
      MESH_DEBUG_PRINTLN("REQ_TYPE_GET_NEIGHBOURS neighbours_count=%d results_count=%d", neighbours_count, results_count);
      memcpy(&reply_data[reply_offset], &neighbours_count, 2); reply_offset += 2;
      memcpy(&reply_data[reply_offset], &results_count, 2); reply_offset += 2;
      memcpy(&reply_data[reply_offset], &results_buffer, results_offset); reply_offset += results_offset;

      return reply_offset;
    }
  } else if (payload[0] == REQ_TYPE_GET_OWNER_INFO) {
    sprintf((char *) &reply_data[4], "%s\n%s\n%s", FIRMWARE_VERSION, _prefs.node_name, _prefs.owner_info);
    return 4 + strlen((char *) &reply_data[4]);
  }

  return payload_len > 0 ? handleRequest(sender, sender_timestamp, payload[0], &payload[1], payload_len - 1) : 0;
}

int MyMesh::handleRequest(ClientInfo *from, uint32_t sender_timestamp, uint8_t req_type, uint8_t *payload, size_t payload_len) {
  uint8_t perms = from->isAdmin() ? 0xFF : from->permissions;

  if (req_type == REQ_TYPE_SUBSCRIBE && payload_len >= 8 && (perms & PERM_ACL_ROLE_MASK) >= PERM_ACL_READ_ONLY) {
    uint16_t timeout_secs;
    memcpy(&timeout_secs, &payload[4], 2);
    uint8_t  reserved = payload[6];
    uint8_t  min_deltas_len = payload[7];
    RegionEntry* r;
    if (recv_pkt_region && !recv_pkt_region->isWildcard()) {   // use request scope
      r = recv_pkt_region;
    } else {   // use default scope
      r = region_map.getDefaultRegion();
    }
    uint8_t reply_len;
    if (r && min_deltas_len >= 3 && min_deltas_len <= sizeof(from->extra.sensor.min_deltas)
        && payload_len >= 8 + (size_t)min_deltas_len) {   // declared deltas must be present
      memcpy(&from->extra.sensor.push_tag, &payload[0], 4);
      if (timeout_secs > TELEM_SUBSCRIBE_MAX_SECS) timeout_secs = TELEM_SUBSCRIBE_MAX_SECS;  // impose max
      memcpy(&from->extra.sensor.push_tag, &payload[0], 4);
      from->extra.sensor.scope_region_id = r->id;
      from->extra.sensor.expiry_timestamp = getRTCClock()->getCurrentTime() + timeout_secs;
      from->extra.sensor.min_deltas_len = min_deltas_len;
      memcpy(from->extra.sensor.min_deltas, &payload[8], min_deltas_len);
      // reply with actual expiry seconds (we could modify/impose restriction)
      memcpy(&reply_data[4], &timeout_secs, 2);
      memset(&reply_data[6], 0, 2);  // reserved
      strcpy((char *)&reply_data[8], r ? r->name : "");  // reply with name of scope that will be used
      reply_len = 8 + strlen((char *)&reply_data[8]);
    } else {
      memset(&reply_data[4], 0, 4);  // expiry secs (0 for error)
      reply_len = 8;
    }
    return reply_len;
  }
  if (req_type == REQ_TYPE_UNSUBSCRIBE && (perms & PERM_ACL_ROLE_MASK) >= PERM_ACL_READ_ONLY) {
    from->extra.sensor.scope_region_id = 0;
    from->extra.sensor.push_tag = 0;
    from->extra.sensor.expiry_timestamp = 0;
    from->extra.sensor.min_deltas_len = 0;
    // REVISIT: maybe return some stats, eg total number of telemetry pushes since SUBSCRIBE?
    memset(&reply_data[4], 0, 8);  // success
    getRNG()->random(&reply_data[12], 2);   // just some entropy for better packet-hash uniqueness
    return 12 + 2;
  }
  return 0; // unknown command
}

mesh::Packet *MyMesh::createSelfAdvert() {
  uint8_t app_data[MAX_ADVERT_DATA_SIZE];
  uint8_t app_data_len = _cli.buildAdvertData(ADV_TYPE_REPEATER, app_data);

  return createAdvert(self_id, app_data, app_data_len);
}

File MyMesh::openAppend(const char *fname) {
#if defined(NRF52_PLATFORM) || defined(STM32_PLATFORM)
  return _fs->open(fname, FILE_O_WRITE);
#elif defined(RP2040_PLATFORM)
  return _fs->open(fname, "a");
#else
  return _fs->open(fname, "a", true);
#endif
}

static uint8_t max_loop_minimal[] =  { 0, /* 1-byte */  4, /* 2-byte */  2, /* 3-byte */  1 };
static uint8_t max_loop_moderate[] = { 0, /* 1-byte */  2, /* 2-byte */  1, /* 3-byte */  1 };
static uint8_t max_loop_strict[] =   { 0, /* 1-byte */  1, /* 2-byte */  1, /* 3-byte */  1 };

bool MyMesh::isLooped(const mesh::Packet* packet, const uint8_t max_counters[]) {
  uint8_t hash_size = packet->getPathHashSize();
  uint8_t hash_count = packet->getPathHashCount();
  uint8_t n = 0;
  const uint8_t* path = packet->path;
  while (hash_count > 0) {      // count how many times this node is already in the path
    if (self_id.isHashMatch(path, hash_size)) n++;
    hash_count--;
    path += hash_size;
  }
  return n >= max_counters[hash_size];
}

void MyMesh::sendFloodReply(mesh::Packet* packet, unsigned long delay_millis, uint8_t path_hash_size) {
  TransportKey req_scope;
  bool is_wildcard = recv_pkt_region != NULL && recv_pkt_region->isWildcard();
  bool req_scope_known = recv_pkt_region != NULL && !is_wildcard
                      && region_map.getTransportKeysFor(*recv_pkt_region, &req_scope, 1) > 0;

  switch (mesh::chooseReplyScope(req_scope_known, is_wildcard, !default_scope.isNull())) {
    case mesh::REPLY_SCOPE_REQUEST:
      sendFloodScoped(req_scope, packet, delay_millis, path_hash_size);   // reply with same scope as request
      break;
    case mesh::REPLY_SCOPE_DEFAULT:
      // requester's scope is unknown: DIRECT request (no transport codes), or code matched no Region.
      // un-scoped would be dropped at hop 0 by repeaters running flood.max.unscoped=0
      sendFloodScoped(default_scope, packet, delay_millis, path_hash_size);
      break;
    case mesh::REPLY_SCOPE_NONE:
      sendFlood(packet, delay_millis, path_hash_size);  // send un-scoped
      break;
  }
}

bool MyMesh::allowPacketForward(const mesh::Packet *packet) {
  if (_prefs.disable_fwd) return false;
  if (packet->_preset == RADIO2_ALT) {
    // a guest on the alt preset: only carry crossing floods home, never repeat on alt
    Radio2Route r = radio2RouteRetransmit(RADIO2_ALT, packet->isRouteFlood(), packet->getPayloadType(),
                                          _prefs.radio2.cross, _prefs.radio2.dir, false);
    if (r != RADIO2_ROUTE_TO_HOME) {
      // don't let a refused alt flood count as 'seen' on home
      if (packet->isRouteFlood()) getTables()->clear(packet);
      return false;
    }
  }
  if (packet->isRouteFlood()
      && mesh::isFloodHopLimitExceeded(packet, _prefs.flood_max, _prefs.flood_max_unscoped, _prefs.flood_max_advert)) {
    return false;
  }
  if (packet->isRouteFlood() && recv_pkt_region == NULL) {
    MESH_DEBUG_PRINTLN("allowPacketForward: unknown transport code, or wildcard not allowed for FLOOD packet");
    return false;
  }
  if (packet->isRouteFlood() && _prefs.loop_detect != LOOP_DETECT_OFF) {
    const uint8_t* maximums;
    if (_prefs.loop_detect == LOOP_DETECT_MINIMAL) {
      maximums = max_loop_minimal;
    } else if (_prefs.loop_detect == LOOP_DETECT_MODERATE) {
      maximums = max_loop_moderate;
    } else {
      maximums = max_loop_strict;
    }
    if (isLooped(packet, maximums)) {
      MESH_DEBUG_PRINTLN("allowPacketForward: FLOOD packet loop detected!");
      return false;
    }
  }

  // battery gate: after the checks that would drop the packet anyway (so the
  // held-back count only holds packets this repeater would have relayed) and
  // before the packet filter (so a suspended repeater spends no filter rate
  // budget and its filter stats stay about traffic it actually handled).
  // Flood and direct traffic alike: the repeater relays nothing while suspended.
  if (_prefs.bat_gate_enabled && !bat_gate.allowForward()) {
    return false;
  }

  // additional filtering
  return _filter.allowPacketForward(packet);
}

// ---- radio2: second preset ---------------------------------------------------

float MyMesh::getAirtimeBudgetFactorFor(uint8_t preset) const {
  if (preset == RADIO2_ALT) {
    return getEffectiveAirtimeFactor(_prefs.dutycycle_auto, _prefs.airtime_factor, _prefs.radio2.freq);
  }
  return getAirtimeBudgetFactor();
}

void MyMesh::enqueueOutbound(mesh::Packet* packet, uint8_t priority, uint32_t scheduled_for) {
  if (packet->_preset != RADIO2_ALT) {
    mesh::Mesh::enqueueOutbound(packet, priority, scheduled_for);
    return;
  }
  if (!_r2_sched.isRunning() || !_prefs.radio2.tx) {   // listen only (or radio2 just turned off)
    _r2_stats.drop_listen++;
    releasePacket(packet);
    return;
  }
  if (!_r2_queue.add(packet, priority, scheduled_for, futureMillis((int)_prefs.radio2.ttlMillis()))) {
    _r2_stats.drop_full++;
    releasePacket(packet);
  }
}

void MyMesh::routeRetransmit(mesh::Packet* packet, uint8_t priority, uint32_t delay_millis) {
  bool alt_tx = _r2_sched.isRunning() && _prefs.radio2.tx;
  if (packet->_preset != RADIO2_ALT && !alt_tx) {   // radio2 off: today's behaviour
    mesh::Mesh::routeRetransmit(packet, priority, delay_millis);
    return;
  }
  Radio2Route r = radio2RouteRetransmit(packet->_preset, packet->isRouteFlood(), packet->getPayloadType(),
                                        _prefs.radio2.cross, _prefs.radio2.dir, alt_tx);
  switch (r) {
    case RADIO2_ROUTE_DROP:
      releasePacket(packet);
      return;
    case RADIO2_ROUTE_TO_HOME:
      packet->_preset = RADIO2_HOME;
      _r2_stats.cross_in++;
      break;
    case RADIO2_ROUTE_HOME_AND_ALT:
      // keep enough of the pool for home traffic
      if (_mgr->getFreeCount() > RADIO2_QUEUE_SIZE && !_r2_queue.isFull()) {
        mesh::Packet* copy = obtainNewPacket();
        if (copy) {
          *copy = *packet;
          copy->_preset = RADIO2_ALT;
          _r2_stats.cross_out++;
          enqueueOutbound(copy, priority, futureMillis(delay_millis));
        }
      } else {
        _r2_stats.drop_pool++;
      }
      break;
    default:
      break;
  }
  mesh::Mesh::routeRetransmit(packet, priority, delay_millis);
}

#define RADIO2_TX_MARGIN_MS  30   // slack so an alt TX ends inside its window

int MyMesh::outboundCount(uint32_t now) {
  if (getActivePreset() != RADIO2_ALT) return mesh::Mesh::outboundCount(now);
  if (!_prefs.radio2.tx || _r2_sched.windowRemaining(now) == 0) return 0;
  return _r2_queue.countDue(now);
}

mesh::Packet* MyMesh::nextOutbound(uint32_t now) {
  if (getActivePreset() != RADIO2_ALT) return mesh::Mesh::nextOutbound(now);
  if (!_prefs.radio2.tx) return NULL;
  mesh::Packet* p = _r2_queue.peekNext(now);
  if (p == NULL) return NULL;
  uint32_t need = _radio->getEstAirtimeFor(p->getRawLength()) + RADIO2_TX_MARGIN_MS;
  if (need > _r2_sched.windowRemaining(now)) return NULL;   // would overrun the window: next one
  return _r2_queue.takeNext(now);
}

void MyMesh::radio2Tune(uint8_t preset) {
  if (preset == RADIO2_ALT) {
    radio_driver.retune(_prefs.radio2.freq, _prefs.radio2.bw, _prefs.radio2.sf, _prefs.radio2.cr);
  } else {
    radio_driver.retune(_prefs.freq, _prefs.bw, _prefs.sf, _prefs.cr);
  }
  setActivePreset(preset);
  if (preset == RADIO2_ALT) {
    _r2_alt_max_pkt_ms = _radio->getEstAirtimeFor(MAX_TRANS_UNIT);
    _r2_sched.setReturnCap(_r2_alt_max_pkt_ms);
  }
  MESH_DEBUG_PRINTLN("radio2: now on %s preset", preset == RADIO2_ALT ? "alt" : "home");
}

void MyMesh::radio2DrainQueue() {
  mesh::Packet* p;
  while ((p = _r2_queue.takeAny()) != NULL) {
    _r2_stats.drop_listen++;
    releasePacket(p);
  }
}

void MyMesh::radio2Loop() {
  unsigned long now = _ms->getMillis();

  mesh::Packet* p;
  while ((p = _r2_queue.takeExpired(now)) != NULL) {
    _r2_stats.drop_expired++;
    releasePacket(p);
  }

  if (isSending()) return;   // never retune mid-TX

  if (_r2_reapply) {
    _r2_reapply = false;
    _prefs.radio2.sanitize();
    if (getActivePreset() == RADIO2_ALT) radio2Tune(RADIO2_HOME);
    _r2_sched.stop();
    if (_prefs.radio2.enabled) {
      _r2_sched.configure((uint32_t)_prefs.radio2.period_s * 1000UL, _prefs.radio2.effectiveWindowMs(),
                          _prefs.radio2.wait_ms, 3000);
      _r2_sched.start(now);
    } else {
      radio2DrainQueue();
    }
  }

  if (!_r2_sched.isRunning()) return;

  // temporary radio params (tempradio) take over the radio: stay home until they are reverted
  if (set_radio_at || revert_radio_at) {
    if (getActivePreset() == RADIO2_ALT) radio2Tune(RADIO2_HOME);
    if (_r2_sched.onAlt()) { _r2_sched.stop(); _r2_sched.start(now); }
    return;
  }

  Radio2Scheduler::Inputs in;
  in.tx_busy = isSending();
  in.rx_busy = radio_driver.isMidReceive();
  in.home_due = getActivePreset() == RADIO2_HOME && _mgr->getOutboundCount(now) > 0;
  Radio2Scheduler::Action a = _r2_sched.tick(now, in);
  if (a == Radio2Scheduler::R2_GO_ALT) {
    radio2Tune(RADIO2_ALT);
  } else if (a == Radio2Scheduler::R2_GO_HOME) {
    radio2Tune(RADIO2_HOME);
  }
}

void MyMesh::handleRadio2Command(const char* args, char* reply) {
  int rc = radio2HandleConfigCommand(_prefs.radio2, args, reply);
  if (rc == RADIO2_CMD_CHANGED) {
    savePrefs();
    _r2_reapply = true;
    return;
  }
  if (rc != RADIO2_CMD_UNHANDLED) return;

  while (*args == ' ') args++;
  unsigned long now = _ms->getMillis();
  if (strcmp(args, "status") == 0) {
    const char* st;
    switch (_r2_sched.state()) {
      case Radio2Scheduler::R2_IDLE: st = "off"; break;
      case Radio2Scheduler::R2_HOME: st = "home"; break;
      case Radio2Scheduler::R2_WAIT_SAFE: st = "waiting"; break;
      default: st = "alt"; break;
    }
    int n = sprintf(reply, "> %s, next %lus, q %d/%d, win %lu/%lu/%lu run/skip/cut, drop %lu/%lu/%lu/%lu full/exp/listen/pool",
            st, (unsigned long)(_r2_sched.nextWindowIn(now) / 1000), _r2_queue.count(), _r2_queue.capacity(),
            (unsigned long)_r2_sched.windows_run, (unsigned long)_r2_sched.windows_skipped,
            (unsigned long)_r2_sched.windows_cut,
            (unsigned long)_r2_stats.drop_full, (unsigned long)_r2_stats.drop_expired,
            (unsigned long)_r2_stats.drop_listen, (unsigned long)_r2_stats.drop_pool);
    if (_r2_alt_max_pkt_ms && _prefs.radio2.effectiveWindowMs() < 2 * _r2_alt_max_pkt_ms) {
      sprintf(&reply[n], ", WARN window < 2x max pkt %lums", (unsigned long)_r2_alt_max_pkt_ms);
    }
  } else if (strcmp(args, "stats") == 0) {
    sprintf(reply, "> rx %lu/%lu, tx %lu/%lu, air %lu/%lus home/alt, cross in %lu out %lu",
            (unsigned long)_r2_stats.rx[0], (unsigned long)_r2_stats.rx[1],
            (unsigned long)_r2_stats.tx[0], (unsigned long)_r2_stats.tx[1],
            (unsigned long)(getPresetAirTime(RADIO2_HOME) / 1000), (unsigned long)(getPresetAirTime(RADIO2_ALT) / 1000),
            (unsigned long)_r2_stats.cross_in, (unsigned long)_r2_stats.cross_out);
  } else if (strcmp(args, "stats reset") == 0 || strcmp(args, "status reset") == 0) {
    memset(&_r2_stats, 0, sizeof(_r2_stats));
    _r2_sched.resetCounters();
    strcpy(reply, "OK");
  } else {
    strcpy(reply, "Err - radio2 [on|off|params|period|window|wait|ttl|tx|cross|dir|status|stats]");
  }
}

const char *MyMesh::getLogDateTime() {
  static char tmp[32];
  uint32_t now = getRTCClock()->getCurrentTime();
  DateTime dt = DateTime(now);
  sprintf(tmp, "%02d:%02d:%02d - %d/%d/%d U", dt.hour(), dt.minute(), dt.second(), dt.day(), dt.month(),
          dt.year());
  return tmp;
}

void MyMesh::logRxRaw(float snr, float rssi, const uint8_t raw[], int len) {
#ifdef WITH_REPEATER_POLL
  // Read right after recvRaw, the same value the MQTT packet feed gets; logRx follows for this packet.
  _poll_rx_rssi = (int16_t)rssi;
#endif
#if MESH_PACKET_LOGGING
  if (Serial.availableForWrite() > 0) {
    Serial.print(getLogDateTime());
    Serial.print(" RAW: ");
    mesh::Utils::printHex(Serial, raw, len);
    Serial.println();
  }
#endif

#ifdef WITH_BRIDGE
  if (_prefs.bridge_enabled) {
    // Store raw radio data for MQTT messages
    if (bridge) bridge->storeRawRadioData(raw, len, snr, rssi);
  }
#endif
}

#ifdef WITH_REPEATER_POLL
uint32_t MyMesh::pollControlEpoch() { return mesh_poll::controlEpoch(); }
void MyMesh::pollInvalidateControl() { mesh_poll::invalidateControl(); }
#endif

void MyMesh::logRx(mesh::Packet *pkt, int len, float score) {
  _r2_stats.rx[pkt->_preset & 1]++;
  // the alt preset is another frequency, with an airtime limit of its own
  if (pkt->_preset != RADIO2_ALT) _filter.recordHeard(pkt, _radio->getEstAirtimeFor(len));
#ifdef WITH_REPEATER_POLL
  _poller.onRx(pkt, _poll_rx_rssi);
#endif
#ifdef DISPLAY_ACTIVITY_DASHBOARD
  // Valid parsed RF packet: the only event the dashboard's window counts.
  _activity.recordPacket(millis(), (uint16_t)len, _radio->getEstAirtimeFor(len),
                         (int8_t)(pkt->getSNR() * 4.0f), (int16_t)_radio->getLastRSSI());
#endif
#ifdef WITH_MQTT_BRIDGE
  // MQTT bridge: always feed RX packets — bridge decides based on mqtt.rx setting
  if (bridge) bridge->onPacketReceived(pkt);
#elif defined(WITH_BRIDGE)
  // Non-MQTT bridge (ESP-NOW): use bridge.source setting
  if (_prefs.bridge_pkt_src == 1) {
    if (bridge) bridge->onPacketReceived(pkt);
  }
#endif

  if (_logging) {
    File f = openAppend(PACKET_LOG_FILE);
    if (f) {
      f.print(getLogDateTime());
      if (pkt->_preset == RADIO2_ALT) f.print(" [alt]");
      f.printf(": RX, len=%d (type=%d, route=%s, payload_len=%d) SNR=%d RSSI=%d score=%d", len,
               pkt->getPayloadType(), pkt->isRouteDirect() ? "D" : "F", pkt->payload_len,
               (int)_radio->getLastSNR(), (int)_radio->getLastRSSI(), (int)(score * 1000));

      if (pkt->getPayloadType() == PAYLOAD_TYPE_PATH || pkt->getPayloadType() == PAYLOAD_TYPE_REQ ||
          pkt->getPayloadType() == PAYLOAD_TYPE_RESPONSE || pkt->getPayloadType() == PAYLOAD_TYPE_TXT_MSG) {
        f.printf(" [%02X -> %02X]\n", (uint32_t)pkt->payload[1], (uint32_t)pkt->payload[0]);
      } else {
        f.printf("\n");
      }
      f.close();
    }
  }
}

void MyMesh::logTx(mesh::Packet *pkt, int len) {
  _r2_stats.tx[pkt->_preset & 1]++;
#ifdef WITH_REPEATER_POLL
  _poller.onTx(pkt);
#endif
#if defined(WITH_MQTT_NEIGHBORS)
  if (neighbor_discover_active && pkt == neighbor_discover_request
      && neighbor_discover_next < neighbor_discover_count) {
    NeighborDiscoverEntry& entry = neighbor_discover[neighbor_discover_next];
    if (entry.status == ND_QUEUED) {
      entry.status = ND_PENDING;
      neighbor_discover_queried_count++;
      neighbor_discover_request = NULL;
      neighbor_discover_until = futureMillis(neighborDiscoverQueryTimeoutMs());
    }
  }
#endif

#ifdef WITH_MQTT_BRIDGE
  // MQTT bridge: always feed TX packets — bridge decides based on mqtt.tx setting
  if (bridge) bridge->sendPacket(pkt);
#elif defined(WITH_BRIDGE)
  // Non-MQTT bridge (ESP-NOW): use bridge.source setting
  if (_prefs.bridge_pkt_src == 0) {
    if (bridge) bridge->sendPacket(pkt);
  }
#endif

  if (_logging) {
    File f = openAppend(PACKET_LOG_FILE);
    if (f) {
      f.print(getLogDateTime());
      if (pkt->_preset == RADIO2_ALT) f.print(" [alt]");
      f.printf(": TX, len=%d (type=%d, route=%s, payload_len=%d)", len, pkt->getPayloadType(),
               pkt->isRouteDirect() ? "D" : "F", pkt->payload_len);

      if (pkt->getPayloadType() == PAYLOAD_TYPE_PATH || pkt->getPayloadType() == PAYLOAD_TYPE_REQ ||
          pkt->getPayloadType() == PAYLOAD_TYPE_RESPONSE || pkt->getPayloadType() == PAYLOAD_TYPE_TXT_MSG) {
        f.printf(" [%02X -> %02X]\n", (uint32_t)pkt->payload[1], (uint32_t)pkt->payload[0]);
      } else {
        f.printf("\n");
      }
      f.close();
    }
  }
}

void MyMesh::logTxFail(mesh::Packet *pkt, int len) {
#ifdef WITH_REPEATER_POLL
  _poller.onTxFail(pkt);
#endif
#if defined(WITH_MQTT_NEIGHBORS)
  if (neighbor_discover_active && pkt == neighbor_discover_request
      && neighbor_discover_next < neighbor_discover_count) {
    NeighborDiscoverEntry& entry = neighbor_discover[neighbor_discover_next];
    if (entry.status == ND_QUEUED) {
      entry.status = ND_SEND_FAILED;
      neighbor_discover_request = NULL;
      neighbor_discover_until = 0;
    }
  }
#endif

  if (_logging) {
    File f = openAppend(PACKET_LOG_FILE);
    if (f) {
      f.print(getLogDateTime());
      f.printf(": TX FAIL!, len=%d (type=%d, route=%s, payload_len=%d)\n", len, pkt->getPayloadType(),
               pkt->isRouteDirect() ? "D" : "F", pkt->payload_len);
      f.close();
    }
  }
}

int MyMesh::calcRxDelay(float score, uint32_t air_time) const {
  if (_prefs.rx_delay_base <= 0.0f) return 0;
  // double pow, like Dispatcher's: pow(float, float) would link powf as well (~2 KB)
  return (int)((pow((double)_prefs.rx_delay_base, (double)(0.85f - score)) - 1.0) * air_time);
}

uint32_t MyMesh::getRetransmitDelay(const mesh::Packet *packet) {
  uint32_t t = (_radio->getEstAirtimeFor(packet->getPathByteLen() + packet->payload_len + 2) * _prefs.tx_delay_factor);
  return getRNG()->nextInt(0, 5*t + 1);
}
uint32_t MyMesh::getDirectRetransmitDelay(const mesh::Packet *packet) {
  uint32_t t = (_radio->getEstAirtimeFor(packet->getPathByteLen() + packet->payload_len + 2) * _prefs.direct_tx_delay_factor);
  return getRNG()->nextInt(0, 5*t + 1);
}

mesh::DispatcherAction MyMesh::onRecvPacket(mesh::Packet* pkt) {
  if (pkt->getRouteType() == ROUTE_TYPE_TRANSPORT_FLOOD) {
    recv_pkt_region = region_map.findMatch(pkt, REGION_DENY_FLOOD);
  } else if (pkt->getRouteType() == ROUTE_TYPE_FLOOD) {
    if (region_map.getWildcard().effectiveFlags() & REGION_DENY_FLOOD) {   // config or runtime gate
      recv_pkt_region = NULL;
    } else {
      recv_pkt_region =  &region_map.getWildcard();
    }
  } else {
    recv_pkt_region = NULL;
  }
  return Mesh::onRecvPacket(pkt);
}

void MyMesh::onAnonDataRecv(mesh::Packet *packet, const uint8_t *secret, const mesh::Identity &sender,
                            uint8_t *data, size_t len) {
  if (packet->getPayloadType() == PAYLOAD_TYPE_ANON_REQ) { // received an initial request by a possible admin
                                                           // client (unknown at this stage)
    uint32_t timestamp;
    memcpy(&timestamp, data, 4);

    data[len] = 0;  // ensure null terminator
    uint8_t reply_len;

    reply_path_len = 0xFF;
    if (data[4] == 0 || data[4] >= ' ') {   // is password, ie. a login request
      reply_len = handleLoginReq(sender, secret, timestamp, &data[4], packet->isRouteFlood());
    } else if (data[4] == ANON_REQ_TYPE_REGIONS && packet->isRouteDirect()) {
      reply_len = handleAnonRegionsReq(sender, timestamp, &data[5]);
    } else if (data[4] == ANON_REQ_TYPE_OWNER && packet->isRouteDirect()) {
      reply_len = handleAnonOwnerReq(sender, timestamp, &data[5]);
    } else if (data[4] == ANON_REQ_TYPE_BASIC && packet->isRouteDirect()) {
      reply_len = handleAnonClockReq(sender, timestamp, &data[5]);
    } else {
      reply_len = 0;  // unknown/invalid request type
    }

    if (reply_len == 0) return;   // invalid request

    // a DIRECT login can reply via the stored out_path, as onPeerDataRecv() does for REQ
    ClientInfo* client = acl.getClient(sender.pub_key, PUB_KEY_SIZE);
    bool have_out_path = client != NULL && client->out_path_len != OUT_PATH_UNKNOWN;

    auto route = mesh::chooseReplyRoute(packet->isRouteFlood(), reply_path_len != 0xFF, have_out_path);

    if (route == mesh::REPLY_ROUTE_PATH_RETURN) {
      // let this sender know path TO here, so they can use sendDirect(), and ALSO encode the response
      mesh::Packet* path = createPathReturn(sender, secret, packet->path, packet->path_len,
                                            PAYLOAD_TYPE_RESPONSE, reply_data, reply_len);
      if (path) sendFloodReply(path, SERVER_RESPONSE_DELAY, packet->getPathHashSize());
      return;
    }

    mesh::Packet* reply = createDatagram(PAYLOAD_TYPE_RESPONSE, sender, secret, reply_data, reply_len);
    if (reply == NULL) return;

    if (route == mesh::REPLY_ROUTE_DIRECT_SUPPLIED) {
      sendDirect(reply, reply_path, reply_path_len, SERVER_RESPONSE_DELAY);
    } else if (route == mesh::REPLY_ROUTE_DIRECT_OUT_PATH) {
      sendDirect(reply, client->out_path, client->out_path_len, SERVER_RESPONSE_DELAY);
    } else {
      sendFloodReply(reply, SERVER_RESPONSE_DELAY, packet->getPathHashSize());
    }
  }
}

int MyMesh::searchPeersByHash(const uint8_t *hash) {
  int n = 0;
#if defined(WITH_MQTT_NEIGHBORS)
  // While a neighbor-scope discovery is active, overlay the heard neighbours
  // that are NOT already ACL clients so their RESPONSE packets can be decoded.
  // Overlay indices are offset by NEIGHBOR_DISCOVER_PEER_BASE to keep them
  // distinct from real ACL indices.
  if (neighbor_discover_active) {
    for (int i = 0; i < neighbor_discover_count && n < MAX_CLIENTS; i++) {
      auto& entry = neighbor_discover[i];
      if (acl.getClient(entry.id.pub_key, PUB_KEY_SIZE) != nullptr) continue;
      if (entry.heard_timestamp > 0 && entry.id.isHashMatch(hash)) {
        matching_peer_indexes[n++] = NEIGHBOR_DISCOVER_PEER_BASE + i;
      }
    }
  }
#endif
  for (int i = 0; i < acl.getNumClients() && n < MAX_CLIENTS; i++) {
    if (acl.getClientByIdx(i)->id.isHashMatch(hash)) {
      matching_peer_indexes[n++] = i; // store the INDEXES of matching contacts (for subsequent 'peer' methods)
    }
  }
  return n;
}

void MyMesh::getPeerSharedSecret(uint8_t *dest_secret, int peer_idx) {
  int i = matching_peer_indexes[peer_idx];
#if defined(WITH_MQTT_NEIGHBORS)
  // Overlay entries have no precomputed shared secret; derive it on the fly.
  if (neighbor_discover_active && i >= NEIGHBOR_DISCOVER_PEER_BASE) {
    int oi = i - NEIGHBOR_DISCOVER_PEER_BASE;
    if (oi >= 0 && oi < neighbor_discover_count) {
      self_id.calcSharedSecret(dest_secret, neighbor_discover[oi].id);
      return;
    }
  }
#endif
  if (i >= 0 && i < acl.getNumClients()) {
    // lookup pre-calculated shared_secret
    memcpy(dest_secret, acl.getClientByIdx(i)->shared_secret, PUB_KEY_SIZE);
  } else {
    MESH_DEBUG_PRINTLN("getPeerSharedSecret: Invalid peer idx: %d", i);
  }
}

static bool isShare(const mesh::Packet *packet) {
  if (packet->hasTransportCodes()) {
    return packet->transport_codes[0] == 0 && packet->transport_codes[1] == 0;  // codes { 0, 0 } means 'send to nowhere'
  }
  return false;
}

void MyMesh::onAdvertRecv(mesh::Packet *packet, const mesh::Identity &id, uint32_t timestamp,
                          const uint8_t *app_data, size_t app_data_len) {
  mesh::Mesh::onAdvertRecv(packet, id, timestamp, app_data, app_data_len); // chain to super impl

  // if this a zero hop advert (and not via 'Share'), add it to neighbours
  // (not ones heard on the radio2 alt preset: those are another network's repeaters)
  if (packet->getPathHashCount() == 0 && !isShare(packet) && packet->_preset != RADIO2_ALT) {
    AdvertDataParser parser(app_data, app_data_len);
    if (parser.isValid() && parser.getType() == ADV_TYPE_REPEATER) { // just keep neigbouring Repeaters
      putNeighbour(id, timestamp, packet->getSNR());
#if defined(WITH_WEBCONFIG) && MAX_NEIGHBOURS
      for (int i = 0; i < MAX_NEIGHBOURS; i++) {
        if (!id.matches(neighbours[i].id)) continue;
        NeighbourPage::setDetails(neighbours[i].details, parser.getName(), parser.hasLatLon(),
                                  parser.getIntLat(), parser.getIntLon());
        break;
      }
#endif
    }
  }

  // mesh clock sync: every verified advert (signature checked by Mesh) is a
  // time sample, except shared contacts, which may be stale re-sends
  if (_mesh_clock.isEnabled() && !isShare(packet)) {
    if (_mesh_clock.addSample(id.pub_key, timestamp, (uint32_t)(uptime.getMillis() / 1000))) {
      checkMeshClock();
    }
  }
}

void MyMesh::onPeerDataRecv(mesh::Packet *packet, uint8_t type, int sender_idx, const uint8_t *secret,
                            uint8_t *data, size_t len) {
  int i = matching_peer_indexes[sender_idx];
#if defined(WITH_MQTT_NEIGHBORS)
  // Overlay response: a heard neighbour (not an ACL client) answering our
  // anon-regions scope query. Consume it and stop — it is not a client packet.
  if (neighbor_discover_active && i >= NEIGHBOR_DISCOVER_PEER_BASE) {
    int oi = i - NEIGHBOR_DISCOVER_PEER_BASE;
    if (type == PAYLOAD_TYPE_RESPONSE && oi >= 0 && oi < neighbor_discover_count) {
      handleNeighborDiscoverResponse(oi, data, len);
    }
    return;
  }
#endif
  if (i < 0 || i >= acl.getNumClients()) { // get from our known_clients table (sender SHOULD already be known in this context)
    MESH_DEBUG_PRINTLN("onPeerDataRecv: invalid peer idx: %d", i);
    return;
  }
  ClientInfo* client = acl.getClientByIdx(i);
#if defined(WITH_MQTT_NEIGHBORS)
  // A neighbour that IS an ACL client resolves to a normal index above, so a
  // scope-query response from it lands here — match it against the overlay.
  if (neighbor_discover_active && type == PAYLOAD_TYPE_RESPONSE) {
    for (int oi = 0; oi < neighbor_discover_count; oi++) {
      if (client->id.matches(neighbor_discover[oi].id)
          && handleNeighborDiscoverResponse(oi, data, len)) {
        return;
      }
    }
  }
#endif

  if (type == PAYLOAD_TYPE_REQ) { // request (from a Known admin client!)
    uint32_t timestamp;
    memcpy(&timestamp, data, 4);

    if (timestamp > client->last_req_timestamp) { // prevent replay attacks
      int reply_len = handleRequest(client, timestamp, &data[4], len - 4);
      if (reply_len == 0) return; // invalid command

      client->last_req_timestamp = timestamp;
      client->last_activity = getRTCClock()->getCurrentTime();

      if (packet->isRouteFlood()) {
        // let this sender know path TO here, so they can use sendDirect(), and ALSO encode the response
        mesh::Packet *path = createPathReturn(client->id, secret, packet->path, packet->path_len,
                                              PAYLOAD_TYPE_RESPONSE, reply_data, reply_len);
        if (path) sendFloodReply(path, SERVER_RESPONSE_DELAY, packet->getPathHashSize());
      } else {
        mesh::Packet *reply =
            createDatagram(PAYLOAD_TYPE_RESPONSE, client->id, secret, reply_data, reply_len);
        if (reply) {
          if (client->out_path_len != OUT_PATH_UNKNOWN) { // we have an out_path, so send DIRECT
            sendDirect(reply, client->out_path, client->out_path_len, SERVER_RESPONSE_DELAY);
          } else {
            sendFloodReply(reply, SERVER_RESPONSE_DELAY, packet->getPathHashSize());
          }
        }
      }
    } else {
      MESH_DEBUG_PRINTLN("onPeerDataRecv: possible replay attack detected");
    }
  } else if (type == PAYLOAD_TYPE_TXT_MSG && len > 5 && client->isAdmin()) { // a CLI command
    uint32_t sender_timestamp;
    memcpy(&sender_timestamp, data, 4); // timestamp (by sender's RTC clock - which could be wrong)
    uint8_t flags = (data[4] >> 2);        // message attempt number, and other flags

    if (!(flags == TXT_TYPE_PLAIN || flags == TXT_TYPE_CLI_DATA || flags == TXT_TYPE_CLI_COMMAND)) {
      MESH_DEBUG_PRINTLN("onPeerDataRecv: unsupported text type received: flags=%02x", (uint32_t)flags);
    } else if (!mesh::isValidUtf8TextAndPadding(&data[5], len - 5)) {
      MESH_DEBUG_PRINTLN("onPeerDataRecv: invalid text payload! (id prefix: %02X:%02X)", client->id.pub_key[0], client->id.pub_key[1]);
      _err_flags |= ERR_EVENT_DIAG1;   // report in next Get Stats
    } else if (_reply_echo.matches(data, 5 + strnlen((const char *)&data[5], len - 5))) {
      MESH_DEBUG_PRINTLN("onPeerDataRecv: text is our own CLI reply");
    } else if (sender_timestamp >= client->last_timestamp) { // prevent replay attacks
      bool is_retry = (sender_timestamp == client->last_timestamp);
      client->last_timestamp = sender_timestamp;
      client->last_activity = getRTCClock()->getCurrentTime();

      // len can be > original length, but 'text' will be padded with zeroes
      data[len] = 0; // need to make a C string again, with null terminator

      if (flags == TXT_TYPE_PLAIN) { // for legacy CLI, send Acks
        uint32_t ack_hash; // calc truncated hash of the message timestamp + text + sender pub_key, to prove
                           // to sender that we got it
        mesh::Utils::sha256((uint8_t *)&ack_hash, 4, data, 5 + strlen((char *)&data[5]), client->id.pub_key,
                            PUB_KEY_SIZE);

        mesh::Packet *ack = createAck(ack_hash);
        if (ack) {
          if (client->out_path_len == OUT_PATH_UNKNOWN) {
            sendFloodReply(ack, TXT_ACK_DELAY, packet->getPathHashSize());
          } else {
            sendDirect(ack, client->out_path, client->out_path_len, TXT_ACK_DELAY);
          }
        }
      }

      // 5-byte datagram header + 3-byte reflected CLI prefix + 160-byte reply text + NUL
      uint8_t temp[169];
      char *command = (char *)&data[5];
      char *reply = (char *)&temp[5];
      if (is_retry) {
        *reply = 0;
      } else {
        handleCommand(sender_timestamp, command, reply);
      }
#if defined(WITH_MQTT_BRIDGE) && defined(ESP_PLATFORM)
      // Send the job's result instead of "started", so one command gets one final reply.
      const char* poll = (!is_retry && !_pending_cli.active)
                             ? CliAwaitPolicy::pollCommand(command, reply) : nullptr;
      if (poll) {
        _pending_cli.active = true;
        _pending_cli.poll = poll;
        _pending_cli.id = client->id;
        memcpy(_pending_cli.secret, secret, PUB_KEY_SIZE);
        memcpy(_pending_cli.out_path, client->out_path, sizeof(_pending_cli.out_path));
        _pending_cli.out_path_len = client->out_path_len;
        _pending_cli.path_hash_size = packet->getPathHashSize();
        _pending_cli.sender_timestamp = sender_timestamp;
        _pending_cli.started_ms = millis();
        _pending_cli.last_poll_ms = _pending_cli.started_ms;
        _pending_cli.prefix_len = CliAwaitPolicy::prefixLen(command);
        memcpy(_pending_cli.prefix, reply, _pending_cli.prefix_len);
        *reply = 0;
      }
#endif
      if (*reply) {
        sendCliReply(client->id, secret, client->out_path, client->out_path_len, sender_timestamp,
                     reply, packet->getPathHashSize());
      }
    } else {
      MESH_DEBUG_PRINTLN("onPeerDataRecv: possible replay attack detected");
    }
  }
}

void MyMesh::sendCliReply(const mesh::Identity& id, const uint8_t* secret, const uint8_t* out_path,
                          uint8_t out_path_len, uint32_t sender_timestamp, const char* text,
                          uint8_t path_hash_size) {
  // 5-byte datagram header + 160-byte reply text + NUL
  uint8_t temp[169];
  int text_len = strnlen(text, sizeof(temp) - 6);
  if (text_len == 0) return;
  memcpy(&temp[5], text, text_len);
  uint32_t timestamp = getRTCClock()->getCurrentTimeUnique();
  if (timestamp == sender_timestamp) {
    // WORKAROUND: the two timestamps need to be different, in the CLI view
    timestamp++;
  }
  memcpy(temp, &timestamp, 4);        // mostly an extra blob to help make packet_hash unique
  temp[4] = (TXT_TYPE_CLI_DATA << 2); // NOTE: legacy was: TXT_TYPE_PLAIN
  _reply_echo.note(temp, 5 + text_len);

  auto reply = createDatagram(PAYLOAD_TYPE_TXT_MSG, id, secret, temp, 5 + text_len);
  if (reply) {
    if (out_path_len == OUT_PATH_UNKNOWN) {
      sendFloodReply(reply, CLI_REPLY_DELAY_MILLIS, path_hash_size);
    } else {
      sendDirect(reply, out_path, out_path_len, CLI_REPLY_DELAY_MILLIS);
    }
  }
}

#if defined(WITH_MQTT_BRIDGE) && defined(ESP_PLATFORM)
void MyMesh::pollPendingCliReply() {
  if (!_pending_cli.active) return;
  const uint32_t now = millis();
  if (!CliAwaitPolicy::pollDue(now, _pending_cli.last_poll_ms)) return;
  _pending_cli.last_poll_ms = now;
  char cmd[24];
  strncpy(cmd, _pending_cli.poll, sizeof(cmd) - 1);
  cmd[sizeof(cmd) - 1] = 0;
  // The reflected prefix goes back in front of the result.
  char text[3 + 160 + 1] = {0};  // prefix + 160-byte reply + NUL
  memcpy(text, _pending_cli.prefix, _pending_cli.prefix_len);
  char* body = text + _pending_cli.prefix_len;
  handleCommand(_pending_cli.sender_timestamp, cmd, body);
  const bool expired = CliAwaitPolicy::expired(now, _pending_cli.started_ms, _pending_cli.poll);
  // An empty reply means interactive CLI state (region load) took the poll; try again.
  if ((body[0] == 0 || CliAwaitPolicy::stillRunning(_pending_cli.poll, body)) && !expired) {
    return;
  }
  if (body[0] == 0) strcpy(body, "ERR: result unavailable; read it again");
  _pending_cli.active = false;
  // Prefer the client's current path: it may have been learned while the job ran.
  const ClientInfo* client = acl.getClient(_pending_cli.id.pub_key, PUB_KEY_SIZE);
  const uint8_t* path = client ? client->out_path : _pending_cli.out_path;
  const uint8_t path_len = client ? client->out_path_len : _pending_cli.out_path_len;
  sendCliReply(_pending_cli.id, _pending_cli.secret, path, path_len, _pending_cli.sender_timestamp,
               text, _pending_cli.path_hash_size);
}
#endif

bool MyMesh::onPeerPathRecv(mesh::Packet *packet, int sender_idx, const uint8_t *secret, uint8_t *path,
                            uint8_t path_len, uint8_t extra_type, uint8_t *extra, uint8_t extra_len) {
  // TODO: prevent replay attacks
  int i = matching_peer_indexes[sender_idx];

  if (i >= 0 && i < acl.getNumClients()) { // get from our known_clients table (sender SHOULD already be known in this context)
    MESH_DEBUG_PRINTLN("PATH to client, path_len=%d", (uint32_t)path_len);
    auto client = acl.getClientByIdx(i);

    // store a copy of path, for sendDirect()
    client->out_path_len = mesh::Packet::copyPath(client->out_path, path, path_len);
    client->last_activity = getRTCClock()->getCurrentTime();
  } else {
    MESH_DEBUG_PRINTLN("onPeerPathRecv: invalid peer idx: %d", i);
  }

  // NOTE: no reciprocal path send!!
  return false;
}

#define CTL_TYPE_NODE_DISCOVER_REQ   0x80
#define CTL_TYPE_NODE_DISCOVER_RESP  0x90

void MyMesh::onControlDataRecv(mesh::Packet* packet) {
  uint8_t type = packet->payload[0] & 0xF0;    // just test upper 4 bits
  if (type == CTL_TYPE_NODE_DISCOVER_REQ && packet->payload_len >= 6
      && !_prefs.disable_fwd && !isHiddenNode() && discover_limiter.allow(rtc_clock.getCurrentTime())) {
    int i = 1;
    uint8_t  filter = packet->payload[i++];
    uint32_t tag;
    memcpy(&tag, &packet->payload[i], 4); i += 4;
    uint32_t since;
    if (packet->payload_len >= i+4) {   // optional since field
      memcpy(&since, &packet->payload[i], 4); i += 4;
    } else {
      since = 0;
    }

    if ((filter & (1 << ADV_TYPE_REPEATER)) != 0 && _prefs.discovery_mod_timestamp >= since) {
      bool prefix_only = packet->payload[0] & 1;
      uint8_t data[6 + PUB_KEY_SIZE];
      data[0] = CTL_TYPE_NODE_DISCOVER_RESP | ADV_TYPE_REPEATER;   // low 4-bits for node type
      data[1] = packet->_snr;   // let sender know the inbound SNR ( x 4)
      memcpy(&data[2], &tag, 4);     // include tag from request, for client to match to
      memcpy(&data[6], self_id.pub_key, PUB_KEY_SIZE);
      auto resp = createControlData(data, prefix_only ? 6 + 8 : 6 + PUB_KEY_SIZE);
      if (resp) {
        sendZeroHop(resp, getRetransmitDelay(resp)*4);  // apply random delay (widened x4), as multiple nodes can respond to this
      }
    }
  } else if (type == CTL_TYPE_NODE_DISCOVER_RESP && packet->payload_len >= 6) {
    uint8_t node_type = packet->payload[0] & 0x0F;
    if (node_type != ADV_TYPE_REPEATER) {
      return;
    }
    if (packet->payload_len < 6 + PUB_KEY_SIZE) {
      MESH_DEBUG_PRINTLN("onControlDataRecv: DISCOVER_RESP pubkey too short: %d", (uint32_t)packet->payload_len);
      return;
    }

    if (pending_discover_tag == 0 || millisHasNowPassed(pending_discover_until)) {
      pending_discover_tag = 0;
      return;
    }
    uint32_t tag;
    memcpy(&tag, &packet->payload[2], 4);
    if (tag != pending_discover_tag) {
      return;
    }

    mesh::Identity id(&packet->payload[6]);
    if (id.matches(self_id)) {
      return;
    }
    putNeighbour(id, rtc_clock.getCurrentTime(), packet->getSNR());
  }
}

void MyMesh::sendNodeDiscoverReq() {
  uint8_t data[10];
  data[0] = CTL_TYPE_NODE_DISCOVER_REQ; // prefix_only=0
  data[1] = (1 << ADV_TYPE_REPEATER);
  getRNG()->random(&data[2], 4); // tag
  memcpy(&pending_discover_tag, &data[2], 4);
  pending_discover_until = futureMillis(60000);
  uint32_t since = 0;
  memcpy(&data[6], &since, 4);

  auto pkt = createControlData(data, sizeof(data));
  if (pkt) {
    sendZeroHop(pkt);
  }
}

static const int PACKET_POOL_SIZE = 32;

MyMesh::MyMesh(mesh::MainBoard &board, mesh::Radio &radio, mesh::MillisecondClock &ms, mesh::RNG &rng,
               mesh::RTCClock &rtc, mesh::MeshTables &tables)
    : mesh::Mesh(radio, ms, rng, rtc, *createObserverPacketManager(PACKET_POOL_SIZE), tables),
      region_map(key_store), temp_map(key_store),
      _cli(board, rtc, sensors, region_map, acl, &_prefs, this),
      telemetry(MAX_PACKET_PAYLOAD - 4),
      discover_limiter(4, 120),  // max 4 every 2 minutes
      anon_limiter(4, 180),   // max 4 every 3 minutes
      _filter(acl, rtc),
      // samples stamped before this firmware was built are not plausible
      _mesh_clock(DateTime(__DATE__, __TIME__).unixtime() - 86400)
#if defined(WITH_RS232_BRIDGE)
      , bridge(&_prefs, WITH_RS232_BRIDGE, _mgr, &rtc)
#elif defined(WITH_ESPNOW_BRIDGE)
      , bridge(&_prefs, _mgr, &rtc)
#elif defined(WITH_MQTT_BRIDGE)
      , bridge(nullptr)
#endif
{
  next_local_advert = next_flood_advert = 0;
  dirty_contacts_expiry = 0;
  last_read_time = (uint32_t)(0 - SENSOR_READ_INTERVAL_SECS * 1000UL);   // first read is due at once
  set_radio_at = revert_radio_at = 0;
  _logging = false;
  region_load_active = false;
  recv_pkt_region = NULL;
  next_dc_gate_check = 0;
  dc_gate_level = 0;
  next_bat_gate_check = 0;
  memset(&_r2_stats, 0, sizeof(_r2_stats));
  _r2_reapply = false;
  _r2_alt_max_pkt_ms = 0;
  next_mesh_clock_check = 0;

#if MAX_NEIGHBOURS
  memset(neighbours, 0, sizeof(neighbours));
#endif

  // defaults
  _prefs.airtime_factor = 1.0;   // one half
  _prefs.rx_delay_base = 0.0f;   // turn off by default, was 10.0;
  _prefs.tx_delay_factor = 0.5f; // was 0.25f
  _prefs.direct_tx_delay_factor = 0.3f; // was 0.2
  StrHelper::strncpy(_prefs.node_name, ADVERT_NAME, sizeof(_prefs.node_name));
  _prefs.node_lat = ADVERT_LAT;
  _prefs.node_lon = ADVERT_LON;
  StrHelper::strncpy(_prefs.password, ADMIN_PASSWORD, sizeof(_prefs.password));
  _prefs.freq = LORA_FREQ;
  _prefs.sf = LORA_SF;
  _prefs.bw = LORA_BW;
  _prefs.cr = LORA_CR;
  _prefs.tx_power_dbm = LORA_TX_POWER;
  _prefs.advert_interval = 1;        // default to 2 minutes for NEW installs
  _prefs.flood_advert_interval = 47; // 47 hours
  _prefs.flood_max = 64;
  _prefs.flood_max_unscoped = 64;
  _prefs.flood_max_advert = 8;
  _prefs.interference_threshold = 0; // disabled
#ifdef WITH_MQTT_BRIDGE
  // TODO: Re-enable this observer default once AGC reset preserves runtime
  // radio.rxgain, or earlier if disabling it causes receiver regressions.
  // _prefs.agc_reset_interval = 7;  // 28 seconds (secs/4)
#endif
  // Observer defaults (radio_watchdog, alert.*, snmp.*) moved to applyMQTTDefaults()
  // in MQTTDefaults.h — they live in /mqtt.json now, not NodePrefs.
  _prefs.cad_enabled = 0;            // hardware CAD before TX (off by default; 'set cad on')
  _prefs.loop_detect = LOOP_DETECT_MINIMAL;

  // duty-cycle region gating defaults (feature is opt-in, off by default)
  _prefs.dc_gate_enabled = 0;
  _prefs.dc_gate_threshold = 5;   // start gating above 5% true TX duty cycle (half the 10% EU sub-band budget)
  _prefs.dc_gate_hysteresis = 2;  // recover below 3% (must stay below the threshold, or regions never re-open)

  // battery gate defaults (opt-in, off by default); thresholds suit a 1S Li-ion cell
  _prefs.bat_gate_enabled = 0;
  _prefs.bat_gate_cut_mv = BatteryGate::DEFAULT_CUT_MV;
  _prefs.bat_gate_resume_mv = BatteryGate::DEFAULT_RESUME_MV;
  // mesh clock sync defaults (feature is opt-in, off by default)
  _prefs.clock_mesh = 0;
  _prefs.clock_mesh_quorum = MeshClock::QUORUM_DEFAULT;
  _prefs.clock_mesh_window = MeshClock::WINDOW_DEFAULT;
  _prefs.clock_mesh_timeout = MeshClock::TIMEOUT_DEFAULT;

  // bridge defaults
  _prefs.bridge_enabled = 1;    // enabled
  _prefs.bridge_delay   = 500;  // milliseconds
  _prefs.bridge_pkt_src = 1;    // logRx (RX packets)
  _prefs.bridge_baud = 115200;  // baud rate
  _prefs.bridge_channel = 1;    // channel 1

  StrHelper::strncpy(_prefs.bridge_secret, "LVSITANOS", sizeof(_prefs.bridge_secret));

  // GPS defaults
  _prefs.gps_enabled = 0;
  _prefs.gps_interval = 0;
  _prefs.advert_loc_policy = ADVERT_LOC_PREFS;

  // MQTT/WiFi/timezone/radio_watchdog defaults live in /mqtt.json now (see applyMQTTDefaults).

  _prefs.adc_multiplier = 0.0f; // 0.0f means use default board multiplier

#if defined(USE_SX1262) || defined(USE_SX1268)
#ifdef SX126X_RX_BOOSTED_GAIN
  _prefs.rx_boosted_gain = SX126X_RX_BOOSTED_GAIN;
#else
  _prefs.rx_boosted_gain = 1; // enabled by default;
#endif
#endif
  _prefs.radio_fem_rxgain = 1;      // LoRa FEM RX gain on by default (FEM boards)
  _prefs.radio_fem_txgain = 0;      // LoRa FEM TX gain off by default (FEM boards)
  _prefs.cad_enabled = 0;           // hardware CAD before TX (off by default; 'set cad on')

  pending_discover_tag = 0;
  pending_discover_until = 0;

#if defined(WITH_MQTT_NEIGHBORS)
  neighbor_discover_count = 0;
  neighbor_discover_next = 0;
  neighbor_discover_publish_count = 0;
  neighbor_discover_queried_count = 0;
  neighbor_discover_json_size = 0;
  neighbor_discover_truncated = false;
  neighbor_discover_active = false;
  neighbor_table_refresh_active = false;
  neighbor_table_refresh_periodic = false;
  neighbor_discover_periodic = false;
  neighbor_discover_until = 0;
  neighbor_discover_request = NULL;
  next_neighbors_publish = 0;
  self_scopes_buf[0] = 0;
  self_default_scope_buf[0] = 0;
  neighbor_discover_origin[0] = 0;
#endif

  memset(default_scope.key, 0, sizeof(default_scope.key));
}

#if defined(WITH_MQTT_BRIDGE) && defined(ESP_PLATFORM)
// The value reaches DHCP when the link next starts or reconnects: IDF 4.4 states
// plainly that a hostname changed after the interface is up "would only be
// reflected once the interface restarts/reconnects", and Arduino 2.x's
// WiFi.setHostname() does not even touch a running netif — it writes a static
// string the netif reads at bring-up. So this cannot rename a live lease, and
// deliberately does not bounce the link to force one: dropping an observer's
// route mid-operation costs every MQTT slot a reconnect, which is not a
// reasonable price for a cosmetic rename.
void MyMesh::applyNetworkHostname(const char* when) {
  NetworkLink& link = activeNetworkLink();
  char network_hostname[NetworkHostname::kBufferSize];
  NetworkHostname::build(network_hostname, sizeof(network_hostname),
                         _prefs.node_name, self_id.pub_key, PUB_KEY_SIZE);
  link.setHostname(network_hostname);
  Serial.printf("Network: hostname %s%s\n", network_hostname, when);
}
#endif

#ifdef WITH_MQTT_BRIDGE
// Bridge metadata applied before every begin(); SNMP is attached on a start, not a restart.
void MyMesh::prepareBridgeStart(MQTTBridge* b, bool restart) {
  char device_id[65];
  mesh::Utils::toHex(device_id, self_id.pub_key, PUB_KEY_SIZE);
  MESH_DEBUG_PRINTLN("Setting device ID: %s", device_id);
  b->setDeviceID(device_id);
  b->setFirmwareVersion(getFirmwareVer());
  b->setBoardModel(_cli.getBoard()->getManufacturerName());
  b->setBuildDate(getBuildDate());
  b->setStatsSources(this, _radio, _cli.getBoard(), _ms);
#ifdef WITH_SNMP
  if (!restart && _cli.getObserverPrefs()->snmp_enabled) {
    _snmp_agent.setNodeName(_prefs.node_name);
    _snmp_agent.setFirmwareVersion(getFirmwareVer());
    uint32_t reset_reason = board.getResetReason();
    _snmp_agent.setResetReason(reset_reason, board.getResetReasonString(reset_reason));
    _snmp_agent.enableRepeaterGroups();   // duty gate + filter
    b->setSNMPAgent(&_snmp_agent);
  }
#else
  (void)restart;
#endif
}

bool MyMesh::flashFromManifest(char* reply) {
#ifdef WITH_REPEATER_POLL
  _poller.flush();   // a successful flash reboots without returning
#endif
  return _cli.getBoard()->otaFromManifest(ota_resolve_base(_ota_update_channel), getFirmwareVer(), false, reply);
}
#endif

void MyMesh::begin(FILESYSTEM *fs) {
  mesh::Mesh::begin();
  _fs = fs;
  // load persisted prefs
  _cli.loadPrefs(_fs);

#ifdef SIM_WIFI_SSID
  // Emulator builds (Wokwi) boot with fresh NVS every run. Seed WiFi so the
  // observer auto-joins the simulator's network and brings the MQTT bridge up
  // (WiFi is driven by the bridge task), instead of raising the setup AP that
  // the emulator can't model. No-op for real firmware (flag never defined).
  {
    MQTTPrefs* obs = _cli.getObserverPrefs();
    if (obs->wifi_ssid[0] == 0) {
      strncpy(obs->wifi_ssid, SIM_WIFI_SSID, sizeof(obs->wifi_ssid) - 1);
      obs->wifi_ssid[sizeof(obs->wifi_ssid) - 1] = 0;
  #ifdef SIM_WIFI_PWD
      strncpy(obs->wifi_password, SIM_WIFI_PWD, sizeof(obs->wifi_password) - 1);
      obs->wifi_password[sizeof(obs->wifi_password) - 1] = 0;
  #endif
      _prefs.bridge_enabled = 1;   // WiFi comes up via the MQTT bridge task
    }
  }
#endif

#if defined(WITH_MQTT_BRIDGE) && defined(ESP_PLATFORM)
  NetworkLink& boot_network = activeNetworkLink();
  // Retained before any Wi-Fi start, so the first association is capped too.
  boot_network.setWifiTxPower(_cli.getObserverPrefs()->wifi_tx_power);
  // Before any link start: Wi-Fi applies it when the STA interface comes up.
  applyNetworkHostname("");
  if (boot_network.isAutomatic()) {
    MQTTPrefs* obs = _cli.getObserverPrefs();
    Serial.printf("Network: probing Ethernet for up to %lums\n",
                  (unsigned long)NETWORK_ETHERNET_BOOT_WAIT_MS);
    const uint32_t ethernet_probe_started_at = millis();
    boot_network.bootstrap(obs->wifi_ssid, obs->wifi_password,
                           NETWORK_ETHERNET_BOOT_WAIT_MS);
    Serial.printf("Network: selected %s (%s) after %lums\n",
                  boot_network.mediumName(), boot_network.statusName(),
                  (unsigned long)(millis() - ethernet_probe_started_at));
  }
#endif

  acl.load(_fs, self_id);
  // TODO: key_store.begin();
  region_map.load(_fs);
  _filter.setRadio(_radio);   // for the saved-airtime estimate on drops
  _filter.setFrequency(&_prefs.freq);   // for the legal airtime limit
  _filter.load(_fs);
#ifdef WITH_FLEET
  loadFleet();
#endif
  applyMeshClockPrefs();

  // establish default-scope
  {
    RegionEntry* r = region_map.getDefaultRegion();
    if (r) {
      region_map.getTransportKeysFor(*r, &default_scope, 1);
    } else {
#ifdef DEFAULT_FLOOD_SCOPE_NAME
      r = region_map.findByName(DEFAULT_FLOOD_SCOPE_NAME);
      if (r == NULL) {
        r = region_map.putRegion(DEFAULT_FLOOD_SCOPE_NAME, 0);  // auto-create the default scope region
        if (r) { r->flags = 0; }   // Allow-flood
      }
      if (r) {
        region_map.setDefaultRegion(r);
        region_map.getTransportKeysFor(*r, &default_scope, 1);
      }
#endif
    }
  }

#if defined(WITH_BRIDGE)
  // Constructed here, not statically, to avoid static init crashes on ESP32 classic
  if (_prefs.bridge_enabled) setBridgeState(true);
#endif

  // Wire fault-alert reporter. begin() is safe regardless of bridge state.
  // Passing `this` as the callbacks lets the reporter resolve a TransportKey
  // scope (alert.region override, falling back to default_scope) so alert
  // floods ride the same scope as adverts/channel messages.
#ifdef WITH_MQTT_BRIDGE
  _alerter.begin(&_prefs, _cli.getObserverPrefs(), this, this);
  _alerter.setBridge(bridge);
#endif

#if defined(WITH_WEBCONFIG) && !defined(WEBCONFIG_NO_AUTO_AP)
  // Existing Wi-Fi installs are complete by virtue of their stored SSID. An
  // Ethernet-only install uses the explicit completion marker instead.
  if (!mqttNetworkSetupComplete(_cli.getObserverPrefs())) {
    char wc_reply[160];
    startWebConfig(false, wc_reply);
    Serial.println(wc_reply);
  }
#endif

  radio_driver.setParams(_prefs.freq, _prefs.bw, _prefs.sf, _prefs.cr);
  radio_driver.setTxPower(_prefs.tx_power_dbm);

  radio_driver.setRxBoostedGainMode(_prefs.rx_boosted_gain);
  radio_driver.setRxPowerSave(_prefs.rx_powersave);   // 0 = off: continuous receive as before
  if (_prefs.cpu_freq_mhz != 0) board.setCpuFreqMHz(_prefs.cpu_freq_mhz);   // 0 = keep the build default clock
  MESH_DEBUG_PRINTLN("RX Boosted Gain Mode: %s",
                     radio_driver.getRxBoostedGainMode() ? "Enabled" : "Disabled");
  board.attachDynamicPrefs(_prefs.getCustom());

  _prefs.radio2.sanitize();
  _r2_reapply = _prefs.radio2.enabled;   // start the radio2 schedule from the first loop

  updateAdvertTimer();
  updateFloodAdvertTimer();

  board.setAdcMultiplier(_prefs.adc_multiplier);

#if ENV_INCLUDE_GPS == 1
  applyGpsPrefs();
#endif

#ifdef WITH_REPEATER_POLL
  _poller.begin(this, _fs);
#endif
}

void MyMesh::sendFloodScoped(const TransportKey& scope, mesh::Packet* pkt, uint32_t delay_millis, uint8_t path_hash_size) {
  if (scope.isNull()) {
    sendFlood(pkt, delay_millis, path_hash_size);
  } else {
    uint16_t codes[2];
    codes[0] = scope.calcTransportCode(pkt);
    codes[1] = 0;  // REVISIT: set to 'home' Region, for sender/return region?
    sendFlood(pkt, codes, delay_millis, path_hash_size);
  }
}

bool MyMesh::resolveAlertScope(TransportKey& dest) {
  // Prefer an explicit alert.region override; look it up lazily via
  // RegionMap so the operator can name a region that doesn't exist yet
  // without polluting region_map state — we just silently fall through
  // to default_scope on miss.
#ifdef WITH_MQTT_BRIDGE
  const char* alert_region = _cli.getObserverPrefs()->alert_region;
  if (alert_region[0]) {
    auto r = region_map.findByNamePrefix(alert_region);
    if (r && region_map.getTransportKeysFor(*r, &dest, 1) > 0 && !dest.isNull()) {
      return true;
    }
  }
#endif
  if (!default_scope.isNull()) {
    dest = default_scope;
    return true;
  }
  return false;
}

void MyMesh::applyTempRadioParams(float freq, float bw, uint8_t sf, uint8_t cr, int timeout_mins) {
  // radio2 steps aside while temp params are active (see radio2Loop)
  set_radio_at = futureMillis(2000); // give CLI reply some time to be sent back, before applying temp radio params
  pending_freq = freq;
  pending_bw = bw;
  pending_sf = sf;
  pending_cr = cr;

  revert_radio_at = futureMillis(2000 + timeout_mins * 60 * 1000); // schedule when to revert radio params
}

bool MyMesh::formatFileSystem() {
#if defined(NRF52_PLATFORM) || defined(STM32_PLATFORM)
  return InternalFS.format();
#elif defined(RP2040_PLATFORM)
  return LittleFS.format();
#elif defined(ESP32)
  return SPIFFS.format();
#else
#error "need to implement file system erase"
  return false;
#endif
}

void MyMesh::sendSelfAdvertisement(int delay_millis, bool flood) {
  mesh::Packet *pkt = createSelfAdvert();
  if (pkt) {
    if (flood) {
      sendFloodScoped(default_scope, pkt, delay_millis, _prefs.path_hash_mode + 1);
    } else {
      sendZeroHop(pkt, delay_millis);
    }
  } else {
    MESH_DEBUG_PRINTLN("ERROR: unable to create advertisement packet!");
  }
}

void MyMesh::updateAdvertTimer() {
  if (_prefs.advert_interval > 0) { // schedule local advert timer
    next_local_advert = futureMillis((int)((uint32_t)_prefs.advert_interval * 2 * 60 * 1000));
  } else {
    next_local_advert = 0; // stop the timer
  }
}

void MyMesh::updateFloodAdvertTimer() {
  if (_prefs.flood_advert_interval > 0) { // schedule flood advert timer
    next_flood_advert = futureMillis(((uint32_t)_prefs.flood_advert_interval) * 60 * 60 * 1000);
  } else {
    next_flood_advert = 0; // stop the timer
  }
}

void MyMesh::dumpLogFile() {
#if defined(RP2040_PLATFORM)
  File f = _fs->open(PACKET_LOG_FILE, "r");
#else
  File f = _fs->open(PACKET_LOG_FILE);
#endif
  if (f) {
    while (f.available()) {
      int c = f.read();
      if (c < 0) break;
      Serial.print((char)c);
    }
    f.close();
  }
}

void MyMesh::setTxPower(int8_t power_dbm) {
  radio_driver.setTxPower(power_dbm);
}

bool MyMesh::setRxBoostedGain(bool enable) {
  return radio_driver.setRxBoostedGainMode(enable);
}

#if defined(USE_LR2021)
bool MyMesh::configSideDetectors(const uint8_t sideDetSFs[], uint8_t num, float bw) {
  return radio_driver.configSideDetectors(sideDetSFs, num, bw);
}
#endif

void MyMesh::formatNeighborsReply(char *reply) {
  char *dp = reply;

#if MAX_NEIGHBOURS
  // create copy of neighbours list, skipping empty entries so we can sort it separately from main list
  int16_t neighbours_count = 0;
  NeighbourInfo* sorted_neighbours[MAX_NEIGHBOURS];
  for (int i = 0; i < MAX_NEIGHBOURS; i++) {
    auto neighbour = &neighbours[i];
    if (neighbour->heard_timestamp > 0) {
      sorted_neighbours[neighbours_count] = neighbour;
      neighbours_count++;
    }
  }

  // sort neighbours newest to oldest
  std::sort(sorted_neighbours, sorted_neighbours + neighbours_count, [](const NeighbourInfo* a, const NeighbourInfo* b) {
    return a->heard_timestamp > b->heard_timestamp; // desc
  });

  for (int i = 0; i < neighbours_count && dp - reply < 134; i++) {
    NeighbourInfo *neighbour = sorted_neighbours[i];

    // add new line if not first item
    if (i > 0) *dp++ = '\n';

    char hex[10];
    // get 4 bytes of neighbour id as hex
    mesh::Utils::toHex(hex, neighbour->id.pub_key, 4);

    // add next neighbour
    uint32_t secs_ago = getRTCClock()->getCurrentTime() - neighbour->heard_timestamp;
    sprintf(dp, "%s:%d:%d", hex, secs_ago, neighbour->snr);
    while (*dp)
      dp++; // find end of string
  }
#endif
  if (dp == reply) { // no neighbours, need empty response
    strcpy(dp, "-none-");
    dp += 6;
  }
  *dp = 0; // null terminator
}

void MyMesh::removeNeighbor(const uint8_t *pubkey, int key_len) {
#if MAX_NEIGHBOURS
  for (int i = 0; i < MAX_NEIGHBOURS; i++) {
    NeighbourInfo *neighbour = &neighbours[i];
    if (memcmp(neighbour->id.pub_key, pubkey, key_len) == 0) {
      neighbours[i] = NeighbourInfo(); // clear neighbour entry
    }
  }
#endif
}

void MyMesh::startRegionsLoad() {
  temp_map.resetFrom(region_map);   // rebuild regions in a temp instance
  memset(load_stack, 0, sizeof(load_stack));
  load_stack[0] = &temp_map.getWildcard();
  region_load_active = true;
}

bool MyMesh::saveRegions() {
  return region_map.save(_fs);
}

void MyMesh::onDefaultRegionChanged(const RegionEntry* r) {
  if (r) {
    region_map.getTransportKeysFor(*r, &default_scope, 1);
  } else {
    memset(default_scope.key, 0, sizeof(default_scope.key));
  }
}

void MyMesh::formatStatsReply(char *reply) {
  StatsFormatHelper::formatCoreStats(reply, board, *_ms, _err_flags, _mgr);
  if (_prefs.bat_gate_enabled) {   // extra fields only when the gate is on: output unchanged otherwise
    size_t len = strlen(reply);
    if (len > 0 && reply[len - 1] == '}') {
      sprintf(&reply[len - 1], ",\"bat_gate\":\"%s\",\"bat_gate_held\":%u}",
              bat_gate.isSuspended() ? "suspended" : "forwarding", (uint32_t)bat_gate.blockedCount());
    }
  }
}

void MyMesh::formatRadioStatsReply(char *reply) {
  StatsFormatHelper::formatRadioStats(reply, _radio, radio_driver, getTotalAirTime(), getReceiveAirTime());
}

void MyMesh::formatRadioDiagReply(char *reply) {
  StatsFormatHelper::formatRadioDiag(reply, _radio, radio_driver, *_ms, _err_flags, hasOutbound());
}

void MyMesh::formatPacketStatsReply(char *reply) {
  StatsFormatHelper::formatPacketStats(reply, radio_driver, getNumSentFlood(), getNumSentDirect(),
                                       getNumRecvFlood(), getNumRecvDirect());
}

void MyMesh::saveIdentity(const mesh::LocalIdentity &new_id) {
#if defined(NRF52_PLATFORM) || defined(STM32_PLATFORM)
  IdentityStore store(*_fs, "");
#elif defined(ESP32)
  IdentityStore store(*_fs, "/identity");
#elif defined(RP2040_PLATFORM)
  IdentityStore store(*_fs, "/identity");
#else
#error "need to define saveIdentity()"
#endif
  store.save("_main", new_id);
}

void MyMesh::clearStats() {
  radio_driver.resetStats();
  resetStats();
  ((SimpleMeshTables *)getTables())->resetStats();
  _filter.resetStats();
  memset(&_r2_stats, 0, sizeof(_r2_stats));
  _r2_sched.resetCounters();
#ifdef WITH_FLEET
  _fleet.resetStats();
#endif
  bat_gate.clearStats();
}

// Strict millivolt parse: digits only, no sign, no trailing junk, so a typo is
// rejected instead of silently becoming 0 (the old `set dc.gate on` trap).
static bool parseMilliVolts(const char* s, uint16_t& mv) {
  if (*s < '0' || *s > '9') return false;
  uint32_t v = 0;
  for (; *s >= '0' && *s <= '9'; s++) {
    v = v * 10 + (*s - '0');
    if (v > 65535) return false;
  }
  if (*s != 0) return false;
  mv = (uint16_t)v;
  return true;
}

void MyMesh::formatBatGateStatus(char* reply) {
  if (!_prefs.bat_gate_enabled) {
    uint16_t mv = board.getBattMilliVolts();
    if (mv < BatteryGate::MIN_VALID_MV) {
      sprintf(reply, "> off, no battery reading, cut %u/resume %u mV",
              (uint32_t)_prefs.bat_gate_cut_mv, (uint32_t)_prefs.bat_gate_resume_mv);
    } else {
      sprintf(reply, "> off, %u mV, cut %u/resume %u mV", (uint32_t)mv,
              (uint32_t)_prefs.bat_gate_cut_mv, (uint32_t)_prefs.bat_gate_resume_mv);
    }
    return;
  }
  char mv_text[24];
  if (bat_gate.hasReading()) {
    sprintf(mv_text, "%u mV", (uint32_t)bat_gate.lastMilliVolts());
  } else {
    strcpy(mv_text, "no battery reading");   // unsupported board: never suspends
  }
  sprintf(reply, "> on, %s, %s, cut %u/resume %u mV, for %us, suspended %ux, held %u",
          bat_gate.isSuspended() ? "suspended" : "forwarding", mv_text,
          (uint32_t)_prefs.bat_gate_cut_mv, (uint32_t)_prefs.bat_gate_resume_mv,
          bat_gate.secondsInState(getUptimeSecs()), bat_gate.suspendCount(), bat_gate.blockedCount());
}

bool MyMesh::handleBatGateCommand(const char* command, char* reply) {
  if (strcmp(command, "get bat.gate.status") == 0) {
    formatBatGateStatus(reply);
  } else if (strcmp(command, "get bat.gate.cut") == 0) {
    sprintf(reply, "> %u", (uint32_t)_prefs.bat_gate_cut_mv);
  } else if (strcmp(command, "get bat.gate.resume") == 0) {
    sprintf(reply, "> %u", (uint32_t)_prefs.bat_gate_resume_mv);
  } else if (strcmp(command, "get bat.gate") == 0) {
    sprintf(reply, "> %s", _prefs.bat_gate_enabled ? "on" : "off");
  } else if (memcmp(command, "set bat.gate.cut ", 17) == 0) {
    uint16_t mv;
    if (!parseMilliVolts(&command[17], mv) || !BatteryGate::validThresholds(mv, _prefs.bat_gate_resume_mv)) {
      sprintf(reply, "ERROR: bat.gate.cut must be %u mV or more and below bat.gate.resume (%u)",
              (uint32_t)BatteryGate::MIN_CUT_MV, (uint32_t)_prefs.bat_gate_resume_mv);
    } else {
      _prefs.bat_gate_cut_mv = mv;
      savePrefs();
      strcpy(reply, "OK");
    }
  } else if (memcmp(command, "set bat.gate.resume ", 20) == 0) {
    uint16_t mv;
    if (!parseMilliVolts(&command[20], mv) || !BatteryGate::validThresholds(_prefs.bat_gate_cut_mv, mv)) {
      sprintf(reply, "ERROR: bat.gate.resume must be above bat.gate.cut (%u) and at most %u mV",
              (uint32_t)_prefs.bat_gate_cut_mv, (uint32_t)BatteryGate::MAX_RESUME_MV);
    } else {
      _prefs.bat_gate_resume_mv = mv;
      savePrefs();
      strcpy(reply, "OK");
    }
  } else if (memcmp(command, "set bat.gate ", 13) == 0) {
    // accept on/off as well as 1/0; anything else is rejected instead of silently disabling
    const char* v = &command[13];
    bool on = strcmp(v, "on") == 0 || strcmp(v, "1") == 0;
    bool off = strcmp(v, "off") == 0 || strcmp(v, "0") == 0;
    if (on || off) {
      if (on && !_prefs.bat_gate_enabled) {   // start clean: no stale state, first reading right away
        bat_gate.reset(getUptimeSecs());
        next_bat_gate_check = 0;
      }
      _prefs.bat_gate_enabled = on ? 1 : 0;
      savePrefs();
      strcpy(reply, "OK");
    } else {
      strcpy(reply, "ERROR: bat.gate must be on/off (or 1/0)");
    }
  } else {
    return false;
  }
  return true;
}

#ifdef WITH_WEBCONFIG
bool MyMesh::ensureWebConfig() {
  if (_webconfig) return true;
  _webconfig = new (std::nothrow) WebConfigServer(&_prefs, _cli.getObserverPrefs(), this,
                                   self_id.pub_key, getFirmwareVer(), getBuildDate(), getRole(),
                                   _cli.getBoard()->getManufacturerName());
  return _webconfig != NULL;
}

bool MyMesh::startWebConfig(bool force_ap, char* reply) {
  if (_webconfig && (_webconfig->isRunning() || _webconfig->isStopping())) {
    strcpy(reply, _webconfig->isStopping() ? "Err: webconfig still stopping, retry shortly"
                                           : "Err: webconfig already running");
    return true;
  }
  if (!ensureWebConfig()) {
    strcpy(reply, "Err: out of memory");
    return true;
  }
  if (force_ap) {
    // The setup AP owns WiFi outright; refuse while the bridge holds the STA.
    if (bridge && bridge->isRunning() &&
        activeNetworkLink().medium() != NetworkMedium::Ethernet) {
      strcpy(reply, "Err: MQTT bridge is running - 'set bridge off' first");
      return true;
    }
    _webconfig->startSetupMode(reply);
  } else if (activeNetworkLink().isConnected()) {
    _webconfig->startLanMode(!mqttNetworkSetupComplete(_cli.getObserverPrefs()), reply);
  } else if (!mqttNetworkSetupComplete(_cli.getObserverPrefs())) {
    _webconfig->startSetupMode(reply);
  } else {
    strcpy(reply, "Err: selected network not connected");
  }
  return true;
}

// webconfig.autostart: LAN panel on every boot, unpinned so failover and
// stall recovery stay free. A failed start retries; an operator stop holds.
void MyMesh::maybeAutostartWebConfig() {
  const MQTTPrefs* obs = _cli.getObserverPrefs();
  if (obs == NULL || !obs->webconfig_autostart) return;
  if (!WebConfigAutostartPolicy::boardSupported()) return;  // a prefs file from a PSRAM board
  WebConfigAutostartPolicy::Input in = {};
  in.enabled = true;
  in.setup_complete = mqttNetworkSetupComplete(obs);
  in.link_connected = activeNetworkLink().isConnected();
  in.running = _webconfig && _webconfig->isRunning();
  in.stopping = _webconfig && _webconfig->isStopping();
  in.operator_stopped = _wc_operator_stopped;
  in.retry_armed = _wc_autostart_retry;
  in.last_attempt = _wc_autostart_last_attempt;
  const uint32_t now = millis();
  if (!WebConfigAutostartPolicy::shouldStart(in, now)) return;

  _wc_autostart_last_attempt = now;
  char reply[160];
  if (!ensureWebConfig()) {
    strcpy(reply, "Err: out of memory");
  } else if (_webconfig->startLanMode(false, reply, false /*pin_network*/)) {
    _wc_autostart_retry = false;
    _wc_autostart_fail_logged = false;
    Serial.printf("WC autostart: %s\n", reply);
    return;
  }
  _wc_autostart_retry = true;
  if (!_wc_autostart_fail_logged) {
    Serial.printf("WC autostart: %s (retrying every 30 s)\n", reply);
    _wc_autostart_fail_logged = true;
  }
}

bool MyMesh::stopWebConfig(char* reply) {
  _wc_operator_stopped = true;  // also pauses an autostart still waiting to start
  if (WebConfigServer::isRebootPending()) {
    strcpy(reply, "Err: webconfig is rebooting the node to apply settings");
    return true;
  }
  if (!_webconfig || !_webconfig->isRunning()) {
    strcpy(reply, "Err: webconfig not running");
    return true;
  }
  _webconfig->requestStop();
  strcpy(reply, "OK - webconfig stopping");
  return true;
}

#if MAX_NEIGHBOURS
// Neighbour snapshot for GET /api/neighbours. Runs on the loop task (from tick()).
void MyMesh::fillNeighbours(NeighbourPage::Snapshot& out) {
  // The position in its own advert, else the stored one.
  const bool shared = _prefs.advert_loc_policy == ADVERT_LOC_SHARE &&
                      (sensors.node_lat != 0 || sensors.node_lon != 0);
  const double lat = shared ? sensors.node_lat : _prefs.node_lat;
  const double lon = shared ? sensors.node_lon : _prefs.node_lon;
  NeighbourPage::setPosition(out.self_lat, out.self_lon, (int32_t)(lat * 1E6), (int32_t)(lon * 1E6));

  const uint32_t now = getRTCClock()->getCurrentTime();
  out.count = 0;
  for (int i = 0; i < MAX_NEIGHBOURS; i++) {
    const NeighbourInfo& neighbour = neighbours[i];
    if (neighbour.heard_timestamp == 0) continue;
    NeighbourPage::Row& row = out.rows[out.count++];
    memcpy(row.key, neighbour.id.pub_key, sizeof(row.key));
    row.snr4 = neighbour.snr;
    row.details = neighbour.details;
    row.age = NeighbourPage::heardAge(neighbour.heard_timestamp, now);
  }
}
#endif

// Stats snapshot for GET /api/stats. Runs on the loop task (from tick());
// same sources as the REQ_TYPE_GET_STATUS reply and `get mqtt.stats`.
void MyMesh::buildStatsJson(char* buf, size_t buf_size) {
  char ip[20] = "";
  char ip6[48] = "";  // empty without a global/ULA address
  char wifi_rssi[12] = "null";
  NetworkLink& network = activeNetworkLink();
  const char* network_medium = network.mediumName();
  if (network.isConnected()) {
    strncpy(ip, network.localIP().toString().c_str(), sizeof(ip) - 1);
    if (!network.localIPv6(ip6, sizeof(ip6))) ip6[0] = '\0';
    const int signal = network.rssi();
    if (signal != INT_MIN) snprintf(wifi_rssi, sizeof(wifi_rssi), "%d", signal);
  }
#ifndef NETWORK_ETHERNET_ONLY
  else if (_webconfig && _webconfig->mode() == WebConfigServer::MODE_SETUP) {
    strncpy(ip, WiFi.softAPIP().toString().c_str(), sizeof(ip) - 1);
    network_medium = "wifi-ap";
  }
#endif
  int pos = snprintf(buf, buf_size,
      "{\"uptime_s\":%lu,\"batt_mv\":%u,"
      "\"heap_free\":%lu,\"heap_min\":%lu,\"heap_max_alloc\":%lu,"
      "\"noise\":%d,\"rssi\":%d,\"snr\":%.1f,"
      "\"airtime_s\":%lu,\"rx_airtime_s\":%lu,"
      "\"recv\":%lu,\"sent\":%lu,\"rx_err\":%lu,"
      "\"sent_flood\":%lu,\"sent_direct\":%lu,\"recv_flood\":%lu,\"recv_direct\":%lu,"
      "\"tx_queue\":%d,\"wifi_rssi\":%s,\"network_medium\":\"%s\","
      "\"ip\":\"%s\",\"ip6\":\"%s\",\"mqtt_queue\":%d,\"slots\":[",
      (unsigned long)(uptime.getMillis() / 1000), (unsigned)board.getBattMilliVolts(),
      (unsigned long)ESP.getFreeHeap(), (unsigned long)ESP.getMinFreeHeap(),
      (unsigned long)ESP.getMaxAllocHeap(),
      (int)_radio->getNoiseFloor(), (int)radio_driver.getLastRSSI(),
      radio_driver.getLastSNR(),
      (unsigned long)(getTotalAirTime() / 1000), (unsigned long)(getReceiveAirTime() / 1000),
      (unsigned long)radio_driver.getPacketsRecv(), (unsigned long)radio_driver.getPacketsSent(),
      (unsigned long)radio_driver.getPacketsRecvErrors(),
      (unsigned long)getNumSentFlood(), (unsigned long)getNumSentDirect(),
      (unsigned long)getNumRecvFlood(), (unsigned long)getNumRecvDirect(),
      (int)_mgr->getOutboundCount(0xFFFFFFFF), wifi_rssi, network_medium, ip, ip6,
      bridge ? bridge->getQueueSize() : 0);
  if (pos < 0 || pos >= (int)buf_size - 3) return;  // truncated; snprintf terminated it
  bool first = true;
  for (int i = 0; i < RUNTIME_MQTT_SLOTS; i++) {
    MQTTBridge::SlotStatusSnapshot s;
    if (!MQTTBridge::getSlotStatusSnapshot(i, &s)) continue;
    // "filt" is omitted for the all-types default, so the portal only has to
    // render the exception and the JSON stays inside the stats buffer.
    char filt[24];
    filt[0] = '\0';
    if (s.filter_mask != MQTTPacketFilter::kAllPacketTypes) {
      snprintf(filt, sizeof(filt), ",\"filt\":%u", (unsigned)s.filter_mask);
    }
    int n = snprintf(buf + pos, buf_size - pos,
                     "%s{\"n\":%d,\"name\":\"%s\",\"state\":\"%s\",\"ok\":%lu,\"err\":%lu%s}",
                     first ? "" : ",", i + 1, s.name, s.state, s.publish_ok, s.publish_err,
                     filt);
    if (n < 0 || n >= (int)(buf_size - pos)) break;
    pos += n;
    first = false;
  }
  snprintf(buf + pos, buf_size - pos, "]}");
}
#endif

void MyMesh::handleCommand(uint32_t sender_timestamp, char *command, char *reply) {
  if (region_load_active) {
    if (StrHelper::isBlank(command)) {  // empty/blank line, signal to terminate 'load' operation
      region_map = temp_map;  // copy over the temp instance as new current map
      region_load_active = false;

      sprintf(reply, "OK - loaded %d regions", region_map.getCount());
    } else {
      char *np = command;
      while (*np == ' ') np++;   // skip indent
      int indent = np - command;

      char *ep = np;
      while (RegionMap::is_name_char(*ep)) ep++;
      if (*ep) { *ep++ = 0; }  // set null terminator for end of name

      while (*ep && *ep != 'F') ep++;  // look for (optional) flags

      if (indent > 0 && indent < 8 && strlen(np) > 0) {
        auto parent = load_stack[indent - 1];
        if (parent) {
          auto old = region_map.findByName(np);
          auto nw = temp_map.putRegion(np, parent->id, old ? old->id : 0);  // carry-over the current ID (if name already exists)
          if (nw) {
            nw->flags = old ? old->flags : (*ep == 'F' ? 0 : REGION_DENY_FLOOD);   // carry-over flags from curr

            load_stack[indent] = nw;  // keep pointers to parent regions, to resolve parent_id's
          }
        }
      }
      reply[0] = 0;
    }
    return;
  }

  while (*command == ' ') command++; // skip leading spaces

  if (strlen(command) > 4 && command[2] == '|') { // optional prefix (for companion radio CLI)
    memcpy(reply, command, 3);                    // reflect the prefix back
    reply += 3;
    command += 3;
  }

#ifdef WITH_REPEATER_POLL
  if (_poller.handleCommand(command, reply)) return;
#endif

  // handle ACL related commands
  if (memcmp(command, "setperm ", 8) == 0) {   // format:  setperm {pubkey-hex} {permissions-int8}
    char* hex = &command[8];
    char* sp = strchr(hex, ' ');   // look for separator char
    if (sp == NULL) {
      strcpy(reply, "Err - bad params");
    } else {
      *sp++ = 0;   // replace space with null terminator

      uint8_t pubkey[PUB_KEY_SIZE];
      int hex_len = min(sp - hex, PUB_KEY_SIZE*2);
      if (mesh::Utils::fromHex(pubkey, hex_len / 2, hex)) {
        uint8_t perms = atoi(sp);
        if (acl.applyPermissions(self_id, pubkey, hex_len / 2, perms)) {
          dirty_contacts_expiry = futureMillis(LAZY_CONTACTS_WRITE_DELAY);   // trigger acl.save()
          strcpy(reply, "OK");
        } else {
          strcpy(reply, "Err - invalid params");
        }
      } else {
        strcpy(reply, "Err - bad pubkey");
      }
    }
  } else if (sender_timestamp == 0 && strcmp(command, "get acl") == 0) {
    Serial.println("ACL:");
    for (int i = 0; i < acl.getNumClients(); i++) {
      auto c = acl.getClientByIdx(i);
      if (c->permissions == 0) continue;  // skip deleted (or guest) entries

      Serial.printf("%02X ", c->permissions);
      mesh::Utils::printHex(Serial, c->id.pub_key, PUB_KEY_SIZE);
      Serial.printf("\n");
    }
    reply[0] = 0;
  } else if (memcmp(command, "discover.neighbors", 18) == 0) {
    const char* sub = command + 18;
    while (*sub == ' ') sub++;
    if (*sub != 0) {
      strcpy(reply, "Err - discover.neighbors has no options");
#ifdef WITH_REPEATER_POLL
    } else if (_poller.busy()) {
      strcpy(reply, "Err - busy polling a neighbor, try again shortly");
#endif
    } else {
      sendNodeDiscoverReq();
      strcpy(reply, "OK - Discover sent");
    }
#if defined(WITH_MQTT_NEIGHBORS)
  } else if (memcmp(command, "discover.scopes", 15) == 0) {
    const char* sub = command + 15;
    while (*sub == ' ') sub++;
    if (*sub != 0) {
      strcpy(reply, "Err - discover.scopes has no options");
#ifdef WITH_REPEATER_POLL
    } else if (_poller.busy() && !neighbor_discover_active) {
      // Queue the scope pass behind the poll exchange on the air; the loop starts it after.
      if (neighborDiscoverReady(reply)) {
        neighbor_table_refresh_active = true;
        neighbor_table_refresh_periodic = false;
        strcpy(reply, "OK - scopes queued behind a poll exchange");
      }
#endif
    } else if (pending_discover_tag != 0 &&
               !millisHasNowPassed(pending_discover_until) &&
               !neighbor_discover_active) {
      // A zero-hop table refresh is already collecting; queue the scope pass
      // behind it (as a manual, non-periodic request) rather than starting a
      // second refresh.
      if (!neighborDiscoverReady(reply)) {
        // reply already set by neighborDiscoverReady
      } else {
        neighbor_table_refresh_active = true;
        neighbor_table_refresh_periodic = false;
        long remaining_ms = (long)(pending_discover_until - futureMillis(0));
        unsigned remaining_secs = remaining_ms > 0
          ? (unsigned)(((unsigned long)remaining_ms + 999UL) / 1000UL) : 0;
        sprintf(reply, "OK - scopes queued (%us discovery remaining)", remaining_secs);
        MESH_DEBUG_PRINTLN("Neighbor scopes queued behind active discovery (%us remaining)", remaining_secs);
      }
    } else if (!startNeighborDiscover(reply, false)) {
      // reply already set by startNeighborDiscover
    }
#elif defined(WITH_MQTT_BRIDGE)
  } else if (memcmp(command, "discover.scopes", 15) == 0) {
    strcpy(reply, "Err - neighbors not enabled in this build");
#endif
  } else if (memcmp(command, "radio2", 6) == 0 && (command[6] == 0 || command[6] == ' ')) {
    handleRadio2Command(&command[6], reply);
  } else if (memcmp(command, "fleet", 5) == 0 && (command[5] == 0 || command[5] == ' ')) {
#ifdef WITH_FLEET
    _fleet.handleCommand(command, reply);
#else
    strcpy(reply, "ERROR: fleet not supported on this board");
#endif
  } else if (memcmp(command, "clock mesh", 10) == 0 && (command[10] == 0 || command[10] == ' ')) {
    handleMeshClockCommand(&command[10], reply);
  } else if (memcmp(command, "filter", 6) == 0) {
    _filter.handleCommand(_fs, command, reply);
  } else if (handleBatGateCommand(command, reply)) {
    // battery gate: set/get bat.gate[.cut|.resume|.status]
  } else if (strcmp(command, "get dc.gate.status") == 0) {
    sprintf(reply, "> duty %d%%, gate level %d/%d", (int)getTxDutyCyclePercent(),
            (int)dc_gate_level, (int)region_map.getMaxGateLevel());
  } else{
    // an admin setting the clock takes it over from mesh clock sync
    bool sets_clock = memcmp(command, "time ", 5) == 0 || memcmp(command, "clock sync", 10) == 0;
    _cli.handleCommand(sender_timestamp, command, reply);  // common CLI commands
    if (sets_clock && memcmp(reply, "OK", 2) == 0) {
      _mesh_clock.markExternal(MeshClock::SRC_ADMIN);
    }
  }
}

void MyMesh::applyMeshClockPrefs() {
  // out-of-range stored values fall back to the defaults
  if (!_mesh_clock.setQuorum(_prefs.clock_mesh_quorum)) _prefs.clock_mesh_quorum = _mesh_clock.getQuorum();
  if (!_mesh_clock.setWindow(_prefs.clock_mesh_window)) _prefs.clock_mesh_window = _mesh_clock.getWindow();
  if (!_mesh_clock.setTimeout(_prefs.clock_mesh_timeout)) _prefs.clock_mesh_timeout = _mesh_clock.getTimeout();
  _mesh_clock.setEnabled(_prefs.clock_mesh != 0);
}

void MyMesh::checkMeshClock() {
#if ENV_INCLUDE_GPS == 1
  // GPS owns the clock once it has a fix: mesh time never competes with it
  LocationProvider* loc = sensors.getLocationProvider();
  if (_prefs.gps_enabled && loc != NULL && loc->hasValidFix()) {
    _mesh_clock.markExternal(MeshClock::SRC_GPS);
  }
#endif
#ifdef WITH_MQTT_BRIDGE
  // An NTP server set the clock: it is the better source, so mesh time stands
  // down (the tamper check would only notice a step of more than a minute).
  if (MQTTBridge::getNtpServerSyncCount() != 0) {
    _mesh_clock.markExternal(MeshClock::SRC_NTP);
  }
#endif
  uint32_t new_time;
  uint32_t now = getRTCClock()->getCurrentTime();
  if (_mesh_clock.poll(now, (uint32_t)(uptime.getMillis() / 1000), &new_time)) {
    getRTCClock()->setCurrentTime(new_time);
    MESH_DEBUG_PRINTLN("mesh clock: set to %lu (was %lu)", (unsigned long)new_time, (unsigned long)now);
  }
}

static bool parseClockArg(const char* s, uint32_t* out) {
  if (*s == 0) return false;
  uint32_t v = 0;
  for (; *s; s++) {
    if (*s < '0' || *s > '9' || v > 100000) return false;
    v = v * 10 + (*s - '0');
  }
  *out = v;
  return true;
}

static void formatClockTime(uint32_t t, char* out, size_t out_size) {
  DateTime dt = DateTime(t);
  snprintf(out, out_size, "%02d:%02d %d/%d/%d", dt.hour(), dt.minute(), dt.day(), dt.month(), dt.year());
}

void MyMesh::handleMeshClockCommand(const char* args, char* reply) {
  while (*args == ' ') args++;
  uint32_t v;
  if (*args == 0) {   // status
    char now_s[24], last_s[24], step_s[16];
    formatClockTime(getRTCClock()->getCurrentTime(), now_s, sizeof(now_s));
    MeshClock::State st = _mesh_clock.getState();
    if (st == MeshClock::OFF) {
      sprintf(reply, "> off, now %s UTC", now_s);
    } else if (st == MeshClock::STANDBY) {
      sprintf(reply, "> on, standby (%s), now %s UTC", MeshClock::sourceName(_mesh_clock.getSource()), now_s);
    } else {
      if (_mesh_clock.getSyncCount() > 0) {
        formatClockTime(_mesh_clock.getLastSyncTime(), last_s, sizeof(last_s));
        MeshClock::formatStep(_mesh_clock.getLastStep(), step_s, sizeof(step_s));
      } else {
        strcpy(last_s, "never");
        step_s[0] = 0;
      }
      sprintf(reply, "> on, %s, src %d/%d w%us t%um, last %s%s%s, now %s UTC",
              MeshClock::stateName(st), _mesh_clock.getSourceCount(), (int)_mesh_clock.getQuorum(),
              (unsigned)_mesh_clock.getWindow(), (unsigned)_mesh_clock.getTimeout(),
              last_s, step_s[0] ? " " : "", step_s, now_s);
    }
  } else if (strcmp(args, "on") == 0 || strcmp(args, "off") == 0) {
    _prefs.clock_mesh = args[1] == 'n' ? 1 : 0;
    _mesh_clock.setEnabled(_prefs.clock_mesh != 0);
    savePrefs();
    if (_prefs.clock_mesh) checkMeshClock();   // decide ownership right away
    strcpy(reply, "OK");
  } else if (memcmp(args, "quorum ", 7) == 0) {
    if (parseClockArg(&args[7], &v) && _mesh_clock.setQuorum(v)) {
      _prefs.clock_mesh_quorum = (uint8_t)v;
      savePrefs();
      strcpy(reply, "OK");
    } else {
      sprintf(reply, "Err - quorum %d-%d", (int)MeshClock::QUORUM_MIN, (int)MeshClock::QUORUM_MAX);
    }
  } else if (memcmp(args, "window ", 7) == 0) {
    if (parseClockArg(&args[7], &v) && _mesh_clock.setWindow(v)) {
      _prefs.clock_mesh_window = (uint16_t)v;
      savePrefs();
      strcpy(reply, "OK");
    } else {
      sprintf(reply, "Err - window %u-%u secs", (unsigned)MeshClock::WINDOW_MIN, (unsigned)MeshClock::WINDOW_MAX);
    }
  } else if (memcmp(args, "timeout ", 8) == 0) {
    if (parseClockArg(&args[8], &v) && _mesh_clock.setTimeout(v)) {
      _prefs.clock_mesh_timeout = (uint16_t)v;
      savePrefs();
      strcpy(reply, "OK");
    } else {
      sprintf(reply, "Err - timeout %u-%u mins", (unsigned)MeshClock::TIMEOUT_MIN, (unsigned)MeshClock::TIMEOUT_MAX);
    }
  } else {
    strcpy(reply, "Err - clock mesh [on|off|quorum N|window secs|timeout mins]");
  }
}

#ifdef WITH_MQTT_BRIDGE
// Periodically snapshot the packet-filter drop counters + config and hand the
// JSON to the bridge for publishing on the MSG_FILTER topic. Runs on the mesh
// task; the bridge marshals the actual publish to the MQTT task.
void MyMesh::publishFilterStatsIfDue(uint32_t now) {
  if (!bridge) return;
  uint32_t interval = _cli.getObserverPrefs()->mqtt_filter_interval;
  if (interval == 0) { next_filter_publish = 0; return; }  // publishing disabled
  if (next_filter_publish != 0 && !millisHasNowPassed(next_filter_publish)) return;
  next_filter_publish = futureMillis(interval);

  const Counters& c = _filter.getCounters();
  const FilterPrefs& p = _filter.getPrefs();

  MQTTFilterStatsView v;
  v.enabled = _filter.isEnabled();
  v.channel_total = c.channel;
  v.hash_total = c.hash;
  v.malformed_total = c.malformed;
  for (int i = 0; i < MQTTFilterStatsView::TYPE_COUNT; i++) {
    v.hops[i] = c.hops[i];
    v.rate[i] = c.rate[i];
    v.cfg_limit[i] = p.payload_prefs[i].rate_limit;
    v.cfg_secs[i] = p.payload_prefs[i].rate_secs;
    v.cfg_soft[i] = p.soft_limit[i];
    v.cfg_hops_max[i] = p.payload_prefs[i].hops_max;
  }
  for (int j = 0; j < 4; j++) {
    v.hash_size[j] = c.hash_size[j];
    v.malformed_reason[j] = c.malformed_reason[j];
  }

  int nch = 0;
  for (int i = 0; i < FILTER_CHANNEL_COUNT && nch < 16; i++) {
    if (p.filter_channels[i].name[0] == '\0') continue;
    v.channels[nch].hash = p.filter_channels[i].channel.hash[0];
    v.channels[nch].name = p.filter_channels[i].name;
    v.channels[nch].drops = c.channel_slot[i];
    nch++;
  }
  v.channel_count = nch;

  FilterStat::TopEntry top[8];
  int nt = FilterStat::topSrc(c, top, 8);
  for (int i = 0; i < nt; i++) {
    v.top_sources[i].hash = top[i].hash;
    v.top_sources[i].drops = top[i].count;
  }
  v.top_count = nt;

  uint8_t hidx[3];
  uint32_t hval[3];
  int nh = FilterStat::topIndices(c.hash_type, PAYLOAD_TYPE_COUNT, 3, hidx, hval);
  for (int i = 0; i < nh; i++) {
    v.hash_top_types[i].type = hidx[i];
    v.hash_top_types[i].drops = hval[i];
  }
  v.hash_top_count = nh;

  // dry-run, per-origin advert window, path-prefix block list, saved airtime
  v.dryrun = p.dryrun != 0;
  v.advert_total = c.advert;
  v.path_total = c.path;
  v.air_ms = c.air_ms;
  v.advert_window_h = p.advert_hours;
  v.advert_cache = _filter.getAdvertCacheCount();
  v.advert_cache_size = _filter.getAdvertCacheCapacity();
  v.age_total = c.age;
  v.age_max_mins = p.age_mins;
  v.age_clock_set = MessageAge::clockSet(getRTCClock()->getCurrentTime());
  static char path_hex[FILTER_PATH_COUNT][2 * FILTER_PATH_MAX_LEN + 1];  // mesh task only
  int np = 0;
  for (int i = 0; i < FILTER_PATH_COUNT && np < FILTER_PATH_COUNT; i++) {
    if (p.path_block[i].len == 0) continue;
    FilterPath::format(path_hex[np], sizeof(path_hex[np]), p.path_block[i]);
    v.paths[np].prefix = path_hex[np];
    v.paths[np].drops = c.path_slot[i];
    np++;
  }
  v.path_count = np;

  // sender / text rules and the watch list (strings persist in prefs)
  v.sender_total = c.sender;
  v.text_total = c.text;
  int ns = 0, ntx = 0, nw = 0;
  for (int i = 0; i < FILTER_RULE_COUNT; i++) {
    if (p.sender_rules[i].name[0] != '\0') {
      v.senders[ns].pattern = p.sender_rules[i].name;
      v.senders[ns].secs = p.sender_rules[i].secs;
      v.senders[ns].prob = p.sender_rules[i].prob;
      v.senders[ns].drops = c.sender_slot[i];
      v.senders[ns].pass = c.sender_pass[i];
      ns++;
    }
    if (p.text_rules[i].text[0] != '\0') {
      v.texts[ntx].pattern = p.text_rules[i].text;
      v.texts[ntx].secs = p.text_rules[i].secs;
      v.texts[ntx].prob = p.text_rules[i].prob;
      v.texts[ntx].drops = c.text_slot[i];
      v.texts[ntx].pass = c.text_pass[i];
      ntx++;
    }
  }
  for (int i = 0; i < FILTER_WATCH_COUNT; i++) {
    if (p.watch_channels[i].name[0] == '\0') continue;
    v.watch_private[nw] = p.watch_keylen[i] != 0;   // the key itself is never published
    v.watch[nw++] = p.watch_channels[i].name;
  }
  v.sender_count = ns;
  v.text_count = ntx;
  v.watch_count = nw;

  // allow exceptions, minimum SNR
  v.snr_total = c.snr;
  v.allow_total = c.allow;
  v.snr_min_q = p.snr_min;
  int na = 0;
  for (int i = 0; i < FILTER_ALLOW_COUNT && na < 8; i++) {
    const AllowRule& r = p.allow_rules[i];
    if (r.name[0] == '\0') continue;
    MQTTFilterStatsView::Allow& a = v.allow[na++];
    a.pattern = r.name;
    a.hits = c.allow_slot[i];
    if (r.any) {
      a.channel = "any";
      a.hash = -1;
    } else {
      a.hash = r.channel;
      a.channel = nullptr;   // a channel no longer on the watch list
      if (r.channel == PUBLIC_CHANNEL_HASH) a.channel = "Public";
      for (int w = 0; w < FILTER_WATCH_COUNT && a.channel == nullptr; w++) {
        const FilterChannel& ch = p.watch_channels[w];
        if (ch.name[0] != '\0' && ch.channel.hash[0] == r.channel) a.channel = ch.name;
      }
    }
  }
  v.allow_count = na;

  // loop, whitelist, unscoped hops, multipart, advert time, per-flow limiter
  FilterExport::fillRules(v, _filter, millis());

  // duty-cycle region gating state (lets the observer see which repeaters are
  // shedding inter-region traffic, and how hard, across the mesh)
  v.dc_gate_enabled = _prefs.dc_gate_enabled != 0;
  v.dc_gate_duty = getTxDutyCyclePercent();
  v.dc_gate_level = dc_gate_level;
  v.dc_gate_max_level = region_map.getMaxGateLevel();
  v.dc_gate_threshold = _prefs.dc_gate_threshold;
  v.dc_gate_hysteresis = _prefs.dc_gate_hysteresis;

  v.bat_gate_enabled = _prefs.bat_gate_enabled != 0;
  v.bat_gate_suspended = bat_gate.isSuspended();
  v.bat_gate_has_reading = bat_gate.hasReading();
  v.bat_gate_mv = bat_gate.lastMilliVolts();
  v.bat_gate_cut_mv = _prefs.bat_gate_cut_mv;
  v.bat_gate_resume_mv = _prefs.bat_gate_resume_mv;
  v.bat_gate_secs = bat_gate.secondsInState(getUptimeSecs());
  v.bat_gate_suspends = bat_gate.suspendCount();
  v.bat_gate_held = bat_gate.blockedCount();

  // mesh clock sync
  v.clock_mesh_enabled = _mesh_clock.isEnabled();
  v.clock_mesh_state = MeshClock::stateName(_mesh_clock.getState());
  v.clock_mesh_source = _mesh_clock.getState() == MeshClock::STANDBY
                          ? MeshClock::sourceName(_mesh_clock.getSource()) : nullptr;
  v.clock_mesh_sources = (uint8_t)_mesh_clock.getSourceCount();
  v.clock_mesh_quorum = _mesh_clock.getQuorum();
  v.clock_mesh_syncs = _mesh_clock.getSyncCount();
  v.clock_mesh_last_sync = _mesh_clock.getLastSyncTime();
  int64_t step = _mesh_clock.getLastStep();
  v.clock_mesh_last_step = step > INT32_MAX ? INT32_MAX : (step < INT32_MIN ? INT32_MIN : (int32_t)step);
  v.clock_mesh_refused = _mesh_clock.getRefusedCount();
  v.clock_mesh_rejected = _mesh_clock.getRejectedCount();

  // radio2
  v.radio2_enabled = _prefs.radio2.enabled != 0;
  switch (_r2_sched.state()) {
    case Radio2Scheduler::R2_IDLE: v.radio2_state = "off"; break;
    case Radio2Scheduler::R2_HOME: v.radio2_state = "home"; break;
    case Radio2Scheduler::R2_WAIT_SAFE: v.radio2_state = "waiting"; break;
    default: v.radio2_state = "alt"; break;
  }
  v.radio2_queue = (uint8_t)_r2_queue.count();
  v.radio2_queue_size = (uint8_t)_r2_queue.capacity();
  for (int i = 0; i < 2; i++) {
    v.radio2_rx[i] = _r2_stats.rx[i];
    v.radio2_tx[i] = _r2_stats.tx[i];
    v.radio2_air_s[i] = (uint32_t)(getPresetAirTime(i) / 1000);
  }
  v.radio2_cross_in = _r2_stats.cross_in;
  v.radio2_cross_out = _r2_stats.cross_out;
  v.radio2_windows_run = _r2_sched.windows_run;
  v.radio2_windows_skipped = _r2_sched.windows_skipped;
  v.radio2_windows_cut = _r2_sched.windows_cut;
  v.radio2_drop_full = _r2_stats.drop_full;
  v.radio2_drop_expired = _r2_stats.drop_expired;
  v.radio2_drop_listen = _r2_stats.drop_listen;
  v.radio2_drop_pool = _r2_stats.drop_pool;

  // fleet jobs
  const FleetStats& fs = _fleet.stats();
  v.fleet_enabled = _fleet.isEnabled();
  v.fleet_busy = _fleet.isBusy();
  v.fleet_rx = fs.rx; v.fleet_run = fs.run; v.fleet_failed = fs.failed;
  v.fleet_bad = fs.bad; v.fleet_untargeted = fs.untargeted; v.fleet_dup = fs.dup; v.fleet_stale = fs.stale;
  v.fleet_bad_sig = fs.bad_sig; v.fleet_denied = fs.denied; v.fleet_expired = fs.expired;
  v.fleet_rate_limited = fs.rl_verify + fs.rl_exec; v.fleet_busy_refused = fs.busy;
  v.fleet_acks = fs.acks; v.fleet_ack_suppressed = fs.ack_suppressed;

  char origin[32];
  MQTTBridge::getEffectiveMqttOrigin(_prefs.node_name, _cli.getObserverPrefs(), origin, sizeof(origin));
  char self_pubkey_hex[65];
  mesh::Utils::toHex(self_pubkey_hex, self_id.pub_key, PUB_KEY_SIZE);
  char timestamp[40];
  MQTTMessageBuilder::formatIsoTimestampForMqtt(
    getRTCClock()->getCurrentTime(), 0, nullptr, timestamp, sizeof(timestamp));
  v.origin = origin;
  v.origin_id = self_pubkey_hex;
  v.timestamp = timestamp;
  v.uptime_secs = (uint32_t)(uptime.getMillis() / 1000);

  // Per-boot id so an analyzer can tell a counter reset (reboot / clear stats)
  // from a genuine drop in the rate. Seeded once from the boot-time wall clock.
  static uint16_t s_boot_id = 0;
  if (s_boot_id == 0) s_boot_id = (uint16_t)((getRTCClock()->getCurrentTime() & 0xFFFF) | 1);
  v.boot_id = s_boot_id;

  // Serialize straight into the bridge's publish buffer (no second copy).
  size_t cap = 0;
  char* json_buf = bridge->acquireFilterStatsBuffer(&cap);
  if (!json_buf) return;   // previous snapshot still in flight
  JsonDocument doc;
  int len = MQTTMessageBuilder::buildFilterStatsMessage(doc, v, json_buf, cap);
  bridge->commitFilterStats(len > 0 ? (size_t)len : 0);
}

// publishConfigIfDue publishes the node's non-sensitive config to the `config`
// topic unless switched off (set mqtt.config off). It reuses the
// filter-stats interval (config changes rarely). Only public, non-sensitive
// settings are included; GPS lat/lon ride along only when the node already
// broadcasts its location via adverts.
void MyMesh::publishConfigIfDue(uint32_t now) {
  if (!bridge) return;
  MQTTPrefs* op = _cli.getObserverPrefs();
  if (op->mqtt_config_enabled == 0) { next_config_publish = 0; return; }  // switched off
  uint32_t interval = op->mqtt_filter_interval;
  if (interval == 0) { next_config_publish = 0; return; }  // publishing disabled
  if (next_config_publish != 0 && !millisHasNowPassed(next_config_publish)) return;
  next_config_publish = futureMillis(interval);

  MQTTNodeConfigView v;
  v.node_name = _prefs.node_name;
  v.owner_info = _prefs.owner_info;
  v.owner_key = op->mqtt_owner_public_key;
  v.advert_interval_min = (uint16_t)_prefs.advert_interval * 2;   // stored as min/2
  v.flood_advert_interval_hrs = _prefs.flood_advert_interval;      // hours

  // radio
  v.freq = _prefs.freq; v.bw = _prefs.bw; v.sf = _prefs.sf; v.cr = _prefs.cr;
  v.tx_power = _prefs.tx_power_dbm; v.cad = _prefs.cad_enabled;
  v.interference_threshold = _prefs.interference_threshold;
  v.rxgain = _prefs.rx_boosted_gain; v.fem_rxgain = _prefs.radio_fem_rxgain; v.fem_txgain = _prefs.radio_fem_txgain;
  v.airtime_factor = _prefs.airtime_factor;
  v.rx_delay = _prefs.rx_delay_base; v.tx_delay_factor = _prefs.tx_delay_factor;
  v.direct_tx_delay_factor = _prefs.direct_tx_delay_factor;
  v.agc_reset_interval = (uint16_t)_prefs.agc_reset_interval * 4;  // stored as secs/4
  v.path_hash_mode = _prefs.path_hash_mode; v.multi_acks = _prefs.multi_acks;
  for (int i = 0; i < 4; i++) v.extra_sf[i] = _prefs.extra_sf[i];
  v.rxps = _prefs.rx_powersave;

  // repeat
  v.disable_fwd = _prefs.disable_fwd; v.flood_max = _prefs.flood_max;
  v.flood_max_unscoped = _prefs.flood_max_unscoped; v.flood_max_advert = _prefs.flood_max_advert;
  v.loop_detect = _prefs.loop_detect;

  // region gate (config)
  v.rg_enabled = _prefs.dc_gate_enabled != 0;
  v.rg_threshold = _prefs.dc_gate_threshold; v.rg_hysteresis = _prefs.dc_gate_hysteresis;

  // battery gate (config)
  v.bg_enabled = _prefs.bat_gate_enabled != 0;
  v.bg_cut_mv = _prefs.bat_gate_cut_mv; v.bg_resume_mv = _prefs.bat_gate_resume_mv;

  // mesh clock, radio2, fleet (config)
  v.clock_mesh = _prefs.clock_mesh != 0; v.clock_mesh_quorum = _prefs.clock_mesh_quorum;
  v.clock_mesh_window = _prefs.clock_mesh_window; v.clock_mesh_timeout = _prefs.clock_mesh_timeout;
  const Radio2Prefs& r2 = _prefs.radio2;
  v.r2_enabled = r2.enabled != 0; v.r2_freq = r2.freq; v.r2_bw = r2.bw; v.r2_sf = r2.sf; v.r2_cr = r2.cr;
  v.r2_period_s = r2.period_s; v.r2_window_ms = r2.window_ms; v.r2_wait_ms = r2.wait_ms; v.r2_ttl_s = r2.ttl_s;
  v.r2_tx = r2.tx; v.r2_cross = r2.cross; v.r2_dir = r2.dir;
  v.fleet_enabled = _fleet.isEnabled();

  // region scopes tree (from the RegionMap; pointers stay valid for this call)
  const RegionEntry& wc = region_map.getWildcard();
  v.region_wildcard_flood = (wc.flags & REGION_DENY_FLOOD) == 0;
  const RegionEntry* home = region_map.getHomeRegion();
  const RegionEntry* def = region_map.getDefaultRegion();
  v.region_home = home ? home->name : nullptr;
  v.region_default = def ? def->name : nullptr;
  int nsc = 0;
  for (int i = 0; i < region_map.getCount() && nsc < MQTTNodeConfigView::MAX_SCOPES; i++) {
    const RegionEntry* r = region_map.getByIdx(i);
    if (!r || r->name[0] == '\0') continue;
    v.scopes[nsc].name = r->name;
    v.scopes[nsc].flood = (r->flags & REGION_DENY_FLOOD) == 0;
    const RegionEntry* par = (r->parent == 0) ? nullptr : region_map.findById(r->parent);
    v.scopes[nsc].parent = par ? par->name : "*";
    nsc++;
  }
  v.scope_count = nsc;

  // bridge (secret excluded)
  v.bridge_enabled = _prefs.bridge_enabled; v.bridge_delay = _prefs.bridge_delay;
  v.bridge_source = _prefs.bridge_pkt_src; v.bridge_baud = _prefs.bridge_baud;
  v.bridge_channel = _prefs.bridge_channel;

  // gps + conditional location (mirror CommonCLI::buildAdvertData)
  v.gps_enabled = _prefs.gps_enabled; v.gps_interval = _prefs.gps_interval;
  v.advert_loc_policy = _prefs.advert_loc_policy;
  if (_prefs.advert_loc_policy != ADVERT_LOC_NONE) {
    v.has_location = true;
    if (_prefs.advert_loc_policy == ADVERT_LOC_SHARE) {
      v.lat = sensors.node_lat; v.lon = sensors.node_lon;
    } else {  // ADVERT_LOC_PREFS
      v.lat = _prefs.node_lat; v.lon = _prefs.node_lon;
    }
  }

  // power / room
  v.powersaving = _prefs.powersaving_enabled; v.adc_multiplier = _prefs.adc_multiplier;
  v.cpu_freq = _prefs.cpu_freq_mhz; v.cpu_mhz = board.getCpuFreqMHz();
  v.allow_read_only = _prefs.allow_read_only;

  // mqtt publishing (broker host/port/creds excluded)
  v.mqtt_status = op->mqtt_status_enabled; v.mqtt_packets = op->mqtt_packets_enabled;
  v.mqtt_raw = op->mqtt_raw_enabled; v.mqtt_tx = op->mqtt_tx_enabled; v.mqtt_rx = op->mqtt_rx_enabled;
  v.mqtt_status_interval = op->mqtt_status_interval; v.mqtt_filter_interval = op->mqtt_filter_interval;
  v.mqtt_neighbors = op->mqtt_neighbors_enabled; v.mqtt_neighbors_interval = op->mqtt_neighbors_interval;
  v.mqtt_iata = op->mqtt_iata; v.ntp_server = op->mqtt_ntp_server;
  v.watchdog_minutes = op->radio_watchdog_minutes;
  int nsl = 0;
  for (int i = 0; i < MQTT_PREFS_SLOT_COUNT && nsl < MQTTNodeConfigView::MAX_SLOTS; i++) {
    v.slot_presets[nsl] = op->mqtt_slot_preset[i];
    v.slot_topics[nsl] = op->mqtt_slot_topic[i];
    v.slot_filters[nsl] = op->mqtt_slot_packet_filter[i];
    nsl++;
  }
  v.slot_count = nsl;

  // timezone
  v.timezone_string = op->timezone_string; v.timezone_offset = op->timezone_offset;

  // alert (psk excluded)
  v.alert_enabled = op->alert_enabled; v.alert_region = op->alert_region; v.alert_hashtag = op->alert_hashtag;
  v.alert_wifi_minutes = op->alert_wifi_minutes; v.alert_mqtt_minutes = op->alert_mqtt_minutes;
  v.alert_interval_min = op->alert_min_interval_min;

  // snmp (community excluded)
  v.snmp_enabled = op->snmp_enabled;

  // identity + time (mirror the filter-stats snapshot)
  char origin[32];
  MQTTBridge::getEffectiveMqttOrigin(_prefs.node_name, op, origin, sizeof(origin));
  char self_pubkey_hex[65];
  mesh::Utils::toHex(self_pubkey_hex, self_id.pub_key, PUB_KEY_SIZE);
  char timestamp[40];
  MQTTMessageBuilder::formatIsoTimestampForMqtt(
    getRTCClock()->getCurrentTime(), 0, nullptr, timestamp, sizeof(timestamp));
  v.origin = origin;
  v.origin_id = self_pubkey_hex;
  v.timestamp = timestamp;
  v.uptime_secs = (uint32_t)(uptime.getMillis() / 1000);
  static uint16_t s_cfg_boot_id = 0;
  if (s_cfg_boot_id == 0) s_cfg_boot_id = (uint16_t)((getRTCClock()->getCurrentTime() & 0xFFFF) | 1);
  v.boot_id = s_cfg_boot_id;

  // Serialize straight into the bridge's publish buffer (no second copy).
  size_t cap = 0;
  char* json_buf = bridge->acquireConfigBuffer(&cap);
  if (!json_buf) return;   // previous snapshot still in flight
  JsonDocument doc;
  int len = MQTTMessageBuilder::buildConfigMessage(doc, v, json_buf, cap);
  bridge->commitConfig(len > 0 ? (size_t)len : 0);
}
#endif

void MyMesh::loop() {
  // Update before dispatching requests, including across millis() wrap.
  uint32_t now = millis();
  uptime.update();

  // Check radio FIRST to ensure we don't miss incoming packets
  // MQTT processing runs in a separate FreeRTOS task on Core 0, so we don't call bridge.loop() here
  mesh::Mesh::loop();
  radio2Loop();

#ifdef WITH_MQTT_BRIDGE
  _bridge_ctl.poll(*this, bridge);
#endif
#if defined(WITH_MQTT_BRIDGE) && defined(ESP_PLATFORM)
  pollPendingCliReply();
#endif

#ifdef WITH_BRIDGE
  // bridge.loop() is now handled by FreeRTOS task on Core 0 - no need to call it here
#endif

  if (next_flood_advert && millisHasNowPassed(next_flood_advert)) {
    mesh::Packet *pkt = createSelfAdvert();
    uint32_t delay_millis = 0;
    if (pkt) sendFloodScoped(default_scope, pkt, delay_millis, _prefs.path_hash_mode + 1);

    updateFloodAdvertTimer(); // schedule next flood advert
    updateAdvertTimer();      // also schedule local advert (so they don't overlap)
  } else if (next_local_advert && millisHasNowPassed(next_local_advert)) {
    mesh::Packet *pkt = createSelfAdvert();
    if (pkt) sendZeroHop(pkt);

    updateAdvertTimer(); // schedule next local advert
  }

  if (set_radio_at && millisHasNowPassed(set_radio_at)) { // apply pending (temporary) radio params
    set_radio_at = 0;                                     // clear timer
    radio_driver.setParams(pending_freq, pending_bw, pending_sf, pending_cr);
    MESH_DEBUG_PRINTLN("Temp radio params");
  }

#ifdef WITH_FLEET
  _fleet.loop(getRTCClock()->getCurrentTime(), millis());
#endif

  if (revert_radio_at && millisHasNowPassed(revert_radio_at)) { // revert radio params to orig
    revert_radio_at = 0;                                        // clear timer
    radio_driver.setParams(_prefs.freq, _prefs.bw, _prefs.sf, _prefs.cr);
    MESH_DEBUG_PRINTLN("Radio params restored");
  }

#if defined(WITH_MQTT_BRIDGE) && defined(OTA_MANIFEST_BASE)
  if (_ota_update_at && millisHasNowPassed(_ota_update_at)) { // deferred `ota update`
    _ota_update_at = 0;                                       // clear timer
    // Strict: a stopped bridge whose last stop timed out also blocks the flash.
    _bridge_ctl.runOta(*this, bridge, true);
  }
#endif

#ifdef WITH_WEBCONFIG
  if (_webconfig) {
    _webconfig->tick(millis());
    if (!_webconfig->isRunning() && !_webconfig->isStopping()) {
      delete _webconfig;   // teardown finished (or start failed): reclaim the heap
      _webconfig = NULL;
    }
  }
  maybeAutostartWebConfig();
#endif
  uint32_t curr = getRTCClock()->getCurrentTime();
  if ((uint32_t)(millis() - last_read_time) >= SENSOR_READ_INTERVAL_SECS * 1000UL) {   // millis(): immune to RTC corrections
    telemetry.reset();
    telemetry.addVoltage(TELEM_CHANNEL_SELF, (float)board.getBattMilliVolts() / 1000.0f);
    // query other sensors -- target specific
    sensors.querySensors(0xFF, telemetry);  // allow all telemetry permissions
  	// This MCU temperature will be overridden by external sensors (if any)
    float temperature = board.getMCUTemperature();
    if (!isnan(temperature)) {   // Supported boards with built-in temperature sensor. ESP32-C3 may return NAN
      telemetry.addTemperature(TELEM_CHANNEL_SELF, temperature);    // Built-in MCU Temperature
    }

    // compare with previous telemetry, check if any deltas are greater than subscriber minimums
    for (int i = 0; i < acl.getNumClients(); i++) {
      auto c = acl.getClientByIdx(i);
      if (c->permissions == 0 || c->extra.sensor.scope_region_id == 0 || c->extra.sensor.min_deltas_len == 0) continue;  // skip deleted entries, or Not subscribed to deltas
      RegionEntry* r = region_map.findById(c->extra.sensor.scope_region_id);
      if (r == NULL) continue;   // unknown region scope
      if (curr > c->extra.sensor.expiry_timestamp) continue;  // subscription now expired
      if (telemHasChanged(c)) {
        TransportKey scope;
        if (region_map.getTransportKeysFor(*r, &scope, 1) > 0) {
          uint8_t tlen = telemetry.getSize();
          memcpy(reply_data, &c->extra.sensor.push_tag, 4);
          uint32_t timestamp = getRTCClock()->getCurrentTimeUnique();
          memcpy(&reply_data[4], &timestamp, 4);
          memcpy(&reply_data[8], telemetry.getBuffer(), tlen);

          mesh::Packet* reply = createDatagram(PAYLOAD_TYPE_RESPONSE, c->id, c->shared_secret, reply_data, 8 + tlen);
          if (reply) {
            if (c->out_path_len != OUT_PATH_UNKNOWN) {  // we have an out_path, so send DIRECT
              sendDirect(reply, c->out_path, c->out_path_len, 0);
            } else {
              sendFloodScoped(scope, reply, 0, _prefs.path_hash_mode + 1);
            }
          }
        }
      }
    }

    last_read_time = millis();
  }

  // is pending dirty contacts write needed?
  if (dirty_contacts_expiry && millisHasNowPassed(dirty_contacts_expiry)) {
    acl.save(_fs);
    dirty_contacts_expiry = 0;
  }

  // mesh clock sync: notice a clock set elsewhere, re-sync for drift
  if (_mesh_clock.isEnabled() && millisHasNowPassed(next_mesh_clock_check)) {
    checkMeshClock();
    next_mesh_clock_check = futureMillis(60000);
  }

  // duty-cycle region gating: progressively shed outer regions when TX duty cycle is high,
  // restoring them inside-out (with jitter) once it recovers. Purely transient (rt_flags);
  // never persisted, so a reboot or 'region save' can't leave regions permanently gated.
  if (_prefs.dc_gate_enabled) {
    if (millisHasNowPassed(next_dc_gate_check)) {
      uint8_t duty = getTxDutyCyclePercent();
      uint8_t maxLevel = region_map.getMaxGateLevel();
      uint8_t recover = _prefs.dc_gate_threshold > _prefs.dc_gate_hysteresis
                          ? _prefs.dc_gate_threshold - _prefs.dc_gate_hysteresis : 0;
      uint32_t next = DC_GATE_INTERVAL_MS;
      if (duty > _prefs.dc_gate_threshold && dc_gate_level < maxLevel) {
        dc_gate_level++;                          // gate one more (outer) layer
        MESH_DEBUG_PRINTLN("duty gate: level up to %d (duty %d%%)", (int)dc_gate_level, (int)duty);
      } else if (dc_gate_level > 0 && duty < recover) {
        dc_gate_level--;                          // re-enable innermost gated layer
        next += getRNG()->nextInt(0, DC_GATE_RECOVER_JITTER_MS);   // desync recovery across repeaters
        MESH_DEBUG_PRINTLN("duty gate: level down to %d (duty %d%%)", (int)dc_gate_level, (int)duty);
      }
      // re-assert every tick (not just on change): 'region load' commits and other region
      // edits rebuild entries with cleared rt_flags, so the gate state must be reapplied
      region_map.applyDutyGate(dc_gate_level);
      next_dc_gate_check = futureMillis(next);
    }
  } else if (dc_gate_level > 0) {   // feature was disabled while gated: lift the gate
    dc_gate_level = 0;
    region_map.applyDutyGate(0);
    MESH_DEBUG_PRINTLN("duty gate: disabled, gating lifted");
  }

  // battery gate: read the battery every SAMPLE_INTERVAL_MS while enabled. When
  // off, no extra readings are taken and the repeater relays as normal.
  if (_prefs.bat_gate_enabled) {
    if (millisHasNowPassed(next_bat_gate_check)) {
      BatteryGate::Change ch = bat_gate.sample(board.getBattMilliVolts(), _prefs.bat_gate_cut_mv,
                                               _prefs.bat_gate_resume_mv, getUptimeSecs());
      if (ch == BatteryGate::SUSPENDED) {
        MESH_DEBUG_PRINTLN("battery gate: %u mV, relaying suspended", (uint32_t)bat_gate.lastMilliVolts());
      } else if (ch == BatteryGate::RESUMED) {
        MESH_DEBUG_PRINTLN("battery gate: %u mV, relaying resumed", (uint32_t)bat_gate.lastMilliVolts());
      }
      next_bat_gate_check = futureMillis(BatteryGate::SAMPLE_INTERVAL_MS);
    }
  } else if (bat_gate.isSuspended()) {   // feature was turned off while suspended: relay again
    bat_gate.reset(getUptimeSecs());
    MESH_DEBUG_PRINTLN("battery gate: disabled, relaying resumed");
  }

  now = millis();

#ifdef WITH_MQTT_BRIDGE
  _alerter.onLoop(now);
  publishFilterStatsIfDue(now);
  publishConfigIfDue(now);
#endif

#ifdef WITH_REPEATER_POLL
  _poller.loop();
#endif

#if defined(WITH_MQTT_NEIGHBORS)
  // Two-stage periodic neighbors publication:
  //   stage 1 - zero-hop node-discover refreshes the neighbour table (60s window)
  //   stage 2 - anon-regions scope query per neighbour (startNeighborDiscover)
  // then the table JSON is published and the next cycle is rescheduled.
  bool periodic_neighbors_enabled =
      mqttNeighborsCollectionEnabled(_cli.getObserverPrefs(), RUNTIME_MQTT_SLOTS);
  if (neighbor_discover_active) {
    if (neighbor_discover_periodic && !periodic_neighbors_enabled) {
      abortNeighborDiscover();
      MESH_DEBUG_PRINTLN("MQTT periodic neighbor scope pass cancelled");
    } else {
      loopNeighborDiscover();
    }
  } else if (neighbor_table_refresh_active) {
    if (neighbor_table_refresh_periodic && !periodic_neighbors_enabled) {
      // periodic switched off mid-refresh -> cancel (leave pending_discover_tag alone)
      neighbor_table_refresh_active = false;
      neighbor_table_refresh_periodic = false;
      next_neighbors_publish = 0;
    } else if ((pending_discover_tag == 0 || millisHasNowPassed(pending_discover_until))
#ifdef WITH_REPEATER_POLL
               && !_poller.busy()   // a poll exchange on the air finishes first
#endif
               ) {
      // 60s zero-hop window done -> begin the per-neighbour scope queries
      bool was_periodic = neighbor_table_refresh_periodic;
      pending_discover_tag = 0;
      neighbor_table_refresh_active = false;
      neighbor_table_refresh_periodic = false;
      char tmp_reply[80];
      const char* origin_str = was_periodic ? "periodic" : "manual";
      if (startNeighborDiscover(tmp_reply, was_periodic)) {
        MESH_DEBUG_PRINTLN("MQTT %s %s", origin_str, tmp_reply);
      } else {
        if (periodic_neighbors_enabled) {
          next_neighbors_publish = futureMillis(_cli.getObserverPrefs()->mqtt_neighbors_interval);
        }
        MESH_DEBUG_PRINTLN("MQTT %s neighbor scope discovery failed: %s", origin_str, tmp_reply);
      }
    }
  } else if (periodic_neighbors_enabled && bridge && bridge->isRunning()
#ifdef WITH_REPEATER_POLL
             && !_poller.busy()   // stays due until the poll exchange ends
#endif
             ) {
    if (next_neighbors_publish == 0 ||
        (next_neighbors_publish != 0 && millisHasNowPassed(next_neighbors_publish))) {
      if (pending_discover_tag == 0 || millisHasNowPassed(pending_discover_until)) {
        pending_discover_tag = 0;
        sendNodeDiscoverReq();
        MESH_DEBUG_PRINTLN("MQTT periodic neighbor table refresh started");
      } else {
        MESH_DEBUG_PRINTLN("MQTT periodic refresh joined active neighbor discovery");
      }
      neighbor_table_refresh_active = true;
      neighbor_table_refresh_periodic = true;
    }
  }

  // Report the schedule state back to the bridge for `get mqtt.status`.
  if (bridge) {
    if (neighbor_discover_active || neighbor_table_refresh_active) {
      bridge->setNeighborsSchedule(MQTTBridge::NBR_ACTIVE, 0);
    } else if (next_neighbors_publish == 0 || millisHasNowPassed(next_neighbors_publish)) {
      bridge->setNeighborsSchedule(MQTTBridge::NBR_DUE, 0);
    } else {
      long remaining_ms = (long)(next_neighbors_publish - futureMillis(0));
      uint32_t remaining_secs = remaining_ms > 0 ? (uint32_t)(remaining_ms / 1000) : 0;
      bridge->setNeighborsSchedule(MQTTBridge::NBR_SCHEDULED, remaining_secs);
    }
  }
#endif

#ifdef WITH_SNMP
  if (_snmp_agent.isRunning()) pushSNMPStats(now);
#endif
}

#ifdef WITH_SNMP
static uint32_t snmpSatAdd(uint32_t a, uint32_t b) {
  return a > 0xFFFFFFFFu - b ? 0xFFFFFFFFu : a + b;   // filter counters saturate, so the sum does too
}

// Counters every 2 s; battery and MCU temperature every 30 s, because some boards
// block on the ADC read (Heltec V4 waits 10 ms) and neither value moves quickly.
void MyMesh::pushSNMPStats(uint32_t now) {
  static uint32_t last_snmp_stats = 0;
  static uint32_t last_snmp_health = 0;
  static bool health_pushed = false;

  if (!health_pushed || now - last_snmp_health >= 30000) {
    health_pushed = true;
    last_snmp_health = now;
    _snmp_agent.updateBattery(board.getBattMilliVolts());
    _snmp_agent.updateMcuTemperature(board.getMCUTemperature());
  }

  if (now - last_snmp_stats < 2000) return;
  last_snmp_stats = now;

  _snmp_agent.updateRadioStats(
    radio_driver.getPacketsRecv(), radio_driver.getPacketsSent(),
    radio_driver.getPacketsRecvErrors(),
    (int16_t)_radio->getNoiseFloor(),
    (int16_t)radio_driver.getLastRSSI(),
    (int16_t)(radio_driver.getLastSNR() * 4),
    getNumSentFlood(), getNumSentDirect(),
    getNumRecvFlood(), getNumRecvDirect(),
    getTotalAirTime() / 1000, uptime.getMillis() / 1000);

  int neighbour_count = 0;
#if MAX_NEIGHBOURS
  for (int i = 0; i < MAX_NEIGHBOURS; i++) {
    if (neighbours[i].heard_timestamp > 0) neighbour_count++;
  }
#endif
  _snmp_agent.updateMeshStats(
    _mgr->getOutboundCount(0xFFFFFFFF),
    ((SimpleMeshTables *)getTables())->getNumFloodDups(),
    ((SimpleMeshTables *)getTables())->getNumDirectDups(),
    getReceiveAirTime() / 1000, getTxDutyCyclePercent(), _err_flags,
    neighbour_count);

  _snmp_agent.updateDutyGate(_prefs.dc_gate_enabled != 0, dc_gate_level, region_map.getMaxGateLevel(),
                             _prefs.dc_gate_threshold, _prefs.dc_gate_hysteresis);

  SNMPBatteryGate bg;
  bg.enabled = _prefs.bat_gate_enabled != 0;
  bg.suspended = bat_gate.isSuspended();
  bg.mv = (_prefs.bat_gate_enabled && bat_gate.hasReading()) ? bat_gate.lastMilliVolts() : 0;
  bg.cut_mv = _prefs.bat_gate_cut_mv;
  bg.resume_mv = _prefs.bat_gate_resume_mv;
  bg.suspends = bat_gate.suspendCount();
  bg.held = bat_gate.blockedCount();
  _snmp_agent.updateBatteryGate(bg);

  const Counters& c = _filter.getCounters();
  SNMPFilterTotals t;
  t.enabled = _filter.isEnabled();
  t.dryrun = _filter.getPrefs().dryrun != 0;
  for (int i = 0; i < PAYLOAD_TYPE_COUNT; i++) {
    t.hops = snmpSatAdd(t.hops, c.hops[i]);
    t.rate = snmpSatAdd(t.rate, c.rate[i]);
  }
  t.channel = c.channel;
  t.hash = c.hash;
  t.malformed = c.malformed;
  t.advert = c.advert;
  t.path = c.path;
  t.sender = c.sender;
  t.text = c.text;
  t.age = c.age;
  t.air_ms = c.air_ms;
  FilterExport::fillSnmp(t, _filter, millis());
  _snmp_agent.updateFilterStats(t);
}
#endif

#if defined(WITH_MQTT_NEIGHBORS)
#include "helpers/MQTTMessageBuilder.h"
#if defined(ESP_PLATFORM)
#include <esp_heap_caps.h>
#endif

// This node's own non-flood scope names, same source the anon-regions server
// reply uses. Empty string when the node has no scoped regions.
void MyMesh::getLocalScopes(char* buf, size_t len) {
  if (!buf || len == 0) return;
  buf[0] = 0;
  region_map.exportNamesTo(buf, (int)len, REGION_DENY_FLOOD);
}

// Client side of the anon-regions request (the server side is handleAnonRegionsReq).
// Inner payload: {tag(4)}{ANON_REQ_TYPE_REGIONS}{0x00 = zero-hop reply path}.
mesh::Packet* MyMesh::sendAnonRegionsReq(const mesh::Identity& target, uint32_t& tag) {
  // RxReservePacketManager keeps a four-packet emergency floor. Preflight one
  // extra free packet so its void queue API cannot silently shed this request.
  if (_mgr->getFreeCount() < NEIGHBOR_DISCOVER_MIN_FREE_PACKETS) return NULL;

  uint8_t secret[PUB_KEY_SIZE];
  self_id.calcSharedSecret(secret, target);

  tag = getRTCClock()->getCurrentTimeUnique();
  uint8_t inner[6];
  memcpy(inner, &tag, 4);
  inner[4] = ANON_REQ_TYPE_REGIONS;
  inner[5] = 0x00; // request a zero-hop reply path

  mesh::Packet* pkt = createAnonDatagram(PAYLOAD_TYPE_ANON_REQ, self_id, target, secret, inner, sizeof(inner));
  if (!pkt) return NULL;
  sendDirect(pkt, NULL, 0, 0);
  return pkt;
}

bool MyMesh::cancelNeighborDiscoverRequest() {
  if (!neighbor_discover_request) return false;
  for (int i = _mgr->getOutboundTotal() - 1; i >= 0; i--) {
    if (_mgr->getOutboundByIdx(i) == neighbor_discover_request) {
      mesh::Packet* pkt = _mgr->removeOutboundByIdx(i);
      if (pkt) releasePacket(pkt);
      neighbor_discover_request = NULL;
      return true;
    }
  }
  return false;
}

// This timer starts after the request finishes transmitting. Allow the server
// delay, the responder's full CAD deferral window plus one maximum retry
// overshoot, and airtime for one priority-0 packet ahead of the response plus
// the response itself. The radio estimate scales with SF, bandwidth, coding
// rate, and preamble.
uint32_t MyMesh::neighborDiscoverQueryTimeoutMs() const {
  uint32_t response_airtime = _radio->getEstAirtimeFor(MAX_PACKET_PAYLOAD + 2);
  return SERVER_RESPONSE_DELAY + getCADFailMaxDuration() + 360UL
    + response_airtime * 2UL;
}

void MyMesh::resetNeighborDiscoverJsonBudget() {
  getLocalScopes(self_scopes_buf, sizeof(self_scopes_buf));
  {
    // No default region means this node floods unscoped, i.e. the wildcard.
    RegionEntry* def = region_map.getDefaultRegion();
    const char* def_name = (def && def->name[0]) ? def->name : "*";
    if (*def_name == '#') def_name++;  // match how self.scopes renders names
    strncpy(self_default_scope_buf, def_name, sizeof(self_default_scope_buf) - 1);
    self_default_scope_buf[sizeof(self_default_scope_buf) - 1] = 0;
  }
  MQTTBridge::getEffectiveMqttOrigin(
    _prefs.node_name, _cli.getObserverPrefs(),
    neighbor_discover_origin, sizeof(neighbor_discover_origin));

  char self_pubkey_hex[65];
  mesh::Utils::toHex(self_pubkey_hex, self_id.pub_key, PUB_KEY_SIZE);
  char timestamp[40];
  MQTTMessageBuilder::formatIsoTimestampForMqtt(
    getRTCClock()->getCurrentTime(), 0, nullptr, timestamp, sizeof(timestamp));

  neighbor_discover_publish_count = 0;
  neighbor_discover_queried_count = 0;
  neighbor_discover_truncated = false;
  neighbor_discover_json_size = MQTTMessageBuilder::measureNeighborsMessageBase(
    neighbor_discover_origin, self_pubkey_hex, timestamp, self_scopes_buf,
    self_default_scope_buf, neighbor_discover_count);
}

// Account for one terminal result. The base measurement reserves maximum-width
// progress metadata; UINT32_MAX likewise reserves the widest heard-age value.
// If this result cannot fit, stop before transmitting another scope request.
bool MyMesh::completeNeighborDiscoverEntry() {
  NeighborDiscoverEntry& entry = neighbor_discover[neighbor_discover_next];
  char pubkey_hex[65];
  mesh::Utils::toHex(pubkey_hex, entry.id.pub_key, PUB_KEY_SIZE);

  MQTTMessageBuilder::NeighborsMessageEntry measured = {
    pubkey_hex,
    entry.snr / 4.0f,
    UINT32_MAX,
    entry.scopes,
    entry.status == ND_RESPONDED ? "responded"
      : (entry.status == ND_SEND_FAILED ? "send_failed" : "timeout")
  };
  size_t added = MQTTMessageBuilder::measureNeighborsMessageEntry(measured);
  if (neighbor_discover_publish_count > 0) added++;  // array comma

  if (neighbor_discover_json_size + added >= MQTTBridge::NEIGHBORS_JSON_BUFFER_SIZE ||
      neighbor_discover_publish_count >= MQTTBridge::NEIGHBORS_MAX_PUBLISH_ENTRIES) {
    neighbor_discover_truncated = true;
    finishNeighborDiscover();
    return false;
  }

  neighbor_discover_json_size += added;
  neighbor_discover_publish_count++;
  neighbor_discover_next++;
  return true;
}

// Match a RESPONSE against the pending overlay entry by tag; copy its scope
// string (payload after the 8-byte {tag}{clock} header) into the entry.
bool MyMesh::handleNeighborDiscoverResponse(int overlay_idx, const uint8_t* data, size_t len) {
  if (overlay_idx < 0 || overlay_idx >= neighbor_discover_count) return false;
  NeighborDiscoverEntry& entry = neighbor_discover[overlay_idx];
  if (entry.status != ND_PENDING || len < 8) return false;

  uint32_t tag;
  memcpy(&tag, data, 4);
  if (tag != entry.tag) return false;

  size_t scope_len = len - 8;
  if (scope_len >= sizeof(entry.scopes)) {
    scope_len = sizeof(entry.scopes) - 1;
  }
  memcpy(entry.scopes, &data[8], scope_len);
  entry.scopes[scope_len] = 0;
  entry.status = ND_RESPONDED;
  // A zero-hop reply is proof we heard this neighbour now, so re-stamp both the
  // snapshot and the live table; a stamp taken before time sync heals here.
  entry.heard_timestamp = getRTCClock()->getCurrentTime();
  touchNeighbourHeard(entry.id, entry.heard_timestamp);
  return true;
}

// Refresh a live neighbour's heard time only: a scope reply carries no advert
// timestamp or SNR to update.
void MyMesh::touchNeighbourHeard(const mesh::Identity& id, uint32_t heard_timestamp) {
#if MAX_NEIGHBOURS
  for (int i = 0; i < MAX_NEIGHBOURS; i++) {
    if (id.matches(neighbours[i].id)) {
      neighbours[i].heard_timestamp = heard_timestamp;
      return;
    }
  }
#endif
}

// A heard age is a wall-clock delta, so it only means something when both stamps
// share a clock epoch. An entry heard before the clock was set holds the unset
// default, which a synced clock turns into a ~2-year age; report those as
// unknown instead. See UPSTREAM_BUGS.md for the monotonic fix.
static bool neighborHeardAgeUsable(uint32_t heard_timestamp, uint32_t now_secs) {
  if (heard_timestamp == 0 || now_secs < heard_timestamp) return false;
  // Never synced: the stamp shares this clock's boot epoch, so the delta holds.
  if (now_secs < MQTTConnectionPolicy::kSyncedClockEpoch) return true;
  return heard_timestamp >= MQTTConnectionPolicy::kSyncedClockEpoch;
}

// Publish-ordering: usable ages first, then most recently heard, then stronger
// SNR, then pubkey. The JSON builder drops the tail if the buffer fills, so the
// head must be the most useful entries.
static bool neighborPublishEntryComesBefore(
    const MQTTMessageBuilder::NeighborsMessageEntry& lhs,
    const MQTTMessageBuilder::NeighborsMessageEntry& rhs) {
  if (lhs.heard_unknown != rhs.heard_unknown) {
    return !lhs.heard_unknown;
  }
  if (lhs.heard_secs_ago != rhs.heard_secs_ago) {
    return lhs.heard_secs_ago < rhs.heard_secs_ago;  // newer first
  }
  if (lhs.snr != rhs.snr) {
    return lhs.snr > rhs.snr;  // stronger first when equally recent
  }
  return strcmp(lhs.pubkey_hex, rhs.pubkey_hex) < 0;
}

#if defined(ESP_PLATFORM)
// Neighbors allocations prefer PSRAM where it exists and otherwise come from
// internal DRAM, so MQTT_NEIGHBORS_WITHOUT_PSRAM boards can build the table too.
#if defined(BOARD_HAS_PSRAM)
static const uint32_t kNeighborsAllocCaps = MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT;
#else
static const uint32_t kNeighborsAllocCaps = MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT;
#endif

static void* neighborsAlloc(size_t size) {
  if (size == 0) return nullptr;
  void* p = heap_caps_malloc(size, kNeighborsAllocCaps);
#if defined(BOARD_HAS_PSRAM)
  if (!p) p = heap_caps_malloc(size, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
#endif
  return p;
}

static void neighborsFree(void* ptr) {
  if (ptr) heap_caps_free(ptr);
}

// ArduinoJson v7 JsonDocument has no real capacity cap (DynamicJsonDocument(N)
// is a no-op shim), so soft-cap peak pool growth to NEIGHBORS_DOC_POOL_BUDGET.
// used only rises on allocate — conservative for this single-shot doc (overflow
// path removes+breaks, so no further growth after free).
struct NeighborsDocAllocator : ArduinoJson::Allocator {
  size_t used = 0;
  static const size_t kBudget = MQTTBridge::NEIGHBORS_DOC_POOL_BUDGET;

  void* allocate(size_t size) override {
    if (used >= kBudget || size > kBudget - used) return nullptr;
    void* p = neighborsAlloc(size);
    if (p) used += size;
    return p;
  }

  void deallocate(void* ptr) override {
    neighborsFree(ptr);
  }

  void* reallocate(void* ptr, size_t new_size) override {
    size_t old_size = ptr ? heap_caps_get_allocated_size(ptr) : 0;
    size_t next_used = (used >= old_size) ? (used - old_size) : 0;
    if (next_used >= kBudget || new_size > kBudget - next_used) return nullptr;
    void* p = heap_caps_realloc(ptr, new_size, kNeighborsAllocCaps);
#if defined(BOARD_HAS_PSRAM)
    if (!p) p = heap_caps_realloc(ptr, new_size, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
#endif
    if (p) used = next_used + new_size;
    return p;
  }
};
#else
static void* neighborsAlloc(size_t size) { return size ? malloc(size) : nullptr; }
static void neighborsFree(void* ptr) { free(ptr); }
#endif

// Build the neighbors-table JSON and hand it to the bridge, then reschedule.
void MyMesh::finishNeighborDiscover() {
  char self_pubkey_hex[65];
  mesh::Utils::toHex(self_pubkey_hex, self_id.pub_key, PUB_KEY_SIZE);

  char timestamp[40];
  MQTTMessageBuilder::formatIsoTimestampForMqtt(getRTCClock()->getCurrentTime(), 0, nullptr, timestamp, sizeof(timestamp));

  // The entry table plus one hex string each reaches ~4.5 KB at MAX_NEIGHBOURS,
  // which does not fit the mesh loop task's 8 KB stack, so both share a single
  // heap block sized to this pass. Publishing is skipped if either alloc fails.
  const int publish_count = neighbor_discover_publish_count;
  const size_t hex_size = PUB_KEY_SIZE * 2 + 1;
  const size_t entries_bytes =
    sizeof(MQTTMessageBuilder::NeighborsMessageEntry) * publish_count;
  void* scratch = neighborsAlloc(entries_bytes + hex_size * publish_count);
  char* json_buf = (char*)neighborsAlloc(MQTTBridge::NEIGHBORS_JSON_BUFFER_SIZE);

  if (json_buf && (scratch || publish_count == 0)) {
    auto* entries = (MQTTMessageBuilder::NeighborsMessageEntry*)scratch;
    char* pubkey_hex = (char*)scratch + entries_bytes;
    uint32_t now_secs = getRTCClock()->getCurrentTime();

    for (int i = 0; i < publish_count; i++) {
      auto& entry = neighbor_discover[i];
      char* hex = &pubkey_hex[i * hex_size];
      mesh::Utils::toHex(hex, entry.id.pub_key, PUB_KEY_SIZE);
      entries[i].pubkey_hex = hex;
      entries[i].snr = entry.snr / 4.0f;
      bool heard_known = neighborHeardAgeUsable(entry.heard_timestamp, now_secs);
      entries[i].heard_unknown = !heard_known;
      entries[i].heard_secs_ago = heard_known ? (now_secs - entry.heard_timestamp) : 0;
      entries[i].scopes = entry.scopes;
      switch (entry.status) {
        case ND_RESPONDED:   entries[i].status = "responded"; break;
        case ND_SEND_FAILED: entries[i].status = "send_failed"; break;
        default:             entries[i].status = "timeout"; break;
      }
    }

    // insertion sort: most useful first (JSON builder drops the tail on overflow)
    for (int i = 1; i < publish_count; i++) {
      MQTTMessageBuilder::NeighborsMessageEntry entry = entries[i];
      int j = i;
      while (j > 0 && neighborPublishEntryComesBefore(entry, entries[j - 1])) {
        entries[j] = entries[j - 1];
        j--;
      }
      entries[j] = entry;
    }

#if defined(ESP_PLATFORM)
    NeighborsDocAllocator doc_alloc;
    JsonDocument doc(&doc_alloc);
#else
    JsonDocument doc;
#endif
    int json_len = MQTTMessageBuilder::buildNeighborsMessage(
      doc, neighbor_discover_origin, self_pubkey_hex, timestamp, self_scopes_buf,
      self_default_scope_buf, entries, publish_count,
      json_buf, MQTTBridge::NEIGHBORS_JSON_BUFFER_SIZE,
      neighbor_discover_count, neighbor_discover_queried_count,
      neighbor_discover_truncated);

    if (json_len > 0 && bridge) {
      uint8_t slots = mqttNeighborsSlotMask(_cli.getObserverPrefs(), RUNTIME_MQTT_SLOTS,
                                            neighbor_discover_periodic);
      bridge->requestPublishNeighbors(json_buf, (size_t)json_len, slots);
    }
  }

  neighborsFree(scratch);
  neighborsFree(json_buf);

  clearNeighborDiscoverState();
  if (mqttNeighborsCollectionEnabled(_cli.getObserverPrefs(), RUNTIME_MQTT_SLOTS)) {
    next_neighbors_publish = futureMillis(_cli.getObserverPrefs()->mqtt_neighbors_interval);
  }
}

void MyMesh::clearNeighborDiscoverState() {
  neighbor_discover_active = false;
  neighbor_discover_count = 0;
  neighbor_discover_next = 0;
  neighbor_discover_publish_count = 0;
  neighbor_discover_queried_count = 0;
  neighbor_discover_json_size = 0;
  neighbor_discover_truncated = false;
  neighbor_discover_until = 0;
  neighbor_discover_request = NULL;
}

// Drop a periodic scope pass whose collection was switched off mid-run, so it
// stops spending airtime on a snapshot no slot would receive. A request already
// on air is left to finish; with the pass inactive its callbacks ignore it.
void MyMesh::abortNeighborDiscover() {
  cancelNeighborDiscoverRequest();
  clearNeighborDiscoverState();
  next_neighbors_publish = 0;
}

// Advance the newest-first scope-query phase. Keep only one request in flight so
// its responder gets a clear reply opportunity and the packet pool stays free.
void MyMesh::loopNeighborDiscover() {
  if (!neighbor_discover_active) return;

  if (neighbor_discover_next >= neighbor_discover_count) {
    finishNeighborDiscover();
    return;
  }

  NeighborDiscoverEntry& entry = neighbor_discover[neighbor_discover_next];
  if (entry.status == ND_QUEUED) {
    if (!millisHasNowPassed(neighbor_discover_until)) return;
    if (cancelNeighborDiscoverRequest()) {
      entry.status = ND_SEND_FAILED;
      completeNeighborDiscoverEntry();
      return;
    }
    if (isCurrentOutbound(neighbor_discover_request)) {
      neighbor_discover_until = futureMillis(neighborDiscoverQueryTimeoutMs());
      return;
    }
    neighbor_discover_request = NULL;  // packet manager already shed it
    entry.status = ND_SEND_FAILED;
    completeNeighborDiscoverEntry();
    return;
  }
  if (entry.status == ND_PENDING) {
    if (!millisHasNowPassed(neighbor_discover_until)) return;
    entry.status = ND_TIMEOUT;
    completeNeighborDiscoverEntry();
    return;
  }
  if (entry.status == ND_RESPONDED || entry.status == ND_SEND_FAILED
      || entry.status == ND_TIMEOUT) {
    completeNeighborDiscoverEntry();
    return;
  }
  if (entry.status != ND_UNSENT) {
    neighbor_discover_next++;
    return;
  }

  uint32_t tag;
  mesh::Packet* request = sendAnonRegionsReq(entry.id, tag);
  if (request) {
    entry.tag = tag;
    entry.status = ND_QUEUED;
    neighbor_discover_request = request;
    neighbor_discover_until = futureMillis(NEIGHBOR_DISCOVER_QUEUE_TIMEOUT_MS);
  } else {
    entry.status = ND_SEND_FAILED;
    completeNeighborDiscoverEntry();
  }
}

// Shared precondition for starting a discovery: usable buffers + bridge running.
// PSRAM builds size their neighbors buffers for PSRAM, so a board whose PSRAM
// failed to init must not silently spend that much internal DRAM here.
// MQTT_NEIGHBORS_WITHOUT_PSRAM builds are already sized for internal DRAM.
bool MyMesh::neighborDiscoverReady(char* reply) {
#if defined(ESP_PLATFORM) && defined(BOARD_HAS_PSRAM)
  if (!psramFound()) { strcpy(reply, "Err - PSRAM not available"); return false; }
#endif
  if (!bridge || !bridge->isRunning()) { strcpy(reply, "Err - MQTT bridge not running"); return false; }
  return true;
}

// Snapshot the neighbor table newest-first. loopNeighborDiscover() emits one
// anon-regions query at a time so hidden responders do not reply as a burst.
bool MyMesh::startNeighborDiscover(char* reply, bool periodic) {
  if (neighbor_discover_active) {
    strcpy(reply, "Err - neighbor discover already active");
    return false;
  }
  if (!neighborDiscoverReady(reply)) {
    return false;  // reply already set
  }

  neighbor_discover_count = 0;
  for (int i = 0; i < MAX_NEIGHBOURS; i++) {
    if (neighbours[i].heard_timestamp > 0) {
      NeighborDiscoverEntry& entry = neighbor_discover[neighbor_discover_count];
      entry.id = neighbours[i].id;
      entry.heard_timestamp = neighbours[i].heard_timestamp;
      entry.snr = neighbours[i].snr;
      entry.scopes[0] = 0;
      entry.tag = 0;
      entry.status = ND_UNSENT;
      neighbor_discover_count++;
    }
  }

  // Query the freshest/strongest entries first; pubkey makes ties deterministic.
  for (int i = 1; i < neighbor_discover_count; i++) {
    NeighborDiscoverEntry entry = neighbor_discover[i];
    int j = i;
    while (j > 0) {
      auto& rhs = neighbor_discover[j - 1];
      bool before = entry.heard_timestamp > rhs.heard_timestamp
        || (entry.heard_timestamp == rhs.heard_timestamp && entry.snr > rhs.snr)
        || (entry.heard_timestamp == rhs.heard_timestamp && entry.snr == rhs.snr
            && memcmp(entry.id.pub_key, rhs.id.pub_key, PUB_KEY_SIZE) < 0);
      if (!before) break;
      neighbor_discover[j] = neighbor_discover[j - 1];
      j--;
    }
    neighbor_discover[j] = entry;
  }

  neighbor_discover_next = 0;
  resetNeighborDiscoverJsonBudget();
  neighbor_discover_periodic = periodic;
  neighbor_discover_active = true;
  neighbor_discover_until = 0;
  neighbor_discover_request = NULL;

  if (neighbor_discover_count == 0) {
    finishNeighborDiscover();
    strcpy(reply, "OK - neighbor discover started (0 neighbors, self only)");
  } else {
    loopNeighborDiscover();  // queue the first request now
    sprintf(reply, "OK - neighbor discover started (%u neighbors)", (unsigned)neighbor_discover_count);
  }
  return true;
}
#endif // WITH_MQTT_NEIGHBORS

#ifdef WITH_REPEATER_POLL
bool MyMesh::pollDiscoveryActive() const {
  // A zero-hop discovery window (manual or periodic) is still collecting answers.
  if (pending_discover_tag != 0 && !millisHasNowPassed(pending_discover_until)) return true;
#if defined(WITH_MQTT_NEIGHBORS)
  return neighbor_discover_active || neighbor_table_refresh_active;
#else
  return false;
#endif
}

void MyMesh::appendRepeaterPollStatus(char* reply, size_t reply_size) {
  if (!_poller.enabled()) return;
  uint8_t ok = 0, total = 0;
  _poller.summary(&ok, &total);
  char extra[24];
  int n = snprintf(extra, sizeof(extra), ", poll: %u/%u", (unsigned)ok, (unsigned)total);
  size_t used = strlen(reply);
  if (n > 0 && used + (size_t)n < reply_size) memcpy(reply + used, extra, (size_t)n + 1);
}

// The manager sheds a priority-2 packet when fewer than its reserve stay free once it is taken.
static const int POLL_MIN_FREE_PACKETS = observerRxReserve(PACKET_POOL_SIZE) + 1;

mesh::Packet* MyMesh::pollObtainPacket() {
  if (_mgr->getFreeCount() < POLL_MIN_FREE_PACKETS) return NULL;
  return obtainNewPacket();
}

mesh::Packet* MyMesh::pollCreateLogin(const mesh::LocalIdentity& poll_id, const mesh::Identity& target,
                                      const uint8_t* secret, const uint8_t* plain, size_t len) {
  if (_mgr->getFreeCount() < POLL_MIN_FREE_PACKETS) return NULL;
  return createAnonDatagram(PAYLOAD_TYPE_ANON_REQ, poll_id, target, secret, plain, len);
}

// Same on-air form as sendDirect(pkt, NULL, 0); priority 2 lets forwarding go first. Never flooded.
bool MyMesh::pollSendDirect(mesh::Packet* pkt) {
  pkt->header &= ~PH_ROUTE_MASK;
  pkt->header |= ROUTE_TYPE_DIRECT;
  pkt->path_len = 0;
  getTables()->markSeen(pkt);
  sendPacket(pkt, 2, 0);
  // The queue API is void and frees what it refuses; only a packet found queued is still ours.
  for (int i = _mgr->getOutboundTotal() - 1; i >= 0; i--) {
    if (_mgr->getOutboundByIdx(i) == pkt) return true;
  }
  return false;
}

bool MyMesh::pollCancelQueued(const mesh::Packet* pkt) {
  for (int i = _mgr->getOutboundTotal() - 1; i >= 0; i--) {
    if (_mgr->getOutboundByIdx(i) == pkt) {
      mesh::Packet* removed = _mgr->removeOutboundByIdx(i);
      if (removed) releasePacket(removed);
      return true;
    }
  }
  return false;
}

bool MyMesh::pollNeighbor(const uint8_t* pub, uint32_t* heard_at, int8_t* snr_x4) {
  for (int i = 0; i < MAX_NEIGHBOURS; i++) {
    if (neighbours[i].heard_timestamp == 0) continue;
    if (memcmp(neighbours[i].id.pub_key, pub, PUB_KEY_SIZE) != 0) continue;
    if (heard_at) *heard_at = neighbours[i].heard_timestamp;
    if (snr_x4) *snr_x4 = neighbours[i].snr;
    return true;
  }
  return false;
}

int MyMesh::pollResolveNeighborPrefix(const char* hex, uint8_t* pub_out) {
  size_t n = hex ? strlen(hex) : 0;
  if (n == 0 || n > PUB_KEY_SIZE * 2) return 0;
  int matches = 0;
  for (int i = 0; i < MAX_NEIGHBOURS; i++) {
    if (neighbours[i].heard_timestamp == 0) continue;
    char full[PUB_KEY_SIZE * 2 + 1];
    mesh::Utils::toHex(full, neighbours[i].id.pub_key, PUB_KEY_SIZE);
    if (strncasecmp(full, hex, n) != 0) continue;
    if (++matches == 1 && pub_out) memcpy(pub_out, neighbours[i].id.pub_key, PUB_KEY_SIZE);
  }
  return matches;
}

bool MyMesh::pollNtpSeen() {
  return MQTTBridge::ntpTimeApplied();
}

// The neighbor-scope query's reply window (see neighborDiscoverQueryTimeoutMs).
uint32_t MyMesh::pollReplyWindowMs() {
  uint32_t response_airtime = _radio->getEstAirtimeFor(MAX_PACKET_PAYLOAD + 2);
  return SERVER_RESPONSE_DELAY + getCADFailMaxDuration() + 360UL + response_airtime * 2UL;
}

void MyMesh::pollReadSettings(PollSettings& out) {
  const MQTTPrefs* obs = _cli.getObserverPrefs();
  memset(&out, 0, sizeof(out));
  out.enabled = obs->poll_enabled != 0;
  out.consent = obs->poll_consent != 0;
  out.interval_min = obs->poll_interval_min;
  out.status_hours = obs->poll_status_hours;
  strncpy(out.url, obs->poll_url, sizeof(out.url) - 1);
  out.slot = obs->poll_slot;
  out.community = obs->poll_community != 0;
  out.requests = obs->poll_requests != 0;
  out.limit = obs->poll_limit;
  out.gps = obs->poll_gps != 0;
  for (int i = 0; i < MQTT_POLL_MAX_TARGETS && out.count < mesh_poll::kMaxTargets; i++) {
    if (mesh_poll::targetIsEmpty(obs->poll_targets[i])) continue;
    memcpy(out.targets[out.count], obs->poll_targets[i], PUB_KEY_SIZE);
    out.pw_mode[out.count] = obs->poll_pw_mode[i];
    if (obs->poll_pw_mode[i] == MQTT_POLL_PW_CUSTOM) memcpy(out.pw[out.count], obs->poll_pw[i], sizeof(out.pw[0]));
    out.count++;
  }
}

static_assert(kPollPwModeCustom == MQTT_POLL_PW_CUSTOM, "poller custom password mode");
static_assert(sizeof(PollSettings::pw[0]) == sizeof(MQTTPrefs::poll_pw[0]), "poller password size");

void MyMesh::pollDiscardPassword(const uint8_t* pub) {
  MQTTPrefs* obs = _cli.getObserverPrefs();
  for (int i = 0; i < MQTT_POLL_MAX_TARGETS; i++) {
    if (memcmp(obs->poll_targets[i], pub, PUB_KEY_SIZE) != 0) continue;
    if (mesh_poll::discardTargetPassword(obs->poll_pw_mode, obs->poll_pw, i)) _cli.saveObserverPrefs(_fs);
    return;
  }
}
#endif  // WITH_REPEATER_POLL

// To check if there is pending work
bool MyMesh::hasPendingWork() const {
#if defined(WITH_BRIDGE)
  if (bridge && bridge->isRunning()) return true;  // bridge needs WiFi radio, can't sleep
#endif
  if (_r2_sched.isRunning() || _r2_queue.count() > 0) return true;   // radio2 schedule needs the MCU awake
  return _mgr->getOutboundTotal() > 0;
}

#ifdef WITH_FLEET
// ---------------------------------------------------------------------------
// Fleet jobs

void MyMesh::loadFleet() {
  if (_fs->exists(FLEET_PREFS_FILE)) {
#if defined(RP2040_PLATFORM)
    File file = _fs->open(FLEET_PREFS_FILE, "r");
#else
    File file = _fs->open(FLEET_PREFS_FILE);
#endif
    if (file) {
      _fleet.prefs().loadSerial(file);
      file.close();
    }
  }
  if (_fs->exists(FLEET_REPLAY_FILE)) {
#if defined(RP2040_PLATFORM)
    File file = _fs->open(FLEET_REPLAY_FILE, "r");
#else
    File file = _fs->open(FLEET_REPLAY_FILE);
#endif
    if (file) {
      FleetReplayPrefs rp(_fleet.replay());
      rp.loadSerial(file);
      file.close();
    }
  }
  _fleet.begin(this, self_id.pub_key);
}

bool MyMesh::saveFleetFile(const char* filename, ConfigSerializer& obj) {
#if defined(NRF52_PLATFORM) || defined(STM32_PLATFORM)
  _fs->remove(filename);
  File file = _fs->open(filename, FILE_O_WRITE);
#elif defined(RP2040_PLATFORM)
  File file = _fs->open(filename, "w");
#else
  File file = _fs->open(filename, "w", true);
#endif
  if (!file) return false;
  bool ok = obj.saveSerial(file);
  file.close();
  return ok;
}

void MyMesh::fleetSavePrefs() {
  saveFleetFile(FLEET_PREFS_FILE, _fleet.prefs());
}

void MyMesh::fleetSaveReplay() {
  FleetReplayPrefs rp(_fleet.replay());
  saveFleetFile(FLEET_REPLAY_FILE, rp);
}

int MyMesh::searchChannelsByHash(const uint8_t* hash, mesh::GroupChannel channels[], int max_matches) {
  if (max_matches < 1 || !_fleet.channelMatches(hash[0])) return 0;
  channels[0].hash[0] = _fleet.channelHash();
  memcpy(channels[0].secret, _fleet.channelSecret(), PUB_KEY_SIZE);
  return 1;
}

void MyMesh::onGroupDataRecv(mesh::Packet* packet, uint8_t type, const mesh::GroupChannel& channel, uint8_t* data, size_t len) {
  // only fleet jobs: GRP_DATA of our data type on the fleet channel (our own acks are GRP_TXT)
  if (type != PAYLOAD_TYPE_GRP_DATA || !_fleet.channelMatches(channel.hash[0]) || len < 3) return;
  uint16_t data_type = (uint16_t)data[0] | ((uint16_t)data[1] << 8);
  size_t blob_len = data[2];
  if (data_type != FLEET_DATA_TYPE || 3 + blob_len > len) return;
  _fleet.onJob(&data[3], blob_len, packet->path, (uint8_t)packet->path_len,
               getRTCClock()->getCurrentTime(), millis());
}

bool MyMesh::fleetVerify(const uint8_t* pub, const uint8_t* sig, const uint8_t* msg, size_t len) {
  mesh::Identity id(pub);
  return id.verify(sig, msg, (int)len);
}

void MyMesh::fleetExec(char* cmd, char* reply) {
  // a non-zero sender timestamp: the command is treated like a remote admin's,
  // never like the serial console (no erase, prv.key, log dump, ...)
  uint32_t ts = getRTCClock()->getCurrentTime();
  handleCommand(ts ? ts : 1, cmd, reply);
}

bool MyMesh::fleetAckAllowed() {
  // no acks of our own while the duty-cycle gate or the battery gate holds back traffic
  if (_prefs.bat_gate_enabled && bat_gate.isSuspended()) return false;
  return dc_gate_level == 0;
}

void MyMesh::fleetSendAck(const char* line, const uint8_t* path, uint8_t path_len) {
  mesh::GroupChannel ch;
  ch.hash[0] = _fleet.channelHash();
  memcpy(ch.secret, _fleet.channelSecret(), PUB_KEY_SIZE);

  uint8_t data[5 + 32 + 2 + FLEET_ACK_MAX + 1];
  uint32_t ts = getRTCClock()->getCurrentTimeUnique();
  memcpy(data, &ts, 4);
  data[4] = 0;   // TXT_TYPE_PLAIN, attempt 0
  int n = snprintf((char*)&data[5], sizeof(data) - 5, "%s: %s", _prefs.node_name, line);
  if (n < 0) return;
  size_t len = 5 + std::min((size_t)n, sizeof(data) - 6);

  mesh::Packet* pkt = createGroupDatagram(PAYLOAD_TYPE_GRP_TXT, ch, data, len);
  if (pkt == NULL) return;
  if ((path_len & 63) == 0) {
    sendZeroHop(pkt);
  } else {
    sendDirect(pkt, path, path_len);
  }
}

void MyMesh::fleetAckTag(const uint8_t* signer_pub, const uint8_t* msg, size_t len, uint8_t tag[FLEET_ACK_TAG_LEN]) {
  uint8_t secret[PUB_KEY_SIZE];
  self_id.calcSharedSecret(secret, signer_pub);
  SHA256 sha;
  sha.resetHMAC(secret, PUB_KEY_SIZE);
  sha.update(msg, len);
  sha.finalizeHMAC(secret, PUB_KEY_SIZE, tag, FLEET_ACK_TAG_LEN);
  memset(secret, 0, sizeof(secret));
}

void MyMesh::fleetSha256(uint8_t* out, size_t out_len, const uint8_t* data, size_t len) {
  mesh::Utils::sha256(out, out_len, data, (int)len);
}

uint32_t MyMesh::fleetRandom(uint32_t max) {
  return max ? getRNG()->nextInt(0, max) : 0;
}
#endif  // WITH_FLEET
