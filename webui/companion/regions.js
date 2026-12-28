"use strict";

// The regions that this page knows by name. The radio and its packets only have their keys.
class KnownRegions {
  constructor() {
    this.keys = new Map();
  }

  // A name that makes no key is left out.
  add(name) {
    if (this.keys.has(name)) return;
    try { this.keys.set(name, Companion.regionKey(name)); } catch {}
  }

  // The region of a packet from the radio log. undefined: none, or not one of these.
  find({code, type, body}) {
    if (code) for (const [name, key] of this.keys) if (Companion.transportCode(key, type, body) === code) return name;
  }

  // The name for a frame of cmd.sessionScope.
  name(frame) {
    if (frame.length <= 2) return T`no region`;
    for (const [name, key] of this.keys) if (String(Companion.cmd.sessionScope(key)) === String(frame)) return name;
    return T`another region`;
  }
}

if (typeof module !== "undefined") module.exports = {KnownRegions};
