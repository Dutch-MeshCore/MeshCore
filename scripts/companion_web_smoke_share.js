"use strict";

// Links and QR codes, the file with the configuration, and the settings of the board. Needs its own mock, so that it
// can run beside the other browser tests:
//   python scripts/companion_web_mock.py --port 8089 --ws-port 8774 --interval 1000
process.env.MOCK_URL ??= "http://127.0.0.1:8089";
const {
  assert, login, connected, chat, freshRadio, runCases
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
  }
};

runCases(cases);
