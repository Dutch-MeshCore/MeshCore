"use strict";

const assert = require("node:assert/strict");
globalThis.T = require("../webui/companion/text.js");
globalThis.Companion = require("../webui/companion/protocol.js");
const {Kept, packBytes, unpackBytes} = require("../webui/companion/kept.js");
Object.assign(globalThis, {packBytes, unpackBytes});
const {PacketLog} = require("../webui/companion/packetlog.js");
const {Heard} = require("../webui/companion/samples.js");

// Items are properties, as in a browser.
class Storage {
  getItem(name) { return this[name] ?? null; }
  setItem(name, value) { this[name] = value; }
  removeItem(name) { delete this[name]; }
}
const KEY = "a5719eec38106b43".repeat(4), name = "kept-a5719eec38106b43";
const list = () => ({values:[], save() { return this.values; }, load(values) { this.values = [...values, "loaded"].slice(0, -1); }, clear() { this.values = []; }});
const tab = storage => {
  const a = list(), b = list(), kept = new Kept({a, b}, () => storage);
  return {a, b, kept};
};

const all = Uint8Array.from({length:256}, (_, i) => i);
assert.deepEqual(unpackBytes(packBytes(all)), all);

const storage = new Storage(), one = tab(storage);
one.a.values.push(1);
one.kept.changed();
assert.equal(one.kept.timer, undefined, "nothing before the radio is known");
one.kept.open(KEY);
assert.deepEqual(one.a.values, []);
one.a.values.push(1, 2);
one.b.values.push(3);
one.kept.changed();
one.kept.flush();
const two = tab(storage);
two.kept.open(KEY);
assert.deepEqual([two.a.values, two.b.values], [[1, 2], [3]]);
const before = storage[name];
two.a.values.push(9);
two.kept.flush();
assert.equal(storage[name], before, "no write without a change");

// What one tab clears does not come back from the other.
one.kept.clear("a");
two.kept.changed();
two.kept.flush();
assert.deepEqual([two.a.values, two.b.values, JSON.parse(storage[name]).a], [[], [3], []]);
one.kept.clear();
assert.deepEqual([JSON.parse(storage[name]).a, JSON.parse(storage[name]).b], [[], []]);

// Another radio has its own, and the last three stay.
for (let i = 1; i < 5; i++) {
  two.kept.open(String(i).repeat(64));
  assert.deepEqual(two.b.values, []);
  two.b.values.push(i);
  two.kept.changed();
  two.kept.flush();
  const saved = "kept-" + String(i).repeat(16);
  storage[saved] = JSON.stringify({...JSON.parse(storage[saved]), at:i});
}

assert.deepEqual(Object.keys(storage).sort(), [...[3, 4].map(i => "kept-" + String(i).repeat(16)), name]);

// A damaged item, or no storage at all.
for (const text of ["", "x", "null", "[]", '{"a":5,"b":[7]}']) {
  storage[name] = text;
  const damaged = tab(storage);
  damaged.kept.open(KEY);
  assert.deepEqual([damaged.a.values, damaged.b.values], [[], text.length > 9 ? [7] : []], text);
}
const none = new Kept({a:one.a}, () => { throw Error("blocked"); });
none.open(KEY);
one.a.values.push(1);
none.changed();
none.flush();
assert.deepEqual(one.a.values, [1]);

// The packet log: also packets that somebody has looked at.
const push = hex => Uint8Array.from(Buffer.from(hex, "hex"));
const log = new PacketLog(3);
for (let i = 1; i < 6; i++) log.add(push("8807a615000" + i), 1000 + i);
log.update();
log.shown();
log.add(push("8807a6150007"), 1007);
const again = new PacketLog(3);
again.load(JSON.parse(JSON.stringify(log.save())));
assert.deepEqual(again.shown().map(p => [p.at, Companion.hex(p.raw), p.snr, p.rssi]),
  [[1007, "150007", 1.75, -90], [1005, "150005", 1.75, -90], [1004, "150004", 1.75, -90]]);
assert.equal(again.fresh, 0);
assert.throws(() => again.load([["x", "AAAA"]]));
assert.throws(() => again.load([[5, "%"]]));

// Senders count for a day, and a repeater for an hour as before.
const heard = new Heard("ff".repeat(32)), at = 1_800_000_000_000;
Object.assign(heard, {since:at});
heard.count("Anna"); heard.count("Anna"); heard.near.set("a571", at);
const next = new Heard("ff".repeat(32));
next.load(JSON.parse(JSON.stringify(heard.save())), at + 1000);
assert.deepEqual([next.since, next.senders(), next.repeaters(at + 1000)], [at, [["Anna", 2]], 1]);
const late = new Heard("ff".repeat(32));
late.load(heard.save(), at + 86400001);
assert.deepEqual(late.senders(), []);
assert.throws(() => late.load({since:at, near:[], counts:[["Anna", "<b>"]]}, at));

console.log("Kept data passed.");
