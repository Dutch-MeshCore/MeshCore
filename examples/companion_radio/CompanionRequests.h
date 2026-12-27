// Taken from Elektr0Vodka/meshcomod, commit d07ed8d7, MIT license
#pragma once

#include <stdint.h>
#include <helpers/CompanionClientRef.h>
#include <helpers/CompanionFrameRules.h>

// Who waits for which answer from the mesh: login, status, telemetry, binary and path discovery.
// A client (target of CompanionClientRef) has EACH requests at most, the oldest makes room.
// `node` is the first 4 bytes of the public key of the remote node, `now` a millisecond clock.
template <int CLIENTS, int EACH = 8>
class CompanionRequests {
public:
  // A login or status older than this loses its match by node to a newer one. It does not expire.
  static const uint32_t COMPANION_NODE_MATCH_MAX_AGE = 2 * 60 * 1000UL;

  struct Match {
    RequestKind kind;   // None = nobody waits. Binary also for a request that is not the client's newest
    int count;
    CompanionClientRef who[CLIENTS];
  };

  void note(const CompanionClientRef& who, RequestKind kind, uint32_t node, uint32_t tag, uint32_t now) {
    age(now);
    if (who.target < 0 || who.target >= CLIENTS) return;
    if (kind != RequestKind::Login && kind != RequestKind::Status && kind != RequestKind::Telemetry
        && kind != RequestKind::Binary && kind != RequestKind::PathDiscovery) return;

    Entry* e = &_entries[who.target][0];
    for (int i = 1; i < EACH && e->kind != RequestKind::None; i++) {
      Entry& other = _entries[who.target][i];
      if (other.kind == RequestKind::None || other.seq < e->seq) e = &other;
    }
    e->who = who;
    e->kind = kind;
    e->node = node;
    e->tag = tag;
    e->at = now;
    e->seq = ++_seq;
    e->old = false;
    e->tag_only = false;
    _newest[who.target] = e->seq;
  }

  // A login, status, telemetry or binary answer from `node`. Removes the requests it answers.
  Match response(uint32_t node, uint32_t tag, bool has_payload, uint32_t now) {
    age(now);
    Match m;
    m.kind = RequestKind::None;
    m.count = 0;

    // Exact match on node and tag. A login answer has the repeater's clock in place of the tag.
    if (has_payload) {
      Entry* found = nullptr;
      bool shared = false;
      for (int c = 0; c < CLIENTS; c++) {
        for (int i = 0; i < EACH; i++) {
          Entry& e = _entries[c][i];
          if (!byTag(e.kind) || e.node != node || e.tag != tag) continue;
          if (found) {
            if (!sameClient(found->who, e.who)) shared = true;
            Entry& older = e.seq < found->seq ? e : *found;
            if (&older == found) found = &e;
            older.kind = RequestKind::None;
          } else {
            found = &e;
          }
        }
      }
      if (found) {
        if (!shared) {
          m.kind = isNewest(*found) ? found->kind : RequestKind::Binary;
          m.who[m.count++] = found->who;
        }
        found->kind = RequestKind::None;
        return m;
      }
    }

    // A login belongs to the radio, so every client that logs in to this node may know the result.
    takeByNode(RequestKind::Login, node, has_payload, m);
    // Old repeaters do not return the tag of a status request.
    if (m.count == 0 && has_payload) takeByNode(RequestKind::Status, node, has_payload, m);
    return m;
  }

  // A path discovery answer. False if nobody, or more than one client, sent this tag.
  bool discovery(uint32_t tag, CompanionClientRef& who) {
    bool found = false, shared = false;
    for (int c = 0; c < CLIENTS; c++) {
      for (int i = 0; i < EACH; i++) {
        Entry& e = _entries[c][i];
        if (e.kind != RequestKind::PathDiscovery || e.tag != tag) continue;
        if (found && !sameClient(who, e.who)) shared = true;
        who = e.who;
        found = true;
        e.kind = RequestKind::None;
      }
    }
    return found && !shared;
  }

private:
  struct Entry {
    CompanionClientRef who;
    RequestKind kind;   // None = free
    uint32_t node, tag, at;
    uint32_t seq;       // order of note()
    bool old;           // stays set when the clock comes round
    bool tag_only;      // a status that lost its match by node
  };
  Entry _entries[CLIENTS][EACH] = {};
  uint32_t _newest[CLIENTS] = {};
  uint32_t _seq = 0;

  static bool byTag(RequestKind kind) {
    return kind == RequestKind::Status || kind == RequestKind::Telemetry || kind == RequestKind::Binary;
  }

  bool isNewest(const Entry& e) const { return e.seq == _newest[e.who.target]; }

  void age(uint32_t now) {
    for (int c = 0; c < CLIENTS; c++) {
      for (int i = 0; i < EACH; i++) {
        Entry& e = _entries[c][i];
        if ((uint32_t)(now - e.at) > COMPANION_NODE_MATCH_MAX_AGE) e.old = true;
      }
    }
  }

  // Is there a later request that could also be answered by this node's answer?
  bool newerFits(const Entry& old, bool has_payload) const {
    for (int c = 0; c < CLIENTS; c++) {
      for (int i = 0; i < EACH; i++) {
        const Entry& e = _entries[c][i];
        if (e.node != old.node || e.seq <= old.seq) continue;
        if (e.kind == RequestKind::Login || (e.kind == RequestKind::Status && has_payload)) return true;
      }
    }
    return false;
  }

  void takeByNode(RequestKind kind, uint32_t node, bool has_payload, Match& m) {
    // first decide, then remove: a request that goes must still count as the newer one
    bool lost[CLIENTS][EACH];
    for (int c = 0; c < CLIENTS; c++) {
      for (int i = 0; i < EACH; i++) {
        const Entry& e = _entries[c][i];
        lost[c][i] = e.kind == kind && e.node == node && e.old && newerFits(e, has_payload);
      }
    }

    bool live = false;
    for (int c = 0; c < CLIENTS; c++) {
      const Entry* latest = nullptr;   // one per client, its newest
      for (int i = 0; i < EACH; i++) {
        Entry& e = _entries[c][i];
        if (e.kind != kind || e.node != node || (kind == RequestKind::Status && e.tag_only)) continue;
        if (lost[c][i]) {
          if (kind == RequestKind::Status) e.tag_only = true;
          else e.kind = RequestKind::None;
          continue;
        }
        if (!latest || e.seq > latest->seq) latest = &e;
        e.kind = RequestKind::None;
      }
      if (latest) {
        m.who[m.count++] = latest->who;
        if (isNewest(*latest)) live = true;
      }
    }
    if (m.count > 0) m.kind = live ? kind : RequestKind::Binary;
  }
};
