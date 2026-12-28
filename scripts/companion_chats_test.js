"use strict";

const assert = require("node:assert/strict");
globalThis.T = require("../webui/companion/text.js");
globalThis.Companion = require("../webui/companion/protocol.js");
const {ChatOptions} = require("../webui/companion/chatoptions.js");

// What the browser keeps, per chat.
function storage(rows = {}) {
  return {rows, getItem:name => rows[name] ?? null, setItem:(name, value) => rows[name] = value, removeItem:name => delete rows[name]};
}
const kept = storage();
let options = new ChatOptions(() => kept);
assert.deepEqual(options.get("a"), {});
assert(options.set("a", {region:"nl-ut", size:1, muted:true}));
options.set("b", {region:"", size:undefined, muted:false});
options.set("c", {});
options = new ChatOptions(() => kept);
assert.deepEqual(options.get("a"), {region:"nl-ut", size:1, muted:true});
assert.deepEqual(options.get("b"), {region:""});
assert.deepEqual(Object.keys(JSON.parse(kept.rows.chatSettings)), ["a", "b"]);
assert.deepEqual(options.regions(), ["nl-ut"]);
options.set("a", {});
assert.deepEqual(new ChatOptions(() => kept).get("a"), {});

// A mark from before the message until the region is back, also when the page closes meanwhile.
options.unfinished = true;
assert.equal(new ChatOptions(() => kept).unfinished, true);
options.unfinished = false;
assert.equal(new ChatOptions(() => kept).unfinished, false);

// Damaged, by another version, or without storage.
for (const text of ["{", "null", "[1]", '"x"', '{"a":{"region":5,"size":9,"muted":"yes"},"b":null}', '{"a":{"region":"$club"}}']) {
  options = new ChatOptions(() => storage({chatSettings:text}));
  assert.deepEqual(options.get("a"), {}, text);
}
options = new ChatOptions(() => { throw Error("Blocked"); });
assert.equal(options.set("a", {muted:true}), false);
assert.deepEqual(options.get("a"), {muted:true});
options.unfinished = true;
assert.equal(options.unfinished, true);

console.log("Chat options passed.");
