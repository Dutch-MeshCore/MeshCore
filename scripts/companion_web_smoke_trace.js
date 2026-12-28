"use strict";

// Paths by hand and looked up, traces, the packet log, and what an admin does with a repeater. Needs its own mock, so
// that it can run beside the other browser tests:
//   python scripts/companion_web_mock.py --port 8089 --ws-port 8774 --interval 1000
process.env.MOCK_URL ??= "http://127.0.0.1:8089";
const {
  assert, url, login, radio, until, chat, shorten, freshRadio, runCases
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
  }
};

runCases(cases);
