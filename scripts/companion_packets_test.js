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

// A packet over 170 bytes comes in parts (CompanionRxLog.h): signal, strength, number, size, place, bytes.
assert.deepEqual([...Companion.cmd.longPackets()], [56, 209, 7]);
const long = Uint8Array.from({length:255}, (_, i) => i ? i * 7 & 255 : 0x15), whole = [0x88, 0xf5, 0xa1, ...long];
const part = (number, at, end = Math.min(at + 167, 255)) => Uint8Array.of(0xd1, 0xf5, 0xa1, number, 255, at, ...long.subarray(at, end)).buffer;
let joiner = new Companion.LongPackets();
const joined = (...parts) => parts.map(data => joiner.join(data)).filter(Boolean).map(b => [...b]);
assert.deepEqual(joined(part(7, 0), part(7, 167)), [whole]);
// Other frames pass, also between two parts.
const other = push("88 07 a6 15 00 01");
assert.deepEqual(joined(part(8, 0), other.buffer, part(8, 167)), [[...other], whole]);
// Without one of its parts a packet is left out, and the next one is not touched by it.
for (const broken of [[part(9, 0)], [part(9, 167)], [part(9, 0), part(10, 167)], [part(9, 0), part(9, 0, 100), part(9, 167)], [push("d1 07 a6").buffer]]) {
  joiner = new Companion.LongPackets();
  assert.deepEqual(joined(...broken), []);
}
assert.deepEqual(joined(part(9, 0), part(10, 0), part(10, 167)), [whole]);
assert.deepEqual(joined(part(10, 167)), []);
const seen = Companion.parse(Uint8Array.from(whole).buffer);
assert.deepEqual([seen.code, seen.raw.length], [0x88, 258]);
assert.equal(readPacket(seen.raw).size, 255);

// With the time of the radio, in ms since its start, every packet looks like this. `late`: how long ago it was heard.
const timed = (number, ms, raw, at = 0) => {
  const b = new Uint8Array(10 + Math.min(raw.length - at, 163));
  b.set([0xd2, 0xf5, 0xa1, number, raw.length, at]);
  new DataView(b.buffer).setUint32(6, ms, true);
  b.set(raw.subarray(at, at + 163), 10);
  return b.buffer;
};
const answer = ms => Uint8Array.of(24, 209, 1, 3, ms, ms >>> 8, ms >>> 16, ms >>> 24).buffer;
const short = Uint8Array.of(0x15, 0, 1);
joiner = new Companion.LongPackets();
assert.deepEqual([...joiner.join(timed(0, 5000, short), 100000)], [0x88, 0xf5, 0xa1, ...short]);
assert.equal(joiner.late, 0);
joiner.join(timed(1, 6000, short), 105000);         // waited 4 s for the connection
assert.ok(joiner.late > 3990 && joiner.late <= 4000, joiner.late);
joiner.join(timed(2, 10000, short), 105000);        // a quick one again
assert.ok(joiner.late < 10, joiner.late);
assert.equal(joiner.join(timed(3, 11000, long), 106000), undefined);
assert.deepEqual([...joiner.join(timed(3, 11000, long, 163), 108000)], whole);
assert.ok(joiner.late > 1990 && joiner.late <= 2000, joiner.late);
// The answer to the question comes at once, so it corrects a first packet that was late.
joiner = new Companion.LongPackets();
joiner.join(answer(5000), 100000);
joiner.join(timed(0, 4000, short), 109000);
assert.ok(joiner.late > 9990 && joiner.late <= 10000, joiner.late);
// The clock of the radio starts again after 49 days.
joiner = new Companion.LongPackets();
joiner.join(answer(0xffffff00), 100000);
joiner.join(timed(0, 0x100, short), 100512);
assert.ok(joiner.late < 1, joiner.late);
joiner.join(timed(1, 0x200, short), 101768);
assert.ok(joiner.late > 990 && joiner.late <= 1000, joiner.late);
// A slow clock in the radio, 50 ppm: after a day a packet that came at once is still not late.
joiner = new Companion.LongPackets();
for (let hour = 0; hour <= 24; hour++) joiner.join(timed(hour, hour * 3600000 * .99995, short), hour * 3600000);
assert.ok(joiner.late < 1, joiner.late);
// A packet without a time, from other firmware.
joiner.join(push("88 07 a6 15 00 01").buffer, 1e9);
assert.equal(joiner.late, 0);
// A radio that started again counts from 0, and the page asks again.
joiner = new Companion.LongPackets();
joiner.join(answer(9000000), 100000);
joiner.join(answer(3000), 200000);
joiner.join(timed(0, 4000, short), 201000);
assert.ok(joiner.late < 1, joiner.late);

// With how far beside the frequency of the radio it was sent, in Hz. 0x80000000: not measured.
const measured = (number, ms, hz, raw, at = 0) => {
  const old = new Uint8Array(timed(number, ms, raw)), b = new Uint8Array(14 + Math.min(raw.length - at, 159));
  b.set(old.subarray(0, 10));
  b.set([0xd3], 0);
  b[5] = at;
  new DataView(b.buffer).setInt32(10, hz, true);
  b.set(raw.subarray(at, at + 159), 14);
  return b.buffer;
};
joiner = new Companion.LongPackets();
joiner.join(Uint8Array.of(24, 209, 1, 7, 0x88, 0x13, 0, 0).buffer, 100000);
for (const hz of [-112, 0, 1054]) {
  assert.deepEqual([...joiner.join(measured(0, 5000, hz, short), 100000)], [0x88, 0xf5, 0xa1, ...short]);
  assert.equal(joiner.offset, hz);
}
assert.ok(joiner.late < 1, joiner.late);
joiner.join(measured(1, 5000, -0x80000000, short), 100000);
assert.equal(joiner.offset, undefined);
assert.equal(joiner.join(measured(2, 6000, -230, long), 101000), undefined);
assert.deepEqual([...joiner.join(measured(2, 6000, -230, long, 159), 101000)], whole);
assert.equal(joiner.offset, -230);
joiner.join(push("88 07 a6 15 00 01").buffer, 102000);     // not the one of the packet before it
assert.equal(joiner.offset, undefined);
// The list keeps it, also when the page loads again, and reads a list from before it was there.
const kept = new PacketLog(), again = new PacketLog();
kept.add(push("88 07 a6 15 00 01"), 1, -112);
kept.add(push("88 07 a6 15 00 01"), 2, 0);
kept.add(push("88 07 a6 15 00 01"), 3);
again.load(JSON.parse(JSON.stringify(kept.save())));
assert.deepEqual(again.shown().map(p => p.offset), [undefined, 0, -112]);
again.load(kept.save().map(([at, text]) => [at, text]));
assert.deepEqual(again.shown().map(p => p.offset), [undefined, undefined, undefined]);
again.load([[1, kept.save()[0][1], "<b>"]]);
assert.deepEqual(again.shown().map(p => p.offset), [undefined]);

console.log("Packet log passed.");
