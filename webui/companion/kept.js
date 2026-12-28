"use strict";

// What this page heard: packets, nodes that are no contact, and senders. The radio does not keep those, so the browser
// does, for the last three radios. One item per radio: {at, cleared:{name:when}, name:value, ...}.
const packBytes = bytes => btoa(String.fromCharCode(...bytes));
const unpackBytes = text => Uint8Array.from(atob(text), c => c.charCodeAt(0));

class Kept {
  // parts: {name:{save(), load(value), clear()}}. load may throw, for a value that makes no sense.
  constructor(parts, storage = () => localStorage) {
    Object.assign(this, {parts, storage, cleared:{}});
  }

  read(name) {
    try { return JSON.parse(this.storage().getItem(name)) || {}; } catch { return {}; }
  }

  // Another radio, or the first one.
  open(key) {
    this.flush();
    this.name = "kept-" + key.slice(0, 16);
    const all = this.read(this.name);
    this.cleared = all.cleared || {};
    for (const [name, part] of Object.entries(this.parts)) {
      part.clear();
      try { if (all[name]) part.load(all[name]); } catch { part.clear(); }
    }
  }

  // Writes a few seconds later, so that a busy mesh does not keep the browser at work.
  changed() {
    if (this.name) this.timer ??= setTimeout(() => this.flush(), 5000);
  }

  flush() {
    if (!this.timer) return;
    clearTimeout(this.timer);
    this.timer = undefined;
    // Another tab can have cleared something meanwhile.
    this.follow(this.read(this.name));
    const all = {at:Date.now(), cleared:this.cleared};
    for (const name in this.parts) all[name] = this.parts[name].save();
    try {
      const storage = this.storage();
      const others = Object.keys(storage).filter(name => name.startsWith("kept-") && name !== this.name);
      if (others.length > 2) others.map(name => [this.read(name).at || 0, name]).sort((a, b) => b[0] - a[0]).slice(2).forEach(([, name]) => storage.removeItem(name));
      storage.setItem(this.name, JSON.stringify(all));
    } catch {}
  }

  // Without a name everything.
  clear(...names) {
    for (const name of names.length ? names : Object.keys(this.parts)) {
      this.parts[name].clear();
      this.cleared[name] = Date.now();
    }
    this.changed();
    this.flush();
  }

  // What another tab cleared goes here too, else this one would write it back.
  follow({cleared = {}}) {
    for (const name in this.parts) if (cleared[name] > (this.cleared[name] || 0)) {
      this.cleared[name] = cleared[name];
      this.parts[name].clear();
    }
  }
}

if (typeof module !== "undefined") module.exports = {Kept, packBytes, unpackBytes};
