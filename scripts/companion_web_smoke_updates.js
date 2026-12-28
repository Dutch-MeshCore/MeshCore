"use strict";

// The page while the radio gets new firmware, started by this browser or by another client.
// Needs its own mock, so that it can run beside the other browser tests:
//   python scripts/companion_web_mock.py --port 8083 --ws-port 8768 --interval 1
process.env.MOCK_URL ??= "http://127.0.0.1:8083";
const {
  assert, connected, login, radio, until, status, shorten, runCases
} = require("./companion_web_smoke_common.js");

// The end of an update: the radio restarts and forgets its sessions, or goes on.
async function restarted(page) {
  await page.locator("#login").waitFor();
  await page.fill("#password", "meshcore");
  await page.press("#password", "Enter");
  await back(page);
}
async function back(page) {
  await connected(page);
  assert(await page.isHidden("#update"));
  await page.click("[data-view=device]");
  await page.click("#refresh");
  await page.getByText("Stats updated.").waitFor();
}
const updating = page => page.locator("#update").getByText("Updating the radio", {exact:true}).waitFor();
const byAnother = page => page.locator("#update").getByText("OTA: started by another client", {exact:true}).waitFor();

const cases = {
  async "an update that fails"(page) {
    await shorten(page, 10000, 600);
    await login(page);
    await page.click("[data-view=device]");
    await radio({update:["OTA: connecting", "OTA: downloading 10%"]});
    await page.locator("#update").getByText("Updating the radio").waitFor();
    await page.locator("#update").getByText("OTA: downloading 10%", {exact:true}).waitFor();
    // One request before the next line, longer than the request timeout.
    await page.click("#refresh");
    await page.waitForTimeout(400);
    await radio({update:["OTA: downloading 60%"]});
    await page.waitForTimeout(800);
    await page.locator("#update").getByText("OTA: downloading 60%", {exact:true}).waitFor();
    assert.equal(await page.textContent("#status"), "Connected");
    await radio({resume:true});
    await page.getByText("Stats updated.").waitFor();
    assert(await page.isHidden("#update"));
    // The timeout works again.
    await page.evaluate(() => window.rewrite = data => data[0] === 12 ? false : undefined);
    await page.click("#refresh");
    await status(page, "Disconnected");
  },

  async "an update without news"(page) {
    await page.clock.install();
    await login(page);
    const update = page.locator("#update"), button = update.locator("button");
    const normal = update.getByText("Updating the radio", {exact:true});
    const quiet = update.getByText("No news from the radio for 3 minutes", {exact:true});
    await radio({update:["OTA: downloading 10%"]});
    await normal.waitFor();
    await page.clock.fastForward("02:50");
    assert(await normal.isVisible() && await button.isHidden());
    // Each line starts the three minutes again.
    await radio({update:["OTA: downloading 20%"]});
    await update.getByText("OTA: downloading 20%").waitFor();
    await page.clock.fastForward("02:50");
    assert(await normal.isVisible());
    await page.clock.fastForward("00:15");
    await quiet.waitFor();
    assert.equal(await normal.count(), 0);
    assert(await button.isVisible());
    // It does not reconnect by itself, and a new line brings the notice back.
    const queries = () => page.evaluate(() => window.sent.filter(data => data[0] === 22).length);
    await page.clock.fastForward("10:00");
    assert.equal(await queries(), 1);
    assert.equal(await page.textContent("#status"), "Connected");
    await radio({update:["OTA: downloading 30%"]});
    await normal.waitFor();
    assert(await button.isHidden());
    await page.clock.fastForward("03:05");
    await quiet.waitFor();
    // The radio is back, but the old connection never closed.
    await button.click();
    await radio({resume:true});
    await until(async () => await queries() === 2, "a new connection");
    await connected(page);
    assert(await update.isHidden());
    // Nothing of the old connection is left to change the next notice.
    await radio({update:["OTA: connecting"]});
    await normal.waitFor();
    await page.clock.fastForward("02:50");
    assert(await normal.isVisible() && await button.isHidden());
  },

  async "an update during a request"(page) {
    await shorten(page, 10000, 600);
    await login(page);
    await page.click("[data-view=device]");
    await page.evaluate(() => window.rewrite = data => data[0] === 12 ? false : undefined);
    await page.click("#refresh");
    await radio({update:["OTA: connecting"]});
    await page.waitForTimeout(900);
    assert.equal(await page.textContent("#status"), "Connected");
    // The answer is lost for good, so the timeout runs after the update.
    await radio({resume:true, messages:[{from:0, text:"River: back", time:1800000200}]});
    await status(page, "Disconnected");
  },

  async "an update that restarts the radio"(page) {
    await login(page);
    await radio({update:["OTA: verifying"]});
    await page.locator("#update").getByText("Updating the radio").waitFor();
    await radio({restart:1.5});
    await page.locator("#status").getByText("The radio is restarting", {exact:true}).waitFor();
    assert(await page.isHidden("#update"));
    // It stays that way while the radio does not answer. Its sessions are gone, so the login comes back.
    await page.waitForTimeout(500);
    assert.equal(await page.textContent("#status"), "The radio is restarting");
    await page.locator("#login").waitFor();
    await page.fill("#password", "meshcore");
    await page.press("#password", "Enter");
    await connected(page);
  },

  async "a restart without a close"(page) {
    await shorten(page, 10000, 600);
    await login(page);
    // esp_restart() ends the connection without a word, right after a last push.
    await radio({update:["OTA: rebooting"]});
    await page.locator("#status").getByText("The radio is restarting", {exact:true}).waitFor();
  },

  async "a contact cannot fake an update line"(page) {
    await login(page);
    const hex = text => Buffer.from(text).toString("hex");
    await radio({response:"00000000" + hex("OTA: rebooting")});
    await radio({response:"000000"});
    // Any other tag still arrives.
    await radio({response:"01000000" + hex("OTA: rebooting")});
    await page.waitForFunction(() => window.got.includes(0x8c));
    assert.equal(await page.evaluate(() => window.got.filter(code => code === 0x8c).length), 1);
    assert(await page.isHidden("#update"));
    await back(page);
  },

  async "a push that cannot be read"(page) {
    await login(page);
    const sockets = () => page.evaluate(() => window.sent.filter(data => data[0] === 22).length);
    for (const push of ["8c00", "81", "8a01", "850001", "8b00", "87"]) await radio({push});
    await page.waitForFunction(() => window.got.includes(0x87));
    await back(page);
    assert.equal(await sockets(), 1);
  },

  async "power off and factory reset without a close"(page) {
    await shorten(page, 10000, 600);
    await login(page);
    await page.click("[data-view=device]");
    await page.fill("#localCommand", "poweroff");
    await page.press("#localCommand", "Enter");
    await page.locator("#question").filter({hasText:"Power off"}).waitFor();
    await page.locator("#confirmation .danger").click();
    await status(page, "Power off requested. Turn the radio on before reconnecting.");
    assert(await page.isVisible("#retry"));
    await page.click("#retry");
    await restarted(page);
    await page.fill("#confirmReset", "RESET");
    await page.click("#danger button.danger");
    await page.locator("#confirmation .danger").click();
    await status(page, "Reset requested. Check the USB console before reconnecting.");
    assert(await page.isVisible("#retry"));
  },

  async "an update over TCP"(page) {
    // The later tries come sooner than in real life.
    for (const wait of [4000, 8000, 15000, 16000]) await shorten(page, wait, 300);
    for (const failed of [true, false]) {
      await login(page);
      await radio({update:[], by:"tcp"});
      await updating(page);
      await byAnother(page);
      // The socket is gone and the HTTP port is closed. The page keeps trying and keeps the notice.
      await until(async () => (await radio()).length === 0, "the socket is dropped");
      await page.waitForTimeout(2200);
      await updating(page);
      assert(await page.isHidden("#retry"));
      if (failed) {
        await radio({resume:true});
        await back(page);
      } else {
        await radio({restart:1});
        await restarted(page);
      }
    }
  },

  async "an update over TCP without a word"(page) {
    // The later tries come sooner than in real life. Not the one after 4 s, or its text is gone too soon.
    for (const wait of [8000, 15000, 16000]) await shorten(page, wait, 300);
    for (const failed of [true, false]) {
      await login(page);
      // No notice came through. The first time the HTTP port stays open, and answers ws_unavailable.
      await radio({update:[], by:"tcp", notice:false, http:failed});
      const reason = failed ? "The radio’s WebSocket listener is unavailable." : "Disconnected.";
      await status(page, reason + " Retrying in 2 s");
      await status(page, reason + " Retrying in 4 s");
      assert(await page.isHidden("#retry"));
      if (failed) {
        await radio({resume:true});
        await back(page);
      } else {
        await radio({restart:0});
        await restarted(page);
      }
    }
  },

  async "a WebSocket listener that stays off"(page) {
    for (const wait of [4000, 8000, 16000, 32000]) await shorten(page, wait, 300);
    await shorten(page, 60000, 3000);
    await login(page);
    await radio({ws:false});
    await status(page, "Disconnected. Retrying in 1 s");
    for (const seconds of [2, 60]) {
      await status(page, "The radio’s WebSocket listener is unavailable. Retrying in " + seconds + " s");
    }
    assert(await page.isHidden("#update"));
    await radio({resume:true});
    await back(page);
  },

  async "log out while the update page has port 80"(page) {
    await login(page);
    await radio({update_page:true});
    await page.click("#logout");
    await status(page, "Disconnected. The login could not be ended on the radio. It ends when the radio restarts.");
    await until(async () => (await radio()).length === 0, "the socket is closed");
    // The page does not come back by itself.
    await page.waitForTimeout(1500);
    assert.deepEqual(await radio(), []);
    assert.equal(await page.locator("main section:visible").count(), 0);
  },

  async "a radio that shows its update page"(page) {
    await login(page);
    await radio({update_page:true, close:1013});
    await status(page, "The radio shows its update page. Retrying in 2 s");
    await radio({update_page:false});
    await back(page);
  },

  async "a WebSocket that is refused after it worked"(page) {
    await login(page);
    await page.evaluate(() => {
      const Original = WebSocket;
      window.refused = 0;
      window.WebSocket = class extends Original {
        constructor(url, protocol) {
          super(url, window.refused++ < 3 ? "wrong-protocol" : protocol);
        }
      };
    });
    await radio({close:1013});
    await until(() => page.evaluate(() => window.refused === 4), "another try");
    await connected(page);
  },

  async "an update by another WebSocket client"(page) {
    // The later tries come sooner than in real life.
    for (const wait of [1000, 2000, 4000, 8000, 16000, 32000]) await shorten(page, wait, 300);
    await shorten(page, 10000, 600);
    await shorten(page, 15000, 500);
    for (const failed of [true, false]) {
      for (const pending of [true, false]) {
        await login(page);
        await page.click("[data-view=device]");
        await radio({update:[], by:"other", http:pending});
        await updating(page);
        await byAnother(page);
        if (pending) await page.click("#refresh");
        await page.waitForTimeout(1300);
        await updating(page);
        assert.equal(await page.textContent("#status"), "Connected");
        if (failed) {
          await radio({resume:true});
          await page.locator("#update").waitFor({state:"hidden"});
          await back(page);
        } else {
          await radio({restart:0.5, silent:true});
          await restarted(page);
        }
      }
    }
  },

  async "an update by another WebSocket client without a word"(page) {
    // The later tries come sooner than in real life.
    for (const wait of [1000, 2000, 4000, 8000, 16000, 32000]) await shorten(page, wait, 300);
    await shorten(page, 10000, 600);
    await shorten(page, 60000, 500);
    for (const failed of [true, false]) {
      await login(page);
      // Nobody touches the page. It asks for a sign of life by itself.
      await radio({update:[], by:"other", notice:false});
      await status(page, "Disconnected");
      await page.waitForTimeout(1500);
      assert(await page.isHidden("#retry"));
      if (failed) {
        await radio({resume:true});
        await back(page);
      } else {
        await radio({restart:0.5, silent:true});
        await restarted(page);
      }
    }
  },

  async "only the browser that started an update gets its lines"(page, open) {
    const other = await open();
    await login(page);
    await login(other);
    const id = await page.evaluate(() => localStorage.clientId);
    await radio({update:["OTA: downloading 10%"], by:id});
    await page.locator("#update").getByText("OTA: downloading 10%", {exact:true}).waitFor();
    await byAnother(other);
    // The radio sends the reason twice, the second time as the last line.
    await radio({update:["OTA: ERR timeout", "ERR: timeout"]});
    await page.locator("#notice.error").getByText("The update failed: timeout", {exact:true}).waitFor();
    assert(await page.isHidden("#update"));
    await byAnother(other);
    await radio({resume:true, messages:[{from:0, text:"River: back", time:1800000300}]});
    await other.locator("#update").waitFor({state:"hidden"});
    await Promise.all([back(page), back(other)]);
  }
};

runCases(cases);
