"use strict";

// The Status page, and filter templates from the Toolbox or a file. The Toolbox is played by the test. Needs its own
// mock, so that it can run beside the other browser tests:
//   python scripts/companion_web_mock.py --port 8087 --ws-port 8772 --interval 1000
process.env.MOCK_URL ??= "http://127.0.0.1:8087";
const {assert, connected, login, freshRadio, localLines, until, ask, cli, answerOf, runCases} = require("./companion_web_smoke_common.js");

const TOOLBOX = "https://toolbox.dutchmeshcore.nl/filter-templates/companion/";
const template = (name, settings, more = {}) => JSON.stringify({type:"dmc-filter-template", version:1, id:"x", name, description:{en:"About " + name, nl:"Over " + name},
  author:"Tester", minFirmware:"v1.19.0.1-dev", tags:[], settings:{enabled:true, ...settings}, ...more});
const SPAM = template("Spam", {malformed:true, senders:[{pattern:"Bot*"}, {pattern:"Loud\\sNode", secs:60}], forgedHops:["011e", "01c8", "0490"]});
async function toolbox(page, files) {
  await page.route("https://toolbox.dutchmeshcore.nl/**", route => {
    const body = files?.[route.request().url().replace(TOOLBOX, "")];
    return body === undefined ? route.abort() : route.fulfill({body, contentType:"application/json", headers:{"access-control-allow-origin":"*"}});
  });
}
const said = (page, text) => page.locator("#filterTemplates output").getByText(text, {exact:true}).waitFor();
const open = async page => {
  await login(page);
  await page.click("[data-view=device]");
  await page.locator("#filterTemplates").waitFor();
  await page.locator("#forgedCount").getByText(/./).waitFor();
};

const cases = {
  async "how the radio is doing"(page) {
    await freshRadio(page);
    await login(page);
    await page.click("[data-view=overview]");
    await page.locator("#tiles").getByText(/^-\d+ dBm$/).waitFor();
    assert.equal(await page.locator("#tiles .panel").count() >= 3, true);
    // The whole version, not the 19 characters that fit the frame for apps.
    assert.match(await page.textContent("#overviewModel"), / · 1\.0 mock$/);
    await page.locator("#networkNow dd").getByText("1", {exact:true}).waitFor();
    assert.match(await page.textContent("#overviewRadio"), /^[\d.]+ MHz · [\d.]+ kHz · SF\d+ · 4\/\d · \d+ dBm$/);
    assert.match(await page.textContent("#signalNow"), /Most it may send50\.0% of the time/);
    assert.match(await page.textContent("#filterNow"), /Message FilterOff/);
    for (const group of ["signal", "traffic", "network", "device", "filter"]) assert(await page.isVisible("#" + group + "Now"), group);
    // The button is there again, and asks everything anew.
    const before = (await localLines(page)).filter(line => line === "filter").length;
    await page.click("#overviewRefresh");
    await until(async () => (await localLines(page)).filter(line => line === "filter").length === before + 1, "asked again");
    // On a phone nothing sticks out.
    for (const width of [320, 390, 820]) {
      await page.setViewportSize({width, height:800});
      assert.equal(await page.evaluate(() => document.documentElement.scrollWidth - innerWidth), 0, String(width));
      assert.equal(await page.locator("#overview").evaluate(el => el.scrollWidth - el.clientWidth), 0, String(width));
      assert.equal(await page.locator("nav").evaluate(el => el.scrollWidth - el.clientWidth), 0, "tabs at " + width);
    }
  },

  async "the numbers follow while the page is open"(page) {
    await freshRadio(page);
    await page.clock.install();
    await login(page);
    await page.click("[data-view=overview]");
    await page.locator("#tiles").getByText(/^-\d+ dBm$/).waitFor();
    const asked = () => page.evaluate(() => window.sent.filter(data => data[0] === 56 && data[1] === 2).length);
    const before = await asked();
    await page.clock.runFor(10500);
    await until(async () => await asked() === before + 1, "asked again");
    await page.click("[data-view=chats]");
    // In steps, with time for each answer: a request that waits too long ends the connection, and a new one asks again.
    for (let i = 0; i < 3; i++) {
      await page.clock.runFor(4000);
      await page.waitForTimeout(300);
    }
    assert.equal(await asked(), before + 1);
  },

  async "a short first screen in Settings"(_, open) {
    const page = await open({folded:true});
    await freshRadio(page);
    await login(page);
    await page.click("[data-view=device]");
    const shown = () => page.evaluate(() => [...document.querySelectorAll("#panels :is(input,select,textarea)")].filter(el => el.checkVisibility()).map(el => el.id));
    const first = ["name", "preset", "scopeName", "wifiName", "wifiPassword", "bleOn", "pin", "filterChoice", "newPassword", "language"];
    await until(async () => (await shown()).join() === first.join(), "only the first settings");
    const listed = () => page.locator("#sections button:visible").allTextContents();
    assert.deepEqual((await listed()).slice(-5), ["Radio and region", "Filter rules and templates", "Contacts and telemetry", "This device", "Management"]);
    // One step to each group, and the browser remembers it.
    await page.click("#groupDevice > summary");
    assert(await page.isVisible("#clock") && await page.isHidden("#localConsole"));
    await until(async () => (await listed()).includes("Clock"), "the group in the menu");
    await page.reload();
    await connected(page);
    await page.click("[data-view=device]");
    assert(await page.isVisible("#clock"));
    await page.click("#groupDevice > summary");
    await until(async () => !(await listed()).includes("Clock"), "the closed group out of the menu");
    // From the list, and from a link elsewhere on the page.
    await page.click("#sections button:text-is('Management')");
    await page.click("#sections button:text-is('Local Console')");
    assert(await page.isVisible("#localCommand"));
    await page.click("#filterEdit");
    assert(await page.isVisible("#senderForm"));
    // A wrong value that is folded away comes in sight.
    await page.click("#morePosition > summary");
    await page.fill("#lat", "95");
    await page.click("#morePosition > summary");
    assert(await page.isHidden("#lat"));
    await page.click("#identity .primary");
    await page.locator("#lat").waitFor();
    // A phone has one list with all of them.
    await page.setViewportSize({width:375, height:800});
    await page.selectOption("#jump", "tuning");
    assert(await page.isVisible("#airtime"));
    assert.equal(await page.evaluate(() => document.documentElement.scrollWidth <= innerWidth), true);
  },

  async "the radio settings of a country"(page) {
    await freshRadio(page);
    await login(page);
    await page.click("[data-view=device]");
    const names = await page.locator("#preset option").allTextContents();
    assert.deepEqual(names.slice(0, 2), ["Netherlands, Hungary, Slovakia · 869.618 MHz · SF7",
      "European Union, United Kingdom, Switzerland, Limburg · 869.618 MHz · SF8"]);
    assert(names.includes("United States, Canada · 910.525 MHz · SF7"));
    assert.equal(names.at(-1), "Own values");
    const values = () => page.evaluate(() => ["freq", "bw", "sf", "cr"].map(id => document.getElementById(id).value).join());
    // The values of this radio belong to no country.
    assert.equal(await page.inputValue("#preset"), "");
    assert(await page.isVisible("#presetNone"));
    const before = await values();
    await page.selectOption("#preset", {label:names[0]});
    assert(await page.isHidden("#presetNone"));
    assert.equal(await values(), "869.618,62.5,7,5");
    await page.selectOption("#preset", "");
    assert.equal(await values(), before);
    await page.selectOption("#preset", {label:names[0]});
    await page.fill("#sf", "9");
    assert.equal(await page.inputValue("#preset"), "");
    await page.fill("#sf", "7");
    assert.equal(await page.inputValue("#preset"), "869.618,62.5,7,5");
    await page.click("#radio .primary");
    await page.locator("#radio output").getByText("Radio saved.", {exact:false}).waitFor();
    // 869618 kHz and 62500 Hz.
    assert.deepEqual(await page.evaluate(() => window.sent.filter(data => data[0] === 11).pop().slice(1, 11)), [242, 68, 13, 0, 36, 244, 0, 0, 7, 5]);
    await page.reload();
    await connected(page);
    await page.click("[data-view=device]");
    assert.equal(await page.inputValue("#preset"), "869.618,62.5,7,5");
  },

  async "the filter in one choice"(page) {
    await freshRadio(page);
    await toolbox(page, {"spam-dutch-channels.json":template("Dutch", {malformed:true, forgedHops:["011E", "0490"]})});
    await open(page);
    const choice = () => page.inputValue("#filterChoice"), says = text => page.locator("#filterQuick output").getByText(text, {exact:true}).waitFor();
    const ready = () => page.locator("#filterChoice:enabled").waitFor();
    const save = () => page.click("#filterQuick .primary");
    await ready();
    assert.equal(await choice(), "off");
    // The latest list of the Toolbox.
    await page.selectOption("#filterChoice", "spam-dutch-channels");
    assert.match(await page.textContent("#filterAbout"), /made-up hops/);
    await save();
    await says("Filter saved.");
    const orders = async () => (await localLines(page)).filter(line => / (add|on|run \d|off|reset|dryrun \w+|age \d+)\b/.test(line));
    assert.deepEqual(await orders(), ["filter reset", "filter malformed on", "filter forged run 3", "filter forged add 011E,0490", "filter on"]);
    assert.equal(await choice(), "spam-dutch-channels");
    await page.reload();
    await connected(page);
    await page.click("[data-view=device]");
    await ready();
    assert.equal(await choice(), "spam-dutch-channels");
    // Without internet the list of the firmware does, and no question is asked: these rules are not the user's.
    await page.selectOption("#filterChoice", "spam-persona-names");
    await save();
    await says("Filter saved, with the list from this firmware. With internet you get the latest list.");
    assert.equal(await page.locator("#senderRules code").count(), 6);
    assert.equal(await choice(), "spam-persona-names");
    // Another browser knows that list too.
    await page.evaluate(() => localStorage.removeItem("filterChoice"));
    // A rule of one's own.
    await page.fill("#senderPattern", "Mine");
    await page.click("#senderForm button");
    await page.locator("#senderRules code").getByText("Mine", {exact:true}).waitFor();
    assert.equal(await choice(), "own");
    await page.selectOption("#filterChoice", "broken-and-late");
    await save();
    await page.click("dialog[open] #cancelAction, dialog[open] button:text-is('Cancel')");
    await until(async () => await choice() === "own", "nothing changed");
    assert.equal(await page.locator("#senderRules code").count(), 7);
    // Off keeps them, and on again too.
    for (const [id, text] of [["off", "The filter is off. Your rules stay on the radio."], ["own", "Filter saved."]]) {
      await page.selectOption("#filterChoice", id);
      await save();
      await says(text);
      assert.equal(await choice(), id);
      assert.equal(await page.locator("#senderRules code").count(), 7);
    }
    await page.selectOption("#filterChoice", "broken-and-late");
    await save();
    await page.click("#approve");
    await says("Filter saved, with the list from this firmware. With internet you get the latest list.");
    assert.equal(await page.inputValue("#filterAge"), "60");
    assert.equal(await page.locator("#senderRules code").count(), 0);
    assert.equal(await choice(), "broken-and-late");
    await freshRadio(page);
  },

  async "a template from the Toolbox"(page) {
    await freshRadio(page);
    await ask(page, ["filter sender add Mine 0 100", "filter sender add Bot* 30 50"].map(cli));
    await toolbox(page, {"index.json":JSON.stringify({templates:["spam.json", "other.json", "gone.json", "../../evil.json"]}), "spam.json":SPAM,
      "other.json":template("Other", {ageMins:60})});
    const asked = [];
    page.on("request", request => { if (request.url().startsWith("https:")) asked.push(request.url().replace(TOOLBOX, "")); });
    await open(page);
    assert.deepEqual(asked, [], "nothing leaves this network before the user asks");
    assert(await page.isHidden("#template"));
    await page.click("#templateGet");
    await said(page, "Choose a template. Nothing changes until you apply it.");
    assert.deepEqual(asked.sort(), ["gone.json", "index.json", "other.json", "spam.json"]);
    assert.deepEqual(await page.locator("#templateList option").allTextContents(), ["Spam", "Other"]);
    assert.equal(await page.textContent("#templateAbout"), "About Spam");
    assert.match(await page.textContent("#templateRows"), /SendersBot\*, Loud Node.*Made-up hops3 hashes, 3 in a row/);
    assert(await page.isHidden("#templatePartly"));
    assert.equal((await localLines(page)).some(line => / (add|on|off|reset)\b/.test(line)), false);

    await page.click("#templateApply");
    await said(page, "Template set. The filter is on.");
    assert(await page.isChecked("#filterOn") && await page.isChecked("#filterMalformed"));
    const lines = (await localLines(page)).filter(line => / (add|on|run \d|off|reset)\b/.test(line));
    assert.deepEqual(lines, ["filter malformed on", "filter sender add Loud\\sNode 60 100", "filter forged run 3", "filter forged add 011E,01C8,0490", "filter on"]);
    // Rules of the user stay as they were.
    assert.deepEqual(await page.locator("#senderRules code").allTextContents(), ["Mine", "Bot*", "Loud Node"]);

    // Only counting stays as the user had it, and the page says so.
    await ask(await page.context().newPage(), [cli("filter dryrun on")]);
    await page.click("#templateApply");
    await said(page, "Template set. The filter only counts and hides nothing.");

    await page.selectOption("#templateList", {label:"Other"});
    await page.check("#templateErase");
    await page.click("#templateApply");
    await page.click("#approve");
    await said(page, "Template set. The filter is on.");
    assert.equal(await page.inputValue("#filterAge"), "60");
    assert.equal(await page.isChecked("#filterMalformed"), false);
    assert.equal(await page.locator("#senderRules code").count(), 0);
    await page.locator("#forgedCount").getByText("No hashes. Hidden: 0", {exact:true}).waitFor();
    await freshRadio(page);
  },

  async "a template from a file, without internet"(page) {
    await freshRadio(page);
    await toolbox(page);
    await open(page);
    await page.click("#templateGet");
    await said(page, "The Toolbox cannot be reached. This device needs internet for it. Without internet, load a template from a file.");
    const load = async text => {
      const chooser = page.waitForEvent("filechooser");
      await page.click("#templateOpen");
      await (await chooser).setFiles({name:"template.json", mimeType:"application/json", buffer:Buffer.from(text)});
    };
    await load("{");
    await said(page, "This is not a filter template, or it is damaged.");
    await load(template("Bad", {senders:[{pattern:"a\nreboot"}]}));
    await said(page, "This is not a filter template, or it is damaged.");
    assert(await page.isHidden("#template"));
    // One of a repeater, with markup in its name.
    await load(template("<img src=x onerror=alert(1)>", {perType:[{hops:24}], texts:Array.from({length:64}, (_, i) => ({pattern:"T" + i}))}));
    await said(page, "Check the template. Nothing changes until you apply it.");
    assert.deepEqual(await page.locator("#templateList option").allTextContents(), ["<img src=x onerror=alert(1)>"]);
    assert.equal(await page.locator("#filterTemplates img").count(), 0);
    assert(await page.isVisible("#templatePartly"));
    await ask(await page.context().newPage(), [cli("filter text add Mine 0 100")]);
    await page.click("#templateApply");
    await page.locator("#filterTemplates output.error").getByText(/^Text: the radio has room for 64 and this is 1 too many\./).waitFor();
    assert.equal((await localLines(page)).some(line => line.startsWith("filter text add")), false);
    await freshRadio(page);
  }
};

runCases(cases);
