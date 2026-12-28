"use strict";

// Links and QR codes, the file with the configuration, and the settings of the board. Needs its own mock, so that it
// can run beside the other browser tests:
//   python scripts/companion_web_mock.py --port 8089 --ws-port 8774 --interval 1000
process.env.MOCK_URL ??= "http://127.0.0.1:8089";
const {
  assert, login, connected, localLines, chat, bubble, radio, run, answer, status, shorten, freshRadio, runCases
} = require("./companion_web_smoke_common.js");
globalThis.T = require("../webui/companion/text.js");
globalThis.Companion = require("../webui/companion/protocol.js");
const {qrCode} = require("../webui/companion/qr.js");
const {channelLink, contactLink} = require("../webui/companion/share.js");

const enter = async page => {
  await freshRadio(page);
  await login(page);
};
const view = (page, name) => page.click("[data-view=" + name + "]");
const see = (page, selector, text) => page.locator(selector).filter({hasText:text}).waitFor();
const reads = async (page, selector, text) => assert.equal(await page.textContent(selector), text);

// The squares of the code on the page, without its light edge.
const drawn = page => page.evaluate(() => {
  const svg = document.querySelector("#shareCode svg"), size = svg.viewBox.baseVal.width - 8;
  const rows = Array.from({length:size}, () => Array(size).fill(0));
  for (const [, x, y, run] of svg.querySelector("path").getAttribute("d").matchAll(/M(\d+) (\d+)h(\d+)v1h-\3z/g)) {
    for (let i = 0; i < run; i++) rows[y - 4][x - 4 + i] = 1;
  }
  return rows;
});
const shared = async (page, link) => {
  await page.locator("#shareView").waitFor();
  assert.equal(await page.inputValue("#shareLink"), link);
  assert.deepEqual(await drawn(page), qrCode(link));
};
const paste = async (page, button, link) => {
  await page.click(button);
  await page.fill("#linkText", link);
};
const rows = page => page.locator("#linkRows dd").allTextContents();

const river = "01".repeat(32), own = "63".repeat(32), secret = "ab".repeat(16);
const {createHash} = require("node:crypto");
const ridge = createHash("sha256").update("#ridge").digest("hex").slice(0, 32);

// Made up for these tests. The mock makes its public key like this.
const secretKey = "c5a1".repeat(32);
const publicOf = key => createHash("sha256").update(Buffer.from(key, "hex")).digest("hex");
const asks = "dialog:has(#approve)";
const toBackup = async page => {
  await view(page, "device");
  await page.locator("#backup").scrollIntoViewIfNeeded();
};
const ticks = (page, box) => page.locator(box + " input:checked + span").allTextContents();
async function saved(page, confirm) {
  const [download] = await Promise.all([page.waitForEvent("download"), (async () => {
    await page.click("#backupSave");
    if (confirm) await page.click("#approve");
  })()]);
  return {name:download.suggestedFilename(), source:require("node:fs").readFileSync(await download.path(), "utf8")};
}
const load = (page, source) => page.setInputFiles("#restoreFile", {name:"x.json", mimeType:"application/json", buffer:Buffer.from(source)});
// The commands that change something, without the clock and the line and message commands.
const writes = page => page.evaluate(() => window.sent.map(data => data[0]).filter(code => [8, 9, 11, 12, 13, 15, 21, 24, 32, 61, 63].includes(code)));
// Not in the page, not in what the browser keeps, and not in the console.
async function nowhere(page, key, logged) {
  const kept = await page.evaluate(async () => {
    const all = [document.documentElement.outerHTML, ...[...document.querySelectorAll("input, textarea")].map(el => el.value),
      JSON.stringify(localStorage), JSON.stringify(sessionStorage)];
    for (const {name} of await indexedDB.databases()) {
      const db = await new Promise((resolve, reject) => Object.assign(indexedDB.open(name), {onsuccess() { resolve(this.result); }, onerror:reject}));
      for (const store of db.objectStoreNames) all.push(JSON.stringify(await new Promise(resolve =>
        db.transaction(store).objectStore(store).getAll().onsuccess = event => resolve(event.target.result))));
      db.close();
    }
    return all;
  });
  assert(kept.length > 3);
  const bytes = [...Buffer.from(key, "hex")].join();
  for (const text of [...kept, ...logged]) assert(!text.toLowerCase().includes(key) && !text.includes(bytes), "the key is kept somewhere");
}

const cases = {
  async "a link and QR code of a channel, a contact and this radio"(page) {
    await enter(page);
    await view(page, "channels");
    await page.click("#channel-2-details");
    await page.click("#shareChannel");
    await shared(page, channelLink({name:"#ridge", secret:ridge}));
    await reads(page, "#shareNote", "Anyone with this link can read the channel.");
    // Black on white, whatever the page looks like.
    for (const theme of ["dark", "light"]) {
      const colors = await page.evaluate(theme => {
        document.documentElement.dataset.theme = theme;
        return [...document.querySelectorAll("#shareCode svg > *")].map(el => [getComputedStyle(el).fill, getComputedStyle(el).stroke]);
      }, theme);
      assert.deepEqual(colors, [["rgb(255, 255, 255)", "none"], ["rgb(0, 0, 0)", "none"]]);
    }
    await page.evaluate(() => Object.defineProperty(navigator, "clipboard", {configurable:true, value:{writeText:async text => window.copied = text}}));
    await page.click("#copyLink");
    await see(page, "#shareCopied", "Link copied.");
    assert.equal(await page.evaluate(() => window.copied), channelLink({name:"#ridge", secret:ridge}));
    // A page over HTTP has no clipboard.
    await page.evaluate(() => {
      Object.defineProperty(navigator, "clipboard", {value:undefined});
      document.execCommand = what => window.copied = what + " " + getSelection();
    });
    await page.click("#copyLink");
    await see(page, "#shareCopied", "Link copied.");
    await page.evaluate(() => document.execCommand = () => false);
    await page.click("#copyLink");
    await see(page, "#shareCopied", "Automatic copy is unavailable. Copy the selected text manually.");
    assert.deepEqual(await page.evaluate(() => [document.activeElement.id, document.activeElement.selectionEnd]),
      ["shareLink", channelLink({name:"#ridge", secret:ridge}).length]);
    await page.click("#shareView .close");

    await view(page, "contacts");
    await page.click("#contact-" + river + "-open");
    await page.click("#shareContact");
    await shared(page, contactLink({name:"River", key:river, type:1}));
    await page.click("#shareView .close");
    await page.click("#shareSelf");
    await shared(page, contactLink({name:"Trailhead", key:own, type:1}));
    await reads(page, "#shareTitle", "Trailhead");
    await page.click("#shareView .close");
  },

  async "the region of a chat goes with its channel"(page) {
    await enter(page);
    await chat(page, "#ridge");
    await page.click("#chatOptions");
    await page.selectOption("#chatRegion", "custom");
    await page.fill("#chatRegionName", "nl-ut");
    await page.click("#chatForm .primary");
    await page.click("#chatInfo");
    await page.click("#shareChannel");
    await shared(page, channelLink({name:"#ridge", secret:ridge}, "nl-ut"));
    await see(page, "#shareNote", "It also holds the region of this chat: nl-ut.");
    await page.click("#shareView .close");
    // Without a region is nothing that a link can say.
    await page.click("#channelChat");
    await page.click("#chatOptions");
    await page.selectOption("#chatRegion", "none");
    await page.click("#chatForm .primary");
    await page.click("#chatInfo");
    await page.click("#shareChannel");
    await shared(page, channelLink({name:"#ridge", secret:ridge}));
  },

  async "add a channel from a link"(page) {
    await enter(page);
    await view(page, "channels");
    const sent = () => page.evaluate(() => window.sent.filter(data => data[0] === 32).length);
    await paste(page, "#pasteChannel", channelLink({name:"The crew", secret}, "nl-ut"));
    assert.deepEqual(await rows(page), ["The crew", secret, "nl-ut"]);
    await see(page, "#linkNote", "The region goes into the settings of this chat, in this browser.");
    await reads(page, "#linkSave", "Add channel");
    // Nothing before the person says so.
    await page.click("#linkForm .close");
    assert.equal(await sent(), 0);
    await page.click("#pasteChannel");
    assert.equal(await page.inputValue("#linkText"), "");
    assert(await page.isDisabled("#linkSave"));
    await page.fill("#linkText", channelLink({name:"The crew", secret}, "nl-ut"));
    await page.click("#linkSave");
    await see(page, "#notice", "The crew joined in slot 1.");
    await see(page, "#channelsTitle", "The crew");
    await page.click("#channelChat");
    await page.locator("#route").getByText(/ · nl-ut$/).waitFor();

    // One that is there already opens, also when the link has another name.
    await view(page, "channels");
    await paste(page, "#pasteChannel", channelLink({name:"Other", secret}));
    await see(page, "#linkNote", "Already joined · The crew · Shared key · Slot 1.");
    await reads(page, "#linkSave", "Open chat");
    await page.click("#linkSave");
    await see(page, "#title", "The crew");
    assert.equal(await sent(), 1);

    await view(page, "channels");
    await paste(page, "#pasteChannel", channelLink({name:"the crew", secret:"cd".repeat(16)}));
    await see(page, "#linkNote", "Another channel has this name · Shared key · Slot 1. Use the slot to tell them apart.");
    await page.click("#linkSave");
    await see(page, "#notice", "the crew joined in slot 3.");
    // All four slots are taken now.
    await paste(page, "#pasteChannel", channelLink({name:"One more", secret:"ef".repeat(16)}));
    await see(page, "#linkError", "All slots are full. Remove a channel first.");
    assert(await page.isDisabled("#linkSave"));
    assert.equal(await sent(), 2);
  },

  async "add a contact from a link"(page) {
    await enter(page);
    await view(page, "contacts");
    const key = "5a".repeat(32);
    await paste(page, "#pasteContact", contactLink({name:"Caf\u00e9", key, type:3}));
    assert.deepEqual(await page.locator("#linkRows dt").allTextContents(), ["Room Server", "Public key"]);
    assert.deepEqual(await rows(page), ["Caf\u00e9", key]);
    await page.click("#linkSave");
    await see(page, "#notice", "Caf\u00e9 added to contacts.");
    await see(page, "#contactsTitle", "Caf\u00e9");
    await see(page, "#contactInfo", "Outbound path · Unknown (flood)");

    await paste(page, "#pasteContact", contactLink({name:"Someone", key:river, type:1}));
    await see(page, "#linkNote", "You have this contact: River.");
    await page.click("#linkSave");
    await see(page, "#contactsTitle", "River");
    await paste(page, "#pasteContact", contactLink({name:"Me", key:own, type:1}));
    await see(page, "#linkError", "This link is to this radio itself.");
    await page.fill("#linkText", contactLink({name:"Twin", key:river.slice(0, 12) + "7".repeat(52), type:1}));
    await see(page, "#linkError", "Another contact shares this key prefix.");
    // The older form, a whole advert.
    await page.fill("#linkText", "meshcore://1100" + "6b".repeat(32) + "01020304" + "00".repeat(64) + "82" + Buffer.from("Hilltop").toString("hex"));
    assert.deepEqual(await rows(page), ["Hilltop", "6b".repeat(32)]);
    await page.click("#linkSave");
    await see(page, "#contactsTitle", "Hilltop");
    await see(page, "#contactInfo", "Repeater");
  },

  async "links that cannot be added"(page) {
    await enter(page);
    await view(page, "channels");
    await page.click("#pasteChannel");
    for (const [link, message] of [
      ["hello", "This is no link to a contact or channel."],
      ["meshcore://channel/add?name=x&secret=12", "The channel key in this link is not right."],
      ["meshcore://contact/add?name=x&public_key=12&type=1", "The public key in this link is not right."],
      [contactLink({name:"x", key:"5a".repeat(32), type:7}), "This link has an unknown type of contact."],
      [channelLink({name:"x".repeat(32), secret}), "The name in this link is longer than 31 bytes."],
      [channelLink({name:"x", secret}, "$club"), "Regions that start with $ do not work yet. No repeater can store their key."]
    ]) {
      await page.fill("#linkText", link);
      await reads(page, "#linkError", message);
      assert(await page.isDisabled("#linkSave"));
      assert.deepEqual(await rows(page), []);
      await page.press("#linkText", "Control+Enter");
    }
    assert.equal(await page.evaluate(() => window.sent.filter(data => [9, 32].includes(data[0])).length), 0);
    // A radio with no place left for a contact.
    await page.fill("#linkText", "");
    await reads(page, "#linkError", "");
    await page.addInitScript(() => window.rewrite = data => {
      if (data[0] !== 13) return;
      const info = data.slice();
      info[2] = 2;
      return info;
    });
    await page.reload();
    await connected(page);
    await view(page, "contacts");
    await paste(page, "#pasteContact", contactLink({name:"x", key:"5a".repeat(32), type:1}));
    await see(page, "#linkError", "Contact storage full. Remove a contact to make space.");
    assert(await page.isDisabled("#linkSave"));
  },

  async "save the settings in a file"(page) {
    await enter(page);
    await radio({private:secretKey});
    await toBackup(page);
    assert.deepEqual(await ticks(page, "#saveParts"), ["Name", "Default Region", "Message Filter", "Contacts", "Channels", "Tuning", "Radio Settings"]);
    assert.equal(await page.isChecked("#savePrivate"), false);
    const {name, source} = await saved(page);
    assert.match(name, /^meshcore-Trailhead-\d{4}-\d\d-\d\d\.json$/);
    await see(page, "#backup output", "Saved as " + name + ".");
    const {format, version, settings, ...others} = JSON.parse(source);
    assert.deepEqual([format, version, Object.keys(others)], ["dmc-companion-config", 1, ["saved"]]);
    assert.equal(settings.name, "Trailhead");
    assert.deepEqual(settings.radio, {freq:915.125, bw:62.5, sf:8, cr:5, power:17, pathMode:0, repeat:false});
    assert.deepEqual(settings.tuning, {rx:0, airtime:1, auto:false});
    assert.deepEqual(settings.channels.map(channel => channel.name), ["Public", "#ridge"]);
    assert.equal(settings.contacts.length, 4);
    assert.equal(settings.contacts.find(contact => contact.key === river).path, "12,34");
    assert.equal(settings.filter.enabled, false);
    assert.equal(settings.region, "");
    // Nothing that lets somebody in: not the key, and no password or PIN.
    for (const word of [secretKey, "private", "identity", "mock-wifi-secret", "mock-community", "password", "pin", "wifi", "snmp"]) {
      assert(!source.toLowerCase().includes(word), word);
    }
    assert(!(await page.evaluate(() => window.sent)).some(data => data[0] === 23), "the key is not even asked for");

    for (const id of ["name", "region", "filter", "contacts", "channels", "tuning"]) await page.uncheck("#save-" + id);
    assert.deepEqual(Object.keys(JSON.parse((await saved(page)).source).settings), ["radio"]);
    await page.uncheck("#save-radio");
    await page.click("#backupSave");
    await see(page, "#backup output", "Choose what to save.");
  },

  async "the private key goes into the file only when asked, twice"(page) {
    const logged = [];
    page.on("console", message => logged.push(message.text()));
    await enter(page);
    await radio({private:secretKey});
    await toBackup(page);
    await page.check("#savePrivate");
    const asked = () => page.evaluate(() => window.sent.filter(data => data[0] === 23).length);
    await page.click("#backupSave");
    await see(page, asks, "Whoever has the file can pose as this radio.");
    await page.click(asks + " button:text-is('Cancel')");
    assert.equal(await asked(), 0);
    const {name, source} = await saved(page, true);
    assert.match(name, /-with-private-key\.json$/);
    assert.deepEqual(JSON.parse(source).identity, {name:"Trailhead", publicKey:own, privateKey:secretKey});
    assert.equal(await asked(), 1);
    // The tick does not stay.
    assert.equal(await page.isChecked("#savePrivate"), false);
    await nowhere(page, secretKey, logged);
    await page.reload();
    await connected(page);
    await toBackup(page);
    assert.equal(await page.isChecked("#savePrivate"), false);
    await nowhere(page, secretKey, logged);

    // Firmware without it.
    await radio({keys:"off"});
    assert(await page.isEnabled("#savePrivate"));
    await page.check("#savePrivate");
    await page.click("#backupSave");
    await page.click("#approve");
    await see(page, "#backup output", "This firmware does not give its private key. Nothing was saved.");
    assert(await page.isDisabled("#savePrivate"));
    assert(await page.isVisible("#savePrivateNo"));
    assert(!JSON.parse((await saved(page)).source).identity);
  },

  async "restore a file"(page) {
    await enter(page);
    await toBackup(page);
    const {source} = await saved(page);
    const file = JSON.parse(source), {settings} = file, fresh = "5a".repeat(32);
    settings.name = "Basecamp";
    settings.region = "nl-ut";
    settings.radio = {...settings.radio, freq:869.618, sf:9, power:10, pathMode:1};
    settings.tuning = {rx:2, airtime:3, auto:false};
    settings.channels.push({name:"The crew", secret});
    settings.contacts.push({key:fresh, name:"Hilltop", type:2, flags:1, path:"a1b2,c3d4", lat:52.09, lon:5.12, advert:1700000000});
    settings.filter = {...settings.filter, enabled:true, dry:true, senders:[{pattern:"Bot*", secs:0, prob:100}], allows:["River"]};
    // A rule that is not in the file goes.
    await run(page, "filter sender add Old* 0 100");
    await answer(page, "Filter: sender Old* added");
    await load(page, JSON.stringify(file));
    await see(page, "#backup output", "Check the file. Nothing changes until you restore it.");
    const row = id => page.textContent("label:has(#restore-" + id + ") small");
    assert.equal(await row("name"), "Trailhead \u2192 Basecamp");
    assert.equal(await row("region"), "no region \u2192 nl-ut");
    assert.equal(await row("contacts"), "1 new, 4 already on this radio");
    assert.equal(await row("channels"), "1 new, 2 already on this radio");
    assert.equal(await row("filter"), "Off, 1 rule \u2192 On, 2 rules");
    assert.equal(await row("tuning"), "RX delay 0, airtime factor 1 \u2192 RX delay 2, airtime factor 3");
    assert.equal(await row("radio"), "915.125 MHz \u00b7 62.5 kHz \u00b7 SF8 \u00b7 4/5 \u00b7 17 dBm \u00b7 Path Hash Mode 1 byte \u2192 " +
      "869.618 MHz \u00b7 62.5 kHz \u00b7 SF9 \u00b7 4/5 \u00b7 10 dBm \u00b7 Path Hash Mode 2 bytes");
    assert.equal(await page.isVisible("#restoreIdentity"), false);

    // Not without a yes.
    await page.evaluate(() => window.sent.length = 0);
    await page.click("#restore .primary");
    await see(page, asks, "Its own filter rules are erased first.");
    await page.click(asks + " button:text-is('Cancel')");
    assert.deepEqual(await writes(page), []);
    await page.click("#restore .primary");
    await page.click("#approve");
    await see(page, "#notice", "Restored.");
    // The radio settings go last.
    assert.deepEqual((await writes(page)).slice(-3), [12, 61, 11]);
    await connected(page);
    await reads(page, "#node", "Basecamp");
    // A new file has the same settings.
    await toBackup(page);
    const again = JSON.parse((await saved(page)).source).settings;
    for (const {channels, contacts} of [again, settings]) {
      channels.sort((a, b) => a.secret < b.secret ? -1 : 1);
      contacts.sort((a, b) => a.key < b.key ? -1 : 1);
    }
    assert.deepEqual(again, settings);
    // Then there is nothing to change.
    await load(page, JSON.stringify({...file, settings}));
    await see(page, "#backup output", "Check the file.");
    assert.equal(await page.locator("#restoreParts input:checked").count(), 0);
    assert.equal(await page.locator("#restoreParts input:disabled").count(), 7);
    await page.click("#restore .primary");
    await see(page, "#backup output", "Choose what to restore.");
  },

  async "a restore goes on after what the radio refuses"(page) {
    await enter(page);
    await toBackup(page);
    const {settings, ...file} = JSON.parse((await saved(page)).source);
    const crew = n => ({name:"Crew " + n, secret:String(n).repeat(32)});
    await load(page, JSON.stringify({...file, web_password:"hunter22", settings:{name:"Basecamp", channels:[crew(1), {name:"x".repeat(40), secret}, crew(2), crew(3)],
      radio:{...settings.radio, freq:200, power:12}}}));
    await see(page, "#restoreNotes", "This file also holds passwords or other keys. They are left out.");
    assert.match(await page.textContent("label:has(#restore-channels) small"), /^4 new, 0 already on this radio\. There is room for 2\.$/);
    await page.click("#restore .primary");
    await page.click("#approve");
    await see(page, "#notice", "Restored, except for:");
    const text = await page.textContent("#notice");
    assert(text.includes("Channels (2): Text exceeds 31 UTF-8 bytes. All slots are full. Remove a channel first."), text);
    assert(text.includes("Radio Settings: Invalid setting"), text);
    assert(!text.includes("hunter22"));
    await connected(page);
    await reads(page, "#node", "Basecamp");
    await view(page, "channels");
    await see(page, "#channels", "Crew 2");
  },

  async "files that cannot be used"(page) {
    await enter(page);
    await toBackup(page);
    for (const [source, message] of [
      ["{", "This file is damaged, or it was not saved by this page."],
      ['{"type":"dmc-filter-template"}', "This file is damaged, or it was not saved by this page."],
      ['{"format":"dmc-companion-config","version":9,"settings":{}}', "This file was saved by a newer version of this page."],
      [" ".repeat((1 << 20) + 1), "This file is larger than 1 MB."]
    ]) {
      await load(page, source);
      await see(page, "#backup output", message);
      assert.equal(await page.isVisible("#restore"), false);
    }
  },

  async "another identity from a file"(page) {
    const logged = [];
    page.on("console", message => logged.push(message.text()));
    await enter(page);
    await chat(page, "River");
    await page.fill("#body", "From the old node");
    await page.press("#body", "Enter");
    await bubble(page, "From the old node").waitFor();
    // Adverts keep coming in, so the radio does not store the new contact in time.
    await radio({store_delay:600});
    await toBackup(page);
    const file = JSON.parse((await saved(page)).source), fresh = "5a".repeat(32);
    file.settings = {contacts:[{key:fresh, name:"Hilltop", type:2, flags:0, lat:0, lon:0, advert:5}], radio:{...file.settings.radio, power:9}};
    file.identity = {name:"Old faithful", publicKey:publicOf(secretKey), privateKey:secretKey};
    await load(page, JSON.stringify(file));
    await see(page, "#restoreKeys", publicOf(secretKey));
    assert.deepEqual(await page.locator("#restoreKeys dd").allTextContents(), ["Trailhead \u00b7 " + own, "Old faithful \u00b7 " + publicOf(secretKey)]);
    assert.equal(await page.isChecked("#restorePrivate"), false);
    await page.check("#restorePrivate");
    await page.evaluate(() => window.sent.length = 0);
    await page.click("#restore .primary");
    await page.click("#approve");
    await see(page, asks, "Its present identity is lost unless you saved it first.");
    await page.click(asks + " button:text-is('Cancel')");
    assert.deepEqual(await writes(page), []);

    await page.click("#restore .primary");
    await page.click("#approve");
    await see(page, asks, "Old faithful");
    const start = Date.now();
    await page.click("#approve");
    await page.waitForFunction(() => window.sent.some(data => data[0] === 24));
    assert(Date.now() - start >= 6000, "time to store the contacts");
    await see(page, "#notice", "This radio is now \u201cOld faithful\u201d.");
    // The contact that was lost goes back in after the key, and the radio settings last.
    assert.deepEqual(await writes(page), [9, 24, 9, 12, 61, 11]);
    await connected(page);
    await nowhere(page, secretKey, logged);
    await view(page, "device");
    assert.equal(await page.inputValue("#key"), publicOf(secretKey));
    await view(page, "contacts");
    await see(page, "#contactsList, #contacts", "Hilltop");
    // The messages of the old node are not those of the new one.
    await view(page, "chats");
    await chat(page, "River");
    assert.equal(await bubble(page, "From the old node").count(), 0);
  },

  async "a connection that ends before the key goes out"(page) {
    await enter(page);
    await toBackup(page);
    const file = JSON.parse((await saved(page)).source);
    await load(page, JSON.stringify({...file, settings:{name:"Basecamp"}, identity:{name:"Other", publicKey:publicOf(secretKey), privateKey:secretKey}}));
    await see(page, "#restoreKeys", "Other");
    await page.check("#restorePrivate");
    await page.click("#restore .primary");
    await page.click("#approve");
    await see(page, asks, "Other");
    await page.click("#approve");
    await see(page, "#backup output", "Waiting until the radio has stored its contacts\u2026");
    await radio({close:1001});
    await see(page, "#notice", "The connection ended while saving. Check the settings.");
    await connected(page);
    await see(page, "#node", "Basecamp");
    await toBackup(page);
    assert.equal(await page.isVisible("#restore"), false);
    assert.equal(await page.inputValue("#key"), own);
    assert(!(await writes(page)).includes(24));
    await nowhere(page, secretKey, []);
  },

  async "an identity that is the same or that the radio refuses"(page) {
    await shorten(page, 6000, 50);
    await enter(page);
    await toBackup(page);
    const file = JSON.parse((await saved(page)).source), identity = {name:"Other", publicKey:publicOf(secretKey), privateKey:secretKey};
    const only = more => JSON.stringify({...file, settings:{name:file.settings.name}, ...more});
    await load(page, only({identity:{...identity, publicKey:own}}));
    await see(page, "#restoreNotes", "The file has the private key that this radio already uses.");
    assert.equal(await page.isVisible("#restoreIdentity"), false);
    for (const privateKey of ["00".repeat(64), "c5".repeat(63), "zz".repeat(64)]) {
      await load(page, only({identity:{...identity, privateKey}}));
      await see(page, "#restoreNotes", "The private key in this file is not right. It is left out.");
      assert.equal(await page.isVisible("#restoreIdentity"), false);
    }
    for (const [keys, message] of [["off", "This firmware does not take another private key."],
      ["invalid", "The radio does not accept this private key."],
      ["full", "The radio could not store the private key and keeps the one it has."]]) {
      await radio({keys});
      await load(page, only({identity, settings:{name:"Base " + keys}}));
      await see(page, "#restoreKeys", publicOf(secretKey));
      await page.check("#restorePrivate");
      await page.click("#restore .primary");
      await page.click("#approve");
      await see(page, asks, "Other");
      await page.click("#approve");
      // The rest is done all the same.
      await see(page, "#notice", "Restored, except for: Private key: " + message);
      await connected(page);
      await see(page, "#node", "Base " + keys);
      await toBackup(page);
    }
    await nowhere(page, secretKey, []);
  },

  async "the screen, the buzzer and the GPS"(page) {
    await enter(page);
    // Not at the connection, only when Settings opens.
    const asked = async () => (await localLines(page)).filter(line => /^get (ui\.(?!show_clock)|adc)|^gps/.test(line));
    assert.deepEqual(await asked(), []);
    await view(page, "device");
    await page.locator("#battery").waitFor();
    assert.match(await page.textContent("#sections"), /Screen and Buzzer.*GPS.*Battery/);
    // The GPS has its own form now.
    assert.equal(await page.isVisible("#custom"), false);
    assert.equal(await page.inputValue("#screenOff"), "15");
    assert.equal(await page.isChecked("#buzzerOn"), true);
    assert.equal(await page.isChecked("#screenNames"), true);

    const changes = async (task, message, panel) => {
      const before = (await localLines(page)).length;
      await task();
      await page.click("#" + panel + " .primary");
      await see(page, "#" + panel + " output", message);
      return (await localLines(page)).slice(before).filter(line => /^set |^gps (on|off|\w+ \d)/.test(line));
    };
    // Only what changed goes to the radio.
    assert.deepEqual(await changes(async () => {
      await page.uncheck("#buzzerOn");
      await page.fill("#screenOff", "30");
      await page.selectOption("#lightTime", "-2");
      await page.selectOption("#screenGps", "once");
      await page.check("#paperBlank");
    }, "Saved.", "screen"), ["set buzzer off", "set ui.auto_off_delay 30", "set ui.gps_action once", "set ui.backlight_delay -2", "set ui.auto_off_blank 1"]);
    assert.equal(await page.inputValue("#lightTime"), "-2");
    assert.deepEqual(await changes(async () => {}, "Saved.", "screen"), []);

    assert.deepEqual(await page.locator("#gpsState dd").allTextContents(), ["Waiting for the next time", "47.500000, -122.250000", "7", "3m"]);
    // A new period turns the GPS on, so off goes after it.
    assert.deepEqual(await changes(async () => {
      await page.uncheck("#gpsOn");
      await page.fill("#gpsPeriod", "600");
      await page.fill("#gpsLimit", "300");
    }, "GPS saved.", "gps"), ["gps firstfix 300", "gps period 600", "gps off"]);
    assert.deepEqual(await page.locator("#gpsState dd").allTextContents(), ["Off"]);
    assert.deepEqual([await page.isChecked("#gpsOn"), await page.inputValue("#gpsPeriod"), await page.inputValue("#gpsLimit")], [false, "600", "300"]);
    await page.click("#gpsOnce");
    await see(page, "#gps output", "The GPS looks for the position. Refresh to see it.");
    await page.click("#gpsRefresh");
    // Still there on the next visit.
    await page.reload();
    await connected(page);
    await view(page, "device");
    await page.locator("#battery").waitFor();
    assert.equal(await page.inputValue("#screenOff"), "30");
    assert.equal(await page.inputValue("#lightTime"), "-2");
    assert.equal(await page.isChecked("#paperBlank"), true);
  },

  async "calibrate the battery"(page) {
    await enter(page);
    await view(page, "device");
    await page.locator("#battery").waitFor();
    assert.deepEqual(await page.locator("#batteryState dd").allTextContents(), ["3.91 V", "1.500"]);
    await page.fill("#batteryVolts", "4.1");
    await page.click("#battery .primary");
    await see(page, "#battery output", "Calibrated. The radio now measures 4.10 V.");
    assert.deepEqual(await page.locator("#batteryState dd").allTextContents(), ["4.10 V", "1.573"]);
    await page.fill("#batteryVolts", "12");
    await page.click("#battery .primary");
    await see(page, "#battery output", "That is too far from the 4.10 V that the radio measures. Check the voltage.");
    await page.click("#batteryReset");
    await see(page, "#battery output", "Back to the value of the board.");
    assert.deepEqual(await page.locator("#batteryState dd").allTextContents(), ["3.91 V", "1.500"]);
  },

  async "a board without these parts"(page) {
    await freshRadio(page);
    await radio({bare:true});
    await login(page);
    await view(page, "device");
    await page.waitForFunction(() => window.sent.some(data => String.fromCharCode(...data.slice(1)) === "get adc.multiplier"));
    await page.locator("#custom").waitFor();
    for (const id of ["screen", "gps", "battery"]) assert.equal(await page.isVisible("#" + id), false, id);
    assert.doesNotMatch(await page.textContent("#sections"), /Buzzer|GPS|Battery/);
    // Then the GPS stays where it was.
    await page.locator("#variables input").first().fill("0");
    await page.click("#custom .primary");
    await see(page, "#custom output", "Variables saved.");
  },

  async "the dialogs fit a phone"(page) {
    await enter(page);
    await page.setViewportSize({width:375, height:700});
    const fits = async what => assert(await page.evaluate(() => [document.documentElement, ...document.querySelectorAll("dialog[open], .listing")]
      .every(el => el.scrollWidth <= el.clientWidth)), what);
    await view(page, "contacts");
    await fits("contacts");
    await page.click("#shareSelf");
    const {width} = await page.locator(".qr").boundingBox();
    assert(width > 280, "large enough to scan: " + width);
    await fits("share");
    await page.click("#shareView .close");
    await paste(page, "#pasteContact", contactLink({name:"W".repeat(31), key:"5a".repeat(32), type:1}));
    await fits("paste");
    await page.click("#linkForm .close");
    await view(page, "channels");
    await fits("channels");
    await view(page, "device");
    await page.locator("#battery").waitFor();
    await page.setInputFiles("#restoreFile", {name:"x.json", mimeType:"application/json", buffer:Buffer.from(JSON.stringify({format:"dmc-companion-config", version:1,
      settings:{name:"W".repeat(31)}, identity:{name:"W".repeat(31), publicKey:"5a".repeat(32), privateKey:secretKey}}))});
    await page.locator("#restoreIdentity").waitFor();
    await fits("settings");
  }
};

runCases(cases);
