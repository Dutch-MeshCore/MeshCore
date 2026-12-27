// Run by test_webui_neighbours.py, or by hand:
//   node --test scripts/tests/webui_neighbours.test.js
"use strict";
const { test } = require("node:test");
const assert = require("node:assert/strict");
const fs = require("node:fs");
const path = require("node:path");
const vm = require("node:vm");

const SOURCE = path.join(__dirname, "..", "..", "webui", "neighbours.js");
const HOME = [52090000, 5120000];
const GAP = 18 - 1e-6;

/** The page loads the file as a plain script, so everything in it is global. */
function load(globals) {
  const context = vm.createContext(globals || {});
  vm.runInContext(fs.readFileSync(SOURCE, "utf8"), context, { filename: SOURCE });
  return context;
}
const nb = load();

function close(actual, expected, margin, what) {
  assert.ok(Math.abs(actual - expected) <= margin, `${what || ""} ${actual} is not ${expected} within ${margin}`);
}

function key(i) {
  return (0x10000000 + i * 7919).toString(16);
}

/** The position that is this far from self, on a round earth. */
function away(self, km, degrees) {
  const rad = Math.PI / 180, d = km / 6371, b = degrees * rad, lat = self[0] / 1e6 * rad;
  const to = Math.asin(Math.sin(lat) * Math.cos(d) + Math.cos(lat) * Math.sin(d) * Math.cos(b));
  const lon = Math.atan2(Math.sin(b) * Math.sin(d) * Math.cos(lat), Math.cos(d) - Math.sin(lat) * Math.sin(to));
  return [Math.round(to / rad * 1e6), Math.round(self[1] + lon / rad * 1e6)];
}

function row(i, pos, more) {
  return Object.assign({ key: key(i), name: "Node " + i, pos, snr4: 20, age: 60 * i }, more);
}

function answer(list, self) {
  return { self: self === undefined ? HOME : self, max: 50, list };
}

function times(n, make) {
  return Array.from({ length: n }, (_, i) => make(i));
}

test("offset", () => {
  const north = nb.nbOffset(HOME, [HOME[0] + 100000, HOME[1]]);
  close(north.y, 11.1, 0.05);
  close(north.x, 0, 0.05);
  const east = nb.nbOffset(HOME, [HOME[0], HOME[1] + 100000]);
  close(east.x, 6.8, 0.05);
  close(east.y, 0, 0.05);
});

test("offset close to the real distance", () => {
  for (const [lat, part] of [[52, 0.01], [69, 0.02]]) {
    const self = [lat * 1e6, 5120000];
    for (let i = 0; i < 16; i++) {
      const o = nb.nbOffset(self, away(self, 200, i * 22.5));
      close(Math.hypot(o.x, o.y), 200, 200 * part, `${lat} north, ${i * 22.5} degrees:`);
    }
  }
});

test("offset across the date line", () => {
  close(nb.nbOffset([0, 179900000], [0, -179900000]).x, 22.2, 0.05);
  close(nb.nbOffset([0, -179900000], [0, 179900000]).x, -22.2, 0.05);
});

test("scale", () => {
  for (const [km, step, rings] of [[0, 0.1, 1], [4.2, 2, 3], [40, 10, 4], [200, 50, 4]]) {
    const s = nb.nbScale(km);
    assert.deepEqual([s.step, s.rings], [step, rings], km + " km");
  }
  for (let i = 0; i <= 2000; i++) {
    const s = nb.nbScale(i / 10);
    assert.ok(s.rings >= 1 && s.rings <= 4, i / 10 + " km");
    assert.ok(s.step * s.rings >= i / 10, i / 10 + " km");
  }
});

test("far", () => {
  const near = row(1, away(HOME, 8, 90));
  const alone = nb.nbPlace(answer([near]));
  const far = nb.nbPlace(answer([near, row(2, away(HOME, 600, 0))]));
  assert.equal(far.items[1].state, "far");
  close(far.items[1].km, 600, 6);
  assert.equal(far.dots.length, 1);
  assert.equal(far.dots[0].id, key(1));
  assert.deepEqual([far.step, far.rings], [alone.step, alone.rings]);
  const edge = nb.nbPlace(answer([row(1, away(HOME, 199, 0))]));
  assert.equal(edge.items[0].state, "map");
  assert.equal(edge.dots.length, 1);
});

test("none", () => {
  const none = nb.nbPlace(answer([row(1, null)]));
  assert.equal(none.items[0].state, "none");
  assert.equal(none.items[0].km, null);
  assert.equal(none.dots.length, 0);
  const noself = nb.nbPlace(answer([row(1, null), row(2, HOME)], null));
  assert.deepEqual(noself.items.map((i) => [i.state, i.km]), [["noself", null], ["noself", null]]);
  assert.equal(noself.dots.length, 0);
});

test("items hold the facts, last heard first", () => {
  const items = nb.nbPlace(answer([
    row(1, away(HOME, 30, 225), { age: null }), row(2, null, { age: 90, snr4: -29 }), row(3, null, { age: 0 }),
  ])).items;
  assert.deepEqual(items.map((i) => i.key), [key(3), key(2), key(1)]);
  assert.equal(items[1].snr, -7.25);
  assert.equal(items[1].name, "Node 2");
  assert.equal(items[2].age, null);
  assert.equal(items[2].dir, "SW");
});

test("dots stay apart", () => {
  const spot = away(HOME, 20, 70);
  const cases = {
    "one spot": times(50, (i) => row(i, spot)),
    "one spot at the edge": times(50, (i) => row(i, away(HOME, 200, 90))),
    "spot of the node": times(50, (i) => row(i, HOME)),
    "close by and one far": times(50, (i) => row(i, away(HOME, i / 50, i * 77))).concat(row(50, away(HOME, 190, 10))),
  };
  for (const [name, list] of Object.entries(cases)) {
    const dots = nb.nbPlace(answer(list)).dots;
    assert.equal(dots.length, list.length, name);
    dots.forEach((a, i) => {
      assert.ok(a.x >= 0 && a.x <= 360 && a.y >= 0 && a.y <= 360, `${name}: ${a.id} is outside the box`);
      assert.ok(Math.hypot(a.x - 180, a.y - 180) >= GAP, `${name}: ${a.id} is on the node`);
      dots.slice(i + 1).forEach((b) =>
        assert.ok(Math.hypot(a.x - b.x, a.y - b.y) >= GAP, `${name}: ${a.id} is on ${b.id}`));
    });
  }
});

test("dots stay put", () => {
  const list = times(50, (i) => row(i, i % 3 ? away(HOME, i % 7, 40) : HOME));
  const other = list.map((r, i) => Object.assign({}, r, { age: i % 5 ? 7000 - i * 11 : null })).reverse();
  const spots = (data) => new Map(nb.nbPlace(answer(data)).dots.map((d) => [d.id, d.x + "," + d.y]));
  const before = spots(list), after = spots(other);
  assert.equal(before.size, 50);
  before.forEach((spot, id) => assert.equal(after.get(id), spot, id));
});

test("true spot", () => {
  const placed = nb.nbPlace(answer([row(1, [HOME[0] + 100000, HOME[1]])]));
  const dot = placed.dots[0];
  assert.equal(dot.x, 180);
  assert.equal(dot.tx, 180);
  assert.equal(dot.y, dot.ty);
  assert.ok(dot.y < 180);
  assert.equal(placed.items[0].dir, "N");
});

test("same key start", () => {
  const placed = nb.nbPlace(answer([row(1, null, { name: "a" }), row(1, HOME, { name: "b" }), row(1, HOME, { name: "c" })]));
  assert.deepEqual(placed.items.map((i) => i.name).sort(), ["a", "b", "c"]);
  assert.deepEqual(placed.items.map((i) => i.id).sort(), [key(1), key(1) + "/2", key(1) + "/3"]);
});

test("nearest", () => {
  const dots = [{ id: "a", x: 100, y: 100 }, { id: "b", x: 130, y: 100 }];
  assert.equal(nb.nbNearest(dots, 90, 100), "a");
  assert.equal(nb.nbNearest(dots, 118, 100), "b");
  assert.equal(nb.nbNearest(dots, 100, 130), null);
  assert.equal(nb.nbNearest([], 100, 100), null);
});
