"use strict";

// The optional web password, and the settings for listening and sending. Needs its own mock, so that it can run
// beside the other browser tests:
//   python scripts/companion_web_mock.py --port 8086 --ws-port 8771 --interval 1000
process.env.MOCK_URL ??= "http://127.0.0.1:8086";
const {
  assert, tap, url, login, connected, radio, freshRadio, localLines, until, ask, cli, answerOf, runCases
} = require("./companion_web_smoke_common.js");

const settings = page => page.click("[data-view=device]");
const saved = (page, panel, text) => page.locator(panel + " output").getByText(text, {exact:true}).waitFor();
const visit = async page => {
  await page.addInitScript(tap);
  await page.goto(url);
};
// The mock starts with a password. A real radio starts without one.
const closed = async () => {
  await radio({login:true, password:"meshcore"});
};

const cases = {
  async "a region needs only its name"(page) {
    await freshRadio(page);
    await login(page);
    await page.click("[data-view=device]");
    const save = async () => {
      await page.click("#scope .primary");
      await page.locator("#scope output").getByText("Region saved.", {exact:true}).waitFor();
      const frame = await page.evaluate(() => window.sent.filter(data => data[0] === 63).pop());
      return [new TextDecoder().decode(new Uint8Array(frame.slice(1, 32))).replace(/\0/g, ""), Buffer.from(frame.slice(32)).toString("hex")];
    };
    await page.fill("#scopeName", "nl-nh");
    assert.deepEqual(await save(), ["nl-nh", "a1379645314d526f6b45c576af090996"]);
    await page.reload();
    await page.click("[data-view=device]");
    await page.waitForFunction(() => document.getElementById("scopeName").value === "nl-nh");

    // Repeaters have no place for the key of a private region.
    await page.fill("#scopeName", "$club");
    await page.click("#scope .primary");
    await saved(page, "#scope", "Regions that start with $ do not work yet. No repeater can store their key.");

    await page.selectOption("#scopeMode", "custom");
    await page.fill("#sessionRegion", "nl-ut");
    await page.click("#override .primary");
    await page.locator("#override output").getByText("Region applied until this connection ends.", {exact:true}).waitFor();
    assert.equal(await page.evaluate(() => window.sent.filter(data => data[0] === 54).pop().length), 18);

    await page.fill("#scopeName", "");
    await page.click("#scope .primary");
    await page.locator("#scope output").getByText("Region saved.", {exact:true}).waitFor();
    assert.deepEqual(await page.evaluate(() => window.sent.filter(data => data[0] === 63).pop()), [63]);
    await freshRadio(page);
  },

  async "without a password the page just opens"(page, open) {
    await freshRadio(page);
    await radio({login:false});
    await visit(page);
    await connected(page);
    assert(await page.isHidden("#login"));
    assert(await page.isHidden("#logout"));
    await settings(page);
    await page.locator("#webPasswordState").getByText(/^Off: anyone on this network/).waitFor();
    assert(await page.isHidden("#endSession"));
    assert(await page.isHidden("#webPasswordOff"));
    const phone = await open();
    await visit(phone);
    await connected(phone);
    assert.equal((await radio()).length, 2);
    await closed();
  },

  async "a password set on the page counts at once, for everybody"(page, open) {
    await freshRadio(page);
    await radio({login:false});
    const other = await open();
    await visit(other);
    await connected(other);
    await visit(page);
    await connected(page);
    await settings(page);
    await page.locator("#webPasswordState").getByText(/^Off/).waitFor();
    // Every password and key has an eye. Leaving the settings hides what was shown.
    const eyes = await page.evaluate(() => [...document.querySelectorAll(".secret")].map(box => {
      const input = box.querySelector("input"), eye = box.querySelector(".eye"), types = [input.type];
      for (let i = 0; i < 2; i++) { eye.click(); types.push(input.type, eye.title); }
      eye.click();
      return input.id + " " + types.join(" ");
    }));
    assert.deepEqual(eyes, ["password", "remotePassword", "pin", "wifiPassword", "snmpCommunity", "newPassword", "secret"]
      .map(id => id + " password text Hide password Show"));
    assert.equal(await page.getAttribute("#pin", "type"), "text");
    await page.click("[data-view=chats]");
    assert.equal(await page.locator(".secret input[type=text]").count(), 0);
    await settings(page);
    for (const wrong of ["short", " blank first", "blank last "]) {
      await page.fill("#newPassword", wrong);
      await page.click("#webPassword button.primary");
      await saved(page, "#webPassword", "A web password has 8 to 64 characters, and no space at the start or end.");
    }
    await page.fill("#newPassword", "campfire 42");
    await page.click(".secret:has(#newPassword) .eye");
    assert.equal(await page.getAttribute("#newPassword", "type"), "text");
    await page.click("#webPassword button.primary");
    await page.locator("#loginError").getByText("The web password is set. Log in with it.", {exact:true}).waitFor();
    await other.locator("#loginError").getByText("Your session ended. Log in again.", {exact:true}).waitFor();
    await page.fill("#password", "meshcore");
    await page.press("#password", "Enter");
    await page.locator("#loginError").getByText("Incorrect web password.", {exact:true}).waitFor();
    await page.fill("#password", "campfire 42");
    await page.press("#password", "Enter");
    await connected(page);
    await settings(page);
    await page.locator("#webPasswordState").getByText("On: this page asks for the web password.", {exact:true}).waitFor();
    assert.equal(await page.inputValue("#newPassword"), "");
    assert(await page.isVisible("#logout"));

    await page.click("#webPasswordOff");
    await page.click("#approve");
    await saved(page, "#webPassword", "This page no longer asks for a password.");
    assert(await page.isHidden("#logout"));
    await other.goto(url);
    await connected(other);
    await closed();
  },

  async "a password that was turned on elsewhere ends open pages"(page) {
    await freshRadio(page);
    await radio({login:false});
    await visit(page);
    await connected(page);
    await closed();
    await page.locator("#loginError").getByText("Your session ended. Log in again.", {exact:true}).waitFor();
    // No try without a password in between: five of those lock the login.
    await page.goto(url);
    await page.locator("#login").waitFor();
    const response = await page.request.post(url + "/api/login", {headers:{origin:url}, form:{password:"meshcore"}});
    assert.equal(response.status(), 200);
  },

  async "a page never reads the password"(page) {
    await freshRadio(page);
    const replies = (await ask(page, ["get web.password", "web.password reset", "get web.login"].map(cli))).map(answerOf);
    assert.deepEqual(replies, ["ERR: only over USB or Bluetooth", "ERR: only over USB or Bluetooth", "> 1"]);
  },

  async "listening and sending"(page) {
    await freshRadio(page);
    await login(page);
    await settings(page);
    await page.locator("#dutyState").getByText("Now: at most 50.0% of the time, from the airtime factor under Tuning.", {exact:true}).waitFor();
    assert(await page.isChecked("#cad"));
    assert.equal(await page.inputValue("#noiseLimit"), "");
    assert(await page.isChecked("#rxAmplifier"));

    const before = (await localLines(page)).length;
    await page.uncheck("#cad");
    await page.fill("#noiseLimit", "14");
    await page.check("#dutyAuto");
    await page.click("#listening button.primary");
    await saved(page, "#listening", "Saved.");
    // Only what changed goes to the radio.
    assert.deepEqual((await localLines(page)).slice(before).filter(line => line.startsWith("set ")),
      ["set cad off", "set int.thresh 14", "set dutycycle auto"]);
    await page.locator("#dutyState").getByText("Now: at most 10.0% of the time.", {exact:true}).waitFor();
    assert.equal(await page.inputValue("#airtime"), "9");

    // The panel beside it knows the new factor.
    await page.fill("#rx", "2");
    await page.click("#tuning button.primary");
    await saved(page, "#tuning", "Tuning saved.");

    await page.fill("#noiseLimit", "");
    await page.uncheck("#dutyAuto");
    await page.click("#listening button.primary");
    await until(async () => (await localLines(page)).includes("set af 9"), "the limit of this moment stays");
    await page.locator("#dutyState").getByText(/from the airtime factor under Tuning\.$/).waitFor();
    assert(await page.isChecked("#cad") === false);
    assert.equal(await page.inputValue("#noiseLimit"), "");
    await freshRadio(page);
  },

  async "a board without its own amplifier"(page) {
    await freshRadio(page);
    await page.addInitScript(() => window.rewrite = data => {
      const text = new TextDecoder().decode(data.slice(1));
      if (data[0] === 29 && window.sent.at(-1)[0] === 66 &&
          new TextDecoder().decode(Uint8Array.from(window.sent.at(-1).slice(1))) === "get radio.fem.rxgain") {
        return Uint8Array.from([29, ...new TextEncoder().encode("Error: unsupported")]);
      }
    });
    await login(page);
    await settings(page);
    await page.locator("#dutyState").getByText(/^Now/).waitFor();
    assert(await page.isHidden("#rxAmplifier"));
  }
};

runCases(cases);
