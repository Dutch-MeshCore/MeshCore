// Taken from Elektr0Vodka/meshcomod, commit d07ed8d7, MIT license
#pragma once

#include <stddef.h>
#include <stdint.h>
#include <string.h>
#include <helpers/CompanionClientRef.h>
#include <helpers/CompanionFrameRules.h>
#include "CompanionDropped.h"

// Who waits for which answer from the mesh: login, status, telemetry, binary and path discovery.
// A client (target of CompanionClientRef) has EACH requests at most, the oldest makes room.
// An answer that could be for another client goes to nobody. Without a tag that is only another target:
// of the connections that follow each other on one target, the latest that asked gets it.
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
    bool maybe_binary;  // a match by node, but the tag is of another request: for the connection only
    bool push;          // surely pushed telemetry: for the door of who[0], also after a reconnect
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
    if (e->kind != RequestKind::None && !e->old) _dropped.add(e->who, e->node, e->tag, e->at, now);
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

  // For command 50, after SENT. A subscription makes the node push telemetry with a tag that the app
  // chose, so those answers have no request. They are for the subscriber.
  void noteSubscription(const CompanionClientRef& who, const uint8_t* frame, size_t len, uint32_t now) {
    age(now);
    if (len < 34 || frame[0] != 50) return;
    uint32_t node, tag;
    memcpy(&node, &frame[1], 4);

    if (frame[33] == 9) {   // unsubscribe. Pushes that still come stay with the subscriber
      for (int i = 0; i < PUSHES; i++) {
        if (_pushes[i].node == node) _pushes[i].ended = true;
      }
      return;
    }
    // what the node accepts: 3 to 14 bytes of minimum changes
    if (frame[33] != 8 || len < 42 || frame[41] < 3 || frame[41] > 14) return;
    memcpy(&tag, &frame[34], 4);
    uint16_t secs;
    memcpy(&secs, &frame[38], 2);

    Push& p = pushPlace(node, tag);
    p.who = who;
    p.node = node;
    p.tag = tag;
    p.at = now;
    // as long as the app asked, a sensor does not cap it. Some margin for the way there and back
    p.lasts = secs * 1000UL + COMPANION_NODE_MATCH_MAX_AGE;
    p.seq = ++_seq;
    p.used = true;
    p.ended = false;
  }

  // A login, status, telemetry or binary answer from `node`. Removes the requests it answers.
  Match response(uint32_t node, uint32_t tag, bool has_payload, uint32_t now) {
    age(now);
    Match m;
    m.kind = RequestKind::None;
    m.count = 0;
    m.maybe_binary = false;
    m.push = false;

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
          bool live = isNewest(*found) && found->kind != RequestKind::PathDiscovery;
          if (!live && found->kind == RequestKind::Status) {   // the app asked the status again
            const Entry* newest = newestStatus(found->who.target, node);
            if (newest) {
              live = true;
              _newest[found->who.target] = 0;
            }
          }
          m.kind = live ? found->kind : RequestKind::Binary;
          m.who[m.count++] = found->who;
        }
        found->kind = RequestKind::None;
        done(found->who, node, tag, now);
        return m;
      }
    }

    // Pushed telemetry. Stays noted, more will come.
    if (has_payload) {
      for (int i = 0; i < PUSHES; i++) {
        const Push& p = _pushes[i];
        if (!p.used || p.node != node || p.tag != tag) continue;
        bool mine, others;
        sameTag(p, now, mine, others);
        if (others) return m;
        m.kind = RequestKind::Binary;
        m.who[m.count++] = p.who;
        m.push = !mine;   // in doubt for the connection only
        return m;
      }
    }

    // Old repeaters do not return the tag of a status request. The newest request of a client goes first.
    bool status = false;
    for (int c = 0; c < CLIENTS; c++) {
      if (newestStatus(c, node)) status = true;
    }
    if (status && has_payload) takeByNode(RequestKind::Status, node, tag, has_payload, now, m);
    // A login belongs to the radio, so every client that logs in to this node may know the result.
    if (m.count == 0) takeByNode(RequestKind::Login, node, tag, has_payload, now, m);
    if (m.count == 0 && has_payload) takeByNode(RequestKind::Status, node, tag, has_payload, now, m);
    // The request lost its place, but its tag still tells whose it was.
    if (m.count == 0 && has_payload && _dropped.asker(node, tag, now, m.who[0])) {
      m.kind = RequestKind::Binary;
      m.count = 1;
      m.maybe_binary = false;
    }
    return m;
  }

  // A path discovery answer. False if nobody, or more than one client, sent this tag, or if it is not
  // the client's newest request. Then it is an ordinary answer, for response().
  bool discovery(uint32_t tag, CompanionClientRef& who) {
    Entry* found = nullptr;
    for (int c = 0; c < CLIENTS; c++) {
      for (int i = 0; i < EACH; i++) {
        Entry& e = _entries[c][i];
        if (e.kind != RequestKind::PathDiscovery || e.tag != tag) continue;
        if (found && !sameClient(found->who, e.who)) return false;
        if (!found || e.seq > found->seq) found = &e;
      }
    }
    if (!found || !isNewest(*found)) return false;
    who = found->who;
    done(who, found->node, tag, found->at);
    found->kind = RequestKind::None;
    return true;
  }

private:
  struct Entry {
    CompanionClientRef who;
    RequestKind kind;   // None = free
    uint32_t node, tag, at;
    uint32_t seq;       // order of note()
    bool old;           // stays set when the clock comes round
    bool tag_only;      // a status without a match by node any more
  };
  Entry _entries[CLIENTS][EACH] = {};
  uint32_t _newest[CLIENTS] = {};
  uint32_t _seq = 0;
  CompanionDropped<> _dropped;

  static const int PUSHES = 16;
  struct Push {
    CompanionClientRef who;
    uint32_t node, tag, at, lasts, seq;
    bool used, ended;
  };
  Push _pushes[PUSHES] = {};

  bool hasNewer(const Push& old) const {
    for (int i = 0; i < PUSHES; i++) {
      if (_pushes[i].used && _pushes[i].node == old.node && _pushes[i].seq > old.seq) return true;
    }
    return false;
  }

  // The place of this node and tag, else a free one, else the oldest: of the ended ones, then of
  // those with a newer one for their node, then of all.
  Push& pushPlace(uint32_t node, uint32_t tag) {
    for (int i = 0; i < PUSHES; i++) {
      if (_pushes[i].used && _pushes[i].node == node && _pushes[i].tag == tag) return _pushes[i];
    }
    int best = 0, best_rank = 4;
    for (int i = 0; i < PUSHES; i++) {
      const Push& p = _pushes[i];
      int rank = !p.used ? 0 : p.ended ? 1 : hasNewer(p) ? 2 : 3;
      if (rank < best_rank || (rank == best_rank && p.seq < _pushes[best].seq)) {
        best = i;
        best_rank = rank;
      }
    }
    return _pushes[best];
  }

  static const int DONE = 32;
  struct Done {
    CompanionClientRef who;
    uint32_t node, tag, at;
  };
  Done _done[DONE] = {};   // the last answered tags, so a second copy goes to nobody else
  int _next_done = 0;

  void done(const CompanionClientRef& who, uint32_t node, uint32_t tag, uint32_t now) {
    _done[_next_done] = { who, node, tag, now };
    _next_done = (_next_done + 1) % DONE;
  }

  static bool isDone(const Done& d, uint32_t node, uint32_t tag, uint32_t now) {
    return d.who.conn != 0 && d.node == node && d.tag == tag && (uint32_t)(now - d.at) <= COMPANION_NODE_MATCH_MAX_AGE;
  }

  // Is it the tag of a request that was answered or dropped?
  // Accepted: not known any more if the next app of the door sent 24 requests and a status within two minutes.
  bool isKnownTag(uint32_t node, uint32_t tag, uint32_t now) {
    for (const Done& d : _done) {
      if (isDone(d, node, tag, now)) return true;
    }
    return _dropped.isKey(node, tag, now);
  }

  // Could this be a (second) answer to a request that had the same tag as the push?
  // mine: to one of this connection, others: to one of another.
  void sameTag(const Push& p, uint32_t now, bool& mine, bool& others) {
    others = _dropped.other(p.who, p.node, p.tag, true, now);
    mine = _dropped.own(p.who, p.node, p.tag);
    for (const Done& d : _done) {
      if (!isDone(d, p.node, p.tag, now)) continue;
      if (sameClient(d.who, p.who)) mine = true;
      else others = true;
    }
  }

  // The status request of client c for `node`, if that is its newest request.
  const Entry* newestStatus(int c, uint32_t node) const {
    for (int i = 0; i < EACH; i++) {
      const Entry& e = _entries[c][i];
      if (e.kind == RequestKind::Status && e.node == node && !e.tag_only && isNewest(e)) return &e;
    }
    return nullptr;
  }

  // Could this answer be for a request of another client? `whole`: its bytes go out as they are.
  bool inDoubt(const Entry& mine, uint32_t tag, bool whole, uint32_t now) {
    if (whole && _dropped.otherDoor(mine.who, mine.node, tag, false, now)) return true;
    if (_dropped.isOthersKey(mine.who, mine.node, tag)) return true;
    for (const Done& d : _done) {   // the same answer again
      if (d.who.conn != 0 && d.node == mine.node && d.tag == tag && !sameClient(d.who, mine.who)) return true;
    }
    if (!whole) return false;   // a login result shows only a few flags, and others are answered by tag
    for (int c = 0; c < CLIENTS; c++) {
      for (int i = 0; i < EACH; i++) {
        const Entry& e = _entries[c][i];
        if (e.kind == RequestKind::None || e.kind == mine.kind || e.tag_only || e.node != mine.node) continue;
        if (e.who.target != mine.who.target && (!e.old || e.seq > mine.seq)) return true;
      }
    }
    return false;
  }

  static bool byTag(RequestKind kind) {
    return kind == RequestKind::Status || kind == RequestKind::Telemetry || kind == RequestKind::Binary
        || kind == RequestKind::PathDiscovery;
  }

  bool isNewest(const Entry& e) const { return e.seq == _newest[e.who.target]; }

  void age(uint32_t now) {
    for (int i = 0; i < PUSHES; i++) {
      if ((uint32_t)(now - _pushes[i].at) > _pushes[i].lasts) _pushes[i].used = false;
    }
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

  // If two targets wait for the status of an old node, both get the first answer: it holds no secret.
  void takeByNode(RequestKind kind, uint32_t node, uint32_t tag, bool has_payload, uint32_t now, Match& m) {
    // first decide, then remove: a request that goes must still count as the newer one
    bool lost[CLIENTS][EACH];
    for (int c = 0; c < CLIENTS; c++) {
      for (int i = 0; i < EACH; i++) {
        const Entry& e = _entries[c][i];
        lost[c][i] = e.kind == kind && e.node == node && e.old && newerFits(e, has_payload);
      }
    }

    Entry* latest[CLIENTS];   // the newest of each client
    bool live = false;
    for (int c = 0; c < CLIENTS; c++) {
      latest[c] = nullptr;
      for (int i = 0; i < EACH; i++) {
        Entry& e = _entries[c][i];
        if (e.kind != kind || e.node != node || (kind == RequestKind::Status && e.tag_only)) continue;
        if (lost[c][i]) {
          if (kind == RequestKind::Status) e.tag_only = true;
          else e.kind = RequestKind::None;
          continue;
        }
        if (!latest[c] || e.seq > latest[c]->seq) latest[c] = &e;
      }
      if (latest[c] && isNewest(*latest[c])) live = true;
    }
    const bool whole = kind == RequestKind::Status || !live;
    m.maybe_binary = whole && isKnownTag(node, tag, now);
    for (int c = 0; c < CLIENTS; c++) {
      if (latest[c] && inDoubt(*latest[c], tag, whole, now)) latest[c] = nullptr;   // keeps waiting
    }
    for (int c = 0; c < CLIENTS; c++) {
      if (!latest[c]) continue;
      m.who[m.count++] = latest[c]->who;
      done(latest[c]->who, node, tag, now);   // a second copy goes to nobody else
      for (int i = 0; i < EACH; i++) {
        Entry& e = _entries[c][i];
        if (e.kind != kind || e.node != node || (kind == RequestKind::Status && e.tag_only)) continue;
        if (kind == RequestKind::Status) {   // its own answer may still come
          if (isNewest(e)) _newest[c] = 0;
          e.tag_only = true;
          continue;
        }
        e.kind = RequestKind::None;
      }
    }
    if (m.count > 0) m.kind = live ? kind : RequestKind::Binary;
  }
};
