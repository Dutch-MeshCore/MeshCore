"use strict";

// What the DMC companion adds to the page: the filter screen, Wi-Fi, updates and SNMP, sending again by itself, the
// line above new messages and the air bar. Needs its own mock, so that it can run beside the other browser tests:
//   python scripts/companion_web_mock.py --port 8084 --ws-port 8769 --interval 1000
process.env.MOCK_URL ??= "http://127.0.0.1:8084";
const {
  assert, url, login, localLines, radio, until, chat, bubble, ask, cli, freshRadio, runCases
} = require("./companion_web_smoke_common.js");

const settings = async page => {
  await freshRadio(page);
  await login(page);
  await page.click("[data-view=device]");
};
const says = (page, panel, text) => page.locator("#" + panel + " > output").getByText(text, {exact:true}).waitFor();
// Attempt number, time and target of each direct message that the page sent.
const directs = page => page.evaluate(() => window.sent.filter(data => data[0] === 2)
  .map(data => ({attempt:data[2], time:data.slice(3, 7).join(), at:data.slice(7, 13).join()})));
const resets = page => page.evaluate(() => window.sent.filter(data => data[0] === 13).length);

const cases = {
  async "the filter as the radio has it"(page) {
    await settings(page);
    await page.locator("#senderRules").getByText("No rules.").waitFor();
    await page.locator("#pathRules").getByText("No rules.").waitFor();
    assert.equal(await page.isChecked("#filterOn"), false);
    await page.check("#filterOn");
    await page.check("#filterMalformed");
    await page.fill("#filterAge", "60");
    await page.fill("#filterEcho", "30");
    for (const text of ["It helps only you, not the mesh.", "You can miss real messages"]) await page.locator("#filterMain").getByText(text).waitFor();
    await page.click("#filterMain button");
    await says(page, "messageFilter", "Filter saved.");
    const lines = await localLines(page);
    for (const line of ["filter on", "filter malformed on", "filter age 60", "filter echo 30"]) assert(lines.includes(line), line);
    await page.reload();
    await page.getByText("Connected", {exact:true}).waitFor();
    await page.click("[data-view=device]");
    await until(() => page.isChecked("#filterOn"), "the filter is on");
    assert.equal(await page.isChecked("#filterMalformed"), true);
    assert.equal(await page.inputValue("#filterAge"), "60");
    assert.equal(await page.inputValue("#filterEcho"), "30");
    await page.fill("#filterAge", "");
    await page.fill("#filterEcho", "");
    await page.click("#filterMain button");
    await says(page, "messageFilter", "Filter saved.");
    for (const line of ["filter age off", "filter echo off"]) assert((await localLines(page)).includes(line), line);
  },

  async "rules for senders, text and repeaters"(page) {
    await settings(page);
    await page.locator("#pathRules").getByText("No rules.").waitFor();
    await page.fill("#senderPattern", "Bot*");
    await page.click("#senderForm button");
    await says(page, "messageFilter", "Rule added. The filter itself is off.");
    await page.locator("#senderRules li").filter({hasText:"Bot*"}).getByText("Hides all · Hidden: 0").waitFor();
    // A space goes over the command line as \s and comes back as a space.
    await page.fill("#textPattern", "free crypto");
    await page.fill("#textSecs", "300");
    await page.fill("#textShare", "50");
    await page.click("#textForm button");
    await page.locator("#textRules li").filter({hasText:"free crypto"})
      .getByText("Shows one per 300 s · 50% of the matches · Hidden: 0").waitFor();
    assert((await localLines(page)).includes("filter text add free\\scrypto 300 50"));
    await page.fill("#pathPattern", "a1b2");
    await page.click("#pathForm button");
    await page.locator("#pathRules li").filter({hasText:"A1B2"}).waitFor();
    // Refused in the page, and by the radio.
    await page.fill("#textPattern", "a b ".repeat(12));
    await page.click("#textForm button");
    await says(page, "messageFilter", "Too long. The radio keeps up to 64 bytes, and a space takes two.");
    await page.fill("#pathPattern", "A1B2");
    await page.click("#pathForm button");
    await until(async () => (await page.getAttribute("#messageFilter > output", "class")) === "error", "a rule twice is refused");
    await page.click("#textRules button");
    await says(page, "messageFilter", "Rule removed.");
    await page.locator("#textRules").getByText("No rules.").waitFor();
    assert((await localLines(page)).includes("filter text remove free\\scrypto"));
  },

  async "senders that always show, made-up hops and adverts"(page) {
    await settings(page);
    await page.locator("#keyRules").getByText("No rules.").waitFor();
    assert.equal(await page.inputValue("#pathFirst"), "0");
    assert.equal(await page.inputValue("#forgedRun"), "3");
    await page.selectOption("#pathFirst", "2");
    await page.fill("#forgedRun", "4");
    await page.check("#filterOn");
    await page.click("#filterMain button");
    await says(page, "messageFilter", "Filter saved.");
    assert.equal(await page.inputValue("#pathFirst"), "2");
    assert.equal(await page.inputValue("#forgedRun"), "4");

    await page.fill("#allowPattern", "Hut keeper");
    await page.click("#allowForm button");
    await page.locator("#allowRules li").filter({hasText:"Hut keeper"}).getByText("Shown: 0", {exact:true}).waitFor();
    assert((await localLines(page)).includes("filter allow add Hut\\skeeper"));

    // One rule with several conditions.
    await page.click("#sigForm button");
    await says(page, "messageFilter", "Fill in at least one field.");
    await page.fill("#sigSender", "Win*");
    await page.fill("#sigText", "your prize");
    await page.fill("#sigPath", "a1b2");
    await page.fill("#sigHops", "0-3");
    await page.click("#sigForm button");
    const signature = page.locator("#sigRules li");
    await signature.getByText("Name: Win* · Text: your prize · Repeater: A1B2 · Number of hops: 0-3").waitFor();
    assert((await localLines(page)).includes("filter sig add sender=Win* text=your\\sprize path=a1b2 hops=0-3"));
    assert.equal(await page.inputValue("#sigText"), "");
    await signature.getByRole("button").click();
    await page.locator("#sigRules").getByText("No rules.").waitFor();
    assert((await localLines(page)).includes("filter sig remove 1"));

    // A whole key: the radio keeps the first 16 characters.
    await page.fill("#keyPattern", "a1b2c3d4".repeat(8));
    await page.fill("#keySecs", "600");
    await page.click("#keyForm button");
    await page.locator("#keyRules li").filter({hasText:"A1B2C3D4A1B2C3D4"}).getByText("Shows one per 600 s · Hidden: 0").waitFor();
    for (let i = 0; i < 7; i++) {
      await page.fill("#keyPattern", String(i).repeat(16));
      await page.click("#keyForm button");
      // The radio sends this list in parts.
      await page.locator("#keyRules li").nth(i + 1).getByText(String(i).repeat(16)).waitFor();
    }
    assert(await page.isHidden("#keyForm"));
    await page.click("#keyRules button");
    await says(page, "messageFilter", "Rule removed.");
    assert.equal(await page.locator("#keyRules li").count(), 7);

    await page.fill("#forgedHashes", "011E,01C");
    await page.click("#forgedForm button");
    await says(page, "messageFilter", "“01C” is not a hash. A hash has 4 or 6 hex characters.");
    const hashes = Array.from({length:128}, (_, i) => (0xA00000 + i).toString(16).toUpperCase());
    await page.fill("#forgedHashes", hashes.join("\n"));
    await page.click("#forgedForm button");
    await says(page, "messageFilter", "Hashes added.");
    assert.equal(await page.textContent("#forgedList"), hashes.join(" "));
    assert.equal(await page.textContent("#forgedCount"), "128 of 128 places in use. Hidden: 0");
    await page.fill("#forgedHashes", "011E");
    await page.click("#forgedForm button");
    await says(page, "messageFilter", "That is more than the 128 hashes that fit. Nothing was added.");
    assert.equal(await page.inputValue("#forgedHashes"), "011E");
    await page.fill("#forgedHashes", hashes[0]);
    await page.click("#forgedRemove");
    await says(page, "messageFilter", "Hashes removed.");
    assert.equal(await page.textContent("#forgedCount"), "127 of 128 places in use. Hidden: 0");
    await page.click("#forgedClear");
    await page.click("#approve");
    await says(page, "messageFilter", "List cleared.");
    assert.equal(await page.textContent("#forgedCount"), "No hashes. Hidden: 0");
    assert(await page.isHidden("#forgedClear"));

    await page.click("#forgedDutch");
    await says(page, "messageFilter", "Hashes added.");
    assert.equal(await page.textContent("#forgedCount"), "52 of 128 places in use. Hidden: 0");
    assert.match(await page.textContent("#forgedWarning"), /starts with 4 of them is hidden too/);
  },

  async "only counting"(page) {
    await settings(page);
    await page.locator("#keyRules").getByText("No rules.").waitFor();
    assert(await page.isHidden("#filterDryNote"));
    await page.check("#filterOn");
    await page.check("#filterDry");
    await page.click("#filterMain button");
    await says(page, "messageFilter", "Filter saved.");
    assert(await page.isChecked("#filterDry"));
    assert(await page.isVisible("#filterDryNote"));
    const lines = await localLines(page);
    assert(lines.indexOf("filter dryrun on") < lines.indexOf("filter on"));
    await page.uncheck("#filterDry");
    await page.click("#filterMain button");
    await page.locator("#filterDryNote").waitFor({state:"hidden"});
    assert.equal(await page.isChecked("#filterDry"), false);
  },

  async "64 long rules all show"(page) {
    const rule = i => String(i).padStart(64, "x");
    await freshRadio(page);
    await ask(page, Array.from({length:63}, (_, i) => cli("filter text add " + rule(i))));
    await login(page);
    await page.click("[data-view=device]");
    await page.locator("#textRules li").nth(62).getByText(rule(62)).waitFor();
    assert(await page.isVisible("#textForm"));
    await page.fill("#textPattern", "x" + rule(63));
    await page.click("#textForm button");
    await says(page, "messageFilter", "Too long. The radio keeps up to 64 bytes, and a space takes two.");
    await page.fill("#textPattern", rule(63));
    await page.click("#textForm button");
    await page.locator("#textRules li").nth(63).getByText(rule(63)).waitFor();
    assert(await page.isHidden("#textForm"));
    assert(await page.isVisible("#textFull"));
    await page.click("#filterReset");
    await page.click("#approve");
    await says(page, "messageFilter", "Filter reset.");
    assert(await page.isVisible("#textForm"));
  },

  async "rule with markup stays text"(page) {
    await settings(page);
    await page.locator("#pathRules").getByText("No rules.").waitFor();
    await page.fill("#senderPattern", "<img src=x>");
    await page.click("#senderForm button");
    await page.locator("#senderRules").getByText("<img src=x>").waitFor();
    assert.equal(await page.locator("img").count(), 0);
  },

  async "Wi-Fi, updates and SNMP"(page) {
    await settings(page);
    await page.locator("#wifiState").getByText("127.0.0.1").waitFor();
    assert.equal(await page.inputValue("#wifiName"), "Trail Wi-Fi");
    await page.fill("#wifiPassword", "short");
    await page.click("#wifi button.primary");
    await says(page, "wifi", "A Wi-Fi password has 8 to 63 characters.");
    await page.fill("#wifiPassword", "long enough");
    await page.click("#wifi button.primary");
    await says(page, "wifi", "Wi-Fi saved. Reboot to apply.");
    assert.equal(await page.inputValue("#wifiPassword"), "");
    // Another network asks first.
    await page.fill("#wifiName", "Camp");
    await page.click("#wifi button.primary");
    await page.locator("#question").filter({hasText:"Camp"}).waitFor();
    await page.keyboard.press("Escape");
    assert(!(await localLines(page)).includes("set wifi.ssid Camp"));
    // For a network that only lets in devices it knows.
    assert.match(await page.locator("#wifiState").innerText(), /MAC address, Wi-Fi\s+AA:BB:CC:DD:EE:01\s+MAC address, Bluetooth\s+AA:BB:CC:DD:EE:02/);

    assert.equal(await page.inputValue("#updateChannel"), "default");
    await page.selectOption("#updateChannel", "dev");
    await page.click("#updateSave");
    await says(page, "firmwareUpdate", "Update channel saved.");
    assert.equal(await page.inputValue("#updateChannel"), "dev");
    await page.click("#updateCheck");
    await says(page, "firmwareUpdate", "update available: v1.19.0.2 (abc1234)");

    // Both ways to get the time start off.
    const clock = text => page.locator("#clockState").filter({hasText:text}).waitFor();
    assert(!await page.isChecked("#ntpOn") && !await page.isChecked("#meshTimeOn"));
    assert.equal(await page.inputValue("#ntpServer"), "");
    await page.check("#ntpOn");
    await page.fill("#ntpServer", "http://ntp");
    await page.click("#clock button.primary");
    await says(page, "clock", "Enter a server name such as time.example.org, or an IPv4 address.");
    await page.fill("#ntpServer", "192.168.1.1");
    await page.click("#clock button.primary");
    await says(page, "clock", "Clock saved.");
    await clock("In step, last answer 1 min ago");
    await page.check("#meshTimeOn");
    await page.fill("#ntpServer", "");
    await page.click("#clock button.primary");
    await clock("Waiting, 2 of 5 nodes heard");
    const sent = (await localLines(page)).filter(line => /^(set ntp|clock mesh o)/.test(line));
    assert.deepEqual(sent, ["set ntp.server 192.168.1.1", "set ntp on", "set ntp.server none", "clock mesh on"]);

    // Bluetooth is off at first. The PIN is only sent when it changes.
    assert(!await page.isChecked("#bleOn"));
    await page.check("#bleOn");
    await page.click("#bleSave");
    await says(page, "bluetooth", "Bluetooth saved. A new PIN works after a reboot.");
    assert((await localLines(page)).includes("set ble.enabled 1"));
    assert(!await page.evaluate(() => window.sent.some(data => data[0] === 37)));

    await page.check("#snmpOn");
    await page.fill("#snmpCommunity", "ridge");
    await page.click("#snmp button.primary");
    await says(page, "snmp", "SNMP saved.");
    const lines = await localLines(page);
    assert(lines.includes("set snmp on") && lines.includes("set snmp.community ridge"));
    // The page asks for no password or community.
    assert.deepEqual(lines.filter(line => /^get (wifi\.pwd|snmp\.community|web\.password)/.test(line)), []);
  },

  async "an update from the page"(page) {
    await settings(page);
    await page.click("#updateNow");
    await page.click("#approve");
    await page.locator("#firmwareUpdate > output").getByText(/installing, reboots when done$/).waitFor();
    await page.locator("#update").getByText("Updating the radio", {exact:true}).waitFor();
  },

  async "firmware without these commands"(page) {
    await page.addInitScript(() => window.rewrite = data => {
      const line = new TextDecoder().decode(Uint8Array.from(window.sent.at(-1).slice(1)));
      if (data[0] === 29 && /^(filter|ota|get snmp|get wifi|get ntp|get ble|clock)/.test(line)) {
        return Uint8Array.of(29, ...new TextEncoder().encode("Unknown command"));
      }
    });
    await login(page);
    await page.click("[data-view=device]");
    for (const id of ["messageFilter", "wifi", "clock", "firmwareUpdate", "snmp"]) assert(await page.isHidden("#" + id), id);
    assert(await page.isHidden("#bleSwitch"));
    assert.doesNotMatch(await page.textContent("#sections"), /Filter|Wi-Fi|Update|SNMP/);
  },

  async "a message over a known path: two over it, then two floods"(page) {
    await freshRadio(page);
    await login(page);
    await radio({confirms:[false, false, false, true], estimate:200});
    await chat(page, "River");
    await page.fill("#body", "Anyone there?");
    await page.press("#body", "Enter");
    const mine = bubble(page, "Anyone there?");
    await mine.getByText(/try 2/).waitFor();
    assert.equal(await resets(page), 0);
    await mine.getByText(/try 4/).waitFor();
    assert.equal(await resets(page), 1);
    await mine.getByText(/Confirmed/).waitFor();
    const sent = await directs(page);
    assert.deepEqual(sent.map(row => row.attempt), [0, 1, 2, 3]);
    // The same message for the other side.
    assert.equal(new Set(sent.map(row => row.time)).size, 1);
    assert.equal(await mine.count(), 1);
    await page.waitForTimeout(1500);
    assert.equal((await directs(page)).length, 4);
  },

  async "a message without a path: three floods"(page) {
    await freshRadio(page);
    await login(page);
    await page.click("[data-view=contacts]");
    await page.locator("#contact-" + "01".repeat(32) + " .summary").click();
    await page.click("#clearPath");
    await page.click("#approve");
    await page.locator("#notice").getByText(/Path reset for River/).waitFor();
    const before = await resets(page);
    await radio({confirms:[false, false, false], estimate:200});
    await page.addInitScript(() => 0);
    await page.click("[data-view=chats]");
    await chat(page, "River");
    await page.fill("#body", "Over flood");
    await page.press("#body", "Enter");
    await bubble(page, "Over flood").getByText(/try 3/).waitFor();
    await page.waitForTimeout(1500);
    assert.deepEqual((await directs(page)).map(row => row.attempt), [0, 1, 2]);
    assert.equal(await resets(page), before);
  },

  async "a confirmed message is sent once"(page) {
    await freshRadio(page);
    await login(page);
    await radio({confirms:[], estimate:200});
    await chat(page, "River");
    await page.fill("#body", "Quick one");
    await page.press("#body", "Enter");
    await bubble(page, "Quick one").getByText(/Confirmed/).waitFor();
    await page.waitForTimeout(2000);
    assert.equal((await directs(page)).length, 1);
  },

  async "a late answer to an earlier try counts"(page) {
    await freshRadio(page);
    await login(page);
    await radio({confirms:[false, false, false, false], estimate:200});
    await page.evaluate(() => window.rewrite = data => { if (data[0] === 6) (window.acks ??= []).push([...data.slice(2, 6)]); });
    await chat(page, "River");
    await page.fill("#body", "Slow path");
    await page.press("#body", "Enter");
    const mine = bubble(page, "Slow path");
    await mine.getByText(/try 2/).waitFor();
    // The first try is confirmed after the second one left.
    await page.evaluate(() => window.sockets.at(-1).dispatchEvent(new MessageEvent("message",
      {data:Uint8Array.of(130, ...window.acks[0], 1, 0, 0, 0).buffer})));
    await mine.getByText(/Confirmed/).waitFor();
    await page.waitForTimeout(1500);
    assert.equal((await directs(page)).length, 2);
  },

  async "a line above the new messages"(page) {
    await freshRadio(page);
    await login(page);
    await chat(page, "River");
    await bubble(page, "Are you at the trailhead?").waitFor();
    await chat(page, "Camp");
    await radio({store:["First new", "Second new"]});
    await page.locator("#threads button").filter({hasText:"Second new"}).locator(".count").waitFor();
    await chat(page, "River");
    const order = await page.locator("#log > div").evaluateAll(rows => rows.map(row =>
      row.classList.contains("new") ? "NEW" : row.querySelector("div")?.textContent).filter(Boolean));
    assert.deepEqual(order.slice(-3), ["NEW", "First new", "Second new"]);
    // It stays while more arrives, and goes with an answer or on the way out.
    await radio({store:["Third new"]});
    await bubble(page, "Third new").waitFor();
    assert.equal(await page.locator("#log .new").count(), 1);
    await page.fill("#body", "Got it");
    await page.press("#body", "Enter");
    await bubble(page, "Got it").waitFor();
    assert.equal(await page.locator("#log .new").count(), 0);
    await radio({store:["Fourth new"]});
    await bubble(page, "Fourth new").waitFor();
    assert.equal(await page.locator("#log .new").count(), 0);
  },

  async "more new messages than fit start at the line"(page) {
    await freshRadio(page);
    await login(page);
    await chat(page, "Camp");
    await radio({store:Array.from({length:40}, (_, i) => "Row " + i)});
    await page.locator("#threads button").filter({hasText:"Row 39"}).waitFor();
    await chat(page, "River");
    const top = await page.evaluate(() => document.querySelector("#log .new").getBoundingClientRect().top -
      document.querySelector("#log").getBoundingClientRect().top);
    assert(top >= 0 && top < 60, "the line is at the top, not at " + top);
  },

  async "about your data at the first visit"(first, open) {
    const page = await open({firstVisit:true, viewport:{width:375, height:740}});
    await page.goto(url);
    const about = page.locator("#aboutData");
    await about.getByText("Your data", {exact:true}).waitFor();
    assert(await about.evaluate(el => el.scrollWidth <= el.clientWidth));
    await about.getByRole("button", {name:"Close"}).click();
    // Not again during this visit, and again at the next one.
    await page.reload();
    await page.locator("#login").waitFor();
    assert(await about.isHidden());
    await page.evaluate(() => sessionStorage.clear());
    await page.reload();
    await about.waitFor();
    await about.getByLabel("Do not show this again").check();
    await page.keyboard.press("Escape");
    await about.waitFor({state:"hidden"});
    await page.evaluate(() => sessionStorage.clear());
    await login(page);
    assert(await about.isHidden());
    // It can be read again, and the choice can be changed.
    await page.click("[data-view=device]");
    await page.evaluate(() => document.querySelector("#aboutDataShow").click());
    assert(await about.getByLabel("Do not show this again").isChecked());
    await about.getByLabel("Do not show this again").uncheck();
    await about.getByRole("button", {name:"Close"}).click();
    await page.evaluate(() => sessionStorage.clear());
    await page.reload();
    await about.waitFor();

    // A page without a password connects at once. The window stays until somebody closes it.
    await radio({login:false});
    const other = await open({firstVisit:true});
    await other.goto(url);
    await other.locator("#status").getByText("Connected", {exact:true}).waitFor();
    assert(await other.locator("#aboutData").isVisible());
    await other.locator("#aboutData").getByRole("button", {name:"Close"}).click();
    await radio({login:true});
  },

  async "how busy the air is"(page) {
    await freshRadio(page);
    await page.clock.install();
    await login(page);
    assert(await page.isHidden("#air"));
    await radio({air:[21, 104]});
    // Step by step, for the answers of the radio come in real time.
    for (let i = 0; i < 7; i++) {
      await page.clock.runFor(10000);
      await page.waitForTimeout(600);
    }
    await page.locator("#air").getByText(/^Air \d+%$/).waitFor();
    // 3 s sent and 12 s heard in about 60 s.
    const used = Number((await page.locator("#air span").textContent()).match(/\d+/)[0]);
    assert(used >= 18 && used <= 32, String(used));
    assert.match(await page.getAttribute("#air", "title"), /This radio sent [456]%\.$/);
  }
};

runCases(cases);
