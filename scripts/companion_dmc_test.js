"use strict";

const assert = require("node:assert/strict");
const fs = require("node:fs");
const path = require("node:path");
globalThis.T = require("../webui/companion/text.js");
const {cmd} = require("../webui/companion/protocol.js");
globalThis.duration = secs => secs + " s";
const {AirMeter, clockRows, cliReply, patternOut, patternIn, filterRule, filterSummary, keyRules, hashLists, pageEnd, FORGED_NL} = require("../webui/companion/dmc.js");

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

// "clock mesh" and "get ntp.status" as the firmware gives them, see CompanionClock.h.
const clock = (ntp, mesh) => clockRows(ntp, mesh + ", now 14:02 4/12/2026 UTC").map(row => row[1]);
assert.deepEqual(clock("off", "off"), ["Off", "Off"]);
assert.deepEqual(clock("synced 125s ago, step -1s", "on, standby (NTP)"), ["In step, last answer 125 s ago", "Not needed, the clock was set already"]);
assert.deepEqual(clock("waiting for an answer", "on, waiting, src 3/5 w300s t360m, last never"), ["Waiting for an answer", "Waiting, 3 of 5 nodes heard"]);
assert.deepEqual(clock("wrong time from the server", "on, synced, src 0/5 w300s t360m, last 14:00 4/12/2026 +39d0h"), ["The server gives a wrong time", "The mesh set the clock"]);
assert.deepEqual(clock("no Wi-Fi", "off")[0], "No Wi-Fi");

assert.equal(patternOut("  free  crypto "), "free\\s\\scrypto");
assert.equal(patternIn("free\\scrypto"), "free crypto");
assert.deepEqual(filterRule("300 50 41 7 ^a b"), {secs:300, share:50, hidden:41, passed:7, pattern:"^a b"});
assert.equal(filterRule("empty"), null);
assert.deepEqual(filterSummary("Filter on: Hidden [ Malformed: 3 | Age: 0 | Path: 12 | Sender: 41 | Text: 7 ]"),
  {on:true, dry:false, counts:[["Malformed","3"], ["Age","0"], ["Path","12"], ["Sender","41"], ["Text","7"]]});
assert.equal(filterSummary("Filter on: Hidden [ Malformed: 3 ] (dry-run)").dry, true);
assert.equal(filterSummary(""), null);
assert.deepEqual(keyRules("A1B2C3D4 block: 3, 1122334455667788 600s: 12, more: 7"),
  [{pattern:"A1B2C3D4", secs:0, hidden:3}, {pattern:"1122334455667788", secs:600, hidden:12}]);
assert.deepEqual(keyRules("None"), []);
assert.equal(pageEnd("A1B2C3D4 block: 3, more: 7"), 7);
assert.equal(pageEnd("011E,01C8"), 0);
// Pasted in any shape, also the commands of the manual. Each hash once.
assert.deepEqual(hashLists("011e, 01C8;a1b2c3\n011E"), ["011E,01C8,A1B2C3"]);
assert.deepEqual(hashLists("filter forged add 011e,01c8\r\nfilter forged add 0490"), ["011E,01C8,0490"]);
assert.deepEqual(hashLists(" , "), []);
assert.throws(() => hashLists("011E,01C"), {message:"“01C” is not a hash. A hash has 4 or 6 hex characters."});
// The button adds the list of the manual, which follows the Toolbox.
const manual = fs.readFileSync(path.join(__dirname, "../docs/packet_filter_reference.md"), "utf8")
  .split("## List for the Dutch spam generator")[1].match(/```text([^`]*)```/)[1];
assert.equal(hashLists(FORGED_NL).join().split(",").length, 52);
assert.deepEqual(hashLists(FORGED_NL), hashLists(manual));
const many = hashLists(Array.from({length:128}, (_, i) => (0xA00000 + i).toString(16)).join());
assert.equal(many.join().split(",").length, 128);
// The radio refuses a command of 158 characters or more.
for (const list of many) assert(("filter forged remove " + list).length < 158);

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
