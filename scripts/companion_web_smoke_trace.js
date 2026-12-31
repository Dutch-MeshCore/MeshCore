"use strict";

// Paths by hand and looked up, traces, the packet log, and what an admin does with a repeater. Needs its own mock, so
// that it can run beside the other browser tests:
//   python scripts/companion_web_mock.py --port 8089 --ws-port 8774 --interval 1000
process.env.MOCK_URL ??= "http://127.0.0.1:8089";
const {
  assert, url, connected, login, radio, until, showSilent, shorten, freshRadio, runCases
} = require("./companion_web_smoke_common.js");

const RIVER = "01".repeat(32), SUMMIT = "02".repeat(32), CAMP = "03".repeat(32), RIDGE = "a5719eec38106b43".repeat(4);
const enter = async page => {
  await freshRadio(page);
  await login(page);
};
const contact = async (page, name) => {
  await page.click("[data-view=contacts]");
  await page.locator("#people .summary").filter({has:page.locator("strong", {hasText:name})}).click();
  await page.locator("#contactsTitle").getByText(name, {exact:true}).waitFor();
};
const frames = (page, code) => page.evaluate(code => window.sent.filter(data => data[0] === code), code);
// What the radio stores for a contact: the length byte and the hops.
const saved = async (page, key) => {
  const last = (await frames(page, 9)).filter(data => Buffer.from(data.slice(1, 33)).toString("hex") === key).at(-1);
  const bytes = (last[35] & 63) * (1 + (last[35] >> 6));
  assert(last.slice(36 + bytes, 100).every(b => !b));
  return Buffer.from(last.slice(35, 36 + bytes)).toString("hex");
};
const hops = page => page.locator("dialog[open] .hops-list code").allTextContents();
const add = async (page, text) => {
  await page.fill("dialog[open] .hops-find", text);
  await page.press("dialog[open] .hops-find", "Enter");
};
const problem = (page, text) => page.locator("#pathError").getByText(text).waitFor();
// A repeater that is only heard, so not saved.
const hearRidge = page => radio({push:"8a" + RIDGE + "020000" + "00".repeat(64) + Buffer.from("Ridge").toString("hex").padEnd(64, "0") +
  "00".repeat(16)}).then(() => page.locator("#heard, #threads").first().waitFor({state:"attached"}));
const fits = async (page, dialog) => {
  for (const width of [375, 1280]) {
    await page.setViewportSize({width, height:812});
    assert.equal(await page.evaluate(() => document.documentElement.scrollWidth - innerWidth), 0, String(width));
    if (dialog) assert.equal(await page.locator(dialog).evaluate(el => el.scrollWidth - el.clientWidth), 0, dialog + " at " + width);
  }
};

const traceProblem = (page, text) => page.locator("#traceError").getByText(text, {exact:true}).waitFor();
const links = page => page.locator("#traceRows tbody tr").evaluateAll(rows => rows.map(row => [...row.cells].map(cell => cell.textContent).join("|")));

// Frames of MyMesh::logRxRaw: a channel message with a region over three repeaters, and an advert heard directly.
const GROUP = "88f5a1" + "14" + "3412" + "0000" + "43" + "a57102026ba1" + "d9" + "beef" + "00".repeat(16);
const ADVERT = "88f5a1" + "11" + "00" + "6ba1".padEnd(64, "0") + "78563412" + "00".repeat(64) + "82" + Buffer.from("Harbour").toString("hex");
const openLog = async page => {
  await page.click("[data-view=packetLog]");
  await page.locator("#packetLog").waitFor();
};
const packetRow = (page, i) => page.locator("#packetRows button").nth(i);

const manage = async (page, name, password) => {
  await showSilent(page);
  await page.click(`#threads strong:text-is('${name}')`);
  await page.fill("#remotePassword", password);
  await page.press("#remotePassword", "Enter");
  await page.locator("#remoteTools").waitFor();
};

const cases = {
  async "a path by hand"(page) {
    await enter(page);
    await hearRidge(page);
    await contact(page, "River");
    await page.click("#setPath");
    assert.deepEqual(await hops(page), ["12", "34"]);
    assert.equal(await page.textContent("#pathNow"), "Now: Unknown node 12 → Unknown node 34");
    await fits(page, "#pathEditor");
    for (const row of [2, 1]) await page.locator("#pathEditor .hops-list li").nth(row - 1).locator(".remove").click();
    await page.locator("#pathEditor .hops-none").waitFor();

    await page.selectOption("#pathEditor .hops-size", "2");
    // By name, by the start of the key, and one that nobody knows.
    await page.fill("#pathEditor .hops-find", "ridg");
    await page.click("#pathEditor .hops-found button");
    await add(page, "0202");
    await add(page, "6BA1");
    assert.deepEqual(await hops(page), ["a571", "0202", "6ba1"]);
    assert.match(await page.locator("#pathEditor .hops-list").innerText(), /a571 Ridge[\s\S]*0202 Summit[\s\S]*6ba1 Unknown node/);
    await page.locator("#pathEditor .hops-list li").nth(2).locator(".up").click();
    assert.deepEqual(await hops(page), ["a571", "6ba1", "0202"]);
    assert(await page.locator("#pathEditor .hops-list li").nth(1).locator(".up").evaluate(el => el === document.activeElement));
    await page.locator("#pathEditor .hops-list li").nth(0).locator(".down").click();
    assert.deepEqual(await hops(page), ["6ba1", "a571", "0202"]);
    assert(await page.locator("#pathEditor .hops-list li").nth(0).locator(".up").isDisabled());
    await page.click("#pathEditor .primary");
    await page.locator("#notice").getByText("Path saved for River.", {exact:true}).waitFor();
    assert.equal(await saved(page, RIVER), "43" + "6ba1a5710202");
    await page.locator("#contactInfo").getByText("Outbound path · Unknown · 6ba1 → Ridge · a571 → Summit · 0202", {exact:true}).waitFor();
    // The rest of the contact is as it was.
    const [last] = (await frames(page, 9)).slice(-1);
    assert.equal(Buffer.from(last.slice(100, 105)).toString(), "River");
    assert.deepEqual(last.slice(33, 35), [1, 2]);
  },

  async "what does not fit a path"(page) {
    await enter(page);
    await hearRidge(page);
    // A second repeater that starts with the same byte.
    await radio({push:"8a" + "a5ff".padEnd(64, "0") + "020000" + "00".repeat(64) + Buffer.from("Hill").toString("hex").padEnd(64, "0") + "00".repeat(16)});
    await contact(page, "Summit");
    await page.click("#setPath");
    assert.equal(await page.textContent("#pathNow"), "Now: not known, messages go as a flood.");
    assert(await page.isHidden("#pathForget"));
    await page.click("#pathEditor .primary");
    await problem(page, "Add a repeater first, or choose Direct.");
    await add(page, "a5");
    await page.locator("#pathEditor .hops-list .warning").getByText(/^Fits 2 known repeaters: (Ridge, Hill|Hill, Ridge)$/).waitFor();
    // Two bytes do not fit both, and one byte does not say which.
    await page.selectOption("#pathEditor .hops-size", "2");
    await page.locator("#pathEditor .hops-list .error").getByText("Too short for this size. Remove it and add it again.", {exact:true}).waitFor();
    await page.click("#pathEditor .primary");
    await problem(page, "One of the hops is too short for this size.");
    await page.click("#pathEditor .remove");
    await add(page, "zz");
    await page.locator("#pathEditor .hops-error").getByText("“zz” is not a hash of this size. It needs 4 hex characters.", {exact:true}).waitFor();
    // 32 hops of 2 bytes, 21 of 3 and 63 of 1.
    for (const [size, most] of [["2", 32], ["3", 21], ["1", 63]]) {
      await page.selectOption("#pathEditor .hops-size", size);
      while (await page.locator("#pathEditor .remove").count()) await page.locator("#pathEditor .remove").first().click();
      const many = Array.from({length:most}, (_, i) => (i + 16).toString(16).repeat(Number(size)));
      await add(page, [...many, many[0]].join());
      await page.locator("#pathEditor .hops-error").getByText(`Too long. With this size a path has at most ${most} hops.`, {exact:true}).waitFor();
      await add(page, many.join());
      assert.equal((await hops(page)).length, most);
    }
    // One size larger no longer fits.
    await page.selectOption("#pathEditor .hops-size", "2");
    await page.click("#pathEditor .primary");
    await problem(page, /too short|Too long/);
    await page.selectOption("#pathEditor .hops-size", "1");
    await page.click("#pathEditor .primary");
    await page.locator("#notice").getByText("Path saved for Summit.", {exact:true}).waitFor();
    assert.equal((await saved(page, SUMMIT)).slice(0, 2), "3f");
  },

  async "direct, and forgetting a path"(page) {
    await enter(page);
    await contact(page, "River");
    await page.click("#setPath");
    await page.click("#pathDirect");
    await page.locator("#notice").getByText("Messages to River now go direct, without repeaters.", {exact:true}).waitFor();
    assert.equal(await saved(page, RIVER), "00");
    await page.locator("#contactInfo").getByText("Outbound path · Direct", {exact:true}).waitFor();
    await page.click("#setPath");
    assert.equal(await page.textContent("#pathNow"), "Now: Direct");
    await page.click("#pathForget");
    await page.locator("#contactInfo").getByText("Outbound path · Unknown (flood)", {exact:true}).waitFor();
    assert.equal((await frames(page, 13)).length, 1);
  },

  async "copy a path and its reverse"(page) {
    await page.context().grantPermissions(["clipboard-read", "clipboard-write"], {origin:url});
    await enter(page);
    await contact(page, "River");
    await page.click("#setPath");
    await add(page, "56");
    await page.click("#copyPath");
    await page.locator("#pathState").getByText("Copied: 12,34,56", {exact:true}).waitFor();
    assert.equal(await page.evaluate(() => navigator.clipboard.readText()), "12,34,56");
    await page.click("#copyBack");
    await page.locator("#pathState").getByText("Copied: 56,34,12", {exact:true}).waitFor();
    assert.deepEqual(await hops(page), ["12", "34", "56"]);
    // As on the page of a radio, which is not HTTPS.
    await page.evaluate(() => Object.defineProperty(navigator, "clipboard", {value:undefined}));
    await page.click("#copyPath");
    await page.locator("#pathState").getByText("Copied: 12,34,56", {exact:true}).waitFor();
    await page.evaluate(() => document.execCommand = () => false);
    await page.click("#copyPath");
    await page.locator("#pathState").getByText("Copy is not possible here. The path is 12,34,56", {exact:true}).waitFor();
    // A copied path can be pasted.
    while (await page.locator("#pathEditor .remove").count()) await page.locator("#pathEditor .remove").first().click();
    await page.click("#copyPath");
    await problem(page, "There are no hops to copy.");
    await add(page, "12,34,56");
    assert.deepEqual(await hops(page), ["12", "34", "56"]);
  },

  async "looking for a path"(page) {
    await enter(page);
    await hearRidge(page);
    await radio({found:{[RIVER]:["42a5710202", "4302026ba1a571"]}, estimate:3000});
    await contact(page, "River");
    await page.click("#searchPath");
    await page.locator("#pathState").getByText("Looking for the path to River. This takes up to 10 s.", {exact:true}).waitFor();
    assert(await page.isDisabled("#findPath"));
    await page.locator("#pathState").getByText("Path found. Choose Save path to use it.", {exact:true}).waitFor();
    assert.deepEqual((await frames(page, 52)).map(data => Buffer.from(data).toString("hex")), ["3400" + RIVER]);
    assert.equal(await page.textContent("#pathThere"), "Ridge a571 → Summit 0202");
    assert.equal(await page.textContent("#pathReturn"), "Summit 0202 → Unknown node 6ba1 → Ridge a571");
    assert.deepEqual(await hops(page), ["a571", "0202"]);
    await fits(page, "#pathEditor");
    // Not stored before the person says so.
    assert.equal((await frames(page, 9)).length, 0);
    await page.click("#pathEditor .primary");
    await page.locator("#notice").getByText("Path saved for River.", {exact:true}).waitFor();
    assert.equal(await saved(page, RIVER), "42a5710202");

    await radio({found:{[RIVER]:["40", "40"]}});
    await page.click("#searchPath");
    await page.locator("#pathState").getByText("Found without repeaters. Choose Direct to use it.", {exact:true}).waitFor();
    assert.equal(await page.textContent("#pathThere"), "Direct");
  },

  async "a path that is not found"(page) {
    await shorten(page, 12000, 600);
    await enter(page);
    await radio({found:{[RIVER]:null}, estimate:6000});
    await contact(page, "River");
    await page.click("#searchPath");
    await problem(page, "No answer after 12 s. This contact only answers when it shares its telemetry with you.");
    assert(await page.isEnabled("#findPath"));
    await page.click("#pathEditor .close");
    await contact(page, "Summit");
    await page.click("#searchPath");
    await problem(page, "No answer after 12 s. This node only answers after you have logged in to it.");
    // Closed meanwhile: what comes later is for nobody.
    await radio({found:{[RIVER]:["41a571", "41a571"]}, estimate:6000});
    await page.click("#pathEditor .close");
    await contact(page, "River");
    await page.click("#searchPath");
    await page.locator("#pathState").getByText(/^Looking/).waitFor();
    await page.click("#pathEditor .close");
    await page.click("#setPath");
    await page.waitForTimeout(700);
    assert.deepEqual(await hops(page), ["12", "34"]);
    assert.equal(await page.textContent("#pathState"), "");
  },

  async "a trace to a repeater and back"(page) {
    await enter(page);
    await hearRidge(page);
    await contact(page, "Summit");
    assert(await page.isHidden("#pingContact"));
    await page.click("#setPath");
    await add(page, "a5");
    await page.click("#pathEditor .primary");
    await page.locator("#notice").getByText("Path saved for Summit.", {exact:true}).waitFor();
    await page.click("#traceContact");
    assert.equal(await page.textContent("#traceTitle"), "Trace to Summit");
    assert.equal(await page.textContent("#traceRoute summary"), "Route: Ridge a5 → Summit 02");
    // Somebody else's trace, which has another tag.
    await page.click("#traceStart");
    await page.locator("#traceState").getByText(/^Waiting for the answer, up to \d+ s\.$/).waitFor();
    await radio({push:"89000100" + "01020304" + "00000000" + "a5" + "7070"});
    await page.locator("#traceState").getByText(/^Answer after \d\.\d s\.$/).waitFor();
    assert.deepEqual(await links(page), ["This radio → Ridge a5|4.5 dB|3 dB", "Ridge a5 → Summit 02|3.5 dB|5 dB"]);
    const [[code, ...data]] = await frames(page, 36);
    assert.equal(code, 36);
    assert.equal(Buffer.from(data.slice(4)).toString("hex"), "00000000" + "00" + "a502a5");
    await fits(page, "#traceView");

    // One at a time, with a pause. The same dialog for another node waits too.
    await page.click("#traceStart");
    const from = Date.now();
    await page.locator("#traceState").getByText("One moment. There is a pause between two traces.", {exact:true}).waitFor();
    assert(await page.isDisabled("#traceStart"));
    await page.click("#traceView .close");
    await page.click("#traceContact");
    await page.click("#traceStart");
    assert.equal((await frames(page, 36)).length, 1);
    await page.locator("#traceState").getByText(/^Answer after/).waitFor();
    assert(Date.now() - from > 1500, "a pause");
    // The one whose dialog was closed did not go out.
    await page.waitForTimeout(2300);
    assert.equal((await frames(page, 36)).length, 2);
  },

  async "a trace along a route of your own"(page) {
    await enter(page);
    await hearRidge(page);
    await page.click("[data-view=overview]");
    await page.click("#overviewTrace");
    await page.click("#traceStart");
    await traceProblem(page, "Add a repeater first.");
    assert.deepEqual(await page.locator("#traceView .hops-size option:enabled").allTextContents(), ["1 byte", "2 bytes"]);
    await page.selectOption("#traceView .hops-size", "2");
    await add(page, "Summit");
    await add(page, "a571");
    await page.uncheck("#traceBack");
    await page.click("#traceStart");
    await page.locator("#traceState").getByText(/^Answer after/).waitFor();
    assert.deepEqual(await links(page), ["This radio → Summit 0202|4.5 dB", "Summit 0202 → Ridge a571|3.5 dB", "Ridge a571 → This radio|3 dB"]);
    // The size code of 2 bytes is 1.
    assert.equal(Buffer.from((await frames(page, 36))[0].slice(5)).toString("hex"), "00000000" + "01" + "0202a571");
    await fits(page, "#traceView");
    // 28 hops there and 27 back is one too many for an answer.
    await page.click("#traceRoute summary");
    await page.check("#traceBack");
    await add(page, Array(26).fill("0202").join());
    await page.click("#traceStart");
    await traceProblem(page, "Too long. With this size a trace has at most 54 hops, there and back together.");
    await page.locator("#traceView .remove").first().click();
    await page.click("#traceStart");
    await page.locator("#traceState").getByText(/^Answer after/).waitFor();
    assert.equal((await links(page)).length, 27);
  },

  async "a trace that nobody answers"(page) {
    await enter(page);
    await radio({traced:false, estimate:200});
    await contact(page, "Summit");
    await page.click("#traceContact");
    await page.locator("#traceState").getByText("The path to this repeater is not known. Add the repeaters in between, or find its path first.", {exact:true}).waitFor();
    await page.click("#traceStart");
    await traceProblem(page, "No answer after 2 s. A repeater on the route did not hear it, or this radio does not hear the last one.");
    assert(await page.isHidden("#traceResult"));
    assert(await page.isEnabled("#traceStart"));
    // The connection ends meanwhile.
    await radio({traced:false, estimate:9000});
    await page.click("#traceStart");
    await page.locator("#traceState").getByText("Waiting for the answer, up to 10 s.", {exact:true}).waitFor();
    await radio({close:1001});
    await page.locator("#traceView").waitFor({state:"hidden"});
    await page.getByText("Connected", {exact:true}).waitFor();
    await radio({traced:true});
    await contact(page, "Summit");
    await page.click("#traceContact");
    await page.click("#traceStart");
    await page.locator("#traceState").getByText(/^Answer after/).waitFor();
  },

  async "hashes of 3 bytes in a trace"(page) {
    await enter(page);
    await hearRidge(page);
    await contact(page, "Summit");
    await page.click("#setPath");
    await page.selectOption("#pathEditor .hops-size", "3");
    await add(page, "Ridge");
    await page.click("#pathEditor .primary");
    await page.locator("#notice").getByText("Path saved for Summit.", {exact:true}).waitFor();
    assert.equal(await saved(page, SUMMIT), "81a5719e");
    await page.click("#traceContact");
    await page.click("#traceRoute summary");
    await page.locator("#traceCut").getByText("A trace has no hashes of 3 bytes, so it uses the first 2 of each.", {exact:true}).waitFor();
    await page.click("#traceStart");
    await page.locator("#traceState").getByText(/^Answer after/).waitFor();
    assert.equal(Buffer.from((await frames(page, 36))[0].slice(9)).toString("hex"), "01" + "a5710202a571");
  },

  async "a ping"(page) {
    await enter(page);
    await page.click("[data-view=contacts]");
    await page.click("#discover");
    await page.click("#discoverTypes [data-mask='4']");
    await page.locator("#found").getByText("Summit").waitFor();
    await page.click("#closeNearby");
    await contact(page, "Summit");
    await page.click("#pingContact");
    await page.locator("#traceState").getByText(/^Answer after/).waitFor();
    assert(await page.isHidden("#traceRoute"));
    assert.deepEqual(await links(page), ["This radio → Summit 0202|4.5 dB|3 dB"]);
    assert.equal(Buffer.from((await frames(page, 36))[0].slice(9)).toString("hex"), "01" + "0202");
    await radio({traced:false, estimate:200});
    await page.getByRole("button", {name:"Ping again"}).click();
    await traceProblem(page, "No answer after 2 s. Summit did not hear it, or its answer did not reach this radio. Repeaters older than version 1.11 only know 1 byte per hop.");
  },

  async "the packet log"(page) {
    await enter(page);
    await hearRidge(page);
    // Heard before anybody looks at the list, and on a page that is not in view.
    await radio({push:GROUP});
    await openLog(page);
    await packetRow(page, 0).getByText("Channel message", {exact:true}).waitFor();
    assert.match(await packetRow(page, 0).locator("time").textContent(), /^\d\d:\d\d:\d\d/);
    assert.match(await packetRow(page, 0).innerText(), /-2\.75 dB · -95 dBm[\s\S]*Flood · another region · Ridge a571 → Summit 0202 → 6ba1 · \d+ bytes/);
    await radio({push:ADVERT});
    await packetRow(page, 0).getByText("Harbour", {exact:true}).waitFor();
    assert.match(await packetRow(page, 0).innerText(), /Advert[\s\S]*Flood · no region · No repeaters · 110 bytes/);
    // Anything can come out of the air.
    await radio({push:"8807a6c1"});
    await packetRow(page, 0).getByText("Not readable", {exact:true}).waitFor();
    await fits(page);

    await page.selectOption("#packetType", {label:"Advert"});
    assert.equal(await page.locator("#packetRows button").count(), 1);
    await page.selectOption("#packetType", {label:"Trace"});
    await page.getByText("No packets of this type.", {exact:true}).waitFor();
    await page.selectOption("#packetType", "");
    assert.equal(await page.locator("#packetRows button").count(), 3);
    await page.click("#packetClear");
    await page.getByText("Nothing heard yet.", {exact:true}).waitFor();
    assert.equal(await page.locator("#packetRows button").count(), 0);
  },

  // The welcome window closes with the mouse right where the list comes. An empty list has no reader to stand still for.
  async "the first packet under the mouse"(page) {
    await enter(page);
    await openLog(page);
    await page.click("#packetClear");
    await page.getByText("Nothing heard yet.", {exact:true}).waitFor();
    const box = await page.locator("#packetRows").boundingBox();
    await page.mouse.move(box.x + 200, box.y + 200);
    await radio({hears:"150001"});
    await until(async () => await page.locator("#packetRows button").count() === 1, "the first packet");
    // From then on it does stand still.
    await page.locator("#packetRows button").first().hover();
    await radio({hears:"150002"});
    await page.locator("#packetNew:not([hidden])").waitFor();
    assert.equal(await page.locator("#packetRows button").count(), 1);
  },

  // Over 173 bytes: the radio sends it in parts, to a page that asked.
  async "a long packet"(page) {
    const long = "15" + "43" + "a57102026ba1" + "d9" + "beef" + "5a".repeat(244);
    await enter(page);
    await openLog(page);
    await radio({hears:long});
    await packetRow(page, 0).getByText("Channel message", {exact:true}).waitFor();
    assert.match(await packetRow(page, 0).innerText(), /-2\.75 dB · -95 dBm[\s\S]*a571 → Summit 0202 → 6ba1 · 255 bytes/);
    const measured = async () => {
      await packetRow(page, 0).click();
      const text = await page.locator("#packetFields").innerText();
      await page.click("#packetView .close");
      await page.evaluate(() => document.activeElement.blur());   // the list stands still under a reader
      await page.mouse.move(0, 0);
      return text.match(/Frequency error\s*(-?\d+ Hz)/)?.[1];
    };
    assert.equal(await measured(), "-112 Hz");
    await radio({hears:"150001", offset:0});
    await until(async () => await page.locator("#packetRows button").count() === 2, "a short packet");
    assert.equal(await measured(), "0 Hz");
    await radio({hears:"150002", offset:-(2 ** 31)});
    await until(async () => await page.locator("#packetRows button").count() === 3, "a packet that was not measured");
    assert.equal(await measured(), undefined);
    await page.click("#packetClear");
    // A radio that does not measure the frequency error.
    await radio({rx_log:3});
    await page.reload();
    await connected(page);
    await openLog(page);
    await radio({hears:long});
    await until(async () => await page.locator("#packetRows button").count() === 1, "a long packet with its time only");
    assert.equal(await measured(), undefined);
    // Firmware with long packets and without the time.
    await radio({rx_log:1});
    await page.reload();
    await connected(page);
    await openLog(page);
    await radio({hears:long});
    await until(async () => await page.locator("#packetRows button").count() === 2, "a second long packet");
    // Older firmware refuses the question, and the page works as before.
    await radio({rx_log:0});
    await page.reload();
    await connected(page);
    await openLog(page);
    await radio({hears:long});
    await radio({hears:"8807a6"});
    await until(async () => await page.locator("#packetRows button").count() === 3, "the long packets of before and a new one");
  },

  // It waited in the radio for the connection: the list has the time that the radio heard it.
  async "a packet that comes late"(page) {
    await enter(page);
    await openLog(page);
    const seconds = async () => {
      const [h, m, s] = (await packetRow(page, 0).locator("time").textContent()).match(/\d\d/g).map(Number);
      return h * 3600 + m * 60 + s;
    };
    await radio({hears:"150001"});
    await until(async () => await page.locator("#packetRows button").count() === 1, "a packet at once");
    const first = await seconds();
    await radio({hears:"150002", late:25});
    await until(async () => await page.locator("#packetRows button").count() === 2, "a packet that was late");
    const age = (first - await seconds() + 86400) % 86400;
    assert(age >= 20 && age <= 25, `the late packet is ${age} s before the other one`);
  },

  async "what was heard stays when the page loads again"(page) {
    await enter(page);
    await hearRidge(page);
    await radio({push:GROUP});
    // A node with a clock from 1970, heard now.
    await radio({push:"8a" + CAMP.replaceAll("03", "0c") + "020000" + "00".repeat(64) + Buffer.from("Quarry").toString("hex").padEnd(64, "0") +
      "00".repeat(12) + Buffer.from(Uint32Array.of(Date.now() / 1000).buffer).toString("hex")});
    await radio({push:ADVERT});
    await openLog(page);
    await until(async () => await page.locator("#packetRows button").count() === 2, "2 packets");
    const rows = await page.locator("#packetRows").innerText();
    const again = async () => {
      await page.reload();
      await page.locator("#status").getByText("Connected", {exact:true}).waitFor();
    };
    await again();
    await openLog(page);
    // Ridge was heard long ago, so its name is gone.
    assert.equal(await page.locator("#packetRows").innerText(), rows.replace("Ridge a571", "a571"));
    await page.click("[data-view=overview]");
    await page.locator("#sendersNow").getByText("Harbour", {exact:true}).waitFor();
    assert.match(await page.textContent("#sendersSince"), /^Since .*\d\d:\d\d/);
    // A node that was heard and is no contact.
    await page.click("[data-view=contacts]");
    await page.locator("#heard strong").getByText("Quarry", {exact:true}).waitFor();
    assert.equal(await page.locator("#heard strong").getByText("Ridge", {exact:true}).count(), 0);

    // New packets come on top of the old ones.
    await radio({push:"8807a6c1"});
    await openLog(page);
    await until(async () => await page.locator("#packetRows button").count() === 3, "3 packets");
    // What is cleared stays away.
    await page.click("#packetClear");
    await again();
    await openLog(page);
    await page.getByText("Nothing heard yet.", {exact:true}).waitFor();
    await page.click("[data-view=device]");
    await page.click("#clear");
    await page.click("#approve");
    await page.getByText("Message history cleared.", {exact:true}).waitFor();
    await again();
    await page.click("[data-view=contacts]");
    await page.locator("#people strong").first().waitFor();
    assert.equal(await page.locator("#heard strong").getByText("Quarry", {exact:true}).count(), 0);
  },

  async "all fields of a packet"(page) {
    await page.context().grantPermissions(["clipboard-read", "clipboard-write"], {origin:url});
    await enter(page);
    await hearRidge(page);
    await openLog(page);
    await radio({push:GROUP});
    await packetRow(page, 0).click();
    const fields = await page.locator("#packetFields").innerText();
    for (const part of ["Channel message", "Flood", "another region", "-2.75 dB", "-95 dBm", "Message ID"]) assert(fields.includes(part), part);
    assert.match(await page.locator("#packetHops").innerText(), /a571\s*Ridge\s*0202\s*Summit\s*6ba1\s*Unknown node/);
    assert.equal(await page.textContent("#packetRaw"), GROUP.slice(6));
    await page.click("#packetCopy");
    await page.locator("#packetCopied").getByText("Copied.", {exact:true}).waitFor();
    assert.equal(await page.evaluate(() => navigator.clipboard.readText()), GROUP.slice(6));
    await page.evaluate(() => {
      Object.defineProperty(navigator, "clipboard", {value:undefined});
      document.execCommand = () => false;
    });
    await page.click("#packetCopy");
    await page.locator("#packetCopied").getByText("Copy is not possible here. Select the text to copy it.", {exact:true}).waitFor();
    await fits(page, "#packetView");
    await page.click("#packetView .close");
    // The signals of a trace are not hops.
    await page.click("#packetClear");
    await radio({push:"880ca9260212f8" + "78563412" + "00000000" + "01" + "a5710202a571"});
    await packetRow(page, 0).click();
    assert.match(await page.locator("#packetFields").innerText(), /Signals so far\s*4\.5, -2 dB/);
    assert.match(await page.locator("#packetHops").innerText(), /Remaining route\s*a571\s*Ridge\s*0202\s*Summit\s*a571\s*Ridge/);
  },

  async "a packet log that stays still while someone reads"(page) {
    await enter(page);
    await openLog(page);
    const heard = async (from, to) => {
      for (let i = from; i < to; i++) await radio({push:"8807a60d00" + i.toString(16).padStart(8, "0")});
    };
    const count = () => page.locator("#packetRows button").count();
    await heard(0, 30);
    await until(async () => await count() === 30, "30 packets");
    // Away from the top: nothing is added.
    await page.locator("#packetRows").evaluate(el => el.scrollTop = 200);
    const top = () => packetRow(page, 10).evaluate(el => el.getBoundingClientRect().top);
    const before = await top();
    await heard(30, 33);
    await page.getByRole("button", {name:"Show 3 new"}).waitFor();
    assert.equal(await count(), 30);
    assert.equal(await top(), before);
    await page.getByRole("button", {name:"Show 3 new"}).click();
    await until(async () => await count() === 33, "33 packets");
    assert.equal(await page.locator("#packetRows").evaluate(el => el.scrollTop), 0);
    assert(await page.isHidden("#packetNew"));

    await page.click("#packetPause");
    assert.equal(await page.textContent("#packetPause"), "Continue");
    await heard(33, 35);
    await page.getByRole("button", {name:"Show 2 new"}).waitFor();
    assert.equal(await count(), 33);
    await page.click("#packetPause");
    await until(async () => await count() === 35, "35 packets");

    // While a packet is open, and under the mouse.
    await packetRow(page, 3).click();
    await heard(35, 36);
    await page.waitForTimeout(700);
    assert.equal(await count(), 35);
    await page.click("#packetView .close");
    await page.hover("#packetClear");
    await page.locator("#packetType").focus();
    await until(async () => await count() === 36, "36 packets");

    // 500 at most, the newest first.
    await heard(36, 510);
    await until(async () => await page.evaluate(() => document.querySelector("#packetRows button")) && await count() === 500 &&
      await page.isHidden("#packetNew"), "500 packets");
    // The list has 500 rows before the last packets are in it.
    await until(async () => {
      await packetRow(page, 0).click();
      if (await page.textContent("#packetRaw") === "0d00" + (509).toString(16).padStart(8, "0")) return true;
      await page.click("#packetView .close");
      await page.hover("#packetClear");
      await page.locator("#packetType").focus();
      await page.waitForTimeout(700);   // the list only moves while nobody reads
    }, "the last packet on top");
    assert.equal(await count(), 500);
  },

  async "a packet log out of view"(page) {
    await enter(page);
    await openLog(page);
    await page.click("[data-view=contacts]");
    const changes = await page.evaluate(() => {
      window.changed = 0;
      new MutationObserver(all => window.changed += all.length).observe(document.querySelector("#packetLog"), {childList:true, subtree:true, attributes:true});
    });
    assert.equal(changes, undefined);
    await radio({push:GROUP});
    await page.waitForTimeout(800);
    assert.equal(await page.evaluate(() => window.changed), 0);
    await openLog(page);
    await packetRow(page, 0).getByText("Channel message", {exact:true}).waitFor();
    // It is live while somebody looks.
    await radio({push:ADVERT});
    await packetRow(page, 0).getByText("Harbour", {exact:true}).waitFor();
    await page.click("[data-view=overview]");
    await page.locator("#tiles").waitFor();
    assert(await page.isHidden("#packetLog"));
  },

  async "the neighbors of a repeater on the map"(page) {
    await enter(page);
    await manage(page, "Summit", "admin");
    await page.click("[data-panel=neighbors]");
    assert(await page.isHidden("#neighborsMap"));
    await page.click("#refreshRemote");
    await page.locator("#reportTime").getByText(/10 of 12/).waitFor();
    await page.click("#neighborsMap");
    await page.locator("#mapSource option:checked").getByText("Neighbors of Summit", {exact:true}).waitFor({state:"attached"});
    await page.locator("#mapCount").getByText(/^\d of 10 neighbors on the map\. .* Load more in Manage to see all 12\. Updated /).waitFor();
    // The line of a neighbor goes to Summit and has the color of its signal.
    const names = () => page.locator("#mapView text").allTextContents();
    await until(async () => (await names()).includes("Camp -0.25 dB"), "the signal behind the name");
    for (const signal of ["good", "fair"]) assert(await page.locator("#mapView .link." + signal).count() >= 1, signal);
    assert(await page.isHidden("#mapInfo"));
    const camp = await page.locator("#mapView circle.role-3").boundingBox();
    await page.mouse.click(camp.x + camp.width / 2, camp.y + camp.height / 2);
    await page.locator("#mapInfo strong").getByText("Camp", {exact:true}).waitFor();
    await page.locator("#mapInfo small").getByText(/^Heard by Summit: -0\.25 dB · .* · 17 km SW$/).waitFor();
    await fits(page);
    // On a phone the map moves, so that what is told about a dot is not on top of it.
    await page.setViewportSize({width:375, height:700});
    await page.click("#mapInfo .close");
    await page.click("#mapAll");
    await page.waitForTimeout(100);
    const middle = async () => {
      const box = await page.locator("#mapView circle.role-3").boundingBox();
      return [box.x + box.width / 2, box.y + box.height / 2];
    };
    await page.mouse.click(...await middle());
    await page.locator("#mapInfo strong").getByText("Camp", {exact:true}).waitFor();
    await page.waitForTimeout(100);
    assert((await middle())[1] < (await page.locator("#mapInfo").boundingBox()).y, "the dot is above the card");
    await fits(page);
    await page.setViewportSize({width:1280, height:800});
    // All contacts again, and back to the repeater.
    await page.selectOption("#mapSource", {label:"All contacts"});
    await until(async () => (await names()).includes("Camp"), "without signals");
    assert.equal(await page.locator("#mapView .link").count(), 0);
    await page.click("#mapBack");
    await page.locator("#reportTime").getByText(/10 of 12/).waitFor();
  },

  async "removing a neighbor of a repeater"(page) {
    await enter(page);
    await manage(page, "Summit", "admin");
    await page.click("[data-panel=neighbors]");
    await page.click("#refreshRemote");
    await page.locator("#reportTime").getByText(/10 of 12/).waitFor();
    const rows = page.locator("#reportRows dd");
    await page.getByRole("button", {name:"Remove 070707070707"}).click();
    await page.locator("dialog[open]").getByText("Remove 070707070707 from the neighbors of this node? It comes back when the node hears it again.", {exact:true}).waitFor();
    await page.locator("dialog[open]").getByRole("button", {name:"Cancel"}).click();
    assert.equal(await rows.count(), 10);
    await page.getByRole("button", {name:"Remove 070707070707"}).click();
    await page.locator("dialog[open]").getByRole("button", {name:"Remove"}).click();
    await page.locator("#remoteResult").getByText("Removed 070707070707.", {exact:true}).waitFor();
    assert.equal(await rows.count(), 9);
    const [line] = (await frames(page, 2)).slice(-1);
    assert.match(Buffer.from(line.slice(13)).toString(), /^..\|neighbor\.remove 070707070707$/);
    // The rest comes without a gap.
    await page.click("#moreNeighbors");
    await page.locator("#reportTime").getByText(/11 of 11/).waitFor();
    await fits(page);
    await page.click("#refreshRemote");
    await page.locator("#reportTime").getByText(/10 of 11/).waitFor();
    assert.equal(await page.getByText("070707070707").count(), 0);
    // A node that refuses.
    await radio({remote:{[SUMMIT]:"ERR: bad pubkey"}});
    await page.getByRole("button", {name:"Remove 080808080808"}).click();
    await page.locator("dialog[open]").getByRole("button", {name:"Remove"}).click();
    await page.locator("#remoteResult.error").getByText("The node did not remove it: ERR: bad pubkey", {exact:true}).waitFor();
    assert.equal(await rows.count(), 10);
    await radio({remote:{[SUMMIT]:null}});
  },

  async "a repeater as a guest sees it"(page) {
    await enter(page);
    await manage(page, "Summit", "admin");
    await page.click("[data-panel=telemetry]");
    await page.click("#refreshRemote");
    await page.locator("#reportRows").getByText("45 %").waitFor();
    // The zeros at the end of the last block are no readings.
    assert.equal(await page.locator("#reportRows dd").count(), 3);
    await page.click("[data-panel=acl]");
    await page.click("#asGuest");
    assert.match(await page.textContent("#access"), /^What a guest sees/);
    assert.deepEqual(await page.locator("#remotePanels button:visible").allTextContents(), ["Status", "Telemetry", "Neighbors", "About"]);
    await page.click("[data-panel=telemetry]");
    await page.locator("#reportTime").getByText(/^Choose Refresh/).waitFor();
    await page.click("#refreshRemote");
    await page.locator("#reportRows").getByText("21.5 °C").waitFor();
    assert.equal(await page.locator("#reportRows dd").count(), 2);
    const asked = (await frames(page, 50)).at(-1);
    assert.equal(Buffer.from(asked.slice(1, 38)).toString("hex"), SUMMIT + "03ff000000");
    await page.click("[data-panel=neighbors]");
    await page.click("#refreshRemote");
    await page.locator("#reportTime").getByText(/10 of 12/).waitFor();
    assert.equal(await page.getByRole("button", {name:/^Remove/}).count(), 0);
    await fits(page);
    await page.click("#asGuest");
    assert.match(await page.textContent("#access"), /^Admin/);
    assert.equal(await page.getByRole("button", {name:/^Remove/}).count(), 10);
    // The answer for the admin is still there.
    await page.click("[data-panel=telemetry]");
    await page.locator("#reportRows").getByText("45 %").waitFor();
    // No new login, which would take the rights of this radio away.
    assert.equal((await frames(page, 26)).length, 1);
    await page.click("#remoteLogout");
    await page.fill("#remotePassword", "guest");
    await page.press("#remotePassword", "Enter");
    await page.locator("#remoteTools").waitFor();
    assert(await page.isHidden("#asGuest"));
  },

  async "the last answers of a node"(page) {
    await enter(page);
    await manage(page, "Summit", "admin");
    await page.click("#refreshRemote");
    await page.locator("#reportTime").getByText(/^Updated .* · Just now$/).waitFor();
    await page.click("[data-panel=telemetry]");
    await page.click("#refreshRemote");
    await page.locator("#reportRows").getByText("45 %").waitFor();
    // Two hours later, on a page that opens again.
    await page.evaluate(() => {
      const kept = JSON.parse(localStorage.getItem("nodeReports"));
      for (const node of Object.values(kept)) for (const report of Object.values(node)) report.time -= 7200;
      localStorage.setItem("nodeReports", JSON.stringify(kept));
    });
    assert(!await page.evaluate(() => JSON.stringify(localStorage)).then(text => /password|admin/.test(text)));
    await page.goto(url);
    await login(page);
    await manage(page, "Summit", "admin");
    await page.locator("#reportTime").getByText(/^Updated .* · 2h ago$/).waitFor();
    await page.locator("#reportRows").getByText("4.085 V").waitFor();
    await page.click("[data-panel=telemetry]");
    await page.locator("#reportRows").getByText("45 %").waitFor();
    // It stays while the node is asked again.
    await page.click("#refreshRemote");
    assert.equal(await page.locator("#reportRows dd").count(), 3);
    await page.locator("#reportTime").getByText(/Just now$/).waitFor();

    await page.click("[data-view=device]");
    await page.click("#clear");
    await page.locator("dialog[open]").getByText(/The last answers of repeaters and rooms go too\./).waitFor();
    await page.locator("dialog[open]").getByRole("button", {name:"Clear history"}).click();
    await until(() => page.evaluate(() => localStorage.getItem("nodeReports") === null), "no reports kept");
    await page.click("[data-view=chats]");
    assert.equal(await page.locator("#reportRows dd").count(), 0);
  }
};

runCases(cases);
