"use strict";

// The page in Dutch and German. Needs its own mock, so that it can run beside the other browser tests:
//   python scripts/companion_web_mock.py --port 8085 --ws-port 8770 --interval 1000
process.env.MOCK_URL ??= "http://127.0.0.1:8085";
const {assert, tap, url, login, connected, chat, bubble, ask, cli, freshRadio, runCases} = require("./companion_web_smoke_common.js");

// Log in on a page whose buttons are not in English.
async function enter(page, word) {
  await page.addInitScript(tap);
  await page.goto(url);
  await page.fill("#password", "meshcore");
  await page.press("#password", "Enter");
  await page.locator("#status").getByText(word, {exact:true}).waitFor();
}
const wide = page => page.evaluate(() => {
  const limit = document.documentElement.clientWidth;
  return [...document.querySelectorAll("body *")].filter(el => {
    const {right, width} = el.getBoundingClientRect();
    if (!width || right <= limit + 1) return false;
    // Inside something that scrolls by itself is fine.
    for (let at = el.parentElement; at; at = at.parentElement) if (getComputedStyle(at).overflowX !== "visible") return false;
    return true;
  }).map(el => el.tagName + " " + (el.id || el.className) + " " + el.textContent.slice(0, 40));
});

const cases = {
  async "the language of the browser"(page, open) {
    await freshRadio(page);
    const dutch = await open({locale:"nl-NL"});
    await enter(dutch, "Verbonden");
    assert.equal(await dutch.evaluate(() => document.documentElement.lang), "nl");
    assert.equal(await dutch.textContent("[data-view=device]"), "Instellingen");
    const french = await open({locale:"fr-FR"});
    await french.goto(url);
    await french.getByRole("button", {name:"Log in", exact:true}).waitFor();
  },

  async "choosing a language"(page) {
    await freshRadio(page);
    await login(page);
    await page.click("[data-view=device]");
    await page.locator("#filterForm, #messageFilter").first().waitFor();
    assert.equal(await page.inputValue("#language"), "en");
    await page.selectOption("#language", "de");
    await page.locator("#status").getByText("Verbunden", {exact:true}).waitFor();
    assert.equal(await page.textContent("[data-view=device]"), "Einstellungen");
    await page.click("[data-view=device]");
    await page.selectOption("#language", "en");
    await connected(page);
    assert.equal(await page.textContent("[data-view=device]"), "Settings");
  },

  async "a message keeps its state in every language"(page, open) {
    await freshRadio(page);
    const dutch = await open({locale:"nl-NL"});
    await enter(dutch, "Verbonden");
    await chat(dutch, "River");
    await dutch.fill("#body", "Hoi");
    await dutch.press("#body", "Enter");
    await bubble(dutch, "Hoi").getByText(/Bevestigd/).waitFor();
    await dutch.click("#back").catch(() => {});
    await dutch.click("[data-view=device]");
    await dutch.selectOption("#language", "en");
    await connected(dutch);
    await chat(dutch, "River");
    await bubble(dutch, "Hoi").getByText(/Confirmed/).waitFor();
  }
};
for (const [locale, word] of [["en-US", "Connected"], ["nl-NL", "Verbonden"], ["de-DE", "Verbunden"]]) {
  cases["everything fits a phone, " + locale] = async (page, open) => {
    await freshRadio(page);
    // The longest rules, and hashes over more than one line.
    await ask(page, ["sender add " + "W".repeat(15) + " 65535 99", "text add " + "W".repeat(23) + " 65535 99",
      "allow add " + "W".repeat(15), "path add A1B2C3D4", "key add 1122334455667788 65535",
      "dryrun on", "forged add " + Array.from({length:19}, (_, i) => (0xA00000 + i).toString(16)).join()].map(line => cli("filter " + line)));
    const phone = await open({locale, viewport:{width:360, height:740}});
    await phone.goto(url);
    assert.deepEqual(await wide(phone), []);
    await enter(phone, word);
    for (const view of await phone.locator("nav button[data-view]").evaluateAll(all => all.map(b => b.dataset.view))) {
      await phone.click(`nav [data-view=${view}]`);
      if (view === "device") await phone.locator("#forgedList").getByText("A00012").waitFor();
      if (view === "device") await phone.locator("#snmpState dd, #snmpState td, #snmpState *").first().waitFor();
      assert.deepEqual(await wide(phone), [], view);
    }
    await phone.click("nav [data-view]");
    await chat(phone, "River");
    assert.deepEqual(await wide(phone), [], "chat");
  };
}
runCases(cases);
