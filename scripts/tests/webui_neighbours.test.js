// Run by test_webui_neighbours.py, or by hand:
//   node --test scripts/tests/webui_neighbours.test.js
"use strict";
const { test } = require("node:test");
const assert = require("node:assert/strict");
const fs = require("node:fs");
const path = require("node:path");
const vm = require("node:vm");

const SOURCE = path.join(__dirname, "..", "..", "webui", "neighbours.js");
const INDEX = path.join(__dirname, "..", "..", "webui", "index.html");
const HOME = [52090000, 5120000];
const GAP = 18 - 1e-6;

/** The page loads the file as a plain script, so everything in it is global. */
function load(globals) {
  const context = vm.createContext(globals || {});
  vm.runInContext(fs.readFileSync(SOURCE, "utf8"), context, { filename: SOURCE });
  return context;
}
const nb = load({ document: { addEventListener() {} }, $: () => ({ addEventListener() {} }) });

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

test("a dot to the east, and a moved dot", () => {
  const east = nb.nbPlace(answer([row(1, away(HOME, 9.9, 90))])).dots[0];
  close(east.x, 338.4, 2);
  close(east.y, 180, 2);
  const spot = away(HOME, 10, 90);
  const [stays, moved] = nb.nbPlace(answer([row(1, spot), row(2, spot)])).dots;
  assert.deepEqual([stays.x, stays.y], [stays.tx, stays.ty]);
  assert.deepEqual([moved.tx, moved.ty], [stays.x, stays.y]);
  assert.ok(Math.hypot(moved.x - moved.tx, moved.y - moved.ty) >= GAP);
});

test("signal marks", () => {
  assert.deepEqual([20, 0, -0.25, -10, -10.25, -20].map((snr) => nb.nbKind(snr)), [0, 0, 1, 1, 2, 2]);
});

test("a name that shows nothing gives way to the key", () => {
  const names = ["", "   ", "\u202e\u200b\u2066", "\u00a0\u3000\ufeff", "\u200fa", "\u0634"];
  const items = nb.nbPlace(answer(names.map((name, i) => row(i, null, { name })))).items;
  assert.deepEqual(Array.from(items, (i) => i.name), ["", "", "", "", "\u200fa", "\u0634"]);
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
      add: (c) => this.classList.toggle(c, true),
      remove: (c) => this.classList.toggle(c, false),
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
  getComputedTextLength() { return this.textContent.length * this.page.letter; }
  getBoundingClientRect() { return { left: 20, top: 50, width: 180, height: 180 }; }
  all(test) { return this.childNodes.flatMap((c) => (test(c) ? [c] : []).concat(c.all(test))); }
  byTag(tag) { return this.all((e) => e.tagName === tag); }
  byClass(name) { return this.all((e) => e.classList.contains(name)); }
}

/** The tab as in index.html, with requests and timers in the hands of the test. */
function open() {
  const page = { requests: [], timers: new Map(), ids: {}, letter: 8 };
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
  /** Moves the focus to another element, or away from the page's elements. */
  page.focus = (element) => {
    const from = page.document.activeElement;
    page.document.activeElement = element || page.body;
    if (page.ids["nb-list"].contains(from)) page.ids["nb-list"].heard.focusout.forEach((f) => f.call(page.ids["nb-list"], { relatedTarget: element || null }));
  };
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
  assert.match(page.map.textContent, /^Set the latitude and longitude of this node on the Radio tab to see the map\.SNR 0 dB/);
  assert.equal(page.map.byClass("nb-k3").length, 0);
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
  const name = "Thirty-one letters and no space";
  for (const letter of [5, 9, 15]) for (const degrees of [0, 45, 90, 135, 180, 225, 270, 315]) {
    page.letter = letter;
    page.nb.nbClear();
    page.nb.nbRender(answer([row(1, away(HOME, 195, degrees), { name })]));
    page.nb.nbSelect(key(1));
    const label = page.map.byClass("nb-name")[0], half = label.getComputedTextLength() / 2;
    const x = +label.getAttribute("x"), y = +label.getAttribute("y"), what = `${letter}, ${degrees} degrees: ${x},${y}`;
    assert.ok(x - half >= 4 && x + half <= 356 && y >= 14 && y <= 356, what);
    if (letter < 15) assert.equal(label.textContent, name);
    else assert.match(label.textContent, /^Thirty-one letters.*[^ ]…$/);
    assert.equal(page.list.byTag("bdi")[0].textContent, name);
  }
});

test("a cut name keeps its last sign whole", () => {
  const page = open();
  for (const letter of [40, 41, 45, 50, 60]) {
    page.letter = letter;
    page.nb.nbClear();
    page.nb.nbRender(answer([row(1, NEAR, { name: "\u{1f600}".repeat(7) })]));
    page.nb.nbSelect(key(1));
    assert.match(page.map.byClass("nb-name")[0].textContent, /^(\u{1f600})+…$/u);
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

test("the map is drawn where the dots are", () => {
  const page = open();
  const list = [row(1, away(HOME, 9, 90)), row(2, away(HOME, 9, 90), { snr4: -80 }), row(3, away(HOME, 5, 200))];
  page.nb.nbRender(answer(list));
  const at = (e) => e.byTag("circle").map((c) => c.getAttribute("cx") + "," + c.getAttribute("cy"));
  const dots = Array.from(page.nb.nbPlace(answer(list)).dots);
  assert.deepEqual(page.map.byClass("nb-dot").map((d) => at(d)[0]).sort(), dots.map((d) => d.x + "," + d.y).sort());
  const moved = dots.filter((d) => d.x !== d.tx || d.y !== d.ty);
  assert.equal(moved.length, 1);
  assert.deepEqual(page.map.byClass("nb-line").map((l) => l.getAttribute("d")),
    moved.map((d) => `M${d.tx} ${d.ty}L${d.x} ${d.y}`));
  assert.ok(page.map.textContent.includes("moved dot"));
  // The far one, and only that one, is an open ring
  assert.equal(page.map.byClass("nb-svg")[0].byClass("nb-k2").length, 1);
});

test("nobody with a position", () => {
  const page = open();
  page.nb.nbRender(answer([row(1, null), row(2, away(HOME, 600, 0))]));
  assert.equal(page.map.byClass("nb-svg").length, 0);
  assert.ok(page.map.textContent.includes("SNR 0 dB or higher"));
  assert.equal(page.rows().length, 2);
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

test("rows keep their place while the focus is in the list", () => {
  const page = open();
  const order = () => page.rows().map((b) => b.byTag("bdi")[0].textContent.slice(5)).join("");
  page.nb.nbRender(answer([row(1, NEAR), row(2, null), row(3, null)]));
  const button = page.row(2), line = button.parentNode;
  page.focus(button);
  page.nb.nbRender(answer([row(1, NEAR, { age: 70 }), row(2, null, { age: 130 }), row(3, null, { age: 190 })]));
  assert.equal(page.document.activeElement, button);
  assert.ok(button.textContent.includes("2 min ago"));
  // 2 and 3 are heard again, 4 is new
  const later = [row(1, NEAR, { age: 70 }), row(2, null, { age: 5 }), row(3, null, { age: 9 }), row(4, null, { age: 1 })];
  page.nb.nbRender(answer(later));
  assert.equal(order(), "1234");
  assert.equal(line.moves, 0);
  assert.equal(page.document.activeElement, button);
  // From one row to the next is still in the list
  page.focus(page.row(3));
  assert.equal(page.timers.size, 0);
  page.focus(null);
  page.next();
  assert.equal(order(), "4231");
});

test("rows keep their place while a neighbour is selected", () => {
  // Safari gives a tapped button no focus, so this may not depend on the focus.
  const page = open();
  const order = () => page.rows().map((b) => b.byTag("bdi")[0].textContent.slice(5)).join("");
  const list = (...ages) => answer(ages.flatMap((age, i) => (age == null ? [] : [row(i + 1, i ? null : NEAR, { age })])));
  page.nb.nbRender(list(10, 20, 30));
  page.row(2).click();
  assert.equal(page.document.activeElement, page.body);
  page.nb.nbRender(list(10, 5, 3, 1));
  assert.equal(order(), "1234");
  // Pressed again: neither selected nor in focus
  page.row(2).click();
  assert.equal(order(), "4321");

  // Focus without a selection, also after the selection is taken away
  page.focus(page.row(2));
  page.row(2).click();
  page.row(2).click();
  page.nb.nbRender(list(1, 2, 3, 4));
  assert.equal(order(), "4321");
  page.focus(null);
  page.next();
  assert.equal(order(), "1234");

  // A selected neighbour that has gone holds nothing
  page.nb.nbSelect(key(2));
  page.nb.nbRender(list(9, null, 3, 1));
  assert.equal(order(), "431");
  page.nb.nbRender(list(1, null, 3, 9));
  assert.equal(order(), "134");
});

test("the row with the focus is gone", () => {
  const page = open();
  page.nb.nbRender(answer([row(1, NEAR), row(2, null), row(3, null)]));
  page.focus(page.row(2));
  page.nb.nbRender(answer([row(1, NEAR, { age: 9 }), row(3, null, { age: 1 })]));
  assert.equal(page.document.activeElement, page.body);
  assert.deepEqual(page.rows().map((b) => b.byTag("bdi")[0].textContent), ["Node 3", "Node 1"]);
  page.nb.nbRender(answer([row(1, NEAR, { age: 1 }), row(3, null, { age: 9 })]));
  assert.deepEqual(page.rows().map((b) => b.byTag("bdi")[0].textContent), ["Node 1", "Node 3"]);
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

test("tells api() when nobody waits for the answer", async () => {
  const page = open();
  page.nb.nbStart();
  const { wanted } = page.requests[0].options;
  assert.equal(wanted(), true);
  page.document.hidden = true;
  assert.equal(wanted(), false);
  page.document.hidden = false;
  page.nb.nbStop();
  assert.equal(wanted(), false);
  await page.settle("reject", new Error("stopped"));
  assert.ok(!page.ids["nb-info"].textContent.includes("No answer"));
  page.nb.nbStart();
  const again = page.requests[1].options.wanted;
  page.nb.nbClear();
  page.nb.nbStart();
  assert.equal(again(), false);
});

test("an answer after leaving the tab is not drawn", async () => {
  const page = open();
  page.nb.nbStart();
  page.nb.nbStop();
  await page.settle("resolve", answer([row(1, NEAR)]));
  assert.equal(page.rows().length, 0);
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

/* ---------- the places in index.html that this tab depends on ---------- */

/** A function or statement of index.html, up to its closing brace in the first column. */
function piece(start) {
  const lines = fs.readFileSync(INDEX, "utf8").split(/\r?\n/);
  const from = lines.findIndex((line) => line.startsWith(start));
  assert.notEqual(from, -1, start);
  const count = (c) => lines[from].split(c).length;
  if (count("{") === count("}")) return lines[from];
  const to = lines.findIndex((line, i) => i > from && line.startsWith("}"));
  return lines.slice(from, to + 1).join("\n");
}

/** Runs these pieces with stand-ins; every name in `calls` writes itself down when it is called. */
function part(starts, calls, globals) {
  const page = { called: [], ids: {}, tabs: [] };
  const $ = (selector) => page.ids[selector] = page.ids[selector] || new Element(page, "div");
  page.context = Object.assign({ $, $$: () => page.tabs, document: { body: new Element(page, "body") }, st: { logins: 0 } }, globals);
  for (const name of calls) page.context[name] = () => { page.called.push(name); };
  vm.runInContext(starts.map(piece).join("\n"), vm.createContext(page.context));
  return page;
}
const settled = () => new Promise((resolve) => setImmediate(resolve));

test("signing out empties the tab, logging in fills it", () => {
  const page = part(["function showLogin(", "function enterApp("], ["show", "nbClear", "nbResume"],
    { loadConfig: () => new Promise(() => {}) });
  page.context.showLogin();
  assert.deepEqual(page.called, ["show", "nbClear"]);
  page.called.length = 0;
  page.context.enterApp();
  assert.deepEqual(page.called, ["show", "nbResume"]);
});

test("the tab starts and stops the requests", () => {
  const page = part(['$("#tabs").addEventListener("click"'], ["nbStart", "nbStop", "startStats", "stopStats", "enterCli"]);
  const names = ["radio", "mqtt", "wifi", "stats", "neighbours", "cli"];
  for (const name of names) {
    page.called.length = 0;
    const button = { dataset: { t: name }, closest: () => button };
    page.ids["#tabs"].click({ target: button });
    assert.equal(page.called.includes("nbStart"), name === "neighbours", name);
    assert.equal(page.called.includes("nbStop"), name !== "neighbours", name);
    for (const other of names) assert.equal(page.ids["#t-" + other].classList.contains("hide"), other !== name, name + " " + other);
  }
});

test("the tab is there with a table and outside the setup", async () => {
  for (const [mode, neighbours, there] of [["lan", true, true], ["lan", undefined, false], ["setup", true, false]]) {
    const page = part(["function boot("], ["setBoardCmds", "showWizard", "showLogin", "enterApp"], {
      shortVer: () => "", setTimeout: () => {},
      api: (url) => Promise.resolve(url === "/api/status" ? { mode, neighbours, auth: true, role: "", board: "" } : {}),
    });
    page.context.boot();
    await settled();
    await settled();
    assert.equal(page.ids['[data-t="neighbours"]'].classList.contains("hide"), !there, `${mode} ${neighbours}`);
    assert.deepEqual(page.called.slice(1), [mode === "setup" ? "showWizard" : "enterApp"]);
  }
});

/** api() with the answers of the node and the waiting time in the hands of the test. */
function requests() {
  const timers = [], sent = [];
  const page = part(["var API_BUSY_WAIT_MS", "function api(", "function apiReply(", '$("#login-form").addEventListener("submit"'],
    ["showLogin", "enterApp"], {
      window: {}, Date, Promise, Error,
      setTimeout: (run) => { timers.push(run); },
      fetch: (url) => new Promise((resolve) => sent.push({ url, reply: async (status, body, busy) => {
        resolve({ status, ok: status < 400, headers: { get: () => (busy ? "1" : null) }, json: () => Promise.resolve(body || {}) });
        await settled();
      } })),
    });
  page.sent = sent;
  page.wait = async () => { timers.shift()(); await settled(); };
  page.login = async () => {
    page.ids["#login-form"].heard.submit[0]({ preventDefault() {} });
    await sent[sent.length - 1].reply(200);
  };
  page.ask = (options) => {
    const result = {};
    page.context.api("/api/x", options).then((j) => { result.answer = j; }, (e) => { result.error = e.message; });
    return result;
  };
  return page;
}

test("a busy node is asked again, but not when nobody waits", async () => {
  const page = requests();
  let wanted = true;
  for (const options of [undefined, { wanted: () => wanted }]) {
    page.sent.length = 0;
    const result = page.ask(options);
    await page.sent[0].reply(503, {}, true);
    await page.wait();
    assert.equal(page.sent.length, 2);
    await page.sent[1].reply(200, { ok: 1 });
    assert.equal(result.answer.ok, 1);
  }
  page.sent.length = 0;
  const result = page.ask({ wanted: () => wanted });
  await page.sent[0].reply(503, {}, true);
  wanted = false;
  await page.wait();
  assert.equal(page.sent.length, 1);
  assert.equal(result.error, "stopped");
});

test("a 401 from before the login does not end it", async () => {
  const page = requests();
  const now = page.ask();
  await page.sent[0].reply(401);
  assert.equal(now.error, "auth");
  assert.deepEqual(page.called, ["showLogin"]);

  const old = page.ask(), late = page.sent[1];
  await page.login();
  assert.deepEqual(page.called, ["showLogin", "enterApp"]);
  await late.reply(401);
  assert.equal(old.error, "auth");
  assert.deepEqual(page.called, ["showLogin", "enterApp"]);

  // Sent again after the login, so the login counts for it
  const busy = page.ask(), first = page.sent[page.sent.length - 1];
  await page.login();
  await first.reply(503, {}, true);
  await page.wait();
  page.called.length = 0;
  await page.sent[page.sent.length - 1].reply(401);
  assert.equal(busy.error, "auth");
  assert.deepEqual(page.called, ["showLogin"]);
});

test("the statistics stop asking a busy node too", () => {
  let options;
  const page = part(["function pollStats("], [], {
    st: { statsOn: true }, api: (url, o) => { options = o; return new Promise(() => {}); },
  });
  page.context.pollStats();
  assert.equal(options.wanted(), true);
  page.context.st.statsOn = false;
  assert.equal(options.wanted(), false);
});
