"use strict";

// What a chat can do: a region and path hash size of its own, muted chats, blocked senders, search, quick messages,
// positions, and the temporary radio. Needs its own mock, so that it can run beside the other browser tests:
//   python scripts/companion_web_mock.py --port 8088 --ws-port 8773 --interval 1000
process.env.MOCK_URL ??= "http://127.0.0.1:8088";
const {
  assert, url, login, connected, localLines, radio, until, chat, bubble, shorten, freshRadio, runCases
} = require("./companion_web_smoke_common.js");
globalThis.T = require("../webui/companion/text.js");
const {regionKey} = require("../webui/companion/protocol.js");

const enter = async page => {
  await freshRadio(page);
  await login(page);
};
const time = () => Math.floor(Date.now() / 1000);
const say = async (page, text) => {
  await page.fill("#body", text);
  await page.press("#body", "Enter");
  await bubble(page, text).getByText(/Sent|Confirmed/).first().waitFor();
};
// What the radio sent: text, region key and bytes per hop.
const onAir = async (...texts) => {
  const response = await fetch(url + "/mock", {method:"POST", body:"{}"});
  return (await response.json()).sent.filter(row => texts.includes(row.text)).map(({region, bytes}) => [region, bytes]);
};
const choose = async (page, {region, name, size, muted}) => {
  await page.click("#chatOptions");
  if (region) await page.selectOption("#chatRegion", region);
  if (name !== undefined) await page.fill("#chatRegionName", name);
  if (size) await page.selectOption("#chatSize", size);
  if (muted !== undefined) await page.setChecked("#chatMuted", muted);
  await page.click("#chatForm .primary");
};
const applyRegion = async (page, name) => {
  await page.click("[data-view=device]");
  await page.selectOption("#scopeMode", "custom");
  await page.fill("#sessionRegion, #sessionKey", name);
  await page.click("#override .primary");
  await page.locator("#override output").getByText("Region applied until this connection ends.", {exact:true}).waitFor();
  await page.click("[data-view=chats]");
};
// Follows the settings of the connection over all frames of the page. Every message must find those of its chat.
const states = page => page.evaluate(() => {
  let region = "", size = 255;
  const rows = [];
  for (const data of window.sent) {
    const rest = data.slice(2);
    if (data[0] === 54) region = data[1] ? "none" : rest.map(b => b.toString(16).padStart(2, "0")).join("");
    if (data[0] === 61 && data[1] === 1) size = data[2];
    if (data[0] === 2 || data[0] === 3) rows.push([new TextDecoder().decode(Uint8Array.from(data.slice(data[0] === 2 ? 13 : 7))), region, size]);
  }
  return {rows, region, size};
});

// A channel message as the radio reports it: the packet, and then the text.
const {createCipheriv, createHash, createHmac} = require("node:crypto");
const hear = async (region, text) => {
  const secret = createHash("sha256").update("#ridge").digest().subarray(0, 16), at = Buffer.alloc(5);
  at.writeUInt32LE(time());
  const plain = Buffer.concat([at, Buffer.from(text)]), aes = createCipheriv("aes-128-ecb", secret, null).setAutoPadding(false);
  const data = aes.update(Buffer.concat([plain, Buffer.alloc(-plain.length & 15)]));
  const mac = createHmac("sha256", Buffer.concat([secret, Buffer.alloc(16)])).update(data).digest().subarray(0, 2);
  const payload = Buffer.concat([createHash("sha256").update(secret).digest().subarray(0, 1), mac, data]);
  const code = region && createHmac("sha256", Buffer.from(regionKey(region), "hex")).update(Buffer.concat([Buffer.of(5), payload])).digest().subarray(0, 2);
  const frame = Buffer.concat([Buffer.of(0x88, 20, 0xa6, region ? 0x14 : 0x15), ...(code ? [code, Buffer.alloc(2)] : []), Buffer.of(1, 2), payload]);
  await radio({push:frame.toString("hex"), messages:[{from:2, text, time:at.readUInt32LE(0)}]});
};

const names = page => page.locator("#threads strong").allTextContents();

const cases = {
  async "a chat with a region and path hash size of its own"(page) {
    await enter(page);
    await chat(page, "#ridge");
    await choose(page, {region:"custom", name:"nl-ut", size:"1"});
    await page.locator("#route").getByText(/ · nl-ut · 2 bytes$/).waitFor();
    await say(page, "In Utrecht");
    await chat(page, "Public");
    assert.doesNotMatch(await page.textContent("#route"), /bytes/);
    await say(page, "To everybody");
    assert.deepEqual(await onAir("In Utrecht", "To everybody"), [[regionKey("nl-ut"), 2], ["", 1]]);

    // The region that this page uses comes back after a message, not the one of the radio.
    await applyRegion(page, "nl-nh");
    await say(page, "In Holland");
    await chat(page, "#ridge");
    await say(page, "Utrecht again");
    await page.click("#chatOptions");
    assert.equal(await page.textContent("#chatRegion option"), "As the radio · nl-nh");
    await page.click("#chatForm .close");
    await choose(page, {region:"none", size:"radio"});
    await page.locator("#route").getByText(/ · no region$/).waitFor();
    await say(page, "Without");
    await chat(page, "Public");
    await say(page, "Holland again");
    assert.deepEqual(await onAir("In Holland", "Utrecht again", "Without", "Holland again"),
      [[regionKey("nl-nh"), 1], [regionKey("nl-ut"), 2], ["", 1], [regionKey("nl-nh"), 1]]);
    const {region, size} = await states(page);
    assert.deepEqual([region, size], [regionKey("nl-nh"), 255]);

    await page.reload();
    await connected(page);
    await chat(page, "#ridge");
    // This radio has no region either, so nothing differs now.
    assert.doesNotMatch(await page.textContent("#route"), /region/);
    await page.click("#chatOptions");
    assert.equal(await page.inputValue("#chatRegion"), "none");
    await page.click("#chatForm .close");
    // Never the key of a channel.
    const {createHash} = require("node:crypto");
    const secret = createHash("sha256").update("#ridge").digest("hex").slice(0, 32);
    assert(!(await page.evaluate(() => JSON.stringify(localStorage))).includes(secret));
    await choose(page, {region:"radio"});
    assert.equal(await page.evaluate(() => localStorage.getItem("chatSettings")), "{}");
  },

  async "what a chat can not have"(page) {
    await enter(page);
    await chat(page, "#ridge");
    await choose(page, {region:"custom", name:"$club"});
    await page.locator("#chatError").getByText(/^(A region that starts|Regions that start) with \$/).waitFor();
    await page.fill("#chatRegionName", "");
    await page.click("#chatForm .primary");
    await page.locator("#chatError").getByText("Enter a region.", {exact:true}).waitFor();
    await page.click("#chatForm .close");
    assert(await page.isHidden("#chatSettings"));
    await say(page, "Plain");
    assert.deepEqual(await onAir("Plain"), [["", 1]]);
  },

  async "messages, retries and settings do not mix"(page) {
    await enter(page);
    await radio({confirms:[false, false, false, true], estimate:100});
    await chat(page, "River");
    await choose(page, {region:"custom", name:"nl-ge", size:"2"});
    await chat(page, "#ridge");
    await choose(page, {region:"none", size:"1"});
    await chat(page, "River");
    await page.fill("#body", "Try and try");
    await page.press("#body", "Enter");
    await chat(page, "#ridge");
    for (let i = 0; i < 12; i++) {
      await page.fill("#body", "Ridge " + i);
      await page.press("#body", "Enter");
      if (i === 5) await applyRegion(page, "nl-fr");
      await page.waitForTimeout(150);
    }
    await chat(page, "River");
    // Another choice counts for the next message, not for the tries of this one.
    await choose(page, {region:"custom", name:"nl-ze"});
    await bubble(page, "Try and try").getByText(/Confirmed · try 4/).waitFor();
    const {rows, region, size} = await states(page);
    assert.equal(rows.length, 16);
    for (const row of rows) assert.deepEqual(row.slice(1), row[0].startsWith("Ridge") ? ["none", 1] : [regionKey("nl-ge"), 2], row[0]);
    assert.deepEqual([region, size], [regionKey("nl-fr"), 255]);
  },

  async "a region that does not go back ends the connection"(page) {
    await freshRadio(page);
    await page.addInitScript(() => window.rewrite = data => {
      const last = window.sent.at(-1);
      if (window.refuse && last[0] === 54 && last.length === 2) return Uint8Array.of(1, 4);
    });
    await login(page);
    await chat(page, "#ridge");
    await choose(page, {region:"custom", name:"nl-ut"});
    await page.evaluate(() => window.refuse = true);
    await page.fill("#body", "Stuck");
    await page.press("#body", "Enter");
    await until(() => page.evaluate(() => window.sockets[0].readyState > 1), "the connection ends");
    await page.evaluate(() => window.refuse = false);
    await until(() => page.evaluate(() => window.sockets.length === 2), "a new connection");
    await connected(page);
    // The message went out, once.
    await chat(page, "#ridge");
    await bubble(page, "Stuck").getByText(/· Sent/).waitFor();
    assert.equal((await onAir("Stuck")).length, 1);
    await chat(page, "Public");
    await say(page, "Free");
    assert.deepEqual((await onAir("Free")), [["", 1]]);
    // The new connection starts with the region of the radio.
    const {rows} = await states(page);
    assert.deepEqual(rows.at(-1), ["Free", "", 255]);
    assert(await page.evaluate(() => {
      const from = window.sent.map(data => data[0]).lastIndexOf(22);
      return window.sent.slice(from).some(data => data.join() === "54,0");
    }));
  },

  async "firmware without a path hash size per connection"(page) {
    await freshRadio(page);
    await page.addInitScript(() => window.rewrite = data => {
      const last = window.sent.at(-1);
      if (last[0] === 61 && last[1] === 1) return Uint8Array.of(1, 1);
    });
    await login(page);
    await chat(page, "#ridge");
    await page.click("#chatOptions");
    assert(await page.isHidden("#chatSize"));
    assert(await page.isVisible("#chatRegion"));
  },

  async "a muted chat does not count"(page) {
    await enter(page);
    await until(async () => await page.textContent("#unread") === "4", "the queued messages");
    await chat(page, "Public");
    await choose(page, {muted:true});
    await chat(page, "River");
    await until(async () => await page.textContent("#unread") === "2", "two chats were read");
    await radio({messages:[{from:0, text:"River: psst", time:time()}]});
    const row = page.locator("#threads button").filter({hasText:"psst"});
    await row.waitFor();
    assert.equal(await page.textContent("#unread"), "2");
    assert.equal(await row.locator(".count").count(), 0);
    await row.getByText("Muted", {exact:true}).waitFor({state:"attached"});
    await chat(page, "Public");
    await page.locator("#log .new").waitFor();
  },

  async "the region of a message"(page) {
    await enter(page);
    await chat(page, "#ridge");
    await hear("nl-ut", "Rob: from Utrecht");
    await hear("be", "Rob: from Belgium");
    await hear("", "Rob: from anywhere");
    await bubble(page, "from Utrecht").getByText("nl-ut", {exact:true}).waitFor();
    await bubble(page, "from anywhere").waitFor();
    assert.equal(await page.locator("#log .region").count(), 1);
    // The page knows this region once a chat has it.
    await choose(page, {region:"custom", name:"be"});
    await hear("be", "Rob: Belgium again");
    await bubble(page, "Belgium again").getByText("be", {exact:true}).waitFor();
    await say(page, "Hello Belgium");
    await bubble(page, "Hello Belgium").getByText("be", {exact:true}).waitFor();
    await page.reload();
    await connected(page);
    await chat(page, "#ridge");
    await bubble(page, "from Utrecht").getByText("nl-ut", {exact:true}).waitFor();
  },

  async "stop the tries of a direct message"(page) {
    await enter(page);
    await radio({confirms:Array(8).fill(false), estimate:300});
    await chat(page, "River");
    await page.fill("#body", "Hello?");
    await page.press("#body", "Enter");
    await bubble(page, "Hello?").getByText(/try 2/).waitFor();
    await bubble(page, "Hello?").getByText("Stop trying", {exact:true}).click();
    const tries = () => page.evaluate(() => window.sent.filter(data => data[0] === 2).length);
    const before = await tries();
    assert.equal(await bubble(page, "Hello?").getByText("Stop trying").count(), 0);
    await bubble(page, "Hello?").getByText(/no confirmation/).waitFor();
    await page.waitForTimeout(2500);
    assert.equal(await tries(), before);
    await radio({confirms:[]});
  },

  async "delete a message from this browser"(page) {
    await enter(page);
    await radio({confirms:Array(8).fill(false), estimate:300});
    await chat(page, "River");
    const remove = async text => {
      await bubble(page, text).locator(".more").click();
      await page.locator("#messageText").getByText(text).waitFor();
      await page.click("#deleteMessage");
      await bubble(page, text).waitFor({state:"detached"});
    };
    await page.fill("#body", "A mistake");
    await page.press("#body", "Enter");
    await bubble(page, "A mistake").getByText(/· Sent/).waitFor();
    await remove("A mistake");
    // Nothing of it goes out any more.
    const tries = () => page.evaluate(() => window.sent.filter(data => data[0] === 2).length);
    const before = await tries();
    await page.waitForTimeout(2500);
    assert.equal(await tries(), before);
    await remove("Are you at the trailhead?");
    await radio({confirms:[]});

    await page.reload();
    await connected(page);
    await chat(page, "River");
    assert.equal(await bubble(page, "A mistake").count(), 0);
    assert.equal(await bubble(page, "trailhead").count(), 0);
  },

  async "the sections of the chat list"(page) {
    await enter(page);
    const heads = () => page.locator("#threads .fold").evaluateAll(rows => rows.map(row => [...row.querySelectorAll("span")].map(el => el.textContent).join(" ")));
    assert.deepEqual(await heads(), ["Favorites 1", "Channels 2", "Direct messages 1", "Contacts without messages 2"]);
    assert.deepEqual(await names(page), ["Camp", "#ridge", "Public", "River"]);
    const heading = id => page.locator('#threads [data-section="' + id + '"]');
    assert.equal(await heading("silent").getAttribute("aria-expanded"), "false");
    await heading("silent").click();
    assert.deepEqual((await names(page)).slice(-2), ["Summit", "Weather Station"]);
    // Closed, a heading has the number of new messages. The keyboard stays on it.
    await heading("channels").focus();
    await page.keyboard.press("Enter");
    assert.equal(await heading("channels").evaluate(el => el === document.activeElement), true);
    assert.deepEqual(await names(page), ["Camp", "River", "Summit", "Weather Station"]);
    assert.equal(await heading("channels").locator(".count").textContent(), "2");
    // A repeater and a stranger that write.
    await radio({messages:[{from:"02".repeat(6), text:"Summit here", time:time()}, {from:"ee".repeat(6), text:"Who am I", time:time()}]});
    await heading("unknown").waitFor();
    assert.deepEqual(await heads(), ["Favorites 1", "Channels 2 2", "Direct messages 1", "Repeaters and sensors 1", "Unknown senders 1",
      "Contacts without messages 1"]);
    // The search looks in closed sections too, and changes nothing.
    await page.fill("#filter", "ridge");
    assert.deepEqual(await names(page), ["#ridge"]);
    await chat(page, "#ridge");
    await page.fill("#filter", "");
    // The open chat stays, also in a closed section.
    assert.deepEqual((await names(page)).slice(0, 3), ["Camp", "#ridge", "River"]);
    await page.reload();
    await connected(page);
    await heading("unknown").waitFor();
    assert.equal(await heading("channels").getAttribute("aria-expanded"), "false");
    assert.equal(await heading("silent").getAttribute("aria-expanded"), "true");
    assert.deepEqual(await names(page), ["Camp", "River", "Summit", "Unknown eeeeeeeeeeee", "Weather Station"]);
    await page.fill("#filter", "nobody");
    await page.locator("#threads").getByText("Nothing found. Try a shorter text.", {exact:true}).waitFor();
  },

  async "a favorite channel"(page) {
    await enter(page);
    await chat(page, "#ridge");
    await page.click("#chatActions .favorite");
    assert.equal(await page.getAttribute("#chatActions .favorite", "aria-pressed"), "true");
    assert.deepEqual((await names(page)).slice(0, 3), ["#ridge", "Camp", "Public"]);
    await page.reload();
    await connected(page);
    await until(async () => (await names(page)).slice(0, 2).includes("#ridge"), "the favorite after a reload");
    await chat(page, "#ridge");
    await page.click("#chatActions .favorite");
    assert.equal((await names(page))[0], "Camp");
  },

  async "the order of the chats, and unread only"(page) {
    await enter(page);
    await radio({messages:[{from:0, text:"River: one", time:time()}, {from:2, text:"River: two", time:time()}]});
    await until(async () => (await names(page))[1] === "#ridge", "the newest first");
    await chat(page, "#ridge");
    await radio({messages:[{from:2, text:"River: three", time:time()}]});
    await bubble(page, "three").waitFor();
    assert.deepEqual((await names(page)).slice(1, 3), ["#ridge", "Public"]);
    await page.selectOption("#chatSort", "unread");
    assert.deepEqual((await names(page)).slice(1, 3), ["Public", "#ridge"]);
    await page.selectOption("#chatSort", "newest");
    assert.deepEqual((await names(page)).slice(1, 3), ["#ridge", "Public"]);
    await radio({messages:[{from:0, text:"River: four", time:time()}]});
    await until(async () => (await names(page))[1] === "Public", "the newest first again");
    await page.selectOption("#chatSort", "name");
    assert.deepEqual((await names(page)).slice(1, 3), ["#ridge", "Public"]);
    await page.reload();
    await connected(page);
    assert.equal(await page.inputValue("#chatSort"), "name");

    // The chat that is open stays, also when nothing in it is new any more.
    await page.click("#unreadOnly");
    assert.equal(await page.getAttribute("#unreadOnly", "aria-pressed"), "true");
    const unread = await names(page);
    assert(unread.includes("Public") && !unread.includes("Summit") && !unread.includes("#ridge"), unread.join());
    await chat(page, "Public");
    assert((await names(page)).includes("Public"));
    await page.click("#unreadOnly");
    assert((await names(page)).includes("#ridge"));
  },

  async "350 contacts"(page) {
    await freshRadio(page);
    await radio({contacts:350});
    await login(page);
    const silent = page.locator('#threads [data-section="silent"]');
    await until(async () => /352/.test(await silent.textContent()), "all contacts");
    await silent.click();
    await page.locator("#threads strong").getByText("Person 349", {exact:true}).waitFor();
    // Somewhere in the middle, with the keyboard on a row.
    const place = () => page.evaluate(() => {
      const row = document.activeElement;
      return [row.querySelector("strong")?.textContent, Math.round(row.getBoundingClientRect().top)];
    });
    await page.locator("#threads > button").filter({hasText:"Person 200"}).focus();
    const before = await place();
    assert.equal(before[0], "Person 200");
    await page.evaluate(() => window.marked = document.querySelectorAll("#threads > button")[100]);
    // A chat above this place gets its first message: a new section, and every row moves down.
    await radio({messages:[{from:"02".repeat(6), text:"Summit here", time:time()}]});
    await page.locator('#threads [data-section="nodes"]').waitFor();
    assert.deepEqual(await place(), before);
    assert(await page.evaluate(() => window.marked.isConnected), "rows that did not change are kept");
    // Also with a contact that moves away from just above it.
    await radio({messages:[{from:"400064" + "09".repeat(3), text:"Hello from 100", time:time()}]});
    await page.locator("#threads small").getByText("Hello from 100").waitFor();
    assert.deepEqual(await place(), before);
    // The top stays the top.
    await page.evaluate(() => document.querySelector("#threads").scrollTop = 0);
    await radio({messages:[{from:"400065" + "09".repeat(3), text:"Hello from 101", time:time()}]});
    await page.locator("#threads small").getByText("Hello from 101").waitFor();
    assert.equal(await page.evaluate(() => document.querySelector("#threads").scrollTop), 0);
    const ms = await page.evaluate(() => {
      const filter = document.querySelector("#filter"), start = performance.now();
      for (let i = 0; i < 20; i++) {
        filter.value = i % 2 ? "" : "person";
        filter.oninput();
      }
      return (performance.now() - start) / 20;
    });
    assert(ms < 100, "one update takes " + ms + " ms");
  },

  async "remove the chat of an unknown sender"(page) {
    await enter(page);
    await radio({messages:[{from:"ee".repeat(6), text:"Who am I", time:time()}]});
    await chat(page, "Unknown eeeeeeeeeeee");
    await page.click("#removeChat");
    await page.click("#removeChatView [value=cancel]");
    await bubble(page, "Who am I").waitFor();
    await page.click("#removeChat");
    await page.click("#removeChatView .danger");
    await until(async () => !(await names(page)).join().includes("Unknown"), "the chat is gone");
    assert.equal(await page.locator("#log .message").count(), 0);
    await page.reload();
    await connected(page);
    assert(!(await names(page)).join().includes("Unknown"));
    // Known chats do not have it.
    await chat(page, "River");
    assert.equal(await page.locator("#removeChat").count(), 0);
  },

  async "search in the messages of all chats"(page) {
    await enter(page);
    await radio({messages:[...Array.from({length:30}, (_, i) => ({from:2, text:"River: line " + i, time:time()})),
      {from:0, text:"River: the summit is clear today", time:time()}]});
    await until(async () => /30|31/.test(await page.locator("#threads button").filter({hasText:"#ridge"}).locator(".count").textContent()), "all messages");
    const hits = page.locator("#threads .hit");
    await page.fill("#filter", "l");
    assert.equal(await hits.count(), 0);
    await page.fill("#filter", "SUMMIT is");
    assert.equal(await hits.count(), 1);
    assert.equal(await hits.locator("b").textContent(), "Public");
    assert.equal(await hits.locator("mark").textContent(), "summit is");
    // A result opens the chat at the message, with it in view.
    await page.fill("#filter", "line 3");
    await hits.first().click();
    assert.equal(await page.textContent("#title"), "#ridge");
    const found = page.locator("#log .message.found");
    assert.match(await found.textContent(), /line 3/);
    const inView = () => found.evaluate(el => {
      const box = el.getBoundingClientRect(), log = document.querySelector("#log").getBoundingClientRect();
      return box.top >= log.top && box.bottom <= log.bottom;
    });
    assert(await inView());
    await radio({messages:[{from:2, text:"River: one more", time:time()}]});
    await bubble(page, "one more").waitFor();
    assert(await inView(), "it stays in view when a message arrives");
    assert.equal(await page.inputValue("#filter"), "line 3");
    await page.fill("#filter", "");
    await chat(page, "Public");
    assert.equal(await found.count(), 0);

    // Also in an archived thread.
    await page.click("[data-view=channels]");
    await page.locator("#groups .entry").filter({hasText:"#ridge"}).locator("button.link").click();
    await page.click("#removeGroup");
    await page.click("#removeChannel .danger");
    await page.locator("#archived .entry").waitFor();
    await page.click("[data-view=chats]");
    await page.fill("#filter", "line 12");
    await hits.click();
    await page.locator("#channelInfo .transcript .found").getByText("River: line 12").waitFor();
  },

  async "block a sender"(page) {
    await enter(page);
    await radio({messages:[{from:0, text:"Pest: buy now", time:time()}, {from:0, text:"Rob: hello all", time:time()}, {from:2, text:"Pest: buy here", time:time()}]});
    await until(async () => await page.textContent("#unread") === "7", "all messages");
    await chat(page, "#ridge");
    await bubble(page, "buy here").locator(".more").click();
    assert.equal(await page.textContent("#blockSender"), "Block Pest");
    await page.click("#blockSender");
    await bubble(page, "buy here").waitFor({state:"detached"});
    await page.locator("#notice").getByText("Pest is blocked in this browser.", {exact:true}).waitFor();
    // Not in the list, not counted and not found.
    const row = name => page.locator("#threads > button").filter({hasText:name});
    assert.match(await row("#ridge").textContent(), /Clear above the pass/);
    assert.equal(await row("Public").locator(".count").textContent(), "2");
    await page.fill("#filter", "buy");
    await page.locator("#threads").getByText("Nothing found. Try a shorter text.", {exact:true}).waitFor();
    await page.fill("#filter", "");
    await radio({messages:[{from:0, text:"Pest: buy again", time:time()}, {from:0, text:"Rob: anybody?", time:time()}]});
    await until(async () => await row("Public").locator(".count").textContent() === "3", "only the message of Rob counts");
    await page.reload();
    await connected(page);
    await chat(page, "Public");
    await bubble(page, "anybody?").waitFor();
    assert.equal(await bubble(page, "buy").count(), 0);
    // How many, and back. Direct messages and people with a similar name stay.
    await page.locator("#route").getByText("2 hidden", {exact:true}).click();
    await page.locator("#blockedList").getByText("Pest", {exact:true}).waitFor();
    await page.locator("#blockedList button").click();
    await page.locator("#blockedNone").waitFor();
    await page.click("#blockedView .close");
    await bubble(page, "buy again").waitFor();
    assert.equal(await page.locator("#route").getByText(/hidden/).count(), 0);
    // The list is also under the settings of a channel, and a direct message has no sender to block.
    await page.click("#chatOptions");
    await page.locator("#chatBlocked").getByText("Blocked senders · 0", {exact:true}).click();
    await page.click("#blockedView .close");
    await chat(page, "River");
    await page.locator("#log .more").first().click();
    assert(await page.isHidden("#blockSender"));
  },

  async "quick messages"(page) {
    await enter(page);
    await chat(page, "#ridge");
    assert(await page.isHidden("#quick"));
    await page.click("#quickOpen");
    assert.equal(await page.locator("#quickTexts button").count(), 0);
    await page.click("#quickEdit");
    await page.fill("#quickLines", "On my way\n\nHome in 10 minutes\n");
    await page.click("#quickForm .primary");
    assert.deepEqual(await page.locator("#quickTexts button").allTextContents(), ["On my way", "Home in 10 minutes"]);
    // It goes where the cursor is, and is not sent.
    await page.fill("#body", "Hi all.");
    await page.click("#quickTexts button");
    assert.equal(await page.inputValue("#body"), "Hi all. On my way ");
    assert(await page.isHidden("#quick"));
    assert(await page.evaluate(() => document.activeElement.id === "body"));
    assert.equal(await page.locator("#log .mine").count(), 0);
    await page.press("#body", "Enter");
    await bubble(page, "Hi all. On my way").waitFor();
    await page.reload();
    await connected(page);
    await chat(page, "River");
    await page.click("#quickOpen");
    await page.keyboard.press("Tab");
    await page.keyboard.press("Tab");
    await page.keyboard.press("Escape");
    assert(await page.isHidden("#quick"));
    await page.click("#quickOpen");
    assert.equal(await page.locator("#quickTexts button").count(), 2);
    await page.click("#quickOpen");
    assert(await page.isHidden("#quick"));
  },

  async "positions in messages"(page) {
    await enter(page);
    await chat(page, "#ridge");
    await radio({messages:[{from:2, text:"River: @[Camp] meet at 47.6001, -122.3002 at 9.30, not 1.2,3.4", time:time()}]});
    const place = bubble(page, "meet at").locator(".place");
    assert.equal(await place.textContent(), "47.6001, -122.3002");
    await place.click();
    await page.locator("#mapInfo strong").getByText("47.6001, -122.3002", {exact:true}).waitFor();
    assert.match(await page.locator("#mapInfo small").textContent(), /^From a message · \d+ km /);
    await page.locator("#mapView text").getByText("47.6001, -122.3002").waitFor();
    await page.locator("#map .close").click();
    // Not on the map after that.
    await page.click("[data-view=contacts]");
    await page.click("#openMap");
    await page.locator("#mapView circle").first().waitFor();
    assert(!(await page.locator("#mapView text").allTextContents()).join().includes("47.6001"));
    await page.locator("#map .close").click();
    // Your own.
    await page.click("[data-view=chats]");
    await page.fill("#body", "Here:");
    await page.click("#quickOpen");
    await page.click("#myPosition");
    assert.equal(await page.inputValue("#body"), "Here: 47.50000,-122.25000 ");
    await page.press("#body", "Enter");
    await bubble(page, "Here:").locator(".place").waitFor();
    await page.click("[data-view=device]");
    await page.fill("#lat", "0");
    await page.fill("#lon", "0");
    await page.click("#identity .primary");
    await page.locator("#identity output").getByText(/saved/).waitFor();
    await page.click("[data-view=chats]");
    await page.click("#quickOpen");
    await page.click("#myPosition");
    await page.locator("#notice").getByText("This radio has no position. Set it in Settings.", {exact:true}).waitFor();
    assert.equal(await page.inputValue("#body"), "");
  },

  async "the dates in a chat"(page) {
    await enter(page);
    const ago = days => time() - days * 86400;
    await radio({messages:[[400, "long ago"], [8, "last week"], [3, "three days"], [1, "yesterday one"], [0, "today one"]].map(([days, text]) =>
      ({from:"07".repeat(6), text, time:ago(days)}))});
    await chat(page, "Unknown 070707070707");
    await bubble(page, "today one").waitFor();
    const written = await page.locator("#log .date:not(.new)").allTextContents();
    const names = await page.evaluate(times => times.map((t, i) => new Date(t * 1000).toLocaleDateString([],
      i < 2 ? {month:"short", day:"numeric", year:"numeric"} : {weekday:"long"})), [ago(400), ago(8), ago(3)]);
    assert.deepEqual(written, [...names, "Yesterday", "Today"]);
  },

  async "the rail beside a long chat"(page) {
    await page.setViewportSize({width:1280, height:800});
    await enter(page);
    const start = time() - 9 * 86400;
    await chat(page, "#ridge");
    assert(await page.isHidden("#rail"));
    await chat(page, "Public");
    await radio({messages:Array.from({length:50}, (_, i) => ({from:2, text:"Rob: row " + i, time:start + Math.floor(i / 5) * 86400}))});
    await until(async () => /5\d/.test(await page.locator("#threads > button").filter({hasText:"#ridge"}).locator(".count").textContent()), "all messages");
    await chat(page, "#ridge");
    const marks = page.locator("#rail button"), log = page.locator("#log");
    await page.locator("#rail").waitFor();
    // Ten days, today of the first message, and the line with what is new, one below the other.
    const labels = await marks.evaluateAll(all => all.map(el => el.getAttribute("aria-label")));
    assert.equal(labels.filter(label => label === "New").length, 1);
    assert.deepEqual(labels.slice(-3), [labels.at(-3), "Yesterday", "Today"]);
    assert.equal(await page.locator("#rail .fresh").count(), 1);
    // In one go in the page: marks that are drawn again in between measure 0.
    const tops = await page.evaluate(() => [...document.querySelectorAll("#rail button")].map(el => el.getBoundingClientRect().top));
    assert(tops.every((top, i) => !i || top - tops[i - 1] >= 9.5), tops.join());

    // A click goes to the day, with its date above it. That date stays in view.
    const top = () => page.evaluate(() => {
      const box = document.querySelector("#log").getBoundingClientRect(), el = document.elementFromPoint(box.left + box.width / 2, box.top + 20);
      return el.closest(".date")?.textContent;
    });
    const row = text => log.getByText(text, {exact:true}).evaluate(el =>
      el.closest(".message").getBoundingClientRect().top - document.querySelector("#log").getBoundingClientRect().top);
    const yesterday = marks.nth(labels.length - 2), fourth = labels.length - 5;
    await marks.nth(fourth).hover();
    await marks.nth(fourth).locator("span").waitFor();   // drawn again by a message, it is a frame later
    await marks.nth(fourth).click();
    assert.equal(await top(), labels[fourth]);
    assert.equal(await marks.nth(fourth).getAttribute("aria-current"), "true");
    assert(Math.abs(await row("row 25") - 48) < 4, "the first message of the day is under its date");
    await log.evaluate(el => el.scrollTop += 150);
    assert.equal(await top(), labels[fourth]);

    // The keyboard.
    await marks.nth(fourth).focus();
    await page.keyboard.press("ArrowUp");
    assert.equal(await page.evaluate(() => document.activeElement.getAttribute("aria-label")), labels[fourth - 1]);
    await page.keyboard.press("Enter");
    assert.equal(await top(), labels[fourth - 1]);
    // It keeps the focus when a message arrives.
    await radio({messages:[{from:2, text:"Rob: just now", time:time()}]});
    await bubble(page, "just now").waitFor();
    assert.equal(await page.evaluate(() => document.activeElement.getAttribute("aria-label")), labels[fourth - 1]);
    await page.keyboard.press("End");
    assert.equal(await page.evaluate(() => document.activeElement.getAttribute("aria-label")), "Today");
    assert.equal(await page.locator("#rail [tabindex='0']").count(), 1);
    await page.waitForTimeout(1700);
    assert(await page.evaluate(() => document.querySelector("#rail").classList.contains("still")));
    assert.equal(await yesterday.getAttribute("aria-label"), "Yesterday");

    // Not on a phone.
    await page.setViewportSize({width:375, height:700});
    await page.locator("#rail").waitFor({state:"hidden"});
  },

  async "a long history has a mark for each week or month"(page) {
    await page.setViewportSize({width:1280, height:500});
    await enter(page);
    const start = time() - 119 * 86400;
    for (let part = 0; part < 120; part += 30) {
      await radio({messages:Array.from({length:30}, (_, i) => ({from:2, text:"Rob: day " + (part + i), time:start + (part + i) * 86400}))});
    }
    await until(async () => /12\d/.test(await page.locator("#threads > button").filter({hasText:"#ridge"}).locator(".count").textContent()), "all messages");
    await chat(page, "#ridge");
    await page.locator("#rail").waitFor();
    const labels = await page.locator("#rail button").evaluateAll(all => all.map(el => el.getAttribute("aria-label")));
    assert(labels.length >= 5 && labels.length <= 22, labels.length + " marks");
    assert(labels.filter(label => /^Week of /.test(label)).length > 15, labels.join());
    await page.getByRole("navigation", {name:"Days in this chat"}).waitFor();
  },

  async "the button to the newest message"(page) {
    await enter(page);
    await radio({messages:Array.from({length:30}, (_, i) => ({from:2, text:"Rob: row " + i, time:time()}))});
    await chat(page, "#ridge");
    await bubble(page, "row 29").waitFor();
    await page.evaluate(() => { const log = document.querySelector("#log"); log.scrollTop = log.scrollHeight; });
    await page.locator("#newest").waitFor({state:"hidden"});
    await page.evaluate(() => document.querySelector("#log").scrollTop = 0);
    await page.locator("#newest").waitFor();
    assert.equal(await page.getAttribute("#newest", "aria-label"), "Go to the newest message");
    assert.equal(await page.textContent("#newestCount"), "");
    await radio({messages:[{from:2, text:"Rob: extra 1", time:time()}, {from:2, text:"Rob: extra 2", time:time()}]});
    await until(async () => await page.textContent("#newestCount") === "2", "the number that arrived");
    assert.equal(await page.getAttribute("#newest", "aria-label"), "Go to the newest message · 2 new");
    assert.equal(await page.evaluate(() => document.querySelector("#log").scrollTop), 0);
    await page.click("#newest");
    await page.locator("#newest").waitFor({state:"hidden"});
    await page.evaluate(() => document.querySelector("#log").scrollTop = 0);
    await page.locator("#newest").waitFor();
    assert.equal(await page.textContent("#newestCount"), "");
    await chat(page, "Camp");
    assert(await page.isHidden("#newest"));
  },

  async "letters beside the contacts"(page) {
    await page.setViewportSize({width:1280, height:700});
    await freshRadio(page);
    await radio({contacts:40});
    await login(page);
    await page.click("[data-view=contacts]");
    assert(await page.isHidden("#contactRail"));
    await page.selectOption("#order", "name");
    await page.locator("#contactRail").waitFor();
    const letters = page.locator("#contactRail button");
    assert.deepEqual(await letters.evaluateAll(all => all.map(el => el.getAttribute("aria-label"))), ["★ Favorites", "P", "R", "S", "W"]);
    // Inside the list, not over the page beside it.
    assert(await page.evaluate(() => document.querySelector("#contactRail button").getBoundingClientRect().right <=
      document.querySelector("#contacts .listing").getBoundingClientRect().right));
    await letters.nth(4).click();
    assert.equal(await letters.nth(4).getAttribute("aria-current"), "true");
    const seen = await page.locator("#people strong").getByText("Weather Station", {exact:true}).evaluate(el => {
      const box = el.getBoundingClientRect();
      return box.top >= 0 && box.bottom <= innerHeight;
    });
    assert(seen);
    await page.selectOption("#order", "heard");
    await page.locator("#contactRail").waitFor({state:"hidden"});
  },

  async "clearing the history keeps the choices of this browser"(page) {
    await enter(page);
    await chat(page, "#ridge");
    await choose(page, {region:"custom", name:"nl", muted:true});
    await page.click("#quickOpen");
    await page.click("#quickEdit");
    await page.fill("#quickLines", "Hello");
    await page.click("#quickForm .primary");
    await bubble(page, "Clear above").locator(".more").click();
    await page.click("#blockSender");
    const kept = () => page.evaluate(() => ["chatSettings", "blockedSenders", "quickMessages"].map(name => localStorage.getItem(name)));
    const before = await kept();
    assert(before.every(value => value?.length > 2), before.join());
    await page.click("[data-view=device]");
    await page.click("#clear");
    await page.locator("dialog[open]").getByText(/Chat settings, blocked senders and quick messages stay\.$/).waitFor();
    await page.locator("dialog[open]").getByRole("button", {name:"Clear history"}).click();
    await until(() => page.evaluate(() => document.querySelector("#unread").textContent === ""), "no messages");
    assert.deepEqual(await kept(), before);
  },

  async "a temporary radio, and back"(page) {
    await enter(page);
    assert(await page.isHidden("#tempNotice"));
    await page.click("[data-view=device]");
    assert.equal(await page.inputValue("#tempFreq"), "915.125");
    assert(await page.isHidden("#tempStop"));
    await page.selectOption("#tempPreset", "869.618");
    await page.fill("#tempMinutes", "90");
    await page.click("#tempRadio .primary");
    await page.locator("#tempRadio output").getByText("Temporary radio started.", {exact:true}).waitFor();
    assert((await localLines(page)).includes("tempradio 869.618,62.5,8,5,90"));
    for (const view of ["contacts", "channels", "overview", "chats"]) {
      await page.click("[data-view=" + view + "]");
      assert.equal(await page.textContent("#tempNotice strong"), "Temporary radio · 1 h 30 min left");
      assert.match(await page.textContent("#tempNotice"), /869\.618 MHz · 62\.5 kHz · SF8 · 4\/5\. Messages on the normal settings are missed\./);
      assert(await page.isVisible("#tempNotice"));
    }
    // The settings that the radio keeps are the same.
    await page.reload();
    await connected(page);
    await page.locator("#tempNotice").waitFor();
    assert.equal(await page.inputValue("#freq"), "915.125");
    await page.click("#tempBack");
    await page.locator("#notice").getByText("Back on the normal settings.", {exact:true}).waitFor();
    assert(await page.isHidden("#tempNotice"));
    assert((await localLines(page)).includes("tempradio off"));

    // Saving other settings ends it too.
    await page.click("[data-view=device]");
    await page.click("#tempRadio .primary");
    await page.locator("#tempStop").waitFor();
    await page.fill("#sf", "9");
    await page.click("#radio .primary");
    await page.locator("#radio output").getByText("Radio saved.", {exact:true}).waitFor();
    assert(await page.isHidden("#tempNotice"));
  },

  async "a temporary radio from another app"(page) {
    await freshRadio(page);
    await shorten(page, 15000, 300);
    await login(page);
    await radio({tempradio:"868.1,125,7,5,42"});
    await page.locator("#tempNotice").getByText("Temporary radio · 42 min left", {exact:true}).waitFor();
    await radio({tempradio:"off"});
    await page.locator("#tempNotice").waitFor({state:"hidden"});
  },

  async "firmware without a temporary radio"(page) {
    await freshRadio(page);
    await page.addInitScript(() => window.rewrite = data => {
      const line = new TextDecoder().decode(Uint8Array.from(window.sent.at(-1).slice(1)));
      if (data[0] === 29 && line === "get tempradio") return Uint8Array.of(29, ...new TextEncoder().encode("Unknown command"));
    });
    await login(page);
    await page.click("[data-view=device]");
    assert(await page.isHidden("#tempRadio"));
    assert.doesNotMatch(await page.textContent("#sections"), /Temporary Radio/);
    assert(await page.isHidden("#tempNotice"));
  }
};

runCases(cases);
