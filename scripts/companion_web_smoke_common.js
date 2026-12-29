// Ported from agessaman/MeshCore (https://github.com/agessaman/MeshCore), observer-firmware-dev 28a57bb2, MIT License.
"use strict";

// Shared by companion_web_smoke_dmc.js, companion_web_smoke_clients.js,
// companion_web_smoke_updates.js, companion_web_smoke_additions.js, companion_web_smoke_languages.js and
// companion_web_smoke_chats.js, companion_web_smoke_share.js.
// Every case starts from a fresh page. BROWSER_CHANNEL works as in companion_web_smoke.js.
// The first argument is the address of the mock. A second one runs only the cases with that
// text in their name.
const assert = require("node:assert/strict");
const {chromium} = require("playwright-core");
const url = process.argv[2] || process.env.MOCK_URL;

// Record the frames, and let a case change what the radio sends before the page sees it.
function tap() {
  window.sent = [];
  window.got = [];
  window.unsolicited = [];
  let asked = false;
  window.WebSocket = class extends WebSocket {
    constructor(...args) {
      super(...args);
      (window.sockets ??= []).push(this);
      this.addEventListener("message", event => {
        if (event.rewritten) return;
        const data = new Uint8Array(event.data);
        if ([7, 8, 16, 17].includes(data[0]) && !asked) window.unsolicited.push(data[0]);
        if (data[0] < 128) asked = false;
        window.got.push(data[0]);
        const next = window.rewrite?.(data);
        if (next === undefined) return;
        event.stopImmediatePropagation();
        // false drops the frame.
        if (next === false) return;
        const copy = new MessageEvent("message", {data:next.buffer});
        copy.rewritten = true;
        this.dispatchEvent(copy);
      });
    }
    send(data) {
      asked = data[0] === 10;
      window.sent.push([...data]);
      super.send(data);
    }
  };
}

const connected = page => page.getByText("Connected", {exact:true}).waitFor();
async function login(page) {
  await page.addInitScript(tap);
  await page.goto(url);
  await page.fill("#password", "meshcore");
  await page.press("#password", "Enter");
  await connected(page);
}
const localLines = page => page.evaluate(() => window.sent.filter(data => data[0] === 66)
  .map(data => new TextDecoder().decode(Uint8Array.from(data.slice(1)))));
async function run(page, line) {
  await page.fill("#localCommand", line);
  await page.press("#localCommand", "Enter");
}
// What happens outside the page, see Mock.control. Resolves with the connected client ids.
async function radio(order = {}) {
  const response = await fetch(url + "/mock", {method:"POST", body:JSON.stringify(order)});
  return (await response.json()).clients;
}
const until = async (check, what) => {
  for (const end = Date.now() + 8000; !await check();) {
    if (Date.now() > end) throw Error("Timed out: " + what);
    await new Promise(resolve => setTimeout(resolve, 50));
  }
};
const status = (page, text) => page.locator("#status").filter({hasText:text}).waitFor();
// The section of the contacts without messages is closed at first.
const showSilent = async page => {
  const heading = page.locator('#threads [data-section="silent"][aria-expanded="false"]');
  if (await heading.count()) await heading.click();
};
const chat = async (page, name) => {
  const row = page.locator("#threads strong:text-is('" + name + "')");
  if (!await row.count()) await showSilent(page);
  await row.click();
};
const bubble = (page, text) => page.locator("#log .message").filter({hasText:text});
const elsewhere = page => page.locator("#elsewhere").getByText("Open in another tab", {exact:true}).waitFor();
// Make one long timer of the page short, so that a case does not have to wait for it.
const shorten = (page, from, to) => page.addInitScript(([from, to]) => {
  const timer = window.setTimeout;
  window.setTimeout = (fn, ms, ...args) => timer(fn, ms === from ? to : ms, ...args);
}, [from, to]);
const blockStorage = page => page.addInitScript(() => {
  for (const name of ["localStorage", "indexedDB"]) Object.defineProperty(window, name, {
    get() { throw new DOMException("Blocked", "SecurityError"); }
  });
  sessionStorage.setItem("aboutData", "read");   // else its window comes back at every visit
});

// Everything in Settings unfolded, as this browser would remember it. The cases of the folds themselves start without.
const unfolded = context => context.addInitScript(() => {
  try { if (localStorage.getItem("open") === null) localStorage.setItem("open", '["morePosition","moreRadio","moreSave","groupRadio","groupFilter","groupContacts","groupDevice","groupTools"]'); } catch {}
});

// Raw frames to the mock, without the page's link. Takes a browser place while it runs.
// Returns the reply frames of each request.
async function ask(page, frames) {
  await page.goto(url);
  return page.evaluate(async frames => {
    await fetch("/api/login", {method:"POST", body:new URLSearchParams({password:"meshcore"})});
    const session = await (await fetch("/api/session")).json();
    const {ticket} = await (await fetch("/api/ws-ticket", {method:"POST"})).json();
    const socket = new WebSocket("ws://" + location.hostname + ":" + session.ws_port + session.ws_path +
      "?t=" + ticket, "meshcore-companion-v1");
    socket.binaryType = "arraybuffer";
    const queue = [];
    let wake;
    socket.onmessage = event => {
      const data = new Uint8Array(event.data);
      if (data[0] >= 128) return;
      queue.push([...data]);
      wake?.();
    };
    await new Promise(resolve => socket.onopen = resolve);
    const read = async () => {
      while (!queue.length) await new Promise(resolve => wake = resolve);
      return queue.shift();
    };
    const replies = [];
    for (const data of frames) {
      socket.send(Uint8Array.from(data));
      // A factory reset has no reply.
      if (data[0] === 51) continue;
      const rows = [await read()];
      // Contacts come one frame each, up to the end frame.
      if (data[0] === 4) while (rows.at(-1)[0] !== 4) rows.push(await read());
      replies.push(rows);
    }
    socket.close();
    // Fails after `set web.enabled 0`.
    await fetch("/api/logout", {method:"POST"}).catch(() => {});
    return replies;
  }, frames);
}
const text = value => [...Buffer.from(value)];
const cli = line => [66, ...text(line)];
const answerOf = rows => Buffer.from(rows[0].slice(1)).toString();
// The radio as it starts, with its queued messages.
const freshRadio = page => ask(page, [[51, ...text("reset")]]);
const answer = (page, text) => page.locator("#localTranscript").getByText(text, {exact:true}).waitFor();

async function runCases(cases) {
  const browser = await chromium.launch({channel:process.env.BROWSER_CHANNEL || "chrome"});
  let failed = 0;
  const only = process.argv[3];
  // SHARD=1/2 runs every second case, so that two mocks can share the work. It keeps the order.
  const [part, parts] = (process.env.SHARD || "1/1").split("/").map(Number);
  const chosen = Object.entries(cases).filter(([name]) => !only || name.includes(only))
    .filter((_, i) => i % parts === part - 1);
  for (const [name, body] of chosen) {
    const errors = [], contexts = [];
    const watch = page => {
      page.on("pageerror", error => errors.push(error.message));
      // The page must work under the policy that the radio sends with it.
      page.on("console", message => {
        if (!page.mayBreakPolicy && /Content Security Policy/i.test(message.text())) errors.push(message.text());
      });
      page.setDefaultTimeout(8000);
    };
    // Each context is a browser of its own.
    const open = async options => {
      const context = await browser.newContext({viewport:{width:1280, height:800}, ...options});
      if (!options?.firstVisit) await context.addInitScript(() => { try { localStorage.setItem("aboutData", "read"); } catch {} });
      if (!options?.folded) await unfolded(context);
      context.on("page", watch);
      contexts.push(context);
      return context.newPage();
    };
    const page = await open();
    const start = Date.now();
    try {
      await body(page, open);
      assert.deepEqual(errors, []);
      console.log("ok   " + name + " (" + ((Date.now() - start) / 1000).toFixed(1) + " s)");
    } catch (error) {
      failed++;
      console.log("FAIL " + name);
      console.log(error.stack);
      if (errors.length) console.log(errors);
    } finally {
      // Free the radio for the next case, also when this one left a dialog open or an update running.
      await radio({resume:true, web:true, update_page:false});
      for (const context of contexts) {
        await context.request.post(url + "/api/logout", {headers:{origin:url}}).catch(() => {});
        await context.close();
      }
    }
  }
  await browser.close();
  if (failed) {
    console.log(failed + " of " + chosen.length + " cases failed");
    process.exitCode = 1;
  } else console.log("All " + chosen.length + " cases passed.");
}

module.exports = {assert, url, tap, connected, login, localLines, run, radio, until, status, chat, showSilent, bubble,
  elsewhere, shorten, blockStorage, ask, text, cli, answerOf, freshRadio, answer, runCases};
