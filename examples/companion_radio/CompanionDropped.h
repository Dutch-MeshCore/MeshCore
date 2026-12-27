#pragma once

#include <stdint.h>
#include <helpers/CompanionClientRef.h>

// Questions that lost their place in a table while their answer may still come. An answer that could
// be for one of them is not given to another client. A door is the target of a client: the connections
// that follow each other there. `key` is what the answer repeats, 0 = nothing.
template <int N = 16>
class CompanionDropped {
public:
  static const uint32_t MAX_AGE = 2 * 60 * 1000UL;

  // `at`: when the question was asked
  void add(const CompanionClientRef& who, uint32_t node, uint32_t key, uint32_t at, uint32_t now) {
    expire(now);
    if (_count == N) {   // no room: the oldest counts for every node from now on
      if (_rest_used && !sameClient(_rest.who, _entries[0].who)) {
        _rest.who = { _rest.who.target == _entries[0].who.target ? _rest.who.target : -1, 0 };
      }
      if (!_rest_used) _rest = _entries[0];
      if ((uint32_t)(now - _entries[0].at) < (uint32_t)(now - _rest.at)) _rest.at = _entries[0].at;
      _rest_used = true;
      removeAt(0);
    }
    _entries[_count++] = { who, node, key, at };
  }

  // Can an answer from `node` be for a dropped question of another connection than `who`?
  // With by_key only if that question had this key.
  bool other(const CompanionClientRef& who, uint32_t node, uint32_t key, bool by_key, uint32_t now) {
    expire(now);
    if (_rest_used && !sameClient(_rest.who, who)) return true;
    for (int i = 0; i < _count; i++) {
      const Entry& e = _entries[i];
      if (e.node == node && !sameClient(e.who, who) && (!by_key || e.key == key)) return true;
    }
    return false;
  }

  // The same for a dropped question of another door.
  bool otherDoor(const CompanionClientRef& who, uint32_t node, uint32_t key, bool by_key, uint32_t now) {
    expire(now);
    if (_rest_used && _rest.who.target != who.target) return true;
    for (int i = 0; i < _count; i++) {
      const Entry& e = _entries[i];
      if (e.node == node && e.who.target != who.target && (!by_key || e.key == key)) return true;
    }
    return false;
  }

  // Is this the key of a dropped question of another connection? For keys that are never used twice.
  bool isOthersKey(const CompanionClientRef& who, uint32_t node, uint32_t key) const {
    for (int i = 0; i < _count; i++) {
      if (_entries[i].node == node && _entries[i].key == key && !sameClient(_entries[i].who, who)) return true;
    }
    return false;
  }

  // Can an answer from `node` be for a dropped question?
  bool isAsked(uint32_t node, uint32_t now) {
    expire(now);
    if (_rest_used) return true;
    for (int i = 0; i < _count; i++) {
      if (_entries[i].node == node) return true;
    }
    return false;
  }

  // Who asked the dropped question with this key? False if nobody, or more than one client.
  bool asker(uint32_t node, uint32_t key, uint32_t now, CompanionClientRef& who) {
    expire(now);
    bool found = false;
    for (int i = 0; i < _count; i++) {
      if (_entries[i].node != node || _entries[i].key != key) continue;
      if (found && !sameClient(who, _entries[i].who)) return false;
      who = _entries[i].who;
      found = true;
    }
    return found;
  }

  // Is this surely the key of a dropped question?
  bool isKey(uint32_t node, uint32_t key, uint32_t now) {
    expire(now);
    for (int i = 0; i < _count; i++) {
      if (_entries[i].node == node && _entries[i].key == key) return true;
    }
    return false;
  }

  // Can an answer from `node` be for a dropped question of this door?
  bool ownDoor(const CompanionClientRef& who, uint32_t node) const {
    if (_rest_used && (_rest.who.target == -1 || _rest.who.target == who.target)) return true;
    for (int i = 0; i < _count; i++) {
      if (_entries[i].node == node && _entries[i].who.target == who.target) return true;
    }
    return false;
  }
  // Can an answer from `node` with this key be for a dropped question of `who` itself?
  bool own(const CompanionClientRef& who, uint32_t node, uint32_t key) const {
    if (_rest_used && (_rest.who.conn == 0 || sameClient(_rest.who, who))) return true;
    for (int i = 0; i < _count; i++) {
      if (_entries[i].node == node && _entries[i].key == key && sameClient(_entries[i].who, who)) return true;
    }
    return false;
  }

private:
  struct Entry { CompanionClientRef who; uint32_t node, key, at; };
  Entry _entries[N];
  Entry _rest = {};
  int _count = 0;
  bool _rest_used = false;

  static bool old(const Entry& e, uint32_t now) { return (uint32_t)(now - e.at) > MAX_AGE; }

  void removeAt(int idx) {
    _count--;
    for (int i = idx; i < _count; i++) _entries[i] = _entries[i + 1];
  }

  void expire(uint32_t now) {
    if (_rest_used && old(_rest, now)) _rest_used = false;
    for (int i = _count - 1; i >= 0; i--) {
      if (old(_entries[i], now)) removeAt(i);
    }
  }
};
