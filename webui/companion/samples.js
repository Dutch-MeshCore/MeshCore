"use strict";

// The history behind the graphs of the Status page, in localStorage. A row counts for some minutes in a row:
// {t: the first one, in minutes since 1970, n: how many, ...values}. A value that is not known is not there.

// Name, steps for each unit in storage, and what is added first because it can be below 0.
const SAMPLE_FIELDS = [["used",100,0], ["own",100,0], ["noise",4,200], ["rssi",4,200], ["snr",4,200], ["mv",1,0], ["free",1,0],
  ["received",1,0], ["sent",1,0], ["errors",1,0]];
// These add up. Of the others the average counts.
const SAMPLE_COUNTS = ["received", "sent", "errors"];
const SAMPLE_DAY = 1440, SAMPLE_ROW = 14;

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
    this.save(Math.floor(Date.now() / 60000));
  }
}

// How much a counter went up. One that went back started at 0 again.
const sampleRise = (now, before, name, restarted) => now[name] - (restarted || now[name] < before[name] ? 0 : before[name]);

// Makes rows of what the radio answers, whoever asked for it. Stays when the connection is made again.
class Sampler {
  constructor(key, storage) {
    Object.assign(this, {key, samples:new Samples(key, storage), last:[]});
  }

  see(stats, at) {
    if (stats.type < 3) this.last[stats.type] = {...stats, at};
  }

  // What must be asked for a row of now.
  missing(at) {
    return [0, 1, 2].filter(type => !(at - this.last[type]?.at < 45000));
  }

  // free: memory in bytes.
  take(at, free) {
    if (this.missing(at).length) return;
    const t = Math.floor(at / 60000), before = this.base, [core, radio, packets] = this.last, n = t - before?.t;
    this.base = {t, last:[...this.last]};
    // One reading has no rate, and after a longer time away nobody knows when it was busy.
    if (!(n > 0 && n < 4)) return;
    const [oldCore, oldRadio, oldPackets] = before.last, restarted = core.uptime < oldCore.uptime;
    const percent = name => sampleRise(radio, oldRadio, name, restarted) / (radio.at - oldRadio.at) * 1e5;
    const own = percent("txAir"), row = {t:before.t + 1, n, own, used:Math.min(100, own + percent("rxAir")), noise:radio.noise};
    // The signal of the last packet means nothing before there was one, and 0 mV is no battery.
    if (packets.received) Object.assign(row, {rssi:radio.rssi, snr:radio.snr});
    if (core.mv) row.mv = core.mv;
    if (free) row.free = Math.round(free / 1024);
    for (const name of SAMPLE_COUNTS) row[name] = sampleRise(packets, oldPackets, name, restarted);
    // A start of the radio after the oldest row that has no mark yet.
    const start = Math.floor((core.at / 1000 - core.uptime) / 60), {rows} = this.samples.sync();
    if (start > (rows[0]?.t ?? before.t) && !rows.some(old => Math.abs(old.reset - start) < 5)) row.reset = start;
    this.samples.add(row);
  }
}

// An answer that says no is undefined. A connection that ended says so itself.
async function readRadio(link, data, code) {
  try { return await link.request(data, code); } catch (error) {
    if (error.radio === undefined && !error.disabled) throw error;
  }
}

// Asks the radio once a minute for what a history needs and nobody else asked.
function followRadio({link, device, sampler, isCurrent}) {
  const {cmd} = Companion;
  let minute, busy, web = device.version >= 14;
  const read = (...args) => readRadio(link, ...args);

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
    } catch {} finally {
      busy = false;
    }
  }
  const timer = setInterval(tick, 10000);
}

if (typeof module !== "undefined") module.exports = {Samples, Sampler, mergeSamples, packSamples, unpackSamples, followRadio};
