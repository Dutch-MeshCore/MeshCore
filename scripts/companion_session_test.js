"use strict";

// The client id and the choice of one active tab, without a browser.
const assert = require("node:assert/strict");
const {createClientId, ActiveTab} = require("../webui/companion/session.js");

const wait = ms => new Promise(resolve => setTimeout(resolve, ms));

function testClientId() {
  const store = value => ({value, getItem() { return this.value; }, setItem(key, next) {
    assert.equal(key, "clientId");
    this.value = next;
  }});
  for (const bad of [null, "", "web-", "web-0123456789ABCDEF", "web-0123456789abcde", "web-0123456789abcdef0", "Web"]) {
    const storage = store(bad), id = createClientId(() => storage);
    assert.match(id(), /^web-[0-9a-f]{16}$/);
    assert.equal(storage.value, id());
  }
  const kept = "web-0123456789abcdef";
  assert.equal(createClientId(() => store(kept))(), kept);
  assert.notEqual(createClientId(() => store(null))(), createClientId(() => store(null))());
  // Blocked storage, and storage that can be read but is full: one id for the life of the page.
  for (const broken of [() => { throw Error("blocked"); },
      () => ({getItem:() => null, setItem() { throw Error("full"); }})]) {
    const id = createClientId(broken), first = id();
    assert.match(first, /^web-[0-9a-f]{16}$/);
    assert.equal(id(), first);
  }
  // Another tab may have stored an id since.
  const shared = store(null), id = createClientId(() => shared);
  id();
  shared.value = kept;
  assert.equal(id(), kept);
}

async function testTabs() {
  let name = 0, tabs = [];
  const open = (number, leave = () => {}) => {
    const tab = new ActiveTab("radio-" + name, () => {
      tab.left = (tab.left || 0) + 1;
      return leave();
    }, number);
    tabs.push(tab);
    return tab;
  };
  const next = () => {
    for (const tab of tabs) tab.channel?.close();
    tabs = [];
    name++;
  };

  for (const [first, second] of [[1, 2], [2, 1]]) {
    for (const delay of [0, 100]) {
      const a = open(first), one = a.claim();
      if (delay) await wait(delay);
      const b = open(second), two = b.claim();
      assert.deepEqual(await Promise.all([one, two]), [first < second, second < first], "lower number, " + delay + " ms");
      assert.deepEqual([a.active, b.active], [first < second, second < first]);
      assert.deepEqual([a.left, b.left], first < second ? [undefined, 1] : [1, undefined]);
      next();
    }
  }

  const three = [open(3), open(1), open(2)];
  assert.deepEqual(await Promise.all(three.map(tab => tab.claim())), [false, true, false]);
  next();

  // A tab that is active already keeps its place, whatever the numbers.
  const old = open(9);
  assert.equal(await old.claim(), true);
  const fresh = open(1);
  assert.equal(await fresh.claim(), false);
  assert(old.active);
  next();

  // Taking over waits until the other tab has stopped, so that two tabs never write at once.
  const events = [];
  const holder = open(1, async () => {
    await wait(150);
    events.push("stopped");
  });
  await holder.claim();
  const taker = open(2);
  await taker.claim();
  assert.equal(await taker.take(), true);
  events.push("taken");
  assert.deepEqual(events, ["stopped", "taken"]);
  assert(taker.active && !holder.active);
  assert.equal(await holder.take(), true);
  assert(holder.active && !taker.active);
  next();

  // "Use here" in several tabs at the same moment, with and without an active tab: the lowest number wins, once.
  for (const numbers of [[1, 2], [2, 1], [3, 1, 2], [2, 3, 1]]) {
    for (const holding of [false, true]) {
      for (const delay of [0, 20]) {
        const stopped = [], active = open(0, async () => {
          await wait(50);
          stopped.push("active");
        });
        if (holding) await active.claim();
        const takers = numbers.map(number => open(number, () => stopped.push(number)));
        const results = await Promise.all(takers.map(async (tab, i) => {
          await wait(i * delay);
          const mine = await tab.take();
          if (mine && holding) assert(stopped.includes("active"), "the active tab has stopped first");
          return mine;
        }));
        const what = JSON.stringify({numbers, holding, delay});
        assert.deepEqual(results, numbers.map(number => number === 1), what);
        assert.deepEqual(takers.map(tab => tab.active), results, what);
        assert(!active.active, what);
        next();
      }
    }
  }

  // A frozen tab answers too late. The newer tab stays.
  const frozen = open(1), listener = frozen.channel;
  await frozen.claim();
  const receive = listener.onmessage, held = [];
  listener.onmessage = event => held.push(event);
  const newer = open(2);
  assert.equal(await newer.claim(), true);
  await wait(50);
  held.forEach(receive);
  await wait(50);
  assert(newer.active && !frozen.active);
  next();

  // The other tab is gone: take over without an answer.
  assert.equal(await open(1).take(), true);
  next();

  const {BroadcastChannel} = globalThis;
  for (const missing of [undefined, class { constructor() { throw Error("blocked"); } }]) {
    globalThis.BroadcastChannel = missing;
    const alone = [open(1), open(2)];
    assert.deepEqual(await Promise.all(alone.map(tab => tab.claim())), [true, true]);
  }
  globalThis.BroadcastChannel = BroadcastChannel;
}

testClientId();
testTabs().then(() => {
  console.log("Companion session tests passed");
  process.exit();
}, error => {
  console.error(error);
  process.exit(1);
});
