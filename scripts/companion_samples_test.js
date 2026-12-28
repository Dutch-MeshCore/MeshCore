"use strict";

// The history behind the graphs of the Status page: storing, thinning out, reading, counters, gaps and restarts.
const assert = require("node:assert/strict");
globalThis.Companion = require("../webui/companion/protocol.js");
const {Samples, Sampler, Heard, mergeSamples, packSamples, unpackSamples, followRadio} = require("../webui/companion/samples.js");
globalThis.mergeSamples = mergeSamples;
const {graphSteps, graphScale} = require("../webui/companion/graphs.js");
const {cmd, parse} = Companion;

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
const full = (t, more) => ({t, n:1, used:12.5, own:.75, noise:-117, rssi:-92, snr:-2.75, mv:4100, free:120, received:7, sent:2, errors:1, channels:3, directs:1, adverts:2, acks:0, requests:1, others:0, ...more});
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
  for (const text of ["", "1", "{}", "2" + good.slice(1), good.slice(0, -1), good + good, twice, good.slice(0, 5) + "~".repeat(40)]) {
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
  // A channel message twice, as each copy takes air, and an answer.
  for (const header of [0x15, 0x15, 0x06]) sampler.heard.hear(Uint8Array.of(0x88, 0, 0, header), at(M), []);
  answers(sampler, M + 1, {uptime:7260, tx:13, rx:109, received:62, sent:6, errors:2});
  assert.deepEqual(samples.rows, [{t:M + 1, n:1, used:20, own:5, noise:-117, rssi:-92, snr:-2.75, mv:4100, free:120, received:12, sent:1, errors:2,
    channels:2, directs:0, adverts:0, acks:0, requests:1, others:0}]);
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

// The samples that the radio keeps itself, as bytes.
const sampleBytes = ({mv = 4000, noise = -110, rssi = -90, snr = 5, tx = 30, rx = 270, received = 25, sent = 5, errors = 0, free = 100, kinds = [8, 2, 6, 4, 4, 1]} = {}) => {
  const view = new DataView(new ArrayBuffer(30));
  view.setUint16(0, mv, true); view.setInt8(2, noise); view.setInt8(3, rssi); view.setInt8(4, snr * 4);
  [tx, rx, received, sent, errors, free, ...kinds].forEach((value, i) => view.setUint16(6 + 2 * i, value, true));
  return [...new Uint8Array(view.buffer)];
};
const answer = ({count, since, first, rows, step = 300, version = 1}) => {
  const word = value => [value & 255, value >> 8 & 255, value >> 16 & 255, value >>> 24];
  return Uint8Array.from([24, 208, version, step & 255, step >> 8, ...word(count), ...word(since), ...word(first), rows.length, ...rows.flatMap(sampleBytes)]).buffer;
};
assert.deepEqual([...cmd.samples(0x01020304)], [56, 208, 4, 3, 2, 1]);
{
  const frame = parse(answer({count:300, since:100, first:12, rows:[{}, {mv:0, noise:0, rssi:0, snr:0, received:0, free:0, kinds:[]}]}));
  assert.deepEqual({...frame, samples:undefined}, {code:24, type:208, step:300, count:300, since:100, first:12, samples:undefined});
  assert.deepEqual(frame.samples, [
    {mv:4000, noise:-110, rssi:-90, snr:5, own:1, used:10, received:25, sent:5, errors:0, free:100, channels:8, directs:2, adverts:6, acks:4, requests:4, others:1},
    {mv:undefined, noise:undefined, rssi:undefined, snr:undefined, own:1, used:10, received:0, sent:5, errors:0, free:undefined, channels:0, directs:0, adverts:0, acks:0, requests:0, others:0}]);
  // A layout of later: no samples that this page can read.
  assert.equal(parse(answer({count:1, since:0, first:0, rows:[{}], version:2})).samples, undefined);
  assert.throws(() => parse(answer({count:1, since:0, first:0, rows:[{}]}).slice(0, 30)));
}

// A radio that keeps samples. born: when it started, in seconds.
class FakeRadio {
  constructor(born, keeps = true) { Object.assign(this, {born, keeps, asked:[], extra:0}); }
  get version() { return 14; }
  async request(data) {
    const now = Date.now() / 1000 + this.extra;
    this.asked.push([...data]);
    if (data[0] === 66) return {body:"> web=on browsers=1 free=122880 block=1 lowest=1"};
    let frame;
    const count = Math.floor((now - this.born) / 300), up = Math.floor(now - this.born);
    if (data[1] === 0) frame = {code:24, type:0, mv:4000, uptime:up};
    if (data[1] === 1) frame = {code:24, type:1, noise:-110, rssi:-90, snr:5, txAir:Math.floor(up / 100), rxAir:Math.floor(up * .09)};
    if (data[1] === 2) frame = {code:24, type:2, received:Math.floor(up / 12), sent:Math.floor(up / 60), errors:0};
    if (data[1] === 208) {
      if (!this.keeps) throw Object.assign(Error("Invalid setting"), {radio:6});
      // As CompanionSamples.h: no sample in a gap, and an answer stops before one.
      const [from, to] = this.gap || [-1, -1], inGap = n => n >= from && n < to;
      let first = Math.max(data[2] | data[3] << 8, count - 288, 0);
      while (first < count && inGap(first)) first++;
      const rows = [];
      while (rows.length < 5 && first + rows.length < count && !inGap(first + rows.length)) {
        const steps = first + rows.length === to ? to - from + 1 : 1;
        rows.push({tx:30 * steps, rx:270 * steps, received:25 * steps, sent:5 * steps});
      }
      frame = parse(answer({count, since:Math.floor(now - this.born - count * 300), first, rows}));
    }
    this.sampler?.see(frame, Date.now());
    return frame;
  }
  questions() { return this.asked.splice(0).filter(data => data[1] === 208).map(data => data[2] | data[3] << 8); }
}

(async () => {
  const realNow = Date.now, realInterval = globalThis.setInterval;
  let now = at(M), tick;
  Date.now = () => now;
  globalThis.setInterval = fn => { tick = fn; return 1; };
  const connect = async (radio, storage, sampler = new Sampler(KEY, () => storage)) => {
    radio.sampler = sampler;
    sampler.samples.sync();
    await followRadio({link:radio, device:{version:14}, sampler, isCurrent:() => true});
    return sampler;
  };
  const minutes = async count => { for (let i = 0; i < count; i++) { now += 60000; await tick(); } };
  const noDoubles = rows => {
    const taken = rows.flatMap(row => Array.from({length:row.n}, (_, i) => row.t + i));
    assert.equal(new Set(taken).size, taken.length, "no minute twice");
    return taken;
  };
  // The first rows of the last day are already per 15 minutes.
  const noHoles = rows => {
    const taken = noDoubles(rows).filter((t, i, all) => t > all.at(-1) - 1400);
    assert.equal(taken.length, 1400);
  };
  const noPeaks = rows => {
    for (const row of mergeSamples(rows, 1)) assert(row.received >= 4 && row.received <= 6 && row.used > 7 && row.used < 13, JSON.stringify(row));
  };

  // A day at once on the first connection, in 58 questions, although this browser had nothing.
  const storage = new Storage(), radio = new FakeRadio(now / 1000 - 3 * 86400 - 100);
  let sampler = await connect(radio, storage);
  assert.equal(sampler.alone, false);
  let asked = radio.questions();
  assert.equal(asked.length, 58);
  // The number after the last one that is kept, as the radio starts at its oldest.
  assert.deepEqual(asked.slice(0, 3), [0, 864 - 288 + 5, 864 - 288 + 10]);
  let rows = sampler.samples.rows;
  assert.equal(noDoubles(rows).length, 1440);
  assert(noDoubles(rows).at(-1) >= M - 6);
  assert.equal(Math.round(total(rows, "received")), 288 * 25);
  noPeaks(rows);

  // While the page is open: its own minutes stay, one question for each 5 minutes, and no double data.
  await minutes(16);
  assert.equal(radio.questions().length, 3);
  rows = sampler.samples.rows;
  assert(rows.filter(row => row.n === 1).length >= 14);
  assert(noDoubles(rows).at(-1) === M + 16);
  // Also between the last sample before and the first minute of the page.
  noHoles(rows);
  noPeaks(rows);
  assert.equal(rows.some(row => row.reset), false);

  // Closed for 50 minutes. The next page asks only what is new, and fills exactly the gap.
  now += 50 * 60000;
  sampler = await connect(radio, storage);
  asked = radio.questions();
  assert.equal(asked.length, 2);
  assert(asked[0] > 864);
  await minutes(12);
  rows = sampler.samples.rows;
  noHoles(rows);
  noPeaks(rows);
  radio.questions();

  // The radio restarted 23 minutes ago while no page was open: 4 samples, fewer than before.
  now += 40 * 60000;
  const again = new FakeRadio(now / 1000 - 23 * 60);
  sampler = await connect(again, storage);
  asked = again.questions();
  assert.equal(asked.length, 2);
  assert.equal(asked[1], 0, "from the start of the new list");
  await minutes(12);
  rows = sampler.samples.rows;
  const gap = noDoubles(rows).filter((t, i, all) => t > all.at(-1) - 1300), hole = gap.findIndex((t, i) => i && t !== gap[i - 1] + 1);
  assert(gap[hole] - gap[hole - 1] >= 15, "what the radio lost stays a gap");
  assert.equal(gap.slice(hole).at(-1) - gap[hole] + 1, gap.length - hole);
  assert.equal(rows.filter(row => row.reset).length, 1);

  // Restarted long ago, so that it has more samples than this browser knew: seen by the time of the samples.
  const before = sampler.samples.next;
  now += 20 * 3600000;
  const third = new FakeRadio(now / 1000 - 19 * 3600 - 77);
  sampler = await connect(third, storage);
  asked = third.questions();
  assert(asked[0] === before && asked[1] === 0, String(asked.slice(0, 3)));
  noDoubles(sampler.samples.rows);
  assert.equal(sampler.samples.next, Math.floor((19 * 3600 + 77) / 300));

  // Cleared is cleared: the radio still has its day, but this browser does not ask for it again.
  sampler.samples.clear();
  sampler = await connect(third, storage);
  assert.equal(sampler.samples.rows.length, 0);

  // The radio was too busy to measure for six steps: what it counted then is spread, and an answer that stops
  // before the gap is not the last one.
  for (const [kept, questions] of [[undefined, 6], [40, 1]]) {
    const gone = new FakeRadio(now / 1000 - 40 * 300 - 20), store = new Storage();
    gone.gap = [20, 26];
    if (kept) {
      gone.gap = [36, 39];
      const early = new Samples(KEY, () => store);
      Object.assign(early, {rows:[], next:36, zero:gone.born + 300});
      early.save(Math.floor(now / 60000));
    }
    sampler = await connect(gone, store);
    asked = gone.questions();
    assert(asked.length <= questions + 1, String(asked));
    assert.equal(sampler.samples.next, 40);
    const taken = noDoubles(sampler.samples.rows);
    assert.equal(taken.length, taken.at(-1) - taken[0] + 1, "no hole");
    assert.equal(taken.length, kept ? 20 : 200);
    noPeaks(sampler.samples.rows);
    assert.equal(Math.round(total(sampler.samples.rows, "received")), taken.length * 5);
  }

  // Another tab at the same time.
  const shared = new Storage(), one = await connect(new FakeRadio(now / 1000 - 90000), shared), two = await connect(new FakeRadio(now / 1000 - 90000), shared);
  assert.equal(one.samples.rows.length, two.samples.rows.length);
  noDoubles(two.samples.rows);

  // A radio without this: asked once.
  const old = new FakeRadio(now / 1000 - 90000, false);
  sampler = await connect(old, new Storage());
  assert.equal(sampler.alone, true);
  await minutes(12);
  assert.equal(old.questions().length, 1);
  assert(sampler.samples.rows.length >= 10);
  noPeaks(sampler.samples.rows);
  Date.now = realNow;
  globalThis.setInterval = realInterval;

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

  console.log("History samples passed.");
})().catch(error => { console.error(error); process.exit(1); });
