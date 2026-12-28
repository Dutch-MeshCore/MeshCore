"use strict";

const assert = require("node:assert/strict");
globalThis.T = require("../webui/companion/text.js");
globalThis.Companion = require("../webui/companion/protocol.js");
const {tempState} = require("../webui/companion/tempradio.js");
const {KnownRegions} = require("../webui/companion/regions.js");
const {findMessages, excerpt} = require("../webui/companion/search.js");
const {QuickMessages} = require("../webui/companion/quick.js");
const {placesIn} = require("../webui/companion/map.js");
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

// The answers of `get tempradio`.
assert.equal(tempState("off"), null);
assert.deepEqual(tempState("869.618,62.5,8,8 42"), {freq:869.618, bw:62.5, sf:8, cr:8, minutes:42});
for (const text of [undefined, null, "", "Unknown command", "??: tempradio", "869.618,62.5,8,8"]) assert.equal(tempState(text), undefined);

// The region of a packet, from the first two bytes of the HMAC over its type and payload.
const {createHmac} = require("node:crypto");
const regions = new KnownRegions();
for (const name of ["nl", "nl-ut", "nl-ut", "$club", ""]) regions.add(name);
assert.deepEqual([...regions.keys.keys()], ["nl", "nl-ut"]);
const packet = (name, body, type = 5) => {
  const code = name === undefined ? [0, 0] : [...createHmac("sha256", Buffer.from(Companion.regionKey(name), "hex")).update(Buffer.from([type, ...body])).digest().subarray(0, 2)];
  // signal, header with transport codes, both codes, no hops, payload
  return Companion.parse(Uint8Array.from([0x88, 4, 0xa2, type << 2, ...code, 0, 0, 0, ...body])).rx;
};
const body = [0x11, 1, 2, ...Array(16).fill(7)];
assert.equal(regions.find(packet("nl", body)), "nl");
assert.equal(regions.find(packet("nl-ut", body)), "nl-ut");
assert.equal(regions.find(packet("nl-ut", [0x63, ...body], 2)), "nl-ut");
assert.equal(regions.find(packet("be", body)), undefined);
assert.equal(regions.find(packet(undefined, body)), undefined);
// Without transport codes.
assert.equal(regions.find(Companion.parse(Uint8Array.from([0x88, 4, 0xa2, 5 << 2 | 1, 0, ...body])).rx), undefined);
// The radio never sends 0000 or FFFF: it makes them 0001 and FFFE.
for (const [end, sent] of [[0, 1], [0xffff, 0xfffe]]) {
  const key = Companion.regionKey("nl");
  let n = 0, found;
  while (!found) {
    const payload = Uint8Array.of(n, n >> 8, n++ >> 16);
    if (createHmac("sha256", Buffer.from(key, "hex")).update(Buffer.from([5, ...payload])).digest().readUInt16LE(0) === end) found = payload;
  }
  assert.equal(Companion.transportCode(key, 5, found), sent);
}
assert.equal(regions.name(Companion.cmd.sessionScope(Companion.regionKey("nl-ut"))), "nl-ut");
assert.equal(regions.name(Companion.cmd.sessionScope(null)), "no region");
assert.equal(regions.name(Companion.cmd.sessionScope("ab".repeat(16))), "another region");

// Blocked senders are kept, and what is damaged is left out.
{
  const kept = new Map(), storage = () => ({getItem:name => kept.get(name) ?? null, setItem:(name, value) => kept.set(name, value)});
  const options = new ChatOptions(storage);
  assert(options.block("Rob"));
  options.block("Bo");
  options.block("Rob", false);
  assert.deepEqual([...new ChatOptions(storage).blocked], ["Bo"]);
  for (const value of ['{"a":1}', "null", "x"]) {
    kept.set("blockedSenders", value);
    assert.equal(new ChatOptions(storage).blocked.size, 0);
  }
  kept.set("blockedSenders", '["Al",3,null,""]');
  assert.deepEqual([...new ChatOptions(storage).blocked], ["Al"]);
}

// Quick messages, one on each line.
{
  const kept = new Map(), options = new ChatOptions(() => ({getItem:name => kept.get(name) ?? null, setItem:(name, value) => kept.set(name, value)}));
  const quick = new QuickMessages(options);
  assert(quick.set(" On my way \r\n\nHome\nHome"));
  assert.deepEqual(new QuickMessages(options).texts, ["On my way", "Home"]);
  for (const value of ['{"a":1}', "null", "x"]) {
    kept.set("quickMessages", value);
    assert.deepEqual(new QuickMessages(options).texts, []);
  }
}

// Positions in a text.
const places = text => placesIn(text).map(({lat, lon, start, end}) => [lat, lon, text.slice(start, end)]);
assert.deepEqual(places("I am at 52.0908, 5.1222."), [[52.0908, 5.1222, "52.0908, 5.1222"]]);
assert.deepEqual(places("(-33.857,151.215) or 47.5000,-122.2500!"), [[-33.857, 151.215, "-33.857,151.215"], [47.5, -122.25, "47.5000,-122.2500"]]);
for (const text of ["52.09,5.12", "91.0001,5.1222", "52.0908,181.0001", "0.0000,0.0000", "v1.2.345,6.7890", "869.6180,62.5000",
  "152.0908,5.1222", "52.0908,5.1222.7", "52.0908,5.1222,9.0001", "52.0908 5.1222"]) assert.deepEqual(places(text), [], text);

// The search in messages: newest first, from two letters, not the hidden ones.
const said = ["Good morning", "good evening", "Hello", "GOOD night"].map((body, seq) => ({seq, body}));
assert.deepEqual(findMessages(said, " good ").found.map(m => m.seq), [3, 1, 0]);
assert.deepEqual(findMessages(said, "good", m => m.seq === 1).found.map(m => m.seq), [3, 0]);
assert.deepEqual(findMessages(said, "good", undefined, 2), {found:[said[3], said[1]], more:true});
assert.deepEqual(findMessages(said, "good", undefined, 3).more, false);
assert.deepEqual(findMessages(said, "g").found, []);
assert.deepEqual(excerpt("Good morning", "MORN"), ["Good ", "morn", "ing"]);
const long = excerpt("There are many words in this message before the one that counts is here", "counts");
assert.deepEqual(long, ["…the one that ", "counts", " is here"]);
assert.deepEqual(excerpt("x".repeat(60) + "yes", "yes"), ["…" + "x".repeat(12), "yes", ""]);

console.log("Chat options passed.");
