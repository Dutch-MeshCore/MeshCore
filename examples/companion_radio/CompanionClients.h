#pragma once

// DMC: two apps on one companion, for instance one over Bluetooth and one over TCP. Each gets every
// message, and only its own replies. MyMesh keeps its code for one app: before a command runs, the
// state of that client is put in the fields of MyMesh, and afterwards it is taken out again.
//
// On for ESP32 builds with two or more links. Other builds include nothing of it.
#if !defined(DMC_COMPANION_CLIENTS) && defined(ESP32)
  #if defined(BLE_PIN_CODE) + defined(ENABLE_WIFI_INTERFACE) + defined(ENABLE_USB_INTERFACE) + defined(ETHERNET_ENABLED) >= 2
    #define DMC_COMPANION_CLIENTS
  #endif
#endif
#if !defined(DMC_COMPANION_CLIENTS) && defined(DMC_COMPANION_WEB)   // a browser is a client too
  #define DMC_COMPANION_CLIENTS
#endif

#ifndef DMC_COMPANION_CLIENTS

class MultiSerialInterface;
typedef MultiSerialInterface CompanionInterfaces;

#else

#include <stdlib.h>
#include <string.h>
#include <helpers/CompanionClientRouter.h>
#include "CompanionCliAskers.h"
#include "CompanionHistory.h"
#include "CompanionRequests.h"
#include "CompanionSideEffects.h"

typedef CompanionClientRouter CompanionInterfaces;

// The fields of MyMesh that belong to one client.
struct CompanionClientState {
  uint8_t app_ver;
  bool listing;            // its contact list is running
  int list_steps;          // contacts of the list that were handled
  uint32_t list_since;
  uint32_t list_lastmod;
  uint8_t* sign_data;      // from malloc()
  uint32_t sign_len;
  uint8_t scope[16];
  bool unscoped;
  uint8_t path_hash;       // bytes per hop in floods, 0 = as the radio is set
  uint8_t rx_log;          // what it asked with CompanionRxLog
};

// The size in command 61, 1: 0, 1 or 2 for 1, 2 or 3 bytes, 255 for the setting of the radio.
inline bool companionPathHash(uint8_t size, uint8_t& bytes) {
  if (size > 2 && size != 255) return false;
  bytes = size == 255 ? 0 : size + 1;
  return true;
}

// What onContactResponse() compares an answer with.
struct CompanionPending {
  uint32_t login, status, telemetry, req;
};

// Who gets what, and in which order. `Host` is the companion:
//   void load(const CompanionClientState&)   put these in the fields, and no pending request
//   void store(CompanionClientState&)        take them out again, all but list_steps
//   void run()                               checkSerialInterface(), for the client that is loaded
//   void refuse()                            write the error "not found"
//   void unread(int)                         number of messages for the display
//   bool contactKnown(const uint8_t* key)    whole key
//   bool isRepeater(const uint8_t* prefix)   6 bytes of the key
//   bool isServer(const uint8_t* prefix)     repeater, room server or sensor
//   bool channelKey(int slot, uint8_t* key)  32 bytes, false if there is no such slot
template <class Frame, int SIZE>
class CompanionClients {
public:
  static const int CLIENTS = CompanionClientRouter::MAX_CLIENTS;
  static const uint32_t LIST_GIVE_UP = 5000;   // millis in which no frame of a contact list was taken

  explicit CompanionClients(Frame* frames) : _history(frames) {
    memset(_states, 0, sizeof(_states));
    memset(&_idle, 0, sizeof(_idle));
    _idle.app_ver = 0xFF;   // messages are stored in the newest format
  }

  // One command or one step of a contact list. False inside run(): the companion does the rest itself.
  template <class Host>
  bool serve(CompanionClientRouter& router, Host& host, uint8_t* frame, uint32_t now) {
    if (_current >= 0) return false;

    size_t len;
    int i = router.poll(frame, len);
    seeConnections(router, host);
    if (i < 0) i = nextList(router);
    if (i >= 0) {
      _current = i;
      if (len > 0) command(router, host, i, frame, len, now);
      else listStep(router, host, i, now);
      _current = -1;
    }
    host.load(_idle);
    return true;
  }

  // For addToOfflineQueue(). The next "message waiting" goes to who can read this one.
  template <class Host>
  void storeMessage(CompanionClientRouter& router, Host& host, const uint8_t* frame, int len, uint32_t now) {
    uint8_t readers = CompanionClientRouter::ALL;
    int only = -1;
    int node = consoleAnswerAt(host, frame, len, now);
    if (node >= 0) {
      char start[4];
      copyStart(start, &frame[node + 12], len - node - 12);
      CompanionClientRef who = _askers.owner(&frame[node], start, now);
      only = who.target;
      readers = connectionMask(router, who);
      // From a person it can also be no answer at all. A client that is alone misses none of those.
      int alone = onlyClient(router);
      if (alone >= 0 && !host.isServer(&frame[node])) {
        only = alone;
        readers = 1 << alone;
      }
    }
    if (readers) _history.add(frame, len, only);
    router.tickleTo(readers);
  }

  // For getFromOfflineQueue(): the next message of the client whose command runs, 0 = none.
  int takeMessage(uint8_t* frame, uint8_t app_ver) {
    return companionMessageForVersion(frame, _history.take(_current, frame), app_ver);
  }

  int unread() const { return _history.unread(); }

  // Bit n = client n asked CompanionRxLog for `what`, on the connection that it has now.
  uint8_t rxLogClients(const CompanionClientRouter& router, uint8_t what) const {
    uint8_t mask = 0;
    for (int i = 0; i < CLIENTS; i++) {
      if ((_states[i].rx_log & what) && _conns[i] != 0 && router.client(i).conn == _conns[i]) mask |= 1 << i;
    }
    return mask;
  }

  // Before onContactResponse() handles an answer of `len` bytes, the tag included.
  CompanionPending answer(CompanionClientRouter& router, const uint8_t* key, uint32_t tag, size_t len, uint32_t now) {
    uint32_t node = nodeOf(key);
    auto m = _requests.response(node, tag, len > 4, now);

    // A binary answer can hold anything, so it is for the connection that asked, also if it may only
    // look like a status. The rest is for its door.
    uint8_t mask = 0;
    for (int n = 0; n < m.count; n++) {
      bool door = (m.kind != RequestKind::Binary && !m.maybe_binary) || m.push;
      mask |= door ? 1 << m.who[n].target : connectionMask(router, m.who[n]);
    }
    router.answerTo(mask);

    CompanionPending p = { 0, 0, ~tag, ~tag };   // no match: for the screen of the radio, if it asked
    if (m.kind == RequestKind::Login) p.login = node;
    if (m.kind == RequestKind::Status) p.status = node;
    if (m.kind == RequestKind::Telemetry) p.telemetry = tag;
    if (m.kind == RequestKind::Binary && !m.push) p.req = tag;
    return p;
  }

  // Before onContactPathRecv() handles an answer: does it belong to a path discovery?
  bool discovery(CompanionClientRouter& router, uint32_t tag) {
    CompanionClientRef who;
    bool found = _requests.discovery(tag, who);
    router.answerTo(found ? 1 << who.target : 0);
    return found;
  }

private:
  CompanionClientState _states[CLIENTS];
  CompanionClientState _idle;       // between commands
  uint32_t _conns[CLIENTS] = {};    // the connections that _states belongs to
  uint32_t _list_at[CLIENTS] = {};  // when a frame of the contact list was taken last
  int _last_list = 0;
  int _current = -1;                // the client that is served now

  CompanionHistory<Frame, SIZE> _history;
  CompanionRequests<CLIENTS> _requests;
  CompanionCliAskers<> _askers;
  CompanionChannelGuard<CLIENTS, 256> _guard;

  static uint32_t nodeOf(const uint8_t* key) { uint32_t v; memcpy(&v, key, 4); return v; }

  static uint8_t connectionMask(const CompanionClientRouter& router, const CompanionClientRef& who) {
    return who.conn != 0 && sameClient(router.client(who.target), who) ? 1 << who.target : 0;
  }

  // The one client that is connected, -1 = none or more than one.
  static int onlyClient(const CompanionClientRouter& router) {
    int found = -1;
    for (int i = 0; i < CLIENTS; i++) {
      if (router.client(i).conn == 0) continue;
      if (found >= 0) return -1;
      found = i;
    }
    return found;
  }

  // The first characters of a text that does not end with a zero.
  static void copyStart(char out[4], const uint8_t* text, int len) {
    memset(out, 0, 4);
    for (int i = 0; i < 3 && i < len; i++) out[i] = (char)text[i];
  }

  // Where the node is in a message that answers a console command, -1 = another message.
  // Older repeaters answer with plain text. From other nodes that is an ordinary message. A person's
  // radio sends an answer in the same form as a command of its app, so there it counts who asked.
  template <class Host>
  int consoleAnswerAt(Host& host, const uint8_t* frame, int len, uint32_t now) {
    int node = frame[0] == 16 ? 4 : 1;
    if ((frame[0] != 16 && frame[0] != 7) || len < node + 12) return -1;
    const uint8_t* key = &frame[node];
    bool answer = false;
    if (key[7] == 0) answer = host.isRepeater(key);
    if (key[7] == 1) answer = host.isServer(key) || _askers.isAsked(key, now);
    return answer ? node : -1;
  }

  // Nothing of a connection may reach the next one.
  void forget(int i) {
    CompanionClientState& s = _states[i];
    s.listing = false;
    free(s.sign_data);
    s.sign_data = nullptr;
    s.sign_len = 0;
    s.path_hash = 0;
    s.rx_log = 0;
    _history.forgetPrivate(i);
    _guard.forget(i);
  }

  template <class Host>
  void seeConnections(const CompanionClientRouter& router, Host& host) {
    for (int i = 0; i < CLIENTS; i++) {
      uint32_t conn = router.client(i).conn;
      if (conn == _conns[i]) continue;
      _conns[i] = conn;
      forget(i);
      host.unread(_history.unread());
    }
  }

  int nextList(const CompanionClientRouter& router) {
    for (int n = 1; n <= CLIENTS; n++) {
      int i = (_last_list + n) % CLIENTS;
      if (_states[i].listing && router.canTake(i)) return _last_list = i;
    }
    return -1;
  }

  template <class Host>
  void listStep(CompanionClientRouter& router, Host& host, int i, uint32_t now) {
    CompanionClientState& s = _states[i];
    host.load(s);
    router.begin(i, 0);
    host.run();
    router.end();
    if (router.failed()) {   // the state stays as it was, so the same contact comes again
      if ((uint32_t)(now - _list_at[i]) > LIST_GIVE_UP) s.listing = false;
      return;
    }
    host.store(s);
    s.list_steps++;
    _list_at[i] = now;
  }

  template <class Host>
  void command(CompanionClientRouter& router, Host& host, int i, uint8_t* frame, size_t len, uint32_t now) {
    const CompanionClientRef who = router.client(i);
    CompanionClientState& s = _states[i];

    // This connection goes on, so the message it was given before has arrived.
    _history.taken(i, true);
    host.unread(_history.unread());

    // What is needed afterwards: the companion may write in the frame.
    uint8_t cmd[42];   // up to and with the settings of a telemetry subscription
    memcpy(cmd, frame, sizeof(cmd));
    char start[4];
    size_t at = 13;    // text of command 2. The node skips spaces too
    while (at < len && frame[at] == ' ') at++;
    copyStart(start, &frame[at], (int)len - (int)at);
    const bool existed = cmd[0] == 9 && host.contactKnown(&cmd[1]);
    uint8_t old_key[32];
    const bool sets_channel = cmd[0] == 32 && host.channelKey(cmd[1], old_key);

    host.load(s);
    router.begin(i, len);
    if (_guard.stale(i, companionSendsToSlot(cmd, len))) host.refuse();
    else host.run();
    router.end();
    host.store(s);

    switch (router.reply()) {
      case 0:    // OK
        tellOthers(router, i, cmd, existed);
        if (sets_channel) channelSet(host, i, cmd[1], old_key);
        if (cmd[0] == 54) {   // the last scope that was set also counts between commands
          memcpy(_idle.scope, s.scope, sizeof(_idle.scope));
          _idle.unscoped = s.unscoped;
        }
        break;
      case 2:    // CONTACTS_START
        s.list_steps = 0;
        _list_at[i] = now;
        break;
      case 6:    // SENT
        note(router, host, who, cmd, len, start, now);
        break;
      case 18:   // CHANNEL_INFO
        _guard.known(i, cmd[1]);
        break;
    }
    if (cmd[0] == 10 && router.failed()) _history.taken(i, false);
    host.unread(_history.unread());
  }

  void tellOthers(CompanionClientRouter& router, int i, const uint8_t* cmd, bool existed) {
    uint8_t push[1 + PUB_KEY_SIZE];
    push[0] = companionPushForOthers(cmd[0], existed);
    if (push[0]) {
      memcpy(&push[1], &cmd[1], PUB_KEY_SIZE);
      router.writeTo(CompanionClientRouter::ALL & ~(1 << i), push, sizeof(push));
    }
    for (int c = 0; c < CLIENTS; c++) {
      if (c != i || cmd[0] == 15) _states[c].list_steps = companionListStepAfter(cmd[0], _states[c].list_steps);
    }
  }

  template <class Host>
  void channelSet(Host& host, int i, int slot, const uint8_t* old_key) {
    uint8_t key[32];
    if (host.channelKey(slot, key) && memcmp(key, old_key, sizeof(key)) != 0) {
      _guard.changed(slot, i);
      _history.forgetChannel(slot);
    } else {
      _guard.known(i, slot);
    }
  }

  // The command went out over the mesh, so an answer may come.
  template <class Host>
  void note(CompanionClientRouter& router, Host& host, const CompanionClientRef& who, const uint8_t* cmd,
            size_t len, const char* start, uint32_t now) {
    const CompanionCommand c = companionParseCommand(cmd, len);
    const uint32_t tag = router.sentTag();
    switch (c.kind) {
      case RequestKind::None:
        break;
      case RequestKind::Trace:
        router.own(FrameTo::TraceOwner, tag, who.target);
        break;
      case RequestKind::Message:
        router.own(FrameTo::AckOwner, tag, who.target);
        if (host.isRepeater(c.node)) _askers.note(who, c.node, start, now);   // it runs plain text as a command
        break;
      case RequestKind::RemoteCli:
        _askers.note(who, c.node, start, now);
        break;
      default:
        _requests.note(who, c.kind, nodeOf(c.node), tag, now);
        if (cmd[0] == 50) _requests.noteSubscription(who, cmd, len, now);
    }
  }
};

#endif
