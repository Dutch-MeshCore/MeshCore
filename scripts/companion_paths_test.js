"use strict";

const assert = require("node:assert/strict");
globalThis.T = require("../webui/companion/text.js");
globalThis.Companion = require("../webui/companion/protocol.js");
const {mostHops, readHashes, fitting, Answers} = require("../webui/companion/path.js");

// Packet::isValidPathLen: 6 bits for the number, and 64 bytes in all.
assert.deepEqual([1, 2, 3].map(mostHops), [63, 32, 21]);

// Typed or pasted. What is longer than the size stays whole, for when the size changes.
assert.deepEqual(readHashes("A571", 2), ["a571"]);
assert.deepEqual(readHashes("a571, 0202 → 6ba1", 2), ["a571", "0202", "6ba1"]);
assert.deepEqual(readHashes("a5719e", 1), ["a5719e"]);
for (const wrong of ["a5", "a57", "zz12", "Ridge", "a571," + "a".repeat(66)]) assert.throws(() => readHashes(wrong, 2), /not a hash/);
assert.deepEqual(readHashes("", 2), []);

const repeaters = [{key:"a571" + "0".repeat(60), name:"Ridge"}, {key:"a5ff" + "0".repeat(60), name:"Hill"}, {key:"02".repeat(32), name:"Summit"}];
assert.deepEqual(fitting(repeaters, "a5").map(r => r.name), ["Ridge", "Hill"]);
assert.deepEqual(fitting(repeaters, "a571").map(r => r.name), ["Ridge"]);
assert.deepEqual(fitting(repeaters, "6b"), []);

(async () => {
  const answers = new Answers();
  const first = answers.wait(frame => frame.tag === 1, 1000), late = answers.wait(frame => frame.tag === 2, 20);
  answers.receive({tag:3});
  answers.receive({tag:1, value:"yes"});
  assert.equal((await first).value, "yes");
  assert.equal(await late, undefined);
  const stopped = answers.wait(() => true, 60000);
  answers.stop();
  assert.equal(await stopped, undefined);
  answers.receive({tag:1});
  console.log("Paths passed.");
})();

// Mesh::onRecvPacket and MyMesh::onTraceRecv: 63 signals, and an answer of 176 bytes.
const {traceRoute, traceLinks, mostTraced} = require("../webui/companion/trace.js");
assert.deepEqual([1, 2].map(mostTraced), [63, 54]);
assert.deepEqual(traceRoute(["a5", "02", "6b"], true), ["a5", "02", "6b", "02", "a5"]);
assert.deepEqual(traceRoute(["a5"], true), ["a5"]);
assert.deepEqual(traceRoute(["a5", "02"], false), ["a5", "02"]);
// Each signal is of who hears it: hop 1 hears this radio, and at the end this radio hears the last hop.
assert.deepEqual(traceLinks({hashes:["a5", "02", "a5"], snrs:[8, -2, 3], snr:5}),
  [{to:"a5", there:8, back:5}, {from:"a5", to:"02", there:-2, back:3}]);
assert.deepEqual(traceLinks({hashes:["a5"], snrs:[8], snr:5}), [{to:"a5", there:8, back:5}]);
assert.deepEqual(traceLinks({hashes:["a5", "02"], snrs:[8, -2], snr:5}),
  [{to:"a5", there:8}, {from:"a5", to:"02", there:-2}, {from:"02", there:5}]);
assert.deepEqual(traceLinks({hashes:["a5", "02", "6b"], snrs:[8, -2, 1], snr:5}).length, 4);
