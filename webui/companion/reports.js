"use strict";

// The last status and telemetry of the nodes that this browser asked. The answers as they came, and never a password.
class KeptReports {
  constructor(storage = () => localStorage) {
    this.storage = storage;
    let kept;
    try { kept = JSON.parse(storage().getItem("nodeReports")); } catch {}
    this.nodes = new Map(Object.entries(kept && typeof kept === "object" ? kept : {}));
  }

  // By panel: when it came, in seconds, and its bytes.
  get(key) {
    const reports = {};
    for (const panel of ["status", "telemetry"]) {
      const {time, hex} = this.nodes.get(key)?.[panel] || {};
      if (Number.isFinite(time) && /^([0-9a-f]{2})+$/.test(hex)) reports[panel] = {time, data:Uint8Array.from(hex.match(/../g), part => parseInt(part, 16))};
    }
    return reports;
  }

  put(key, panel, time, data) {
    const node = this.nodes.get(key);
    // The last one asked is at the end, and the first one goes when there are too many.
    this.nodes.delete(key);
    this.nodes.set(key, {...node, [panel]:{time, hex:Array.from(data, b => b.toString(16).padStart(2, "0")).join("")}});
    if (this.nodes.size > 40) this.nodes.delete(this.nodes.keys().next().value);
    this.save();
  }

  forget(key) {
    if (this.nodes.delete(key)) this.save();
  }

  clear() {
    this.nodes.clear();
    this.save();
  }

  // A browser that keeps nothing has them until the page closes.
  save() {
    try {
      if (this.nodes.size) this.storage().setItem("nodeReports", JSON.stringify(Object.fromEntries(this.nodes)));
      else this.storage().removeItem("nodeReports");
    } catch {}
  }
}

if (typeof module !== "undefined") module.exports = {KeptReports};
