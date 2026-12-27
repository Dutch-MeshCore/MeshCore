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
const nb = load({ document: { addEventListener() {} } });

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

/* ---------- the tab, with a small stand-in for the browser ---------- */

class Element {
  constructor(page, tag) {
    Object.assign(this, { page, tagName: tag, parentNode: null, childNodes: [], attrs: {}, heard: {}, moves: 0, own: "" });
    const names = () => (this.attrs.class || "").split(" ").filter(Boolean);
    this.classList = {
      contains: (c) => names().includes(c),
      toggle: (c, on) => { this.attrs.class = names().filter((n) => n !== c).concat(on ? [c] : []).join(" "); },
    };
  }
  get children() { return this.childNodes; }
  get lastChild() { return this.childNodes[this.childNodes.length - 1] || null; }
  get textContent() { return this.own + this.childNodes.map((c) => c.textContent).join(""); }
  set textContent(text) {
    this.childNodes.slice().forEach((c) => this.removeChild(c));
    this.own = String(text);
  }
  setAttribute(name, value) { this.attrs[name] = String(value); }
  getAttribute(name) { return name in this.attrs ? this.attrs[name] : null; }
  contains(other) {
    for (let e = other; e; e = e.parentNode) if (e === this) return true;
    return false;
  }
  removeChild(child) {
    assert.equal(child.parentNode, this);
    if (child.contains(this.page.document.activeElement)) this.page.document.activeElement = this.page.body;
    this.childNodes.splice(this.childNodes.indexOf(child), 1);
    child.parentNode = null;
    child.moves++;
    return child;
  }
  appendChild(child) { return this.insertBefore(child, null); }
  insertBefore(child, before) {
    if (child.parentNode) child.parentNode.removeChild(child);
    this.childNodes.splice(before ? this.childNodes.indexOf(before) : this.childNodes.length, 0, child);
    child.parentNode = this;
    return child;
  }
  focus(options) {
    assert.equal(options && options.preventScroll, true);
    this.page.document.activeElement = this;
  }
  addEventListener(type, listener) { (this.heard[type] = this.heard[type] || []).push(listener); }
  click(at) {
    const event = Object.assign({ target: this }, at);
    for (let e = this; e; e = e.parentNode) (e.heard.click || []).forEach((listener) => listener(event));
  }
  getBoundingClientRect() { return { left: 20, top: 50, width: 180, height: 180 }; }
  all(test) { return this.childNodes.flatMap((c) => (test(c) ? [c] : []).concat(c.all(test))); }
  byTag(tag) { return this.all((e) => e.tagName === tag); }
  byClass(name) { return this.all((e) => e.classList.contains(name)); }
}

/** The tab as in index.html, with requests and timers in the hands of the test. */
function open() {
  const page = { requests: [], timers: new Map(), ids: {} };
  const heard = {};
  let timer = 0;
  page.body = new Element(page, "body");
  for (const id of ["t-neighbours", "nb-about", "nb-info", "nb-map", "nb-list"]) {
    page.ids[id] = page.body.appendChild(new Element(page, "div"));
  }
  page.document = {
    hidden: false,
    activeElement: page.body,
    createElement: (tag) => new Element(page, tag),
    createElementNS: (space, tag) => new Element(page, tag),
    addEventListener: (type, listener) => { heard[type] = listener; },
  };
  page.hide = (hidden) => { page.document.hidden = hidden; heard.visibilitychange(); };
  page.nb = load({
    document: page.document,
    $: (selector) => page.ids[selector.slice(1)],
    api: (url, options) => new Promise((resolve, reject) => page.requests.push({ url, options, resolve, reject })),
    setTimeout: (run, ms) => { page.timers.set(++timer, { run, ms }); return timer; },
    clearTimeout: (id) => page.timers.delete(id),
  });
  page.map = page.ids["nb-map"];
  page.list = page.ids["nb-list"];
  page.rows = () => page.list.byTag("button");
  page.row = (i) => page.rows().find((b) => b.textContent.includes("Node " + i));
  /** Settles the last request, and waits until the page is done with it. */
  page.settle = async (how, value) => {
    page.requests[page.requests.length - 1][how](value);
    await new Promise((resolve) => setImmediate(resolve));
  };
  /** The time until the next request, which is then sent. */
  page.next = () => {
    assert.equal(page.timers.size, 1);
    const [[id, { run, ms }]] = page.timers;
    page.timers.delete(id);
    run();
    return ms;
  };
  return page;
}

const NEAR = [HOME[0] + 100000, HOME[1]];

test("list has the facts", () => {
  const page = open();
  page.nb.nbRender(answer([
    row(1, NEAR, { name: "Utrecht", snr4: -29, age: 120 }), row(2, null, { name: "", age: null }),
    row(3, away(HOME, 600, 0), { name: "Far" }),
  ]));
  const text = page.rows().map((b) => b.textContent);
  for (const fact of ["Utrecht", key(1), "11 km N", "-7.25 dB", "2 min ago"]) assert.ok(text[0].includes(fact), fact);
  assert.ok(text[1].includes("position unlikely (600 km)"), text[1]);
  assert.equal(page.rows()[2].byTag("bdi")[0].textContent, key(2));
  for (const fact of ["no position", "last heard: unknown"]) assert.ok(text[2].includes(fact), fact);
  assert.ok(page.ids["nb-about"].textContent.includes("the last 50 until"));
});

test("age and distance", () => {
  const page = open();
  const ages = { 0: "just now", 59: "just now", 60: "1 min ago", 3599: "59 min ago", 3600: "1 h ago", 172799: "47 h ago", 172800: "2 days ago" };
  for (const [age, text] of Object.entries(ages)) assert.equal(page.nb.nbAge(+age), text);
  for (const [km, text] of [[0.02, "0 km"], [0.44, "0.4 km E"], [9.94, "9.9 km E"], [9.96, "10 km E"], [23.6, "24 km E"]]) {
    assert.equal(page.nb.nbWhere({ state: "map", km, dir: "E" }), text);
  }
});

test("names are text", () => {
  const page = open();
  page.nb.nbRender(answer([row(1, NEAR, { name: "<b>x</b>" })]));
  page.nb.nbSelect(key(1));
  const names = page.list.byTag("bdi");
  assert.equal(names.length, 1);
  assert.equal(names[0].textContent, "<b>x</b>");
  assert.equal(page.body.byTag("b").length, 0);
  // Also on the map the name stands alone, so it cannot turn the text around it.
  const label = page.map.byClass("nb-name");
  assert.equal(label.length, 1);
  assert.equal(label[0].textContent, "<b>x</b>");
});

test("map or hint", () => {
  const page = open();
  const list = [row(1, NEAR), row(2, HOME), row(3, null), row(4, away(HOME, 600, 0))];
  page.nb.nbRender(answer(list));
  const svg = page.map.byClass("nb-svg")[0];
  assert.equal(svg.getAttribute("role"), "img");
  assert.match(svg.getAttribute("aria-label"), /\b2 neighbours\b.*list/);
  assert.equal(page.map.byClass("nb-ring").length, 3);
  assert.equal(page.map.byClass("nb-dot").length, 2);
  assert.ok(page.map.textContent.includes("15 km"));
  assert.equal(page.map.all((e) => e.getAttribute("tabindex") !== null).length, 0);
  page.nb.nbRender(answer(list, null));
  assert.equal(page.map.byClass("nb-svg").length, 0);
  assert.match(page.map.textContent, /^Set the latitude and longitude of this node on the Radio tab to see the map\.$/);
  assert.equal(page.rows().length, 4);
});

test("distances keep clear of the dots", () => {
  const page = open();
  const labels = () => page.map.byTag("text").filter((t) => t.textContent.endsWith(" km"))
    .map((t) => [+t.getAttribute("x"), +t.getAttribute("y") - 4.5]);
  page.nb.nbRender(answer([row(1, away(HOME, 9, 0))]));
  assert.ok(labels().every(([x, y]) => x === 180 && y > 180));
  const list = [row(1, away(HOME, 9, 180)), row(2, away(HOME, 5, 135)), row(3, away(HOME, 5, 225))];
  page.nb.nbRender(answer(list));
  const dots = page.nb.nbPlace(answer(list)).dots;
  for (const [x, y] of labels()) for (const d of dots) assert.ok(Math.hypot(d.x - x, d.y - y) >= 26, d.id);
});

test("a selected name stays inside the map", () => {
  const page = open();
  for (const degrees of [0, 45, 90, 135, 180, 225, 270, 315]) {
    page.nb.nbRender(answer([row(1, away(HOME, 195, degrees), { name: "Fifteen letters" })]));
    page.nb.nbSelect(key(1));
    const name = page.map.byClass("nb-name")[0], x = +name.getAttribute("x"), y = +name.getAttribute("y");
    assert.ok(x >= 67 && x <= 293 && y >= 14 && y <= 356, `${degrees} degrees: ${x},${y}`);
  }
});

test("a selected name covers no other dot when there is room", () => {
  const page = open();
  // The other one is above the selected one, and then below it.
  for (const other of [[11000, 0], [-11000, 0]]) {
    const spot = [HOME[0], HOME[1] + 100000];
    page.nb.nbRender(answer([row(1, spot), row(2, [spot[0] + other[0], spot[1]])]));
    page.nb.nbSelect(key(1));
    const y = +page.map.byClass("nb-name")[0].getAttribute("y");
    assert.equal(y > 180, other[0] > 0);
  }
});

test("nobody heard", () => {
  const page = open();
  page.nb.nbRender(answer([]));
  assert.equal(page.ids["nb-info"].textContent, "No neighbours heard yet.");
  assert.equal(page.map.byClass("nb-svg").length, 0);
  page.nb.nbRender(answer([row(1, NEAR)]));
  assert.equal(page.ids["nb-info"].textContent, "");
  assert.equal(page.map.byClass("nb-svg").length, 1);
});

test("the map is only drawn again when it changes", () => {
  const page = open();
  page.nb.nbRender(answer([row(1, NEAR, { age: 5 }), row(2, HOME, { age: 9 })]));
  const svg = page.map.byClass("nb-svg")[0];
  page.nb.nbRender(answer([row(2, HOME, { age: 1 }), row(1, NEAR, { age: 70 })]));
  assert.equal(page.map.byClass("nb-svg")[0], svg);
  page.nb.nbRender(answer([row(1, NEAR, { snr4: -80 }), row(2, HOME)]));
  assert.notEqual(page.map.byClass("nb-svg")[0], svg);
});

test("focus stays", () => {
  const page = open();
  page.nb.nbRender(answer([row(1, NEAR), row(2, null), row(3, null)]));
  const button = page.row(2), line = button.parentNode;
  button.focus({ preventScroll: true });
  page.nb.nbRender(answer([row(1, NEAR, { age: 70 }), row(2, null, { age: 130 }), row(3, null, { age: 190 })]));
  assert.equal(page.document.activeElement, button);
  assert.equal(line.moves, 0);
  assert.ok(button.textContent.includes("2 min ago"));
  page.nb.nbRender(answer([row(1, NEAR, { age: 70 }), row(2, null, { age: 1 }), row(3, null, { age: 9 })]));
  assert.equal(page.rows()[0], button);
  assert.ok(line.moves > 0);
  assert.equal(page.document.activeElement, button);
  page.nb.nbRender(answer([row(1, NEAR)]));
  assert.equal(page.rows().length, 1);
  assert.equal(page.document.activeElement, page.body);
});

test("selection stays", () => {
  const page = open();
  page.nb.nbRender(answer([row(1, NEAR), row(2, HOME)]));
  const selected = () => [
    page.rows().filter((b) => b.getAttribute("aria-pressed") === "true").map((b) => b.byTag("bdi")[0].textContent),
    page.map.byClass("nb-dot").filter((d) => d.classList.contains("nb-on")).map((d) => d.textContent),
  ];
  assert.deepEqual(selected(), [[], []]);
  page.row(1).click();
  assert.deepEqual(selected(), [["Node 1"], ["Node 1"]]);
  page.nb.nbRender(answer([row(2, HOME, { age: 1 }), row(1, NEAR, { age: 300 })]));
  assert.deepEqual(selected(), [["Node 1"], ["Node 1"]]);
  page.row(2).click();
  assert.deepEqual(selected(), [["Node 2"], ["Node 2"]]);
  page.row(2).click();
  assert.deepEqual(selected(), [[], []]);
});

test("tap selects", () => {
  const page = open();
  const data = answer([row(1, NEAR), row(2, null)]);
  page.nb.nbRender(data);
  const dot = page.nb.nbPlace(data).dots[0];
  // The map is 180 pixels wide on the screen, so half a pixel per unit.
  const tap = (x, y) => page.map.byClass("nb-svg")[0].click({ clientX: 20 + x / 2, clientY: 50 + y / 2 });
  tap(dot.x + 40, dot.y);
  assert.equal(page.row(1).getAttribute("aria-pressed"), "false");
  tap(dot.x + 12, dot.y - 12);
  assert.equal(page.row(1).getAttribute("aria-pressed"), "true");
  tap(dot.x + 40, dot.y);
  assert.equal(page.row(1).getAttribute("aria-pressed"), "true");
});

test("polling", async () => {
  const page = open();
  page.nb.nbStart();
  page.nb.nbStart();
  assert.equal(page.requests.length, 1);
  assert.equal(page.requests[0].url, "/api/neighbours");
  await page.settle("resolve", { state: "pending" });
  assert.equal(page.next(), 1000);
  await page.settle("resolve", answer([row(1, NEAR)]));
  assert.equal(page.rows().length, 1);
  assert.equal(page.next(), 10000);
  await page.settle("reject", new Error("connection"));
  assert.equal(page.rows().length, 1);
  assert.notEqual(page.ids["nb-info"].textContent, "");
  assert.equal(page.next(), 10000);
  assert.equal(page.requests.length, 4);

  page.nb.nbStop();
  await page.settle("resolve", answer([]));
  assert.equal(page.timers.size, 0);

  page.nb.nbStart();
  await page.settle("resolve", answer([]));
  page.hide(true);
  assert.equal(page.timers.size, 0);
  page.nb.nbStart();
  assert.equal(page.requests.length, 5);
  page.hide(false);
  assert.equal(page.requests.length, 6);
  page.hide(true);
  page.hide(false);
  assert.equal(page.requests.length, 6);
  page.hide(true);
  await page.settle("resolve", answer([]));
  assert.equal(page.timers.size, 0);
  page.nb.nbStop();
  page.hide(false);
  assert.equal(page.requests.length, 6);
});

test("an answer that hangs is given up", () => {
  const page = open();
  page.nb.nbStart();
  // api() gives up after this many ms, and then the test above applies: again in 10 seconds
  const { timeout } = page.requests[0].options;
  assert.ok(timeout > 0 && timeout <= 10000, timeout);
});

test("starts again only when the tab is open", () => {
  const page = open();
  page.ids["t-neighbours"].classList.toggle("hide", true);
  page.nb.nbResume();
  assert.equal(page.requests.length, 0);
  page.ids["t-neighbours"].classList.toggle("hide", false);
  page.nb.nbResume();
  assert.equal(page.requests.length, 1);
});

test("logout empties", async () => {
  const page = open();
  page.nb.nbStart();
  await page.settle("resolve", answer([row(1, NEAR)]));
  page.nb.nbSelect(key(1));
  page.next();
  page.nb.nbClear();
  assert.equal(page.body.textContent, "");
  // Logged in again while the old answer is still on its way
  page.nb.nbStart();
  assert.equal(page.requests.length, 2);
  await page.settle("resolve", answer([row(1, NEAR)]));
  assert.equal(page.body.textContent, "");
  assert.equal(page.next(), 0);
  await page.settle("resolve", answer([row(1, NEAR)]));
  assert.equal(page.row(1).getAttribute("aria-pressed"), "false");
  page.nb.nbClear();
  assert.equal(page.body.textContent, "");
  assert.equal(page.timers.size, 0);
});
