"use strict";

// The history behind the graphs of the Status page, in localStorage. A row counts for some minutes in a row:
// {t: the first one, in minutes since 1970, n: how many, ...values}. A value that is not known is not there.

// Name, steps for each unit in storage, and what is added first because it can be below 0.
const SAMPLE_FIELDS = [["used",100,0], ["own",100,0], ["noise",4,200], ["rssi",4,200], ["snr",4,200], ["mv",1,0], ["free",1,0],
  ["received",1,0], ["sent",1,0], ["errors",1,0], ["channels",1,0], ["directs",1,0], ["adverts",1,0], ["acks",1,0], ["requests",1,0], ["others",1,0]];
// What was heard, in kinds: acks are paths too, and requests also the answers. The radio counts the same in CompanionSamples.h.
const PACKET_KINDS = ["channels", "directs", "adverts", "acks", "requests", "others"];
const packetKind = type => PACKET_KINDS[[4, 4, 1, 3, 2, 0, 0, 4, 3, 5, 3][type] ?? 5];
// These add up. Of the others the average counts.
const SAMPLE_COUNTS = ["received", "sent", "errors", ...PACKET_KINDS];
const SAMPLE_DAY = 1440, SAMPLE_ROW = 4 + SAMPLE_FIELDS.length;

// One character for each value up to 50000, a space for one that is not known. Two for a longer number.
const sampleText = value => String.fromCharCode(33 + (value === undefined ? -1 : Math.max(0, Math.min(5e4, Math.round(value)))));
const sampleLong = (value = 0) => sampleText(Math.floor(value / 5e4)) + sampleText(value % 5e4);

// Version 1. next and zero: the first sample of the radio that is not here yet, and when it took its first one.
const packSamples = ({rows, next, zero}) => "1" + sampleLong(next) + sampleLong(zero) + rows.map(row =>
  sampleLong(row.t) + sampleText(row.n) + SAMPLE_FIELDS.map(([name, scale, plus]) => sampleText(row[name] === undefined ? undefined : (row[name] + plus) * scale)).join("") +
  // The minute of a restart can be a little after the start of a row.
  sampleText(row.reset && row.t - row.reset + 20)).join("");

// Undefined for what is damaged or of another version.
function unpackSamples(text) {
  let at = 1, free = 0;
  const rows = [], take = () => {
    const value = text.charCodeAt(at++) - 33;
    return value < 0 ? undefined : value;
  };
  const long = () => take() * 5e4 + take();
  if (text[0] !== "1" || text.length % SAMPLE_ROW !== 5) return;
  const next = long(), zero = long();
  while (at < text.length) {
    const row = {t:long(), n:take()};
    // In order, and nothing twice.
    if (!(row.t >= free && row.n > 0)) return;
    free = row.t + row.n;
    for (const [name, scale, plus] of SAMPLE_FIELDS) {
      const value = take();
      if (value !== undefined) row[name] = value / scale - plus;
    }
    const reset = take();
    if (reset !== undefined) row.reset = row.t - reset + 20;
    rows.push(row);
  }
  return {rows, next, zero};
}

// One row for each step that has something. A row that is in two steps is divided over them.
function mergeSamples(rows, step) {
  const result = [];
  let whole, weights;
  for (const row of rows) {
    for (let t = row.t, end = row.t + row.n; t < end;) {
      const start = t - t % step, part = Math.min(end, start + step) - t;
      if (whole?.t !== start) {
        result.push(whole = {t:start, n:0});
        weights = {};
      }
      for (const [name] of SAMPLE_FIELDS) {
        const value = row[name], weight = weights[name] || 0;
        if (value === undefined) continue;
        whole[name] = SAMPLE_COUNTS.includes(name) ? (whole[name] || 0) + value * part / row.n
          : weight ? (whole[name] * weight + value * part) / (weight + part) : value;
        weights[name] = weight + part;
      }
      if (row.reset !== undefined) whole.reset = row.reset;
      whole.n += part;
      t += part;
    }
  }
  return result;
}

// The rows of one radio.
class Samples {
  constructor(key, storage = () => localStorage) {
    Object.assign(this, {name:"samples-" + key.slice(0, 16), storage, rows:[], next:0, text:null, changed() {}});
  }

  // Takes over what another tab wrote or cleared.
  sync() {
    try {
      const text = this.storage().getItem(this.name);
      if (text === this.text) return this;
      this.text = text;
      Object.assign(this, text === null ? {rows:[], next:0} : unpackSamples(text));
    } catch {}
    return this;
  }

  // now: the newest minute. Without storage the rows stay until the page closes.
  save(now) {
    // Whole quarters of an hour from before the last day.
    const day = now - SAMPLE_DAY, edge = day - day % 15;
    this.rows = [...mergeSamples(this.rows.filter(row => row.t < edge && row.t >= edge - 29 * SAMPLE_DAY), 15),
      ...this.rows.filter(row => row.t >= edge)];
    const text = packSamples(this);
    try {
      const storage = this.storage();
      // Three radios: this one and the two that were heard last.
      const last = name => unpackSamples(storage[name])?.rows.at(-1)?.t || 0;
      if (this.text === null) Object.keys(storage).filter(name => name.startsWith("samples-") && name !== this.name)
        .sort((a, b) => last(b) - last(a)).slice(2).forEach(name => storage.removeItem(name));
      storage.setItem(this.name, text);
      this.text = text;
    } catch {}
    this.changed();
  }

  add(row) {
    this.sync();
    const now = row.t + row.n - 1;
    // Rows from later are from a clock that was wrong.
    this.rows = this.rows.filter(old => old.t <= now);
    const last = this.rows.at(-1);
    if (last && last.t + last.n > row.t) return;
    this.rows.push(row);
    this.save(now);
  }

  clear() {
    this.rows = [];
    // The radio can still have what was cleared. next stays, so nobody asks for it.
    this.cleared = Math.floor(Date.now() / 60000);
    this.save(this.cleared);
  }

  // Whether an answer is about the same start of the radio as the samples that are already here.
  follows({count, since, step}, at) {
    const zero = count ? at / 1000 - since - (count - 1) * step : undefined, off = Math.abs(zero - this.zero);
    const same = count >= this.next && off < step / 2;
    if (!same) this.next = 0;
    // Small differences are the time that an answer takes. Following those would leave holes of a minute.
    if (!same || off > 30) this.zero = zero;
    return same;
  }

  // Samples of the radio: [number, steps since the one before it, values]. Only for minutes that have nothing yet.
  fill(found, next, step) {
    const now = Math.floor(Date.now() / 60000), taken = new Set();
    for (const row of this.rows) for (let i = 0; i < row.n; i++) taken.add(row.t + i);
    for (const [number, steps, values] of found) {
      const minutes = Math.round(steps * step / 60), end = Math.floor((this.zero + number * step) / 60);
      const added = [];
      // The radio divided by one step.
      values.used /= steps;
      values.own /= steps;
      for (let t = end - minutes + 1, run; t <= end; t++) {
        if (taken.has(t) || t <= this.cleared || t > now) run = undefined;
        else {
          if (!run) added.push(run = {...values, t, n:0});
          run.n++;
          taken.add(t);
        }
      }
      for (const row of added) for (const name of SAMPLE_COUNTS) if (row[name] !== undefined) row[name] *= row.n / minutes;
      this.rows.push(...added);
    }
    this.rows.sort((a, b) => a.t - b.t);
    this.next = next;
    this.save(now);
  }
}

// How much a counter went up. One that went back started at 0 again.
const sampleRise = (now, before, name, restarted) => now[name] - (restarted || now[name] < before[name] ? 0 : before[name]);

// Makes rows of what the radio answers, whoever asked for it. Stays when the connection is made again.
class Sampler {
  constructor(key, storage) {
    Object.assign(this, {key, samples:new Samples(key, storage), heard:new Heard(key), last:[], opened:{received:0, sent:0}});
  }

  see(stats, at) {
    const before = this.last[stats.type];
    if (stats.type > 2) return;
    if (stats.type === 2 && before) for (const name in this.opened) this.opened[name] += sampleRise(stats, before, name);
    this.last[stats.type] = {...stats, at};
  }

  // What must be asked for a row of now.
  missing(at) {
    return [0, 1, 2].filter(type => !(at - this.last[type]?.at < 45000));
  }

  // free: memory in bytes.
  take(at, free) {
    if (this.missing(at).length) return;
    const t = Math.floor(at / 60000), before = this.base, [core, radio, packets] = this.last, n = t - before?.t;
    const kinds = {...this.heard.kinds};
    this.base = {t, last:[...this.last], kinds};
    // One reading has no rate, and after a longer time away nobody knows when it was busy.
    if (!(n > 0 && n < 4)) return;
    const [oldCore, oldRadio, oldPackets] = before.last, restarted = core.uptime < oldCore.uptime;
    const percent = name => sampleRise(radio, oldRadio, name, restarted) / (radio.at - oldRadio.at) * 1e5;
    const own = percent("txAir"), row = {t:before.t + 1, n, own, used:Math.min(100, own + percent("rxAir")), noise:radio.noise};
    // The signal of the last packet means nothing before there was one, and 0 mV is no battery.
    if (packets.received) Object.assign(row, {rssi:radio.rssi, snr:radio.snr});
    if (core.mv) row.mv = core.mv;
    if (free) row.free = Math.round(free / 1024);
    for (const name of SAMPLE_COUNTS) row[name] = name in kinds ? kinds[name] - before.kinds[name] : sampleRise(packets, oldPackets, name, restarted);
    // A start of the radio after the oldest row that has no mark yet.
    const start = Math.floor((core.at / 1000 - core.uptime) / 60), {rows} = this.samples.sync();
    if (start > (rows[0]?.t ?? before.t) && !rows.some(old => Math.abs(old.reset - start) < 5)) row.reset = start;
    this.samples.add(row);
  }
}

// Who is on the air, from the packets that the radio passes on while the page is open.
class Heard {
  constructor(self) {
    Object.assign(this, {self, since:Date.now(), near:new Map(), counts:new Map(), known:new Set(), kinds:Object.fromEntries(PACKET_KINDS.map(name => [name, 0]))});
  }

  save() {
    return {since:this.since, near:[...this.near], counts:[...this.counts]};
  }

  // After a day the count starts again, else the busiest of long ago would stay on top.
  load({since, near, counts}, now = Date.now()) {
    if (![since, ...near.map(row => row[1]), ...counts.map(row => row[1])].every(Number.isFinite)) throw Error("No number");
    this.near = new Map(near);
    if (now - since < 864e5) Object.assign(this, {since, counts:new Map(counts)});
  }

  count(name) {
    const count = this.counts.get(name) || 0;
    if (count || this.counts.size < 500) this.counts.set(name, count + 1);
  }

  // A channel message only has the name that its sender chose.
  said({id, body}) {
    const end = body.indexOf(": ");
    if (typeof id === "number" && end > 0) this.count(body.slice(0, end));
  }

  // b: the pushed frame, with the packet from byte 3. Its layout is in Packet.h.
  hear(b, at, contacts) {
    if (b.length < 4) return;
    this.kinds[packetKind(b[3] >> 2 & 15)]++;
    const route = b[3] & 3, type = b[3] >> 2, i = route % 3 ? 4 : 8, path = b[i];
    const width = 1 + (path >> 6), size = (path & 63) * width, start = i + 1 + size;
    if (type > 15 || !(path < 192) || size > 64 || start + 2 > b.length) return;
    const hex = (from, length) => Companion.hex(b.slice(from, from + length));
    const advert = type === 4 && b.length > start + 100, flags = b[start + 100];
    // Each repeater adds itself to a flood packet, so the last one is the one that was heard.
    if (route < 2 && size) this.near.set(hex(start - width, width), at);
    else if (advert && !size && (flags & 15) === 2) this.near.set(hex(start, 32), at);

    const key = advert ? hex(start, 32) : [0, 1, 2, 8].includes(type) ? hex(start + 1, 1) : "";
    // Channel messages count when they are read, the other types do not say who sent them.
    if (!key || this.self.startsWith(key)) return;
    const packet = type + hex(start, 40);
    if (this.known.has(packet)) return;
    this.known.add(packet);
    if (this.known.size > 200) this.known.delete(this.known.values().next().value);
    const known = [...contacts].filter(contact => contact.key.startsWith(key));
    // The name is after the position, if there is one.
    const name = advert && flags > 127 && new TextDecoder().decode(b.slice(start + (flags & 16 ? 109 : 101)));
    this.count(name || (known.length === 1 && known[0].name) || key.slice(0, 8));
  }

  // How many in the last hour. A short hash and a longer one can be the same repeater.
  repeaters(at) {
    for (const [hash, time] of this.near) if (at - time > 3600000) this.near.delete(hash);
    const all = [...this.near.keys()];
    return all.filter(hash => !all.some(other => other !== hash && other.startsWith(hash))).length;
  }

  // The five that were heard most.
  senders() {
    return [...this.counts].sort((a, b) => b[1] - a[1] || a[0].localeCompare(b[0])).slice(0, 5);
  }
}

// An answer that says no is undefined. A connection that ended says so itself.
async function readRadio(link, data, code) {
  try { return await link.request(data, code); } catch (error) {
    if (error.radio === undefined && !error.disabled) throw error;
  }
}

// Asks the radio for what a history needs: once a minute what nobody else asked, and every five minutes the samples
// that the radio keeps itself. Resolves after the first of those.
async function followRadio({link, device, sampler, isCurrent}) {
  const {cmd} = Companion, {samples} = sampler;
  // alone: this radio keeps no samples. Unknown until it answers.
  let minute, asked, busy, web = device.version >= 14;
  sampler.alone = undefined;
  const read = (...args) => readRadio(link, ...args);

  async function pull() {
    asked = Date.now();
    samples.sync();
    const first = samples.next;
    const ask = number => read(cmd.samples(number), 24);
    let answer = await ask(first);
    sampler.alone = !answer?.samples;
    if (sampler.alone) return samples.changed();
    // Another start of the radio has numbers of its own.
    if (!samples.follows(answer, Date.now()) && first) answer = await ask(0);
    const found = [];
    let next = samples.next;
    while (answer?.samples?.length) {
      // The radio keeps a day. It skips numbers from when it was too busy to measure, and what it counted then is in
      // the first sample after those.
      const start = Math.max(next, answer.count - 86400 / answer.step);
      answer.samples.forEach((values, n) => found.push([answer.first + n, n ? 1 : answer.first - start + 1, values]));
      next = answer.first + answer.samples.length;
      if (next >= answer.count) break;
      answer = await ask(next);
      // It restarted meanwhile. The next time finds that out.
      if (!(answer?.count >= next)) return;
    }
    if (found.length) samples.fill(found, next, answer.step);
    else samples.changed();
  }

  async function tick() {
    if (!isCurrent()) return clearInterval(timer);
    const at = Date.now();
    if (busy || link.updating) return;
    busy = true;
    try {
      if (minute !== Math.floor(at / 60000)) {
        minute = Math.floor(at / 60000);
        for (const type of sampler.missing(at)) await read(cmd.stats(type), 24);
        const status = web && await read(cmd.localCli("get web.status"), 29);
        web = !!status;
        if (isCurrent()) sampler.take(Date.now(), Number(status?.body?.match(/ free=(\d+)/)?.[1]));
      }
      if (!sampler.alone && at - asked >= 300000) await pull();
    } catch {} finally {
      busy = false;
    }
  }
  const timer = setInterval(tick, 10000);
  busy = true;
  try { await pull(); } catch {} finally { busy = false; }
}

if (typeof module !== "undefined") module.exports = {Samples, Sampler, Heard, mergeSamples, packSamples, unpackSamples, followRadio};
