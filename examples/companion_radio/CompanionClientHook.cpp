// DMC: two apps on one companion, the MyMesh side. Who gets what is decided in CompanionClients.h;
// this file only connects it to the fields and functions of MyMesh.

#include "MyMesh.h"

#ifdef DMC_COMPANION_CLIENTS

// main.cpp gives startInterface() its CompanionInterfaces.
static CompanionClientRouter& routerOf(BaseSerialInterface* serial) {
  return *static_cast<CompanionClientRouter*>(serial);
}

struct MyMesh::DmcClientHost {
  MyMesh& mesh;

  void load(const CompanionClientState& s) {
    mesh.clearPendingReqs();
    mesh.app_target_ver = s.app_ver;
    mesh._iter = ContactsIterator(MAX_ANON_CONTACTS + s.list_steps);   // as startContactsIterator()
    mesh._iter_started = s.listing;
    mesh._iter_filter_since = s.list_since;
    mesh._most_recent_lastmod = s.list_lastmod;
    mesh.sign_data = s.sign_data;
    mesh.sign_data_len = s.sign_len;
    memcpy(mesh.send_scope.key, s.scope, sizeof(mesh.send_scope.key));
    mesh.send_unscoped = s.unscoped;
    mesh.send_path_hash = s.path_hash;
    mesh.rx_log_wants = s.rx_log;
  }

  void store(CompanionClientState& s) {
    s.app_ver = mesh.app_target_ver;
    s.listing = mesh._iter_started;
    s.list_since = mesh._iter_filter_since;
    s.list_lastmod = mesh._most_recent_lastmod;
    s.sign_data = mesh.sign_data;
    s.sign_len = mesh.sign_data_len;
    memcpy(s.scope, mesh.send_scope.key, sizeof(s.scope));
    s.unscoped = mesh.send_unscoped;
    s.path_hash = mesh.send_path_hash;
    s.rx_log = mesh.rx_log_wants;
  }

  void run() { mesh.checkSerialInterface(); }
  void refuse() { mesh.writeErrFrame(2); }   // ERR_CODE_NOT_FOUND

  void unread(int count) {
    if (count == mesh.offline_queue_len) return;
    mesh.offline_queue_len = count;
    if (mesh._listener) mesh._listener->onQueueSizeChanged(count);
  }

  bool contactKnown(const uint8_t* key) { return mesh.lookupContactByPubKey(key, PUB_KEY_SIZE) != NULL; }

  uint8_t typeOf(const uint8_t* prefix) {
    ContactInfo* contact = mesh.lookupContactByPubKey(prefix, 6);
    return contact ? contact->type : ADV_TYPE_NONE;
  }
  bool isRepeater(const uint8_t* prefix) { return typeOf(prefix) == ADV_TYPE_REPEATER; }
  bool isServer(const uint8_t* prefix) {
    uint8_t type = typeOf(prefix);
    return type == ADV_TYPE_REPEATER || type == ADV_TYPE_ROOM || type == ADV_TYPE_SENSOR;
  }

  bool channelKey(int slot, uint8_t* key) {
    ChannelDetails channel;
    if (!mesh.getChannel(slot, channel)) return false;
    static_assert(sizeof(channel.channel.secret) == 32, "the size that CompanionClients expects");
    memcpy(key, channel.channel.secret, 32);
    return true;
  }
};

bool MyMesh::dmcServeClients() {
  DmcClientHost host = { *this };
  return _clients.serve(routerOf(_serial), host, cmd_frame, millis());
}

bool MyMesh::dmcStoreMessage(const uint8_t frame[], int len) {
  DmcClientHost host = { *this };
  _clients.storeMessage(routerOf(_serial), host, frame, len, millis());
  offline_queue_len = _clients.unread();   // the caller tells the display
  return true;
}

int MyMesh::dmcTakeMessage(uint8_t frame[]) {
  return _clients.takeMessage(frame, app_target_ver);
}

void MyMesh::dmcMatchResponse(const ContactInfo& contact, uint32_t tag, uint8_t len) {
  CompanionPending pending = _clients.answer(routerOf(_serial), contact.id.pub_key, tag, len, millis());
  pending_login = pending.login;
  pending_status = pending.status;
  pending_telemetry = pending.telemetry;
  pending_req = pending.req;
}

void MyMesh::dmcMatchDiscovery(uint8_t type, const uint8_t* extra, uint8_t len) {
  if (type != PAYLOAD_TYPE_RESPONSE || len <= 4) return;
  uint32_t tag;
  memcpy(&tag, extra, 4);
  pending_discovery = _clients.discovery(routerOf(_serial), tag) ? tag : ~tag;
}

// Command 61, 1, size: bytes per hop in what this connection floods. Only in RAM.
bool MyMesh::dmcSetPathHash(size_t len) {
  if (len < 3 || cmd_frame[0] != 61 || cmd_frame[1] != 1) return false;   // CMD_SET_PATH_HASH_MODE
  if (companionPathHash(cmd_frame[2], send_path_hash)) writeOKFrame();
  else writeErrFrame(6);   // ERR_CODE_ILLEGAL_ARG
  return true;
}

#endif
