#pragma once

#include <stddef.h>
#include <stdint.h>
#include <MeshCore.h>

// Which client gets a frame of the companion protocol, and what a command asks for.
// The numbers are the CMD_, RESP_CODE_ and PUSH_CODE_ values of examples/companion_radio/MyMesh.cpp.

enum class FrameTo : uint8_t {
  Asker,        // the connection whose command is handled now
  Answer,       // who waits for this answer from the mesh
  AckOwner,     // who sent the message
  TraceOwner,   // who sent the trace
  Reader,       // who has this message to read
  Everybody,
  Nobody
};

// in_command: a client's command (or a step of its contact list) is being handled.
// A code that is not listed here goes to the asker at most.
inline FrameTo companionFrameTo(uint8_t code, bool in_command) {
  switch (code) {
    case 0x8B:                // telemetry: a direct reply when it is about the own sensors
      if (in_command) return FrameTo::Asker;
      return FrameTo::Answer;
    case 0x85: case 0x86:     // login
    case 0x87:                // status
    case 0x8C:                // binary
    case 0x8D:                // path discovery
      return FrameTo::Answer;
    case 0x82: return FrameTo::AckOwner;
    case 0x89: return FrameTo::TraceOwner;
    case 0x83: return FrameTo::Reader;
    case 0x80: case 0x81:     // advert, path updated
    case 0x84: case 0x88:     // raw data, receive log
    case 0x8A: case 0x8E:     // new advert, control data
    case 0x8F: case 0x90:     // contact deleted, contacts full
      return FrameTo::Everybody;
    default:
      return in_command ? FrameTo::Asker : FrameTo::Nobody;
  }
}

// What a command sends over the mesh, so what its answer will be.
enum class RequestKind : uint8_t { None, Login, Status, Telemetry, Binary, PathDiscovery, Trace, Message, RemoteCli };

struct CompanionCommand {
  uint8_t code;
  RequestKind kind;      // None if handleCmdFrame() does not accept the frame as a request
  const uint8_t* node;   // public key (6 bytes of it for a message) inside the frame, or null
};

inline CompanionCommand companionParseCommand(const uint8_t* frame, size_t len) {
  CompanionCommand cmd = { 0, RequestKind::None, nullptr };
  if (len == 0) return cmd;
  cmd.code = frame[0];

  // the same length checks as handleCmdFrame()
  switch (cmd.code) {
    case 2:    // text type: 0 = message, 1 and 3 = console command
      if (len < 14 || (frame[1] != 0 && frame[1] != 1 && frame[1] != 3)) break;
      cmd.kind = frame[1] == 0 ? RequestKind::Message : RequestKind::RemoteCli;
      cmd.node = &frame[7];
      break;
    case 26:
      if (len < 1 + PUB_KEY_SIZE) break;
      cmd.kind = RequestKind::Login;
      cmd.node = &frame[1];
      break;
    case 27:
      if (len < 1 + PUB_KEY_SIZE) break;
      cmd.kind = RequestKind::Status;
      cmd.node = &frame[1];
      break;
    case 36:
      if (len <= 10 || len - 10 >= MAX_PACKET_PAYLOAD - 5) break;
      cmd.kind = RequestKind::Trace;
      break;
    case 39:   // 4 bytes without a key asks for the own sensors
      if (len < 4 + PUB_KEY_SIZE) break;
      cmd.kind = RequestKind::Telemetry;
      cmd.node = &frame[4];
      break;
    case 50:
      if (len < 2 + PUB_KEY_SIZE) break;
      cmd.kind = RequestKind::Binary;
      cmd.node = &frame[1];
      break;
    case 52:
      if (len < 2 + PUB_KEY_SIZE || frame[1] != 0) break;
      cmd.kind = RequestKind::PathDiscovery;
      cmd.node = &frame[2];
      break;
    case 57:   // the answer has the form of a binary one
      if (len <= 1 + PUB_KEY_SIZE) break;
      cmd.kind = RequestKind::Binary;
      cmd.node = &frame[1];
      break;
  }
  return cmd;
}
