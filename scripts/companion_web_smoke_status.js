"use strict";

// The Status page, and filter templates from the Toolbox or a file. The Toolbox is played by the test. Needs its own
// mock, so that it can run beside the other browser tests:
//   python scripts/companion_web_mock.py --port 8087 --ws-port 8772 --interval 1000
process.env.MOCK_URL ??= "http://127.0.0.1:8087";
const {assert, login, freshRadio, localLines, until, ask, cli, answerOf, runCases} = require("./companion_web_smoke_common.js");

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
    await load(template("<img src=x onerror=alert(1)>", {perType:[{hops:24}], texts:Array.from({length:8}, (_, i) => ({pattern:"T" + i}))}));
    await said(page, "Check the template. Nothing changes until you apply it.");
    assert.deepEqual(await page.locator("#templateList option").allTextContents(), ["<img src=x onerror=alert(1)>"]);
    assert.equal(await page.locator("#filterTemplates img").count(), 0);
    assert(await page.isVisible("#templatePartly"));
    await ask(await page.context().newPage(), [cli("filter text add Mine 0 100")]);
    await page.click("#templateApply");
    await page.locator("#filterTemplates output.error").getByText(/^Text: the radio has room for 8 and this is 1 too many\./).waitFor();
    assert.equal((await localLines(page)).some(line => line.startsWith("filter text add")), false);
    await freshRadio(page);
  }
};

runCases(cases);
