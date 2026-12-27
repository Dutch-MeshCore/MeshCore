#pragma once

#include <stddef.h>
#include <stdint.h>

// What one client's command means for the others. Command and push numbers are the CMD_ and
// PUSH_CODE_ values of MyMesh.cpp.

// The push the other clients get after this command was answered with OK, 0 = none.
inline uint8_t companionPushForOthers(uint8_t cmd, bool contact_existed) {
  switch (cmd) {
    case 9:  return contact_existed ? 0x81 : 0x80;   // add or change a contact
    case 13: return 0x81;                            // reset path
    case 15: return 0x8F;                            // remove contact
    default: return 0;
  }
}

// Where a running contact list of another client goes on. It may send a contact twice, never skip one.
inline int companionListStepAfter(uint8_t cmd, int steps) {
  if (cmd == 15) return steps > 0 ? steps - 1 : 0;   // the later contacts moved down
  if (cmd == 24) return 0;                           // private key import
  return steps;
}

// The channel slot a command sends to, -1 = it does not send to one.
inline int companionSendsToSlot(const uint8_t* frame, size_t len) {
  if (len > 2 && frame[0] == 3) return frame[2];    // channel text
  if (len > 1 && frame[0] == 62) return frame[1];   // channel data
  return -1;
}

// Slots that got another key, for the clients that have not read them since.
template <int CLIENTS, int SLOTS>
class CompanionChannelGuard {
  static_assert(CLIENTS <= 8, "one bit per client");

public:
  void changed(int slot, int by) {
    if (!isSlot(slot)) return;
    _stale[slot] = 0xFF;
    if (isClient(by)) _stale[slot] &= ~(1 << by);
  }
  // The client has read or set the slot.
  void known(int client, int slot) {
    if (isClient(client) && isSlot(slot)) _stale[slot] &= ~(1 << client);
  }
  // For a new connection.
  void forget(int client) {
    if (!isClient(client)) return;
    for (int s = 0; s < SLOTS; s++) _stale[s] &= ~(1 << client);
  }
  bool stale(int client, int slot) const {
    return isClient(client) && isSlot(slot) && (_stale[slot] & (1 << client));
  }

private:
  uint8_t _stale[SLOTS] = {};   // bit n = client n

  static bool isClient(int i) { return i >= 0 && i < CLIENTS; }
  static bool isSlot(int i) { return i >= 0 && i < SLOTS; }
};
