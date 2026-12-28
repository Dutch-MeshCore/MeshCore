"use strict";

const assert = require("node:assert/strict");
const {KeptReports} = require("../webui/companion/reports.js");
const values = new Map();
const storage = () => ({getItem:name => values.get(name) ?? null, setItem:(name, value) => values.set(name, value), removeItem:name => values.delete(name)});
const key = n => String(n).padStart(64, "0"), data = Uint8Array.of(0, 116, 1, 135);

const kept = new KeptReports(storage);
assert.deepEqual(kept.get(key(1)), {});
kept.put(key(1), "telemetry", 1000, data);
kept.put(key(1), "status", 1200, Uint8Array.of(9));
// A page that opens later has it too.
assert.deepEqual(new KeptReports(storage).get(key(1)), {telemetry:{time:1000, data}, status:{time:1200, data:Uint8Array.of(9)}});

// 40 nodes: the one that was asked longest ago goes.
for (let n = 2; n <= 40; n++) kept.put(key(n), "status", n, data);
kept.put(key(1), "status", 2000, data);
kept.put(key(41), "status", 2001, data);
assert.deepEqual(kept.get(key(2)), {});
assert.equal(kept.get(key(1)).status.time, 2000);
assert.equal(Object.keys(JSON.parse(values.get("nodeReports"))).length, 40);

kept.forget(key(1));
assert.deepEqual(kept.get(key(1)), {});
kept.clear();
assert.deepEqual(kept.get(key(41)), {});
assert(!values.has("nodeReports"));

// What does not belong there, and a browser that keeps nothing.
for (const bad of ["{", "[]", "3", "null", `{"${key(1)}":{"status":{"time":"x","hex":"zz"},"acl":{"time":1,"hex":"00"}}}`, `{"${key(1)}":null}`]) {
  values.set("nodeReports", bad);
  assert.deepEqual(new KeptReports(storage).get(key(1)), {}, bad);
}
const none = new KeptReports(() => { throw Error("SecurityError"); });
none.put(key(1), "status", 5, data);
assert.equal(none.get(key(1)).status.time, 5);
none.clear();
assert.deepEqual(none.get(key(1)), {});

console.log("Kept reports passed.");
