"use strict";

const assert = require("node:assert/strict");
globalThis.T = require("../webui/companion/text.js");
const {cmd} = require("../webui/companion/protocol.js");
const {AirMeter, cliReply, patternOut, patternIn, filterRule, filterSummary} = require("../webui/companion/dmc.js");

// The attempt number is the third byte. Without one it is the first try.
assert.deepEqual([...cmd.direct("010203040506", 1, "Hi", 2)], [2, 0, 2, 1, 0, 0, 0, 1, 2, 3, 4, 5, 6, 72, 105]);
assert.equal(cmd.direct("010203040506", 1, "Hi")[2], 0);

assert.equal(cliReply("> on"), "on");
assert.equal(cliReply("OK"), "OK");
for (const [reply, message] of [["Error: 1 to 32 characters", "1 to 32 characters"], ["Failed", "Failed"],
    ["> Filter: error bad <pattern> syntax", "bad <pattern> syntax"], ["Unknown command", "Unknown command"],
    ["ERR: only over USB or Bluetooth", "only over USB or Bluetooth"]]) {
  assert.throws(() => cliReply(reply), {message});
}
// Not an error, although it starts like one.
assert.equal(cliReply("> Errol"), "Errol");

assert.equal(patternOut("  free  crypto "), "free\\s\\scrypto");
assert.equal(patternIn("free\\scrypto"), "free crypto");
assert.deepEqual(filterRule("300 50 41 7 ^a b"), {secs:300, share:50, hidden:41, passed:7, pattern:"^a b"});
assert.equal(filterRule("empty"), null);
assert.deepEqual(filterSummary("Filter on: Hidden [ Malformed: 3 | Age: 0 | Path: 12 | Sender: 41 | Text: 7 ]"),
  {on:true, counts:[["Malformed","3"], ["Age","0"], ["Path","12"], ["Sender","41"], ["Text","7"]]});
assert.equal(filterSummary(""), null);

const meter = new AirMeter();
assert.equal(meter.add({txAir:10, rxAir:100}, 0), undefined);
assert.equal(meter.add({txAir:10, rxAir:101}, 20000), undefined);
assert.deepEqual(meter.add({txAir:13, rxAir:112}, 60000), {used:25, sent:5, minutes:1});
// Five minutes at most: what happened before that no longer counts.
for (let s = 70; s <= 400; s += 10) assert(meter.add({txAir:13, rxAir:112}, s * 1000).used <= 25);
assert.deepEqual(meter.add({txAir:13, rxAir:112}, 410000), {used:0, sent:0, minutes:5});
// The radio restarted.
assert.equal(meter.add({txAir:0, rxAir:2}, 420000), undefined);
assert.deepEqual(meter.add({txAir:0, rxAir:5}, 450000), {used:10, sent:0, minutes:1});

console.log("DMC page parts passed.");
