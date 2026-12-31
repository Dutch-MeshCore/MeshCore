#pragma once

#define DMC_COMPANION_CLIENTS   // the native build has no interfaces of its own
#include <algorithm>
#include <functional>
#include <map>
#include <string>
#include <vector>
#include <helpers/CompanionClientRouter.h>

// Counts the memory for signing, also what CompanionClients.h frees.
inline int g_sign_buffers = 0;
inline void* newSignBuffer(size_t n) { g_sign_buffers++; return malloc(n); }
inline void freeSignBuffer(void* p) { if (p) g_sign_buffers--; free(p); }
#define free freeSignBuffer
#include "../../examples/companion_radio/CompanionClients.h"
#undef free
#include "../../examples/companion_radio/CompanionSamples.h"
#include "../../examples/companion_radio/CompanionRxLog.h"

// A small copy of the companion for the tests: the fields, checkSerialInterface() and the answers of
// examples/companion_radio/MyMesh.cpp, with the hooks at the same places. Without `layer` it is the
// companion as it was: one queue, and every frame to every app.

typedef std::string Bytes;

inline Bytes num(uint32_t v) { return Bytes((const char*)&v, 4); }
inline uint32_t numAt(const Bytes& f, size_t at) { uint32_t v = 0; if (f.size() >= at + 4) memcpy(&v, &f[at], 4); return v; }
inline Bytes keyOf(char node) { return Bytes(32, node); }

// A link with a send queue of 4 frames, that hands over one (or `burst`) per checkRecvFrame().
// With `gap` it is like Bluetooth: so many millis between two frames, and busy in between.
struct Link : public BaseSerialInterface {
  bool on = false, up = false, stuck = false;
  int session = 0;                 // counts the connections
  size_t room = 4, burst = 1;
  uint32_t gap = 0, last_write = 0;
  const uint32_t* now = nullptr;
  std::vector<Bytes> in, queue, got;
  std::function<void()> on_read;

  void connect() { up = true; session++; }
  void disconnect() { up = false; queue.clear(); }
  void enable() override { on = true; }
  void disable() override { on = false; }
  bool isEnabled() const override { return on; }
  bool isConnected() const override { return up; }
  bool isWriteBusy() const override { return gap && *now < last_write + gap; }
  size_t writeFrame(const uint8_t src[], size_t len) override {
    if (!up || queue.size() >= room) return 0;
    queue.push_back(Bytes((const char*)src, len));
    return len;
  }
  size_t checkRecvFrame(uint8_t dest[]) override {
    for (size_t n = 0; n < burst && up && !stuck && !queue.empty() && !isWriteBusy(); n++) {
      if (gap) last_write = *now;
      got.push_back(queue.front());
      queue.erase(queue.begin());
    }
    if (in.empty()) return 0;
    Bytes f = in.front();
    in.erase(in.begin());
    if (on_read) on_read();
    memcpy(dest, f.data(), f.size());
    return f.size();
  }
};

struct Companion {
  struct Frame {
    uint8_t len;
    uint8_t buf[MAX_FRAME_SIZE];
    bool isChannelMsg() const { return buf[0] == 8 || buf[0] == 17 || buf[0] == 27; }
  };
  static const int QUEUE = 256;

  const bool layer;
  CompanionClientRouter router;
  MultiSerialInterface plain;
  BaseSerialInterface* serial;
  uint32_t now = 1000, last_tag = 0, last_ack = 0xA0000000u, step = 5;
  std::function<void(const Bytes&, uint32_t)> on_sent;   // a command went out over the mesh

  // the fields of MyMesh
  uint32_t pending_login = 0, pending_status = 0, pending_telemetry = 0, pending_discovery = 0, pending_req = 0;
  size_t iter = 0;
  bool iter_started = false;
  uint32_t iter_since = 0, iter_lastmod = 0;
  uint8_t app_ver = 0;
  uint8_t* sign_data = nullptr;
  uint32_t sign_len = 0;
  uint8_t scope[16] = {};
  bool unscoped = false;
  uint8_t path_hash = 0;                  // bytes per hop, 0 = saved_path_hash
  uint8_t saved_path_hash = 1;
  uint8_t cmd[MAX_FRAME_SIZE + 1] = {};
  int queue_len = 0;
  Frame queue[QUEUE];
  CompanionClients<Frame, QUEUE> clients { queue };

  std::vector<char> contacts;             // the letter that fills the key
  std::map<char, bool> repeaters, servers;   // room servers and sensors
  char channels[4] = { 'P', 'Q', 'R', 'S' };
  bool screen_handles = false;
  std::vector<uint32_t> screen_got;       // tags of answers for the screen
  std::vector<int> shown;                 // unread counts given to the display
  CompanionSamples samples;
  CompanionRxLog rx_log;
  uint8_t rx_log_wants = 0;
  std::vector<int> hashes;                // path hash size of each command that went out

  explicit Companion(bool with_layer, std::vector<Link*> links) : layer(with_layer) {
    for (Link* l : links) {
      l->now = &now;
      if (layer) router.addInterface(InterfaceType::WiFi, l);
      else plain.addInterface(InterfaceType::WiFi, l);
    }
    serial = layer ? (BaseSerialInterface*)&router : &plain;
    serial->enable();
  }
  ~Companion() { freeSignBuffer(sign_data); }

  // Tags are clock seconds, used once each. The clock of every node is the same here.
  static uint32_t clock(uint32_t ms) { return 1700000000u + ms / 1000; }
  uint32_t newTag() { return last_tag = std::max(last_tag + 1, clock(now)); }

  // ---- what the layer asks of the companion
  void load(const CompanionClientState& s) {
    clearPending();
    app_ver = s.app_ver;
    iter = s.list_steps; iter_started = s.listing; iter_since = s.list_since; iter_lastmod = s.list_lastmod;
    sign_data = s.sign_data; sign_len = s.sign_len;
    memcpy(scope, s.scope, 16); unscoped = s.unscoped; path_hash = s.path_hash;
    rx_log_wants = s.rx_log;
  }
  void store(CompanionClientState& s) {
    s.app_ver = app_ver;
    s.listing = iter_started; s.list_since = iter_since; s.list_lastmod = iter_lastmod;
    s.sign_data = sign_data; s.sign_len = sign_len;
    memcpy(s.scope, scope, 16); s.unscoped = unscoped; s.path_hash = path_hash;
    s.rx_log = rx_log_wants;
  }
  void run() { checkSerialInterface(); }
  void refuse() { w(Bytes("\x01\x02")); }
  void unread(int n) { if (n != queue_len) { queue_len = n; shown.push_back(n); } }
  bool contactKnown(const uint8_t* key) { return find(key[0]) >= 0; }
  bool isRepeater(const uint8_t* prefix) { return repeaters[(char)prefix[0]]; }
  bool isServer(const uint8_t* prefix) { return isRepeater(prefix) || servers[(char)prefix[0]]; }
  bool channelKey(int slot, uint8_t* key) {
    if (slot < 0 || slot >= 4) return false;
    memset(key, channels[slot], 32);
    return true;
  }

  // ---- the main loop
  void loop() { now += step; checkSerialInterface(); }

  void checkSerialInterface() {
    if (layer && clients.serve(router, *this, cmd, now)) return;
    size_t len = serial->checkRecvFrame(cmd);
    if (len > 0) {
      handle(len);
    } else if (iter_started && !serial->isWriteBusy()) {
      if (iter < contacts.size()) {
        char c = contacts[iter++];
        if ((uint8_t)c > iter_since) w(Bytes("\x03") + keyOf(c));   // the letter stands for lastmod too
      } else {
        w(Bytes("\x04") + num(iter_lastmod));
        iter_started = false;
      }
    }
  }

  void w(const Bytes& f) { serial->writeFrame((const uint8_t*)f.data(), f.size()); }
  void clearPending() { pending_login = pending_status = pending_telemetry = pending_discovery = pending_req = 0; }
  int find(char c) const {
    for (size_t i = 0; i < contacts.size(); i++) if (contacts[i] == c) return (int)i;
    return -1;
  }
  int pathHashSize() const { return path_hash ? path_hash : saved_path_hash; }
  void sent(uint32_t tag, const Bytes& f) {
    hashes.push_back(pathHashSize());
    if (on_sent) on_sent(f, tag);
    w(Bytes("\x06\x00", 2) + num(tag) + Bytes(1, unscoped ? 1 : (char)scope[0]));
  }

  void handle(size_t len) {
    const Bytes f((const char*)cmd, len);
    const Bytes ok(1, '\0'), missing("\x01\x02");
    switch (cmd[0]) {
      case 1: rx_log_wants = 0; w("\x05"); break;
      case 22: app_ver = cmd[1]; w("\x0D"); break;
      case 23: w(Bytes(65, 14)); break;
      case 66: w(Bytes("\x1D") + f.substr(1)); break;
      case 4:
        if (iter_started) { w(Bytes("\x01\x04")); break; }
        iter_since = numAt(f, 1);
        w(Bytes("\x02") + num(contacts.size()));
        iter = 0; iter_started = true; iter_lastmod = 0;
        break;
      case 9:
        if (find(cmd[1]) < 0) contacts.push_back(cmd[1]);
        w(ok); break;
      case 13: w(find(cmd[1]) < 0 ? missing : ok); break;
      case 15: {
        int i = find(cmd[1]);
        if (i >= 0) contacts.erase(contacts.begin() + i);
        w(i < 0 ? missing : ok); break;
      }
      case 24: w(ok); break;
      case 10: {
        uint8_t out[MAX_FRAME_SIZE];
        int n = fromQueue(out);
        w(n > 0 ? Bytes((char*)out, n) : Bytes("\x0A"));
        if (n > 0) shown.push_back(queue_len);
        break;
      }
      case 31: w(cmd[1] < 4 ? Bytes("\x12") + Bytes(1, cmd[1]) + Bytes(32, 'n') + Bytes(16, channels[cmd[1]]) : missing); break;
      case 32: if (cmd[1] < 4) channels[cmd[1]] = cmd[34]; w(cmd[1] < 4 ? ok : missing); break;
      case 3: w(cmd[2] < 4 && channels[cmd[2]] == cmd[7] ? ok : Bytes("\x01\x63")); break;   // test only: 99 = wrong key
      case 33: freeSignBuffer(sign_data); sign_data = (uint8_t*)newSignBuffer(8192); sign_len = 0; w(Bytes("\x13")); break;
      case 34:
        if (!sign_data) { w(Bytes("\x01\x04")); break; }
        memcpy(&sign_data[sign_len], &cmd[1], len - 1); sign_len += len - 1;
        w(ok); break;
      case 35:
        if (!sign_data) { w(Bytes("\x01\x04")); break; }
        w(Bytes("\x14") + Bytes((char*)sign_data, sign_len));   // test only: the data in place of a signature
        freeSignBuffer(sign_data); sign_data = nullptr;
        break;
      case 54: memset(scope, cmd[2], 16); unscoped = cmd[1] == 1; w(ok); break;
      case 61:
        if (cmd[1] == 0 && cmd[2] < 3) { saved_path_hash = cmd[2] + 1; w(ok); }
        else w(cmd[1] == 1 && companionPathHash(cmd[2], path_hash) ? ok : Bytes("\x01\x06"));
        break;
      case 56: {
        uint8_t out[MAX_FRAME_SIZE];
        size_t n = samples.answer(cmd, len, now, out, sizeof(out));
        if (n == 0) n = CompanionRxLog::answer(cmd, len, rx_log_wants, now, true, out);
        w(n > 0 ? Bytes((char*)out, n) : Bytes("\x01\x06"));
        break;
      }
      case 2: sent(cmd[1] == 0 ? ++last_ack : 0, f); break;
      case 26: clearPending(); memcpy(&pending_login, &cmd[1], 4); sent(pending_login, f); break;
      case 27: clearPending(); memcpy(&pending_status, &cmd[1], 4); sent(newTag(), f); break;
      case 39: clearPending(); pending_telemetry = newTag(); sent(last_tag, f); break;
      case 50: clearPending(); pending_req = newTag(); sent(last_tag, f); break;
      case 52: clearPending(); pending_discovery = newTag(); sent(last_tag, f); break;
      case 36: sent(numAt(f, 1), f); break;
      default: w(Bytes("\x01\x01"));
    }
  }

  // ---- what comes in from the mesh
  void heard(const Bytes& raw) {   // dmcLogRx()
    uint8_t out[MAX_FRAME_SIZE + 1];
    rx_log.log(clients.rxLogClients(router, CompanionRxLog::LONG_PACKETS), clients.rxLogClients(router, CompanionRxLog::WITH_TIME),
      clients.rxLogClients(router, CompanionRxLog::WITH_FREQUENCY), now, -1500, 5, -90, (const uint8_t*)raw.data(), (int)raw.size(), out,
      [&](uint8_t mask, const uint8_t* f, size_t n) { return router.writeTo(mask, f, n) == n; });
  }
  void toQueue(const Bytes& f) {
    if (layer) {
      clients.storeMessage(router, *this, (const uint8_t*)f.data(), f.size(), now);
      queue_len = clients.unread();
      return;
    }
    queue[queue_len].len = f.size();
    memcpy(queue[queue_len++].buf, f.data(), f.size());
  }
  int fromQueue(uint8_t* out) {
    if (layer) return clients.takeMessage(out, app_ver);
    if (queue_len == 0) return 0;
    int n = queue[0].len;
    memcpy(out, queue[0].buf, n);
    queue_len--;
    for (int i = 0; i < queue_len; i++) queue[i] = queue[i + 1];
    return n;
  }
  void tickle() {
    if (serial->isConnected()) w(Bytes("\x83"));
    shown.push_back(queue_len);
  }
  void message(char from, char type, const Bytes& text) {
    toQueue((app_ver >= 3 ? Bytes("\x10\x20\0\0", 4) : Bytes("\x07")) + Bytes(6, from) + '\x01' + type + num(now) + text);
    tickle();
  }
  void channelMessage(int slot, const Bytes& text) {
    toQueue((app_ver >= 3 ? Bytes("\x11\x20\0\0", 4) : Bytes("\x08")) + Bytes(1, slot) + Bytes("\x01\0", 2) + num(now) + text);
    tickle();
  }
  void ack(uint32_t tag) { w(Bytes("\x82") + num(tag) + num(1)); }

  void response(char from, uint32_t tag, const Bytes& data) {
    uint32_t node;
    memcpy(&node, keyOf(from).data(), 4);
    if (layer) {
      CompanionPending p = clients.answer(router, (const uint8_t*)keyOf(from).data(), tag, 4 + data.size(), now);
      pending_login = p.login; pending_status = p.status; pending_telemetry = p.telemetry; pending_req = p.req;
    }
    const Bytes who = Bytes(1, '\0') + Bytes(6, from);
    if (pending_login && pending_login == node) {
      pending_login = 0;
      w(Bytes(data == "login" ? "\x85" : "\x86") + who);   // no bytes of the answer, but a few flags
    } else if (!data.empty() && pending_status && pending_status == node) {
      pending_status = 0;
      w(Bytes("\x87") + who + data);
    } else if (!data.empty() && tag == pending_telemetry) {
      pending_telemetry = 0;
      w(Bytes("\x8B") + who + data);
    } else if (!data.empty() && tag == pending_req) {
      pending_req = 0;
      w(Bytes("\x8C\0", 2) + num(tag) + data);
    } else if (screen_handles && !data.empty()) {
      screen_got.push_back(tag);
    } else {
      w(Bytes("\x8C\0", 2) + num(tag) + data);
    }
  }
  void path(char from, uint32_t tag, const Bytes& data) {
    if (layer) pending_discovery = clients.discovery(router, tag) ? tag : ~tag;
    if (tag == pending_discovery) {
      pending_discovery = 0;
      w(Bytes("\x8D\0", 2) + Bytes(6, from) + data);
      return;
    }
    w(Bytes("\x81") + keyOf(from));
    response(from, tag, data);
  }
};
