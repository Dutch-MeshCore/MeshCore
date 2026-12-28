"use strict";

// History and graphs on the Status page. Needs its own mock, so that it can run beside the other browser tests:
//   python scripts/companion_web_mock.py --port 8088 --ws-port 8773 --interval 1000
process.env.MOCK_URL ??= "http://127.0.0.1:8088";
globalThis.Companion = require("../webui/companion/protocol.js");
const {packSamples, unpackSamples} = require("../webui/companion/samples.js");
const {assert, url, tap, login, freshRadio, radio, until, blockStorage, connected, runCases} = require("./companion_web_smoke_common.js");

// Shots for the eye: SHOTS=folder.
const shot = async (page, name) => { if (process.env.SHOTS) await page.screenshot({path:process.env.SHOTS + "/" + name + ".png"}); };
const thisMinute = () => Math.floor(Date.now() / 60000);
// The same number always gives the same one between 0 and 1.
const chance = n => (Math.abs(Math.sin(n * 12.9898)) * 43758.5453) % 1;
// A radio on a roof: a day and night rhythm, a gap of six hours and a restart.
function prepared(days = 30, {gap = true, now = thisMinute()} = {}) {
  const rows = [];
  for (let t = now - days * 1440 + 15; t < now;) {
    const old = t < now - 1440 - now % 15, n = old ? 15 : 1, busy = 1 + Math.sin(t / 1440 * 2 * Math.PI), wobble = (chance(Math.floor(t / 30)) + chance(Math.floor(t / 180)) + chance(t)) / 3;
    const received = Math.round(n * (1.5 + 3 * busy + 2 * wobble));
    if (!gap || t < now - 700 || t > now - 340) rows.push({t, n, used:4 + 9 * busy + 5 * wobble, own:.3 + 2 * wobble, noise:-116 + 2 * busy + 2 * wobble,
      rssi:-96 + 22 * wobble, snr:-3 + 12 * wobble, mv:3980 + 90 * busy, free:118 - 5 * wobble, received, sent:Math.round(n * wobble), channels:Math.round(received * .32), directs:Math.round(received * .1), adverts:Math.round(received * .25),
      acks:Math.round(received * .15), requests:Math.round(received * .13), others:Math.round(received * .05), errors:Math.floor(n * wobble * .1 + chance(t + 1) * 1.02)});
    t += n;
  }
  const mark = rows.find(row => row.t >= now - 330);
  if (mark && gap) mark.reset = mark.t - 2;
  return packSamples({rows, next:0});
}
const KEY = "samples-";
// Puts it there under the name that the page uses, before the page starts.
const online = page => page.locator("#status.online").waitFor();
const keep = async (page, text) => {
  await page.addInitScript(tap);
  await page.goto(url);
  await page.fill("#password", "meshcore");
  await page.press("#password", "Enter");
  await online(page);
  const name = await page.evaluate(prefix => Object.keys(localStorage).find(key => key.startsWith(prefix)), KEY);
  await page.addInitScript(([name, text]) => {
    if (sessionStorage.getItem("prepared")) return;
    sessionStorage.setItem("prepared", "1");
    localStorage.setItem(name, text);
  }, [name || await page.evaluate(prefix => prefix + document.getElementById("key").value.slice(0, 16).toLowerCase(), KEY), text]);
  await page.evaluate(() => sessionStorage.removeItem("prepared"));
  await page.reload();
  await online(page);
  return name;
};
// A reset radio starts with nothing. This one is on for longer than a day.
const dayRadio = async page => {
  await freshRadio(page);
  await radio({samples:300});
};
const status = page => page.click("[data-view=overview]");
const graph = (page, title) => page.locator("#graphs .panel").filter({has:page.locator("h4", {hasText:title})});
const questions = page => page.evaluate(() => window.sent.filter(data => data[0] === 56 && data[1] === 208).length);
const range = (page, name) => page.locator("#graphRange").getByText(name, {exact:true}).click();
const RADIO_NOTE = "The radio keeps the last 24 hours. This browser keeps up to 30 days, while the page is open.";
const PAGE_NOTE = "Only collected while a page of this radio is open. This browser keeps up to 30 days.";

const cases = {
  async "the graphs are full right after the first connection"(page) {
    await dayRadio(page);
    await login(page);
    await status(page);
    await page.locator("#graphs").waitFor();
    await until(async () => await questions(page) === 58, "58 questions for a day");
    assert.equal(await page.locator("#graphs .panel:visible").count(), 10);
    assert.equal(await page.textContent("#graphNote"), RADIO_NOTE);
    assert(await page.isHidden("#graphNone"));
    assert.equal(await page.locator("#graphRange [aria-pressed=true]").textContent(), "24 hours");
    // One axis for each graph, and the limit is a line with its number.
    assert.match(await graph(page, "Air in use").textContent(), /Air in use: lowest [\d.]+% · average [\d.]+% · highest [\d.]+%/);
    assert.match(await graph(page, "Air in use").textContent(), /Most it may send: 50%/);
    assert.match(await graph(page, "Packets: received").textContent(), /Total \d{4} · lowest \d+/);
    // Each kind of packet has its amount and its part of all, and the arrow keys tell those of one step.
    const kinds = graph(page, "Packets by type"), amounts = () => kinds.locator(".key").allTextContents();
    const all = await amounts();
    assert.equal(all.length, 6);
    assert.match(all[0], /^Channel messages: \d+ · 3\d%$/);
    assert.equal(await kinds.locator("path.bars").count(), 6);
    await kinds.locator(".plot").focus();
    await page.keyboard.press("ArrowLeft");
    const step = (await amounts()).map(text => Number(text.match(/: (\d+)/)[1]));
    assert(step[0] < Number(all[0].match(/: (\d+)/)[1]) / 10);
    assert.equal(await kinds.locator(".line strong span").textContent(), String(step.reduce((sum, n) => sum + n, 0)));
    assert.match(await kinds.locator(".plot").getAttribute("aria-valuetext"), /Channel messages: \d+ · \d+% · Direct messages: /);
    await page.evaluate(() => document.activeElement.blur());
    assert.deepEqual(await amounts(), all);
    // The questions for the history leave room for others: the first ones came after the contacts.
    const first = await page.evaluate(() => [window.sent.findIndex(data => data[0] === 4), window.sent.findIndex(data => data[0] === 56 && data[1] === 208)]);
    assert(first[0] >= 0 && first[0] < first[1]);
    // The next page of this browser only asks for what is new.
    await page.reload();
    await connected(page);
    await until(async () => await questions(page) === 1, "one question");
    await page.waitForTimeout(400);
    assert.equal(await questions(page), 1);
  },

  async "a radio that keeps nothing"(page) {
    await freshRadio(page);
    await radio({samples:false});
    await page.clock.install();
    await login(page);
    await status(page);
    await page.getByText("Collecting data. Graphs appear after a few minutes.", {exact:true}).waitFor();
    assert(await page.isHidden("#graphs"));
    assert.equal(await page.textContent("#graphNote"), PAGE_NOTE);
    // The answers of the Status page are used, and somewhere else there is one round of questions per minute.
    await page.click("[data-view=chats]");
    const asked = type => page.evaluate(type => window.sent.filter(data => data[0] === 56 && data[1] === type).length, type);
    const before = await asked(2);
    for (let i = 0; i < 42; i++) {
      await page.clock.runFor(6000);
      await page.waitForTimeout(40);
    }
    const more = await asked(2) - before;
    assert(more >= 3 && more <= 5, String(more));
    assert.equal(await questions(page), 1, "asked once");
    await status(page);
    await graph(page, "Noise floor").getByText(/^-117 dBm/).first().waitFor();
    assert.equal(await page.locator("#graphRange [aria-pressed=true]").textContent(), "1 hour");
  },

  async "a restart of the radio"(page) {
    await dayRadio(page);
    await login(page);
    await until(async () => await questions(page) === 58, "all samples");
    const kept = () => page.evaluate(prefix => localStorage.getItem(Object.keys(localStorage).find(key => key.startsWith(prefix))), KEY);
    await until(async () => await kept(), "stored");
    const minutes = text => unpackSamples(text).rows.reduce((sum, row) => sum + row.n, 0);
    const before = minutes(await kept());
    // Four samples since a start that this browser does not know: nothing twice, and nothing skipped.
    await radio({samples:4});
    await page.reload();
    await connected(page);
    await until(async () => await questions(page) === 2, "asked again from the start");
    await until(async () => unpackSamples(await kept()).next === 4, "stored");
    const after = await kept();
    assert(minutes(after) <= 1455 && minutes(after) >= before - 25, String(minutes(after)));
    assert(unpackSamples(after), "still in order, without doubles");
  },

  async "samples that the radio missed"(page) {
    await freshRadio(page);
    // Two and a half hours without, ended four hours ago.
    await radio({samples:300, gap:[222, 252]});
    await login(page);
    await status(page);
    await graph(page, "received").waitFor();
    // An answer that stops before the gap is not the last one.
    const text = await page.evaluate(prefix => localStorage.getItem(Object.keys(localStorage).find(key => key.startsWith(prefix))), KEY);
    const kept = unpackSamples(text);
    assert.equal(kept.next, 300);
    const [lowest, , highest] = (await graph(page, "received").textContent()).match(/owest (\d+) · average (\d+) · highest (\d+)/).slice(1).map(Number);
    assert(highest < 260 && lowest > 0, "no peak after the gap: " + highest);
    // Every 5 minutes has its samples, also in the gap.
    assert.equal(kept.rows.reduce((sum, row) => sum + row.n, 0), 1440);
  },

  async "the value under the pointer, the finger and the arrow keys"(page) {
    await freshRadio(page);
    await radio({samples:false});
    await keep(page, prepared());
    await status(page);
    await range(page, "24 hours");
    const noise = graph(page, "Noise floor"), plot = noise.locator(".plot"), value = noise.locator(".line strong");
    await plot.scrollIntoViewIfNeeded();
    const newest = await value.textContent();
    assert.match(newest, /^-\d+ dBm.*\d.*–/);
    const box = await plot.boundingBox();
    await page.mouse.move(box.x + 60, box.y + 40);
    assert.notEqual(await value.textContent(), newest);
    assert.equal(await noise.locator(".cursor circle").count(), 1);
    // In the hours that no page was open.
    await page.mouse.move(box.x + 40 + (box.width - 44) * (1 - 520 / 1440), box.y + 40);
    assert.match(await value.textContent(), /^Unknown/);
    await page.mouse.move(5, 5);
    assert.equal(await value.textContent(), newest);

    await plot.focus();
    assert.equal(await plot.getAttribute("role"), "slider");
    assert.equal(await plot.getAttribute("aria-valuenow"), "47");
    const text = await plot.getAttribute("aria-valuetext");
    await page.keyboard.press("ArrowLeft");
    assert.equal(await plot.getAttribute("aria-valuenow"), "46");
    assert.notEqual(await plot.getAttribute("aria-valuetext"), text);
    await page.keyboard.press("Home");
    await page.keyboard.press("ArrowLeft");
    assert.equal(await plot.getAttribute("aria-valuenow"), "0");
    // What a screen reader hears first.
    const about = await plot.getAttribute("aria-describedby");
    assert.match(await page.locator("#" + about).textContent(), /^Lowest -\d+ dBm · average -\d+ dBm · highest -\d+ dBm$/);
    assert.match(await page.locator("#" + await graph(page, "Air in use").locator(".plot").getAttribute("aria-describedby")).textContent(), /Air in use: .*This radio sent: .*50%/);

    // The restart is a mark in each graph, and has its name.
    assert.equal(await noise.locator("path.reset").count(), 1);
    assert(await page.isVisible("#graphResets"));
    await range(page, "1 hour");
    assert(await page.isHidden("#graphResets"));
    for (const name of ["7 days", "30 days"]) {
      await range(page, name);
      assert.equal(await noise.locator("path.noise").count(), 1);
      assert.match(await value.textContent(), /\d.*[–-].*\d/);
    }
  },

  async "a phone and the languages"(page, open) {
    await freshRadio(page);
    await radio({samples:false});
    const phone = await open({viewport:{width:375, height:800}, hasTouch:true, isMobile:true, locale:"nl-NL", colorScheme:"dark"});
    await keep(phone, prepared());
    await status(phone);
    await phone.locator("#graphRange").getByText("24 uur", {exact:true}).tap();
    for (const width of [320, 375, 820]) {
      await phone.setViewportSize({width, height:800});
      await phone.waitForTimeout(100);
      assert.equal(await phone.locator("#overview").evaluate(el => el.scrollWidth - el.clientWidth), 0, String(width));
      const plot = phone.locator("#graphs .panel:visible .plot").first();
      const [image, room] = await plot.evaluate(el => [el.firstChild.viewBox.baseVal.width, el.clientWidth]);
      assert.equal(image, room, "drawn for this width");
    }
    await phone.setViewportSize({width:375, height:800});
    await phone.waitForTimeout(100);
    const plot = graph(phone, "Ruisvloer").locator(".plot");
    await plot.scrollIntoViewIfNeeded();
    const box = await plot.boundingBox();
    await phone.touchscreen.tap(box.x + 70, box.y + 50);
    assert.equal(await graph(phone, "Ruisvloer").locator(".cursor circle").count(), 1);
    assert.match(await graph(phone, "Ruisvloer").textContent(), /Laagste -\d+ dBm · gemiddeld/);
    await phone.locator("#history").evaluate(el => el.scrollIntoView());
    await shot(phone, "graphs-1");
    await graph(phone, "Pakketten per soort").evaluate(el => el.scrollIntoView());
    await shot(phone, "graphs-3");
    const wide = await open({viewport:{width:1280, height:1000}, colorScheme:"light"});
    await wide.addInitScript(() => localStorage.setItem("theme", "light"));
    await keep(wide, prepared());
    await status(wide);
    await range(wide, "24 hours");
    await wide.locator("#history").evaluate(el => el.scrollIntoView());
    await shot(wide, "graphs-2");
    await graph(wide, "Packets by type").scrollIntoViewIfNeeded();
    await shot(wide, "graphs-4");
  },

  async "thirty days fit, and clearing"(page) {
    await freshRadio(page);
    await radio({samples:false});
    const text = prepared(30, {gap:false});
    assert(text.length * 2 <= 300 * 1024, String(text.length));
    const name = await keep(page, text) || await page.evaluate(prefix => Object.keys(localStorage).find(key => key.startsWith(prefix)), KEY);
    await status(page);
    await range(page, "30 days");
    await page.locator("#graphs").waitFor();
    await page.click("#graphClear");
    await page.click("#cancelConfirm, dialog[open] button:not(.danger)");
    assert(await page.isVisible("#graphs"));
    await page.click("#graphClear");
    await page.click("dialog[open] .danger");
    await page.locator("#graphNone").waitFor();
    assert.equal(unpackSamples(await page.evaluate(name => localStorage.getItem(name), name)).rows.length, 0);
    // With the message history too.
    await page.evaluate(([name, text]) => { localStorage.setItem(name, text); }, [name, text]);
    await page.reload();
    await connected(page);
    await page.click("[data-view=device]");
    await page.click("#clear");
    await page.click("dialog[open] .danger");
    await until(async () => (await page.evaluate(name => localStorage.getItem(name), name)).length < 20, "cleared");
  },

  async "damaged, full and blocked storage"(page, open) {
    await dayRadio(page);
    await keep(page, "1" + "~".repeat(500));
    await status(page);
    await page.locator("#graphs").waitFor();
    const full = await open();
    await full.addInitScript(() => {
      const set = Storage.prototype.setItem;
      Storage.prototype.setItem = function (name, ...rest) {
        if (name.startsWith("samples-")) throw new DOMException("Full", "QuotaExceededError");
        return set.call(this, name, ...rest);
      };
    });
    const blocked = await open();
    await blockStorage(blocked);
    for (const other of [full, blocked]) {
      await login(other);
      await status(other);
      await other.locator("#graphs").waitFor();
      assert.equal(await other.locator("#graphs .panel:visible").count(), 10);
      await other.close();
    }
  },

  async "who is on the air"(page) {
    await freshRadio(page);
    await login(page);
    await page.evaluate(() => {
      const push = (...data) => sockets.at(-1).dispatchEvent(new MessageEvent("message", {data:Uint8Array.from(data).buffer}));
      const advert = (first, type, name) => [first, ...Array(31).fill(first), 1, 2, 3, 4, ...Array(64).fill(9), 0x80 | type, ...new TextEncoder().encode(name)];
      push(0x88, 20, 200, 0x11, 1, 0xd1, ...advert(0x33, 2, "<b>Tower</b>"));
      push(0x88, 20, 200, 0x11, 1, 0xd2, ...advert(0x33, 2, "<b>Tower</b>"));
      push(0x88, 20, 200);
    });
    await status(page);
    await page.locator("#sendersNow").getByText("<b>Tower</b>", {exact:true}).waitFor();
    assert.equal(await page.locator("#sendersNow dd").first().textContent(), "1");
    assert.match(await page.textContent("#signalNow"), /Repeaters heard directly in the last hour2/);
    const packets = await page.textContent("#trafficNow");
    assert.match(packets, /Packets with errors1\.5%/);
    assert.match(packets, /Time on air RX \/ TX1 min \/ 0 min/);
    assert.match(packets, /Since this page opened · RX \/ TX0 \/ 0/);
  }
};

runCases(cases);
