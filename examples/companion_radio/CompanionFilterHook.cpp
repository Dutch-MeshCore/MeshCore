// DMC companion filter: the MyMesh side. Lives in its own file so the shared
// upstream MyMesh.{cpp,h} only carry one-line calls into it.

#include "MyMesh.h"

bool loadCompanionFilter(CompanionFilter& filter, DataStore& store) {
  FILESYSTEM* fs = store.getPrimaryFS();
  if (fs == nullptr) return true;
  const char* path = CFILTER_PREFS_FILE;
  if (!fs->exists(path)) path = CFILTER_NEW_FILE;   // the power failed between the two steps of a save
  if (!fs->exists(path)) return true;               // nothing saved yet: defaults (off)

  File file = store.openRead(fs, path);
  if (!file) return false;
  filter.prefs().reset();
  bool ok = filter.prefs().loadSerial(file);
  file.close();
  filter.prefs().sanitize();
  return ok;
}

bool saveCompanionFilter(CompanionFilter& filter, DataStore& store) {
  FILESYSTEM* fs = store.getPrimaryFS();
  if (fs == nullptr) return false;

#ifdef DMC_NO_FILTER_BIG_RULES
  const char* path = CFILTER_PREFS_FILE;
#else
  // Beside the old file, which goes only when the new one is complete: with many
  // rules this is several KB, and a power cut halfway would lose all of them.
  const char* path = CFILTER_NEW_FILE;
#endif
#if defined(NRF52_PLATFORM) || defined(STM32_PLATFORM)
  fs->remove(path);
  File file = fs->open(path, FILE_O_WRITE);
#elif defined(RP2040_PLATFORM)
  File file = fs->open(path, "w");
#else
  File file = fs->open(path, "w", true);
#endif
  if (!file) return false;
  bool ok = filter.prefs().saveSerial(file);
  file.close();
#ifndef DMC_NO_FILTER_BIG_RULES
  if (ok) {
    file = store.openRead(fs, path);
    ok = file && CompanionFilterPrefs::isWhole(file);
    if (file) file.close();
  }
  if (!ok) {
    fs->remove(path);
    return false;
  }
  fs->remove(CFILTER_PREFS_FILE);
  ok = fs->rename(path, CFILTER_PREFS_FILE);
#endif
  return ok;
}

// From filterRecvFloodPacket(): true drops the packet before the mesh handles
// it, so it is neither shown nor repeated.
bool MyMesh::dmcFilterFlood(mesh::Packet* packet) {
  _cfilter_hidden_set = false;
  if (!_cfilter.isEnabled()) return false;

  // Already in the mesh's duplicate table: a copy of something we sent (marked
  // seen when sent), or of something handled before and since pushed out of
  // the filter's own short memory. The mesh would only discard it, so it is not
  // judged or counted again. wasSeen() counts a duplicate, so it is asked only
  // where the mesh would ask it itself, and a seen copy is released here so
  // the mesh does not ask a second time: the table's count stays as it was.
  if (CompanionFilter::meshChecksSeen(packet, self_id.pub_key) && getTables()->wasSeen(packet)) {
    return true;
  }

  uint8_t hash[MAX_HASH_SIZE];
  packet->calculatePacketHash(hash);
  // A relayed copy of a packet already judged: the mesh's duplicate check
  // handles it (a dropped one was marked seen below).
  if (_cfilter.alreadyJudged(hash)) return false;

  CFilterVerdict verdict = _cfilter.checkPath(packet);

  // Group text is decrypted here with this node's own channel keys, the same
  // way Mesh::onRecvPacket() is about to. Only channels the user holds can be
  // read, so only those are filtered on content.
  if (verdict == CFilterVerdict::PASS && packet->getPayloadType() == PAYLOAD_TYPE_GRP_TXT &&
      _cfilter.wantsGroupText() && packet->payload_len > PATH_HASH_SIZE + CIPHER_MAC_SIZE) {
    mesh::GroupChannel channels[4];
    int num = searchChannelsByHash(packet->payload, channels, 4);
    for (int i = 0; i < num; i++) {
      uint8_t data[MAX_PACKET_PAYLOAD + 1];
      int len = mesh::Utils::MACThenDecrypt(channels[i].secret, data, &packet->payload[PATH_HASH_SIZE],
                                            packet->payload_len - PATH_HASH_SIZE);
      if (len > 0) {
        uint32_t channel;
        memcpy(&channel, channels[i].secret, sizeof(channel));
        verdict = _cfilter.checkGroupText(data, len, getRTCClock()->getCurrentTime(), millis(), (uint8_t)random(100),
                                          packet, channel);
        break;
      }
    }
  }

  verdict = _cfilter.enforced(verdict);
  if (verdict == CFilterVerdict::PASS) return false;

  if (verdict == CFilterVerdict::HIDE && _prefs.isRepeatEn()) {
    // A personal rule: still repeated for everyone else, only not shown here.
    memcpy(_cfilter_hidden, hash, sizeof(_cfilter_hidden));
    _cfilter_hidden_set = true;
    return false;
  }

  getTables()->markSeen(packet);   // later copies then die in the mesh's duplicate check
  return true;
}

// From onChannelMessageRecv(): true when this is the message dmcFilterFlood()
// let through only so it could be repeated.
bool MyMesh::dmcFilterHidden(const mesh::Packet* packet) {
  if (!_cfilter_hidden_set) return false;

  uint8_t hash[MAX_HASH_SIZE];
  packet->calculatePacketHash(hash);
  if (memcmp(hash, _cfilter_hidden, sizeof(_cfilter_hidden)) != 0) return false;
  _cfilter_hidden_set = false;
  return true;
}

// The mesh has checked the signature by now, and still repeats the advert when repeat is on:
// this only keeps it from the contacts and the app.
void MyMesh::onAdvertRecv(mesh::Packet* packet, const mesh::Identity& id, uint32_t timestamp, const uint8_t* app_data, size_t app_data_len) {
  bool imported = _cfilter_import && memcmp(_cfilter_import_key, id.pub_key, PUB_KEY_SIZE) == 0;
  if (imported) _cfilter_import = false;
  if (!imported && _cfilter.hidesAdvert(packet, id.pub_key, millis())) return;
  if (!imported) dmcClockAdvert(packet, id, timestamp);
  BaseChatMesh::onAdvertRecv(packet, id, timestamp, app_data, app_data_len);
}

// A contact the user adds from a link or QR code comes back in as if its advert was received.
// That one is asked for, so a key rule does not hide it. It is handled in a later step of the loop,
// after any other advert that waits, so the key is remembered.
bool MyMesh::importContact(const uint8_t src_buf[], uint8_t len) {
  if (!BaseChatMesh::importContact(src_buf, len)) return false;
  mesh::Packet advert;
  _cfilter_import = advert.readFrom(src_buf, len) && advert.payload_len >= PUB_KEY_SIZE;
  if (_cfilter_import) memcpy(_cfilter_import_key, advert.payload, PUB_KEY_SIZE);
  return true;
}

// From handleCommand(): `filter ...`.
bool MyMesh::dmcFilterCommand(const char* command, char* reply) {
  if (!CompanionFilter::isCommand(command)) return false;
  if (_cfilter.handleCommand(command, reply, getRTCClock()->getCurrentTime())) {
    saveCompanionFilter(_cfilter, *_store);
  }
  return true;
}
