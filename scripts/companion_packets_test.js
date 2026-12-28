"use strict";

const assert = require("node:assert/strict");
globalThis.T = require("../webui/companion/text.js");
globalThis.Companion = require("../webui/companion/protocol.js");
Object.assign(globalThis, require("../webui/companion/kept.js"));
const {readPacket, PacketLog, typeName} = require("../webui/companion/packetlog.js");
const push = hex => Uint8Array.from(Buffer.from(hex.replace(/ /g, ""), "hex"));
const key = "a5719eec38106b43".repeat(4);

// MyMesh::logRxRaw: signal and strength, then the packet as Packet::writeTo makes it.
const {raw, ...group} = readPacket(push("88 f5 a1 14 3412 0000 42 a571 0202 d9 beef 00112233"));
assert.equal(raw.length, 17);
assert.deepEqual(group, {snr:-2.75, rssi:-95, size:17, type:5, direct:false, code:0x1234, path:0x42, hashes:["a571", "0202"],
  body:push("d9 beef 00112233"), channel:"d9"});
const direct = readPacket(push("88 07 a6 0a 01 12 63 01 beef 0011"));
assert.deepEqual([direct.type, direct.direct, direct.code, direct.hashes, direct.to, direct.from], [2, true, 0, ["12"], "63", "01"]);
assert.equal(readPacket(push("88 07 a6 0f 3412 0000 00 0a0b0c0d")).check, "0a0b0c0d");
const anon = readPacket(push("88 07 a6 1d 00 63 " + key + " beef 00"));
assert.deepEqual([anon.type, anon.to, anon.from], [7, "63", key]);

// AdvertDataBuilder: flags, position, two features, name.
const advert = (flags, rest) => readPacket(push("88 07 a6 11 00 " + key + " 78563412 " + "00".repeat(64) + flags + rest));
assert.deepEqual(["92", "82", "f2", "02"].map((flags, i) =>
  advert(flags, ["11".repeat(8) + "5269646765", "5269646765", "11".repeat(12) + "5269646765", ""][i]).name), ["Ridge", "Ridge", "Ridge", undefined]);
assert.equal(advert("82", "52").from, key);
assert.equal(advert("82", "52").time, 0x12345678);

// The path of a trace holds the signals. Its hops are behind tag, auth and flags.
const trace = readPacket(push("88 0c a9 26 02 12 f8 78563412 00000000 01 a5710202a571"));
assert.deepEqual([trace.type, trace.hashes, trace.snrs], [9, ["a571", "0202", "a571"], [4.5, -2]]);

// Anything can come out of the air.
for (const bad of ["88 07 a6", "88 07 a6 15", "88 07 a6 15 42 a571", "88 07 a6 15 c1 00 00", "88 07 a6 55 00 11", "88 07 a6 14 3412", "88 07 a6 26 00 01"]) {
  assert.equal(readPacket(push(bad)).broken, true, bad);
}
for (const short of ["88 07 a6 11 00 a5", "88 07 a6 09 00 a5", "88 07 a6 1d 00 a5"]) assert(!readPacket(push(short)).broken);
assert.equal(typeName(5), "Channel message");
assert.equal(typeName(13), "Unknown type 13");

const log = new PacketLog(3);
for (const n of [1, 2]) log.add(push("88 07 a6 15 00 0" + n), n);
log.update();
assert.deepEqual(log.shown().map(p => p.at), [2, 1]);
assert.equal(log.fresh, 0);
for (const n of [3, 4]) log.add(push("88 07 a6 0d 00 0" + n), n);
// What a person looks at stays, also when it is no longer among the last ones.
assert.deepEqual(log.shown().map(p => p.at), [2, 1]);
assert.equal(log.fresh, 2);
log.update();
assert.deepEqual(log.shown().map(p => p.at), [4, 3, 2]);
assert.deepEqual(log.shown(3).map(p => p.at), [4, 3]);
assert.equal(log.shown()[0], log.shown()[0]);
log.clear();
assert.deepEqual([log.shown(), log.fresh], [[], 0]);

console.log("Packet log passed.");
