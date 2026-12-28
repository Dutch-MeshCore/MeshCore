"use strict";

// The history behind the graphs of the Status page: storing, thinning out, reading, counters, gaps and restarts.
const assert = require("node:assert/strict");
globalThis.Companion = require("../webui/companion/protocol.js");
const {Samples, Sampler, Heard, mergeSamples, packSamples, unpackSamples} = require("../webui/companion/samples.js");
globalThis.mergeSamples = mergeSamples;
const {graphSteps, graphScale} = require("../webui/companion/graphs.js");

class Storage {
  #room;
  constructor(room = Infinity) { this.#room = room; }
  getItem(name) { return this[name] ?? null; }
  setItem(name, text) {
    if (text.length > this.#room) throw Error("QuotaExceededError");
    this[name] = text;
  }
  removeItem(name) { delete this[name]; }
}
const KEY = "ab".repeat(32), M = 29_000_000;
const full = (t, more) => ({t, n:1, used:12.5, own:.75, noise:-117, rssi:-92, snr:-2.75, mv:4100, free:120, received:7, sent:2, errors:1, ...more});
const store = (storage = new Storage()) => new Samples(KEY, () => storage);
const total = (rows, name) => rows.reduce((sum, row) => sum + (row[name] || 0), 0);

// What goes in comes out, and what was not known stays unknown.
{
  const rows = [full(M), {t:M + 1, n:3, noise:-85}, full(M + 4, {reset:M - 500})];
  assert.deepEqual(unpackSamples(packSamples({rows, next:7, zero:1_700_000_000})), {rows, next:7, zero:1_700_000_000});
  assert.deepEqual(unpackSamples(packSamples({rows:[], next:0})), {rows:[], next:0, zero:0});
}

// Damaged data is no data.
{
  const good = packSamples({rows:[full(M), full(M + 1)], next:0});
  const twice = packSamples({rows:[full(M), full(M)], next:0});
  for (const text of ["", "1", "{}", "2" + good.slice(1), good.slice(0, -1), good + good, twice, good.slice(0, 5) + "~".repeat(28)]) {
    assert.equal(unpackSamples(text), undefined, text.slice(0, 20));
    const storage = new Storage(), samples = store(storage);
    storage.setItem(samples.name, text);
    samples.sync();
    assert.deepEqual(samples.rows, []);
    samples.add(full(M));
    assert.equal(store(storage).sync().rows.length, 1);
  }
}

// 30 days: a day of minutes, the rest per 15 minutes, and within 300 KB also at two bytes for each character.
{
  const storage = new Storage(), samples = store(storage), days = 31 * 1440;
  samples.rows = Array.from({length:days}, (_, i) => full(M + i));
  samples.add(full(M + days));
  const text = storage.getItem(samples.name), rows = store(storage).sync().rows, now = M + days;
  assert(text.length * 2 <= 300 * 1024, String(text.length * 2));
  // Whole characters, so that every browser gives back what it was given.
  assert(text.isWellFormed());
  assert.equal(rows.filter(row => row.n === 1).length >= 1440, true);
  assert.equal(rows.filter(row => row.n === 15).length > 2700, true);
  assert(Math.abs(rows[0].t - (now - 43200)) <= 15);
  // Nothing is lost or counted twice on the way.
  assert.equal(total(rows, "n"), now - rows[0].t + 1);
  assert.equal(total(rows, "received"), 7 * total(rows, "n"));
  assert(rows.every(row => Math.abs(row.used - 12.5) < .02 && row.mv === 4100));
  console.log("30 days of history: " + Math.round(text.length / 1024) + " K characters, " + Math.round(text.length * 2 / 1024) + " KB.");
}

// Averages count each value for its minutes; counts add up; a restart keeps its moment.
{
  const rows = mergeSamples([full(M, {used:10}), full(M + 1, {n:5, used:40, received:50, reset:M - 3}), {t:M + 40, n:1, noise:-90}], 30);
  assert.equal(M % 10, 0);
  const first = rows[0];
  assert.equal(first.t, M - M % 30);
  assert.equal(first.used, (10 + 5 * 40) / 6);
  assert.deepEqual([first.n, first.received, first.reset], [6, 57, M - 3]);
  assert.deepEqual(rows.at(-1), {t:M + 40 - (M + 40) % 30, n:1, noise:-90});
  // Five minutes in steps of one minute: no peak, and no hole.
  const split = mergeSamples([full(M, {n:5, received:50})], 1);
  assert.deepEqual(split.map(row => [row.t - M, row.n, row.received, row.used]), [0, 1, 2, 3, 4].map(i => [i, 1, 10, 12.5]));
}

// Two tabs do not write the same minute twice, and each sees what the other wrote.
{
  const storage = new Storage(), one = store(storage), two = store(storage);
  one.add(full(M)); two.add(full(M, {used:90})); two.add(full(M + 1)); one.add(full(M + 1, {used:90})); one.add(full(M + 2));
  assert.deepEqual(store(storage).sync().rows.map(row => [row.t - M, row.used]), [[0, 12.5], [1, 12.5], [2, 12.5]]);
  // Cleared in one tab is cleared in the other.
  two.clear();
  one.add(full(M + 3));
  assert.deepEqual(store(storage).sync().rows.map(row => row.t - M), [3]);
}

// A full or blocked storage: the page keeps its values as long as it is open.
{
  const tight = new Storage(80), samples = store(tight);
  for (let i = 0; i < 5; i++) samples.add(full(M + i));
  assert.equal(samples.rows.length, 5);
  const blocked = new Samples(KEY, () => { throw Error("SecurityError"); });
  blocked.sync();
  for (let i = 0; i < 5; i++) blocked.add(full(M + i));
  assert.equal(blocked.rows.length, 5);
  blocked.clear();
  assert.equal(blocked.rows.length, 0);
}

// A clock that was ahead for a while does not stop the history.
{
  const samples = store();
  samples.add(full(M)); samples.add(full(M + 600)); samples.add(full(M + 1));
  assert.deepEqual(samples.rows.map(row => row.t - M), [0, 1]);
}

// Three radios. The one that was not heard for longest goes, and other things of the page stay.
{
  const storage = new Storage(), radio = n => new Samples(String(n).repeat(64), () => storage);
  storage.setItem("theme", "dark");
  [2, 1, 3].forEach((n, i) => radio(n).add(full(M + i)));
  radio(4).add(full(M + 9));
  assert.deepEqual(Object.keys(storage).sort(), ["samples-" + "1".repeat(16), "samples-" + "3".repeat(16), "samples-" + "4".repeat(16), "theme"]);
}

// From the answers of the radio to a row for each minute.
const at = minute => minute * 60000 + 5000;
const answers = (sampler, minute, {uptime, tx, rx, received, sent, errors = 0}) => {
  sampler.see({type:0, mv:4100, uptime}, at(minute));
  sampler.see({type:1, noise:-117, rssi:-92, snr:-2.75, txAir:tx, rxAir:rx}, at(minute));
  sampler.see({type:2, received, sent, errors}, at(minute));
  sampler.take(at(minute), 120 * 1024);
};
{
  const storage = new Storage(), sampler = new Sampler(KEY, () => storage), {samples} = sampler;
  answers(sampler, M, {uptime:7200, tx:10, rx:100, received:50, sent:5});
  // One reading has no rate yet.
  assert.equal(samples.rows.length, 0);
  answers(sampler, M + 1, {uptime:7260, tx:13, rx:109, received:62, sent:6, errors:2});
  assert.deepEqual(samples.rows, [{t:M + 1, n:1, used:20, own:5, noise:-117, rssi:-92, snr:-2.75, mv:4100, free:120, received:12, sent:1, errors:2}]);
  // A minute was missed: the next one counts for two.
  answers(sampler, M + 3, {uptime:7380, tx:13, rx:121, received:82, sent:6, errors:2});
  assert.deepEqual([samples.rows[1].t, samples.rows[1].n, samples.rows[1].used, samples.rows[1].received], [M + 2, 2, 10, 20]);
  // Counters that start at 0 again count from there, and the restart has its moment.
  answers(sampler, M + 4, {uptime:30, tx:1, rx:5, received:4, sent:1});
  const last = samples.rows.at(-1);
  assert.deepEqual([last.used, last.own, last.received, last.sent, last.errors, last.reset], [10, 1 / 60 * 100, 4, 1, 0, M + 3]);
  answers(sampler, M + 5, {uptime:90, tx:1, rx:5, received:4, sent:1});
  assert.equal(samples.rows.at(-1).reset, undefined);
  assert.deepEqual(sampler.opened, {received:36, sent:2});
  // Away for an hour: a gap stays a gap.
  answers(sampler, M + 65, {uptime:3690, tx:50, rx:500, received:400, sent:9});
  assert.equal(samples.rows.at(-1).t, M + 5);
  answers(sampler, M + 66, {uptime:3750, tx:50, rx:500, received:400, sent:9});
  assert.deepEqual([samples.rows.at(-1).t, samples.rows.at(-1).received], [M + 66, 0]);
  // The page was closed while the radio restarted.
  const later = new Sampler(KEY, () => storage);
  later.samples.sync();
  answers(later, M + 200, {uptime:600, tx:0, rx:0, received:1, sent:0});
  answers(later, M + 201, {uptime:660, tx:0, rx:0, received:1, sent:0});
  assert.equal(later.samples.rows.at(-1).reset, M + 190);
  answers(later, M + 202, {uptime:720, tx:0, rx:0, received:1, sent:0});
  assert.equal(later.samples.rows.filter(row => row.reset).length, 2);
}
// No battery and no packet yet: unknown, not 0.
{
  const sampler = new Sampler(KEY, () => new Storage());
  for (const minute of [M, M + 1]) {
    sampler.see({type:0, mv:0, uptime:60}, at(minute));
    sampler.see({type:1, noise:-117, rssi:0, snr:0, txAir:0, rxAir:0}, at(minute));
    sampler.see({type:2, received:0, sent:0, errors:0}, at(minute));
    sampler.take(at(minute));
  }
  assert.deepEqual(Object.keys(sampler.samples.rows[0]).filter(name => ["mv", "rssi", "snr", "free"].includes(name) && sampler.samples.rows[0][name] !== undefined), []);
}

// The steps of a graph, with a hole where nothing is known. The last one has now in it.
{
  const now = M + 60, [first, steps] = graphSteps([full(M - 40), full(M + 30), full(now)], [60, 1], now);
  assert.deepEqual([first, steps.length], [M + 1, 60]);
  assert.deepEqual(steps.map((step, i) => step && i).filter(i => i !== undefined), [29, 59]);
  const [, long] = graphSteps([full(now)], [43200, 720], now);
  assert.deepEqual([long.length, long.at(-1).n], [60, 1]);
}
// Round numbers that hold every value, from 0 for amounts, and never one flat line that looks like a cliff.
{
  assert.deepEqual(graphScale([0, 0], 1, true), [0, 1]);
  assert.deepEqual(graphScale([3, 17.2], 1, true), [0, 5, 10, 15, 20]);
  assert.deepEqual(graphScale([-117, -116], 10), [-125, -120, -115, -110]);
  for (const values of [[4.01, 4.12], [0, 83211], [-3.25, 11], [120], [.2, .31]]) {
    const ticks = graphScale(values, .1);
    assert(ticks.length >= 2 && ticks.length <= 6 && ticks[0] <= Math.min(...values) && ticks.at(-1) >= Math.max(...values), JSON.stringify([values, ticks]));
  }
}

{
  // Who is on the air. Flood packets end their path with the repeater that was heard.
  const heard = new Heard("ff".repeat(32)), start = 1_000_000;
  const packet = (header, path, payload, code = []) => Uint8Array.from([0x88, 20, 200, header, ...code, path.length, ...path, ...payload]);
  const advert = (first, type, name) => [first, ...Array(31).fill(first), 1, 2, 3, 4, ...Array(64).fill(9), 0x80 | type, ...Buffer.from(name)];
  const contacts = [{key:"a1" + "00".repeat(31), name:"Anna"}, {key:"b2" + "00".repeat(31), name:"Bert"}, {key:"b2" + "11".repeat(31), name:"Bob"}];
  const hear = (data, time = start) => heard.hear(data, time, contacts);
  hear(packet(0x11, [1, 2], advert(0x33, 2, "Tower")));
  hear(packet(0x11, [1, 3], advert(0x33, 2, "Tower")));
  assert.equal(heard.repeaters(start), 2);
  assert.deepEqual(heard.senders(), [["Tower", 1]], "copies of one packet count once");
  // Direct from a repeater, and with transport codes.
  hear(packet(0x12, [], advert(0x44, 2, "Near")));
  hear(packet(0x14, [9], [7, 1, 1, ...Array(16).fill(1)], [1, 2, 0, 0]));
  assert.equal(heard.repeaters(start), 4);
  // A hash of two bytes of the same repeater is not another one.
  heard.hear(Uint8Array.from([0x88, 0, 0, 0x15, 0x41, 9, 8, 5, 5, 5]), start, contacts);
  assert.equal(heard.repeaters(start), 4);
  // Text of one byte hash: a name only when one contact fits.
  hear(packet(0x09, [2], [0x10, 0xa1, 1, 2, ...Array(16).fill(1)]));
  hear(packet(0x09, [2], [0x10, 0xb2, 1, 2, ...Array(16).fill(1)]));
  hear(packet(0x09, [2], [0x10, 0xff, 1, 2, ...Array(16).fill(1)]));
  heard.said({id:0, body:"Anna: hi"});
  heard.said({id:0, body:"no name"});
  assert.deepEqual(heard.senders(), [["Anna", 2], ["b2", 1], ["Near", 1], ["Tower", 1]]);
  // An hour later only what was heard since. Damaged packets change nothing.
  hear(packet(0x11, [3], advert(0x55, 1, "Late")), start + 3000000);
  hear(Uint8Array.from([0x88, 0, 0]));
  hear(Uint8Array.from([0x88, 0, 0, 0x11, 0xff, 1]));
  assert.equal(heard.repeaters(start + 3700000), 1);
}

console.log("History samples passed.");
