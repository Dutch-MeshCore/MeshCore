#pragma once

// Ported from agessaman/MeshCore (https://github.com/agessaman/MeshCore),
// branch observer-firmware-dev, commit 28a57bb2, MIT license.

#include <stdint.h>
#include <stdio.h>
#include <string.h>

class CompanionWebAuth {
public:
  using Random = uint32_t (*)();
  static constexpr unsigned TicketSeconds = 30;
  static constexpr unsigned MaxPassword = 64;
  static constexpr int MaxSockets = 2;
  using Token = char[33];

  explicit CompanionWebAuth(Random random) : _random(random) {}

  enum class Result { Ok, Denied, Locked, Full };

  static bool cookie(const char* header, Token& value) {
    while (header && *header) {
      header += strspn(header, " \t");
      size_t len = strcspn(header, ";");
      if (len == 43 && strncmp(header, "mc_session=", 11) == 0) {
        memcpy(value, header + 11, 32);
        value[32] = 0;
        return true;
      }
      header += len;
      if (*header) ++header;
    }
    value[0] = 0;
    return false;
  }

  void expire(uint32_t now) {
    for (auto& session : _sessions) {
      if (session.id[0] && now - session.time >= 86400000UL) revoke(session);
    }
    for (auto& ticket : _tickets) {
      if (now - ticket.time >= TicketSeconds * 1000) ticket.id[0] = 0;
    }
    if (_lockMs && now - _lockedAt >= _lockMs) _lockMs = 0;
  }

  // Stored passwords are zero-padded to MaxPassword + 1 bytes.
  Result login(uint32_t now, const char* stored, const char* supplied, size_t length,
               Token& id, unsigned& retry) {
    expire(now);
    if (!_lockMs) {
      char candidate[MaxPassword + 1] = {};
      if (length >= 8 && length <= MaxPassword && !memchr(supplied, 0, length)) {
        memcpy(candidate, supplied, length);
      }
      volatile unsigned diff = !stored[0];
      for (size_t i = 0; i < sizeof(candidate); ++i) diff |= stored[i] ^ candidate[i];
      if (!diff) {
        _failures = 0;
        retry = 0;
        startSession(now, id);
        return Result::Ok;
      }
      if (_failures < 11) ++_failures;
      if (_failures >= 5) {
        _lockedAt = now;
        _lockMs = _failures == 11 ? 300000UL : 5000UL << (_failures - 5);
      }
    }
    retry = _lockMs ? (_lockMs - (now - _lockedAt) + 999) / 1000 : 0;
    return retry ? Result::Locked : Result::Denied;
  }

  // Without a password, for a radio that asks for none.
  void open(uint32_t now, Token& id) {
    expire(now);
    startSession(now, id);
  }

  Result session(uint32_t now, const char* id, Token* ticket = nullptr) {
    expire(now);
    for (auto& session : _sessions) {
      if (session.id[0] && strcmp(id, session.id) == 0) {
        session.time = now;
        if (!ticket) return Result::Ok;
        for (auto& entry : _tickets) {
          if (entry.id[0]) continue;
          entry.owner = &session;
          issue(entry, now, *ticket);
          return Result::Ok;
        }
        return Result::Full;
      }
    }
    return Result::Denied;
  }

  bool consume(uint32_t now, const char* id, Token& owner) {
    expire(now);
    for (auto& ticket : _tickets) {
      if (ticket.id[0] && strcmp(id, ticket.id) == 0) {
        ticket.id[0] = 0;
        ticket.owner->time = now;
        memcpy(owner, ticket.owner->id, sizeof(owner));
        return true;
      }
    }
    return false;
  }

  // A conn is the server's connection id: never 0 (which marks a free place) and never reused.
  // False if the owner is no session or all places are taken. A bound conn stays as it is.
  bool bindSocket(const Token& owner, uint32_t conn) {
    if (!conn) return false;
    if (findSocket(conn)) return true;
    if (!live(owner)) return false;
    for (auto& socket : _sockets) {
      if (socket.conn) continue;
      socket.conn = conn;
      memcpy(socket.owner, owner, sizeof(socket.owner));
      return true;
    }
    return false;
  }

  // A connected socket counts as activity for the session that opened it.
  void refreshSocket(uint32_t now, uint32_t conn) {
    const Socket* socket = findSocket(conn);
    if (!socket) return;
    if (Session* session = live(socket->owner)) session->time = now;
  }

  bool socketRevoked(uint32_t conn) const {
    const Socket* socket = findSocket(conn);
    return socket && !live(socket->owner);
  }

  void releaseSocket(uint32_t conn) {
    if (Socket* socket = findSocket(conn)) socket->conn = 0;
  }

  int socketCount() const {
    int n = 0;
    for (const auto& socket : _sockets) n += socket.conn != 0;
    return n;
  }

  void logout(const char* id) {
    for (auto& session : _sessions) {
      if (session.id[0] && strcmp(id, session.id) == 0) revoke(session);
    }
  }

  void reset() {
    for (auto& session : _sessions) revoke(session);
    _failures = _lockMs = 0;
  }

private:
  struct Session {
    Token id;
    uint32_t time;
  };
  struct Ticket : Session {
    Session* owner;
  };
  struct Socket {
    uint32_t conn;
    Token owner;
  };
  Session _sessions[4] = {};
  Ticket _tickets[4] = {};
  Random _random;
  Socket _sockets[MaxSockets] = {};
  unsigned _failures = 0;
  uint32_t _lockedAt = 0, _lockMs = 0;

  const Session* live(const char* id) const {
    for (const auto& session : _sessions) {
      if (session.id[0] && !strcmp(id, session.id)) return &session;
    }
    return nullptr;
  }
  Session* live(const char* id) {
    return const_cast<Session*>(static_cast<const CompanionWebAuth*>(this)->live(id));
  }

  const Socket* findSocket(uint32_t conn) const {
    if (!conn) return nullptr;
    for (const auto& socket : _sockets) {
      if (socket.conn == conn) return &socket;
    }
    return nullptr;
  }
  Socket* findSocket(uint32_t conn) {
    return const_cast<Socket*>(static_cast<const CompanionWebAuth*>(this)->findSocket(conn));
  }

  // Closed browsers drop the cookie but not the slot, so reuse the least recent.
  void startSession(uint32_t now, Token& id) {
    Session* slot = _sessions;
    for (auto& session : _sessions) {
      if (!session.id[0]) {
        slot = &session;
        break;
      }
      if (now - session.time > now - slot->time) slot = &session;
    }
    revoke(*slot);
    issue(*slot, now, id);
  }

  void revoke(Session& session) {
    session.id[0] = 0;
    for (auto& ticket : _tickets) {
      if (ticket.owner == &session) ticket.id[0] = 0;
    }
  }

  void issue(Session& entry, uint32_t now, Token& id) {
    for (unsigned i = 0; i < 32; i += 8) {
      snprintf(id + i, 9, "%08lx", (unsigned long)_random());
    }
    memcpy(entry.id, id, sizeof(id));
    entry.time = now;
  }
};
