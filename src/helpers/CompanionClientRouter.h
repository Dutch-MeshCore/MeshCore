#pragma once

#include <string.h>
#include "CompanionClientRef.h"
#include "CompanionConnectionCounter.h"
#include "CompanionFrameRules.h"
#include "MultiSerialInterface.h"

// Lets several apps use one companion: knows which client a command came from, and
// gives every frame to who companionFrameTo() says. Used from the main loop only.
//
// The companion takes a command with poll() and handles it between begin() and end().
// It keeps writing its frames with writeFrame(), without knowing who they are for.
class CompanionClientRouter : public MultiSerialInterface {
public:
  static const int MAX_CLIENTS = MAX_INTERFACES;   // client number = order of addInterface()
  static const uint8_t ALL = 0xFF;                 // mask of clients: bit n = client n
  static_assert(MAX_CLIENTS <= 8, "a client mask has 8 bits");

  bool addInterface(InterfaceType type, BaseSerialInterface* iface) {
    if (_count >= MAX_CLIENTS || !MultiSerialInterface::addInterface(type, iface)) return false;
    _types[_count] = type;
    _ifaces[_count++] = iface;
    return true;
  }
  bool removeInterface(BaseSerialInterface* iface) = delete;   // would shift the client numbers

  // Reads one frame at most, starting after the client served last, and sees who came and went.
  // Returns the client, or -1 if there is no frame. The client can be gone already.
  int poll(uint8_t* dest, size_t& len) {
    len = 0;
    _answer_to = 0;
    _tickle_to = ALL;
    for (int i = 0; i < _count; i++) _conns[i].update(isUp(i));
    if (!isEnabled()) return -1;

    for (int n = 1; n <= _count; n++) {
      int i = (_last_served + n) % _count;
      if (!_ifaces[i]->isEnabled()) continue;
      size_t got = _ifaces[i]->checkRecvFrame(dest);
      _conns[i].update(isUp(i));
      if (got > 0) {
        _last_served = i;
        len = got;
        return i;
      }
    }
    return -1;
  }

  // Connection 0 means not connected, or not seen by poll() yet.
  CompanionClientRef client(int i) const {
    CompanionClientRef ref = { i, isClient(i) ? _conns[i].id(isUp(i)) : 0 };
    return ref;
  }

  bool canTake(int i) const { return client(i).conn != 0 && !_ifaces[i]->isWriteBusy(); }

  // Around one command (len = its length) or one step of a contact list (len = 0).
  void begin(int i, size_t len) {
    _asker.target = i;
    _asker.conn = seenConn(i);
    _held_len = len;
    _in_command = true;
    _reply = 255;
    _sent_tag = 0;
    _failed = false;
  }
  void end() {
    _in_command = false;
    _held_len = 0;
  }

  // What the client uses whose command runs now, NONE outside a command.
  InterfaceType askerType() const {
    return _in_command && isClient(_asker.target) ? _types[_asker.target] : InterfaceType::NONE;
  }

  // About the last command, valid until the next begin().
  uint8_t reply() const { return _reply; }        // code of the reply, 255 = none
  uint32_t sentTag() const { return _sent_tag; }  // tag in a SENT reply, else 0
  bool failed() const { return _failed; }         // a reply did not reach the asker

  // Client i sent the message (AckOwner) or trace (TraceOwner) with this tag. Keeps the last 16.
  void own(FrameTo kind, uint32_t tag, int i) {
    if (!isClient(i) || (kind != FrameTo::AckOwner && kind != FrameTo::TraceOwner)) return;
    _owned[_next_owned].tag = tag;
    _owned[_next_owned].kind = kind;
    _owned[_next_owned].client = i;
    _next_owned = (_next_owned + 1) % MAX_OWNED;
  }

  // Who gets the next frame of kind Answer, and of kind Reader. Counts for one frame, and only until
  // the next poll(). Without it an answer goes to nobody, and "message waiting" to everybody.
  void answerTo(uint8_t mask) { _answer_to = mask; }
  void tickleTo(uint8_t mask) { _tickle_to = mask; }

  // Returns len if there was a connected client in the mask and each of them took the frame.
  size_t writeTo(uint8_t mask, const uint8_t* src, size_t len) {
    if (len == 0) return 0;
    bool any = false, all = true;
    for (int i = 0; i < _count; i++) {
      if (!(mask & (1 << i)) || seenConn(i) == 0) continue;
      any = true;
      if (_ifaces[i]->writeFrame(src, len) != len) all = false;
    }
    return any && all ? len : 0;
  }

  size_t writeFrame(const uint8_t src[], size_t len) override {
    if (len == 0) return 0;
    switch (companionFrameTo(src[0], _in_command)) {
      case FrameTo::Asker:      return writeReply(src, len);
      case FrameTo::Answer:     return writeTo(take(_answer_to, 0), src, len);
      case FrameTo::Reader:     return writeTo(take(_tickle_to, ALL), src, len);
      case FrameTo::AckOwner:   return writeTo(ownersOf(FrameTo::AckOwner, src, len, 1), src, len);
      case FrameTo::TraceOwner: return writeTo(ownersOf(FrameTo::TraceOwner, src, len, 4), src, len);
      case FrameTo::Everybody:  return writeTo(ALL, src, len);
      case FrameTo::Nobody:     break;
    }
    return 0;
  }

  // The command that poll() already read, once. Other frames come in through poll() only.
  size_t checkRecvFrame(uint8_t dest[]) override {
    size_t len = _held_len;
    _held_len = 0;
    return len;
  }

  bool isWriteBusy() const override {
    if (!_in_command) return MultiSerialInterface::isWriteBusy();
    return isClient(_asker.target) && _ifaces[_asker.target]->isWriteBusy();
  }

private:
  static const int MAX_OWNED = 16;

  struct Owned {
    uint32_t tag;
    FrameTo kind;   // AckOwner or TraceOwner, else the entry is free
    uint8_t client;
  };

  BaseSerialInterface* _ifaces[MAX_CLIENTS] = {};
  InterfaceType _types[MAX_CLIENTS] = {};
  CompanionConnectionCounter _conns[MAX_CLIENTS];
  int _count = 0;
  int _last_served = -1;

  CompanionClientRef _asker = { -1, 0 };
  size_t _held_len = 0;
  bool _in_command = false;
  bool _failed = false;
  uint8_t _reply = 255;
  uint32_t _sent_tag = 0;

  Owned _owned[MAX_OWNED] = {};
  int _next_owned = 0;
  uint8_t _answer_to = 0;
  uint8_t _tickle_to = ALL;

  bool isClient(int i) const { return i >= 0 && i < _count; }

  // A disabled interface can still say that it is connected.
  bool isUp(int i) const { return isEnabled() && _ifaces[i]->isEnabled() && _ifaces[i]->isConnected(); }

  // The connection now, 0 = none. Notes a client that left, so the next one gets another id.
  uint32_t seenConn(int i) {
    if (!isClient(i)) return 0;
    bool up = isUp(i);
    if (!up) _conns[i].update(false);
    return _conns[i].id(up);
  }

  size_t writeReply(const uint8_t* src, size_t len) {
    _reply = src[0];
    _sent_tag = 0;
    if (src[0] == 6 && len >= 6) memcpy(&_sent_tag, &src[2], 4);

    uint32_t now = seenConn(_asker.target);
    if (now == 0 || now != _asker.conn || _ifaces[_asker.target]->writeFrame(src, len) != len) {
      _failed = true;
      return 0;
    }
    return len;
  }

  // Everybody if the sender is not known.
  uint8_t ownersOf(FrameTo kind, const uint8_t* src, size_t len, size_t tag_at) const {
    if (len < tag_at + 4) return ALL;
    uint32_t tag;
    memcpy(&tag, &src[tag_at], 4);
    uint8_t mask = 0;
    for (int n = 0; n < MAX_OWNED; n++) {
      if (_owned[n].kind == kind && _owned[n].tag == tag) mask |= 1 << _owned[n].client;
    }
    return mask ? mask : ALL;
  }

  static uint8_t take(uint8_t& mask, uint8_t next) {
    uint8_t now = mask;
    mask = next;
    return now;
  }
};
