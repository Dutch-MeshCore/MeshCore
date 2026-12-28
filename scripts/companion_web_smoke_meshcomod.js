// Ported from agessaman/MeshCore (https://github.com/agessaman/MeshCore), observer-firmware-dev 28a57bb2, MIT License.
"use strict";

const http = require("node:http");

// What the page does differently on meshcomod. Needs its own mock, so that it can run beside
// the other browser tests:
//   python scripts/companion_web_mock.py --port 8081 --ws-port 8766 --interval 1
process.env.MOCK_URL ??= "http://127.0.0.1:8081";
const {
  assert, url, connected, login, localLines, radio, run, until, ask, text, cli, answerOf, freshRadio, answer,
  runCases
} = require("./companion_web_smoke_common.js");

const meshcomod = "4d455348434d" + "00".repeat(26);

// The commands MyMesh::handleCommand and the V4 board answer, without secret reads.
const suggested = [
  "ver", "board", "get freq", "get mac", "get wifi.status", "get wifi.ip", "set wifi.pwd ",
  "set wifi.clear", "wifi.apply", "set pin ", "get snmp.status", "set snmp.community ",
  "get web.status", "get web.enabled", "set web.enabled 0", "set web.enabled 1", "get ws.auth",
  "filter", "filter help", "filter on", "filter off", "filter reset", "filter stats",
  "filter stats malformed", "filter stats age", "filter stats path", "filter stats sender",
  "filter stats text", "filter malformed on", "filter malformed off", "filter age ",
  "filter path list", "filter path add ", "filter path remove ", "filter sender list",
  "filter sender add ", "filter sender remove ", "filter text list", "filter text add ",
  "filter text remove ", "reboot", "poweroff", "shutdown",
  "get name", "set name ", "get radio", "set radio ", "get tx", "set tx ", "get af", "set af ",
  "get dutycycle", "set dutycycle ", "get cad", "set cad on", "set cad off",
  "get radio.rxgain", "set radio.rxgain on", "set radio.rxgain off", "get rxdelay", "set rxdelay ",
  "get multi.acks", "set multi.acks ", "get path.hash.mode", "set path.hash.mode 0",
  "set path.hash.mode 1", "set path.hash.mode 2", "get wifi.ssid", "set wifi.ssid ",
  "get wifi.enabled", "set wifi.enabled 0", "set wifi.enabled 1", "get tz.offset", "set tz.offset ",
  "get snmp", "set snmp on", "set snmp off"
];
const frontEnd = ["get radio.fem.rxgain", "set radio.fem.rxgain on", "set radio.fem.rxgain off"];

// One request with exactly these headers. An aborted connection resolves as "reset".
const http1 = (method, path, headers = {}, body = "") => new Promise((resolve, reject) => {
  const request = http.request(url + path, {method, headers}, response => {
    const chunks = [];
    response.on("data", chunk => chunks.push(chunk));
    response.on("end", () => resolve({status:response.statusCode, headers:response.headers, body:Buffer.concat(chunks)}));
  });
  request.on("error", error => error.code === "ECONNRESET" ? resolve("reset") : reject(error));
  request.end(body);
});

const table = page => page.evaluate(() => localCommands(window.fem).map(row => row[0]));

// The middle of a dot, in one step: the map draws its dots again at any moment.
const dotAt = (page, style) => page.evaluate(style => {
  const box = document.querySelector("#mapView circle" + style).getBoundingClientRect();
  return [box.x + box.width / 2, box.y + box.height / 2];
}, style);

const cases = {
  async "observer is gone"(page) {
    await login(page);
    await page.click("[data-view=device]");
    assert.equal(await page.locator("#observer, #observerEditor").count(), 0);
    assert.doesNotMatch(await page.textContent("#sections"), /Observer/);
    assert.doesNotMatch(await page.textContent("#localQuick"), /Broker|Network status/);
    await page.fill("#localCommand", "get mqtt");
    assert(await page.isHidden("#localSuggestions"));
    assert(!(await localLines(page)).some(line => /mqtt|link\./.test(line)));
  },

  async "console suggests what the radio answers"(page) {
    await login(page);
    await page.click("[data-view=device]");
    assert.deepEqual(await localLines(page), ["get radio.fem.rxgain"]);
    await page.evaluate(() => window.fem = true);
    assert.deepEqual((await table(page)).sort(), [...suggested, ...frontEnd].sort());
    await page.fill("#localCommand", "get radio.fem");
    await page.locator("#localSuggestions").getByText("get radio.fem.rxgain", {exact:true}).waitFor();
    for (const gone of ["memory", "gps", "fan", "stats-radio", "web.password", "set ui.", "set txd",
        "set buzzer", "set adc", "set ble.name", "set int.", "set agc", "set direct"]) {
      await page.fill("#localCommand", gone);
      assert(await page.isHidden("#localSuggestions"), gone);
    }
    assert.doesNotMatch(await page.textContent("#localQuick"), /password/i);
    await run(page, "memory");
    await page.locator("#localTranscript .error").filter({hasText:"Unknown command"}).waitFor();
    await run(page, "get web.enabled");
    await answer(page, "1");
    await run(page, "get web.status");
    await page.locator("#localTranscript").getByText(/^web=on http:.* browsers=1 free=\d+ block=\d+ lowest=\d+$/).waitFor();
    await run(page, "set web.enabled 2");
    await page.locator("#localTranscript .error").getByText("ERR: use 0 or 1", {exact:true}).waitFor();
    // Not suggested. Whoever types one of these learns why it does not work.
    const refused = page.locator("#localTranscript .error").getByText("ERR: only over USB or Bluetooth", {exact:true});
    let count = 0;
    for (const line of ["set ws.auth ticket", "get web.password", "set web.password new-secret", "web.password reset"]) {
      await run(page, line);
      if (line.includes("password")) await page.click("#approve");
      await refused.nth(count++).waitFor();
    }
    assert.doesNotMatch(await page.textContent("#localTranscript"), /new-secret/);
    await run(page, "filter");
    await page.locator("#localTranscript").getByText(/Filter off: Hidden/).waitFor();
    await run(page, "set web.enabled 0");
    await page.locator("#question").getByText("Turn off the web page? This page stops working. " +
      "Turn it on again from another app, or over USB or Bluetooth.", {exact:true}).waitFor();
    await page.keyboard.press("Escape");
    await run(page, "wifi.apply");
    await page.locator("#question").filter({hasText:"wifi.apply"}).waitFor();
    await page.keyboard.press("Escape");
    await page.fill("#localCommand", "set wifi.c");
    await page.press("#localCommand", "Tab");
    assert.equal(await page.inputValue("#localCommand"), "set wifi.clear");
    await page.press("#localCommand", "Enter");
    await page.locator("#question").filter({hasText:"set wifi.clear"}).waitFor();
    await page.keyboard.press("Escape");
    await run(page, "é|shutdown");
    await page.locator("#question").filter({hasText:"Power off"}).waitFor();
    await page.keyboard.press("Escape");
  },

  async "no front end gain on a board without it"(page) {
    await page.addInitScript(() => window.rewrite = data => {
      const probe = window.sent.at(-1);
      if (data[0] === 29 && new TextDecoder().decode(Uint8Array.from(probe.slice(1))) === "get radio.fem.rxgain") {
        return Uint8Array.of(29, ...new TextEncoder().encode("Unknown command"));
      }
    });
    await login(page);
    await page.click("[data-view=device]");
    await page.evaluate(() => window.fem = false);
    await page.fill("#localCommand", "get radio.fem");
    assert(await page.isHidden("#localSuggestions"));
    assert.deepEqual((await table(page)).sort(), [...suggested].sort());
  },

  async "repeater console keeps its own list"(page) {
    await login(page);
    await page.click("#threads strong:text-is('Summit')");
    await page.fill("#remotePassword", "admin");
    await page.press("#remotePassword", "Enter");
    await page.click("[data-panel=cli]");
    for (const line of ["memory", "get adc.multiplier", "set txdelay ", "set direct.txdelay ",
        "set int.thresh ", "set agc.reset.interval ", "gps sync"]) {
      await page.fill("#command", line.slice(0, -1));
      await page.locator("#suggestions b").getByText(line, {exact:true}).waitFor();
    }
    await page.selectOption("#quick", {label:"Change radio"});
    await page.fill("#command", "169.5,62.5,8,5");
    await page.click("#cliRun");
    await page.locator("#question").filter({hasText:"set radio 169.5"}).waitFor();
  },

  async "local radio starts at 300 MHz"(page) {
    await login(page);
    await page.click("[data-view=device]");
    const valid = value => page.locator("#freq").evaluate((input, value) => {
      input.value = value;
      return input.checkValidity();
    }, value);
    assert.equal(await valid("299.999"), false);
    assert.equal(await valid("300"), true);
    // Refused at once, from the quick action and typed, with or without a reply tag.
    const refused = async count => {
      await page.locator("#localTranscript .error").filter({hasText:"Check frequency"}).nth(count - 1).waitFor();
      assert.equal(await page.locator("dialog[open]").count(), 0);
    };
    await page.selectOption("#localQuick", {label:"Change radio"});
    await page.fill("#localCommand", "169.5,62.5,8,5");
    await page.click("#localCliRun");
    await refused(1);
    await page.selectOption("#localQuick", "0");
    await run(page, "set radio 169.5,62.5,8,5");
    await refused(2);
    await run(page, "xx|set radio 299.999,62.5,8,5");
    await refused(3);
    assert(!(await localLines(page)).some(line => line.includes("set radio")));
    await run(page, "set radio 300,62.5,8,5");
    await page.locator("#question").filter({hasText:"set radio 300"}).waitFor();
    await page.keyboard.press("Escape");
  },

  async "Meshcomod is a chat only"(page) {
    await login(page);
    await page.click("[data-view=contacts]");
    await page.locator("#resultCount").getByText("4 saved contacts").waitFor();
    const row = page.locator("#contact-" + meshcomod);
    assert.equal(await row.locator(".favorite").count(), 0);
    await row.locator(".summary").click();
    await page.locator("#contactsTitle").getByText("Meshcomod").waitFor();
    for (const id of ["editContact", "removeContact", "clearPath", "advertPath", "broadcastContact",
        "permit-0", "savePermissions", "telemetrySettings", "record-star-" + meshcomod]) {
      assert.equal(await page.locator("#" + id).count(), 0, id);
    }
    assert.doesNotMatch(await page.textContent("#contactInfo"), /Routing|Telemetry|Last advert/);
    await page.click("#contactChat");
    assert.equal(await page.locator("#chatActions .favorite").count(), 0);
    await page.fill("#body", "help");
    await page.press("#body", "Enter");
    await page.locator("#log .mine").getByText(/Confirmed/).waitFor();
    await page.locator("#log .message:not(.mine)").filter({hasText:"wifi scan"}).first().waitFor();
    // A second round of pushes, for the live message check below.
    await page.waitForTimeout(1500);
    assert.doesNotMatch(await page.textContent("#log"), /repeat|SNR|Direct|path/i);
    assert.equal(await page.locator("#log .path, #log .resend").count(), 0);
    assert.deepEqual(await page.evaluate(() => window.unsolicited), []);
  },

  async "Meshcomod alone is no saved contact"(page) {
    await page.addInitScript(() => window.rewrite = data => {
      // No stored contact and no advert, only the chat of the radio itself.
      if (data[0] === 3 && data[1] !== 0x4d || data[0] === 0x80 || data[0] === 0x8a) return false;
    });
    await login(page);
    await page.click("[data-view=contacts]");
    await page.locator("#noContacts").getByText("No contacts yet").waitFor();
    assert.equal(await page.textContent("#resultCount"), "0 saved contacts");
    // A query finds it, so the empty text goes. A query without a match brings its own.
    await page.fill("#contactSearch", "mesh");
    assert(await page.isHidden("#noContacts"));
    await page.fill("#contactSearch", "zzz");
    await page.locator("#noContacts").getByText("No matches").waitFor();
    await page.fill("#contactSearch", "");
    await page.click("#contact-" + meshcomod + "-chat");
    await page.locator("#title").getByText("Meshcomod").waitFor();
    assert(await page.isVisible("#compose"));
  },

  async "Meshcomod names no hop"(page) {
    await page.addInitScript(() => window.rewrite = data => {
      // River's first hop gets the first byte of the Meshcomod key.
      if (data[0] === 3 && data[1] === 1) data[36] = 0x4d;
    });
    await login(page);
    await page.click("[data-view=contacts]");
    await page.locator("#contact-" + "01".repeat(32) + " .summary").click();
    await page.locator("#contactInfo").getByText("Outbound path · Unknown · 4d → Unknown · 34").waitFor();
  },

  async "session scope covers every app"(page) {
    await login(page);
    await page.click("[data-view=device]");
    assert.match(await page.textContent("#override small"), /Applies to every app connected to this radio\./);
  },

  async "help and credit texts"(page) {
    await page.goto(url);
    assert.match((await page.textContent("#login p")).replace(/\s+/g, " "),
      /Run get web\.password over USB or Bluetooth to see it\./);
    await login(page);
    await page.click("[data-view=device]");
    const about = await page.textContent("#browser");
    assert.match(about, /Page based on the companion web client by agessaman \(MIT\)\./);
    assert.match(about, /agessaman\/MeshCore/);
    assert.equal(await page.locator("#browser a").count(), 0);
  },

  async "0 mV is no battery"(page) {
    await page.addInitScript(() => window.rewrite = data => {
      if (data[0] === 12) data.fill(0, 1, 3);
      if (data[0] === 24 && data[1] === 0) data.fill(0, 2, 4);
      if (data[0] === 0x87) data.fill(0, 8, 10);
    });
    await login(page);
    assert(await page.isHidden("#voltage"));
    await page.click("[data-view=device]");
    await page.locator("#stats dt").getByText("Uptime", {exact:true}).waitFor();
    assert.doesNotMatch(await page.textContent("#details"), /Battery/);
    assert.doesNotMatch(await page.textContent("#stats"), /Battery|Unavailable|0 V/);
    await page.click("[data-view=chats]");
    await page.click("#threads strong:text-is('Summit')");
    await page.fill("#remotePassword", "admin");
    await page.press("#remotePassword", "Enter");
    await page.click("#refreshRemote");
    await page.locator("#reportRows").getByText("Noise floor").waitFor();
    assert.doesNotMatch(await page.textContent("#reportRows"), /Battery|0\.000 V/);
  },

  async "mock answers like the firmware"(page) {
    const bytes = meshcomod.match(/../g).map(pair => parseInt(pair, 16));
    const local = ["get web.password", "SET web.password abcdefgh", "set  web.password", "web.password reset",
      "web.password", "set ws.auth ticket", "set ws.auth"];
    const lines = ["memory", "gps", "set txdelay 1", ...local, "set web.enabled", "set web.enabled 2",
      "xx|get web.enabled", "xx|get tx"];
    const [[info], [unknown], [lookup], [low], rows, ...replies] = await ask(page, [[22, 3], [200], [30, ...bytes],
      // 200 MHz, 62.5 kHz, SF8, CR5
      [11, 0x40, 0x0d, 0x03, 0, 0x24, 0xf4, 0, 0, 8, 5], [4], ...lines.map(cli)]);
    assert.equal(info[1], 27);
    assert.deepEqual(unknown, [1, 1]);
    assert.deepEqual(lookup, [1, 2]);
    assert.deepEqual(low, [1, 6]);
    const contacts = rows.filter(row => row[0] === 3).map(row => Buffer.from(row.slice(1, 33)).toString("hex"));
    assert.equal(contacts.length, rows[0][1] + 1);
    assert.equal(contacts.at(-1), meshcomod);
    assert.deepEqual(replies.map(([row]) => row[0]), lines.map(() => 29));
    assert.deepEqual(replies.map(answerOf), ["Unknown command", "Unknown command", "Error: unsupported",
      ...local.map(() => "ERR: only over USB or Bluetooth"), "ERR: use 0 or 1", "ERR: use 0 or 1", "xx|> 1", "xx|> 17"]);
  },

  async "the HTTP answers are those of the firmware"() {
    const host = new URL(url).host, form = {"content-type":"application/x-www-form-urlencoded"};
    const origin = {origin:url};
    const refused = async (status, error, ...request) => {
      const answer = await http1(...request);
      assert.equal(answer.status, status, request.join(" "));
      assert.deepEqual(JSON.parse(answer.body), {ok:false, error});
      assert.equal(answer.headers["cache-control"], "no-store");
      assert.equal(answer.headers["x-frame-options"], "DENY");
    };
    await refused(421, "invalid_request", "GET", "/", {host:"evil.example"});
    await refused(421, "invalid_request", "POST", "/api/login", {host:"evil.example", ...origin});
    await refused(403, "invalid_request", "POST", "/api/login");
    await refused(403, "invalid_request", "POST", "/api/logout", {origin:"null"});
    await refused(404, "not_found", "GET", "/x");
    await refused(404, "not_found", "GET", "/api/login");
    await refused(404, "not_found", "POST", "/", origin);
    await refused(404, "not_found", "POST", "/api/logout", {...origin, ...form}, "a=b");
    await refused(404, "not_found", "POST", "/api/login", {...origin, "content-type":"application/json"}, "{}");
    await refused(413, "too_large", "POST", "/api/login", {...origin, ...form}, "password=" + "x".repeat(600));
    await refused(401, "unauthorized", "GET", "/api/session");
    await refused(401, "unauthorized", "POST", "/api/ws-ticket", origin);
    assert.equal(await http1("GET", "/?" + "x".repeat(128)), "reset");
    assert.equal(await http1("GET", "/", Object.fromEntries([...Array(41)].map((_, i) => ["x-" + i, "1"]))), "reset");
    assert.equal(await http1("POST", "/api/login", {...origin, ...form}, "a&a&a&a&a"), "reset");

    // Five wrong passwords lock the login, also for the right one.
    for (let i = 0; i < 4; i++) {
      await refused(401, "bad_password", "POST", "/api/login", {...origin, ...form}, "password=wrong-password");
    }
    for (const password of ["wrong-password", "meshcore"]) {
      const locked = await http1("POST", "/api/login", {...origin, ...form}, "password=" + password);
      assert.equal(locked.status, 429);
      assert.deepEqual(JSON.parse(locked.body), {ok:false, error:"locked", retry_s:5});
    }
    await new Promise(resolve => setTimeout(resolve, 5100));
    const login = await http1("POST", "/api/login", {...origin, ...form}, "password=meshcore");
    assert.deepEqual(JSON.parse(login.body), {ok:true});
    assert.match(login.headers["set-cookie"][0], /^mc_session=[0-9a-f]{32}; Path=\/; HttpOnly; SameSite=Strict$/);
    const cookie = {cookie:login.headers["set-cookie"][0].split(";")[0]};
    const session = JSON.parse((await http1("GET", "/api/session", cookie)).body);
    assert.deepEqual(Object.keys(session), ["ok", "ws_port", "ws_path", "fw", "node"]);
    const ticket = JSON.parse((await http1("POST", "/api/ws-ticket", {...origin, ...cookie})).body);
    assert.deepEqual(Object.keys(ticket), ["ok", "ticket", "ttl_s"]);
    const logout = await http1("POST", "/api/logout", {...origin, ...cookie});
    assert.equal(logout.headers["set-cookie"][0], "mc_session=; Path=/; HttpOnly; SameSite=Strict; Max-Age=0");
    assert.equal((await http1("GET", "/", {host, "accept-encoding":"gzip"})).status, 200);
  },

  async "the page is cached and has a strict policy"(page) {
    const gzip = {"accept-encoding":"gzip, deflate"};
    const first = await http1("GET", "/", gzip);
    assert.equal(first.status, 200);
    assert.equal(first.headers["content-encoding"], "gzip");
    assert.equal(first.headers["cache-control"], "no-cache");
    const policy = first.headers["content-security-policy"];
    // The port of the policy is part of the tag.
    assert.match(first.headers.etag, new RegExp('^"[0-9a-f]{64}-' + policy.match(/\d+$/)[0] + '"$'));
    const again = await http1("GET", "/", {...gzip, "if-none-match":first.headers.etag});
    assert.equal(again.status, 304);
    assert.equal(again.body.length, 0);
    assert.equal(again.headers["content-encoding"], undefined);
    assert.equal(again.headers["content-security-policy"], policy);
    assert.equal((await http1("GET", "/", {...gzip, "if-none-match":'"other"'})).status, 200);
    for (const accept of [{}, {"accept-encoding":"br"}, {"accept-encoding":"gzip;q=0"}]) {
      const plain = await http1("GET", "/", accept);
      assert.equal(plain.status, 406);
      assert.equal(plain.body.toString(), "This page needs a browser that accepts gzip.\n");
    }

    const {hostname} = new URL(url);
    assert.match(policy, new RegExp("; connect-src 'self' ws://" + hostname.replaceAll(".", "\\.") + ":\\d+$"));
    assert.doesNotMatch(policy, /unsafe|\*/);
    page.mayBreakPolicy = true;
    await login(page);
    const tried = await page.evaluate(async () => {
      const script = document.createElement("script");
      script.textContent = "window.injected = true";
      document.body.append(script);
      const element = document.createElement("div");
      element.innerHTML = "<img src=x onerror='window.injected = true'>";
      document.body.append(element);
      const port = Number(location.port) === 1 ? 2 : 1;
      const failed = [];
      addEventListener("securitypolicyviolation", event => failed.push(event.effectiveDirective));
      await fetch("http://" + location.hostname + ":" + port + "/").catch(() => {});
      try { new WebSocket("ws://" + location.hostname + ":" + port + "/"); } catch {}
      await new Promise(resolve => setTimeout(resolve, 300));
      return {injected:window.injected, failed};
    });
    assert.equal(tried.injected, undefined);
    assert.equal(tried.failed.filter(name => name === "connect-src").length, 2);
  },

  async "the mock answers every suggested command"(page) {
    await freshRadio(page);
    const table = await page.evaluate(() => localCommands(true).map(row => row[0]));
    // A value for each suggestion that ends where one is typed. A new one without a value fails here.
    const values = {"set name ":"Trail Radio", "set radio ":"915.125,62.5,8,5", "set tx ":"20", "set af ":"1",
      "set dutycycle ":"50", "set rxdelay ":"0", "set multi.acks ":"1", "set wifi.ssid ":"Trail",
      "set wifi.pwd ":"secret-pass", "set pin ":"123456", "set tz.offset ":"1", "set snmp.community ":"public",
      "filter age ":"60", "filter path add ":"a1", "filter path remove ":"a1", "filter sender add ":"Bob",
      "filter sender remove ":"Bob", "filter text add ":"spam", "filter text remove ":"spam"};
    const lines = table.filter(line => !["reboot", "poweroff", "shutdown"].includes(line)).map(line => {
      if (!line.endsWith(" ")) return line;
      assert(line in values, "No test value for " + line);
      return line + values[line];
    });
    // This one closes the page, so it comes last.
    const off = "set web.enabled 0";
    assert.equal(lines.splice(lines.indexOf(off), 1)[0], off);
    const replies = (await ask(page, lines.map(cli))).map(answerOf);
    const web = {"get web.enabled":"> 1", "set web.enabled 1":"OK", "get ws.auth":"> open",
      "get web.status":"> web=on http://127.0.0.1 browsers=1 free=91816 block=40960 lowest=30000"};
    for (const [line, reply] of Object.entries(web)) assert.equal(replies[lines.indexOf(line)], reply);
    assert.deepEqual((await ask(page, [cli(off)])).map(answerOf), ["OK"]);
    await assert.rejects(fetch(url));
    await radio({web:true});
    assert.equal(replies[lines.indexOf("filter path add a1")], "> Filter: path A1 added");
    assert.deepEqual(lines.map((line, i) => line + " => " + replies[i])
      .filter(row => /=> (> )?(unknown|err|failed|filter: (command |syntax )?error)/i.test(row)), []);
    await freshRadio(page);
  },

  async "turning the web page off ends its session"(page) {
    await login(page);
    await page.click("[data-view=device]");
    await run(page, "set web.enabled 0");
    await page.click("#approve");
    await page.locator("#loginError").getByText("Your session ended. Log in again.", {exact:true}).waitFor();
    await until(async () => (await radio()).length === 0, "the socket is closed");
  },

  async "no path count without receptions"(page) {
    await freshRadio(page);
    await login(page);
    await page.click("#threads button:has-text('Public')");
    // Queued before this browser connected, so no radio log came with it.
    const queued = page.locator("#log .message").filter({hasText:"Radio check"});
    await queued.locator(".path").waitFor();
    assert.equal(await queued.locator(".path").textContent(), "2 hops");
  },

  async "no view says undefined, NaN or null"(page) {
    await freshRadio(page);
    await login(page);
    const clean = async where => assert.equal(await page.evaluate(() => {
      const texts = [document.body.innerText];
      for (const element of document.querySelectorAll("[title], [aria-label], [placeholder], input, textarea")) {
        texts.push(element.title, element.getAttribute("aria-label"), element.getAttribute("placeholder"),
          element.value);
      }
      return texts.join("\n").match(/.{0,40}\b(undefined|NaN|null)\b.{0,40}/g);
    }), null, where);
    const close = () => page.evaluate(() => {
      for (const dialog of document.querySelectorAll("dialog[open]")) dialog.close();
    });
    const dialog = async (opener, where) => {
      await opener.click();
      await page.locator("dialog[open]").waitFor();
      await clean(where);
      await close();
    };

    await page.click("#threads button:has-text('Public')");
    await page.fill("#body", "Walking through");
    await page.press("#body", "Enter");
    await page.locator("#log .mine").getByRole("button", {name:/^heard \d/}).waitFor();
    for (const name of await page.locator("#threads strong").allTextContents()) {
      await page.click("#threads strong:text-is('" + name + "')");
      await clean("chat " + name);
      const paths = page.locator("#log button.path");
      for (let i = 0; i < await paths.count(); i++) await dialog(paths.nth(i), "path in " + name);
      if (await page.isVisible("#chatInfo")) {
        await page.click("#chatInfo");
        await clean("info of " + name);
        await page.click("[data-view=chats]");
      }
    }

    await page.click("#threads strong:text-is('Summit')");
    await page.fill("#remotePassword", "admin");
    await page.press("#remotePassword", "Enter");
    await page.locator("#remoteTools").waitFor();
    for (const panel of await page.locator("#remotePanels button:visible").evaluateAll(
        buttons => buttons.map(button => button.dataset.panel))) {
      await page.click("[data-panel=" + panel + "]");
      await clean("repeater " + panel);
      if (panel === "cli") continue;
      await page.click("#refreshRemote");
      await page.locator("#reportTime").filter({hasText:"Updated"}).waitFor();
      await clean("repeater " + panel + " report");
    }

    // A contact row shows its record. A channel row opens the chat, its Details button the record.
    for (const [view, open] of [["contacts", "#people .summary, #heard .summary"], ["channels", "#groups button.link"]]) {
      await page.click("[data-view=" + view + "]");
      const rows = page.locator(open);
      assert(await rows.count() > 1, view);
      for (let i = 0; i < await rows.count(); i++) {
        await rows.nth(i).click();
        await clean(view + " row " + i);
      }
    }
    await page.click("[data-view=contacts]");
    await dialog(page.locator("#newContact"), "new contact");
    await page.click("[data-view=channels]");
    await dialog(page.locator("#newChannel"), "new channel");
    await page.click("[data-view=device]");
    await page.locator("#stats dt").first().waitFor();
    await clean("settings");
  },

  // Keep this one last: it renames the node and adds a contact and a channel.
  async "names with markup stay text"(page) {
    const bad = "<img src=x onerror=self.p=1>";
    await page.addInitScript(bad => window.rewrite = data => {
      // Replace the text of every incoming message.
      const head = data[0] === 17 ? 11 : data[0] === 16 ? 16 : 0;
      if (!head) return;
      const text = new TextEncoder().encode(data[0] === 17 ? bad + ": hi @[" + bad + "]" : bad);
      return Uint8Array.of(...data.slice(0, head), ...text);
    }, bad);
    const clean = async () => {
      assert.equal(await page.locator("img").count(), 0);
      assert.equal(await page.evaluate(() => window.p), undefined);
    };
    const shows = selector => page.locator(selector).filter({hasText:bad}).first().waitFor();
    await login(page);
    await page.click("[data-view=device]");
    await page.fill("#name", bad);
    await page.click("#identity button");
    await shows("#node");
    await run(page, "get name");
    await answer(page, bad);
    await clean();
    await page.click("[data-view=contacts]");
    await page.click("#newContact");
    await page.fill("#contactKey", "ee".repeat(32));
    await page.fill("#contactName", bad);
    await page.click("#saveContact");
    await shows("#contactsTitle");
    await page.click("[data-view=channels]");
    await page.click("#newChannel");
    await page.click("#byKey");
    await page.fill("#channelName", bad);
    await page.fill("#secret", "cd".repeat(16));
    await page.click("#saveChannel");
    await shows("#channelsTitle");
    await page.click("#channelChat");
    await page.fill("#body", bad);
    await page.press("#body", "Enter");
    await shows("#log .mine");
    await clean();
    // Everything now comes back from the radio.
    await page.reload();
    await connected(page);
    await shows("#node");
    await shows("#threads strong");
    await page.click("#threads strong:text-is('Public')");
    await shows("#log .message:not(.mine) .sender");
    await shows("#log .message:not(.mine) .mention");
    await clean();
    for (const view of ["contacts", "channels", "device"]) {
      await page.click("[data-view=" + view + "]");
      await shows("#" + view);
      await clean();
    }
  },

  async "chats with the newest message first"(page) {
    await freshRadio(page);
    await login(page);
    const chats = () => page.locator("#threads strong").allTextContents();
    const time = Math.floor(Date.now() / 1000);
    await radio({messages:[{from:2, text:"River: first", time}]});
    await until(async () => (await chats())[0] === "#ridge", "the channel with a new message on top");
    // A sender with a wrong clock does not stay on top.
    await radio({messages:[{from:0, text:"River: from the future", time:time + 90000}]});
    await until(async () => (await chats())[0] === "Public", "the other channel on top");
    await radio({messages:[{from:2, text:"River: second", time:time - 90000}]});
    await until(async () => (await chats())[0] === "#ridge", "the newest arrival on top");
    await radio({messages:[{from:"05".repeat(6), text:"-", time}, {from:"02".repeat(6), text:"Summit here", time}]});
    await until(async () => (await chats()).slice(2)[0] === "Summit", "a contact with a new message before a favorite");
  },

  async "contacts by time, name and distance"(page) {
    await freshRadio(page);
    await login(page);
    await page.click("[data-view=contacts]");
    const node = (byte, name, ago, lat, lon) => {
      const frame = Buffer.alloc(148);
      frame[0] = 0x8a;
      frame.fill(byte, 1, 33);
      frame[33] = 1;
      frame.write(name, 100);
      frame.writeUInt32LE(Math.floor(Date.now() / 1000) - ago, 132);
      frame.writeInt32LE(Math.round(lat * 1e6), 136);
      frame.writeInt32LE(Math.round(lon * 1e6), 140);
      return radio({push:frame.toString("hex")});
    };
    await node(0xb1, "alpha old", 9000, 47.51, -122.25);
    await node(0xb2, "Bravo new", 10, 48.5, -122.25);
    await node(0xb3, "Charlie ahead", -90000, 47.6, -122.25);
    await node(0xb4, "Delta nowhere", 100, 0, 0);
    await page.locator("#heard").getByText("Delta nowhere", {exact:true}).waitFor();
    const heard = async () => (await page.locator("#heard strong").allTextContents()).filter(name => /^(alpha|Bravo|Charlie|Delta)/.test(name));
    const saved = () => page.locator("#people strong").allTextContents();
    // Leaving the page and coming back sorts again, not each new advert.
    await page.click("[data-view=chats]");
    await page.click("[data-view=contacts]");
    assert.equal(await page.inputValue("#order"), "heard");
    assert.deepEqual(await heard(), ["Bravo new","Delta nowhere","alpha old","Charlie ahead"]);
    await page.selectOption("#order", "name");
    assert.deepEqual(await heard(), ["alpha old","Bravo new","Charlie ahead","Delta nowhere"]);
    // Camp is a favorite.
    assert.deepEqual(await saved(), ["Camp","Meshcomod","River","Summit","Weather Station"]);
    await page.selectOption("#order", "near");
    assert.deepEqual(await heard(), ["alpha old","Charlie ahead","Bravo new","Delta nowhere"]);
    assert.match(await page.locator("#heard li").filter({hasText:"alpha old"}).locator("small").textContent(), / · 1\.1 km N$/);
    assert.match(await page.locator("#heard li").filter({hasText:"Delta nowhere"}).locator("small").textContent(), / · No distance$/);
    await page.reload();
    await connected(page);
    await page.click("[data-view=contacts]");
    assert.equal(await page.inputValue("#order"), "near");
  },

  async "reply and names after an @"(page) {
    await freshRadio(page);
    await login(page);
    const time = Math.floor(Date.now() / 1000);
    await radio({messages:[{from:2, text:"Zoë 🚲: anyone there?", time}, {from:2, text:"Rob: yes", time}, {from:2, text:"Bad]name: hi", time}]});
    await page.click("#threads strong:text-is('#ridge')");
    const row = page.locator("#log .message").filter({hasText:"anyone there?"});
    await row.getByText("Reply", {exact:true}).click();
    assert.equal(await page.inputValue("#body"), "@[Zoë 🚲] ");
    await page.keyboard.type("yes!");
    await page.keyboard.press("Enter");
    const mine = page.locator("#log .mine").filter({hasText:"yes!"});
    await mine.locator(".mention").getByText("@Zoë 🚲", {exact:true}).waitFor();
    assert.equal(await mine.locator(".reply").count(), 0);

    const names = () => page.locator("#names button").allTextContents();
    await page.focus("#body");
    await page.keyboard.type("Hi @");
    // Who wrote last comes first. A name that would break the tag is left out, and so is this radio.
    assert.deepEqual(await names(), ["Rob","Zoë 🚲","River"]);
    await page.keyboard.type("r");
    assert.deepEqual(await names(), ["Rob","River"]);
    await page.keyboard.type("i");
    await page.keyboard.press("Tab");
    assert.equal(await page.inputValue("#body"), "Hi @[River] ");
    assert(await page.isHidden("#names"));
    assert(await page.locator("#body").evaluate(el => document.activeElement === el));
    await page.keyboard.type("and @ro");
    await page.click("#names button");
    assert.equal(await page.inputValue("#body"), "Hi @[River] and @[Rob] ");
    // An address is no tag. Escape closes the list, and Tab then leaves the field as always.
    await page.fill("#body", "mail me@r");
    assert(await page.isHidden("#names"));
    await page.fill("#body", "@r");
    await page.keyboard.press("Escape");
    assert(await page.isHidden("#names"));
    assert.equal(await page.inputValue("#body"), "@r");
    await page.keyboard.press("Tab");
    assert(!await page.locator("#body").evaluate(el => document.activeElement === el));
    // Enter sends what is there, also with the list open.
    await page.fill("#body", "at 5 @ro");
    await page.press("#body", "Enter");
    await page.locator("#log .mine").filter({hasText:"at 5 @ro"}).waitFor();
    assert(await page.isHidden("#names"));
    // Only in channels.
    await page.click("#threads strong:text-is('River')");
    await page.fill("#body", "@r");
    assert(await page.isHidden("#names"));
    assert.equal(await page.locator("#log .reply").count(), 0);
    await page.fill("#body", "");
  },

  async "map math"(page) {
    await page.goto(url);
    const result = await page.evaluate(() => {
      const at = (lat, lon) => ({lat, lon});
      return {
        valid:[at(52,5),at(0,5),at(-90,180)].map(hasPosition),
        invalid:[at(0,0),at(91,5),at(52,181),at(2147.4,-2147.4),at(NaN,1),{}].map(hasPosition),
        away:[
          distanceFrom(at(52.3702,4.8952),at(51.9244,4.4777)),  // Amsterdam to Rotterdam, 57 km
          distanceFrom(at(52,5),at(52.005,5)), distanceFrom(at(52,5),at(52,5.05)),
          distanceFrom(at(0,179.9),at(0,-179.9)), distanceFrom(at(52,5),at(52,5))
        ],
        turns:[190,-190,180,540,0].map(wrap),
        link:mapLink(at(52.1,-5.2))
      };
    });
    assert.deepEqual(result.valid, [true,true,true]);
    assert.deepEqual(result.invalid, [false,false,false,false,false,false]);
    assert.deepEqual(result.away, ["57 km SW","556 m N","3.4 km E","22 km E","Same position"]);
    assert.deepEqual(result.turns, [-170,170,-180,-180,0]);
    assert.equal(result.link, "https://www.openstreetmap.org/?mlat=52.1&mlon=-5.2#map=14/52.1/-5.2");
  },

  async "map of the contacts"(page) {
    await freshRadio(page);
    const outside = [];
    page.on("request", request => { if (!request.url().startsWith(url)) outside.push(request.url()); });
    await login(page);
    await page.click("[data-view=contacts]");
    await page.click("#openMap");
    const names = async () => (await page.locator("#mapView text").allTextContents()).slice(0, -1).sort();
    await until(async () => (await names()).includes("Summit"), "the names on the map");
    for (const name of ["Camp","Summit","Trailhead"]) assert((await names()).includes(name), name);
    assert(!(await names()).includes("Weather Station"));
    assert(!(await names()).includes("Meshcomod"));
    assert.match(await page.textContent("#mapCount"), /^\d contacts on the map · 1 without a position$/);

    // A click on a dot tells who it is. A drag moves the map and chooses nothing.
    const dot = type => dotAt(page, ".role-" + type);
    const [x, y] = await dot(2);
    await page.mouse.move(x, y);
    await page.mouse.down();
    await page.mouse.move(x - 50, y + 30, {steps:5});
    await page.mouse.up();
    await until(async () => Math.abs((await dot(2))[0] - x + 50) < 8, "the map moves along");
    assert.equal(await page.textContent("#mapInfo"), "");
    await page.mouse.click(...await dot(2));
    await page.locator("#mapInfo strong").getByText("Summit", {exact:true}).waitFor();
    assert.match(await page.textContent("#mapInfo small"), /^Repeater · 11 km NE · /);
    const link = page.locator("#mapInfo a");
    assert.equal(await link.getAttribute("href"), "https://www.openstreetmap.org/?mlat=47.56&mlon=-122.13#map=14/47.56/-122.13");
    assert.equal(await link.getAttribute("rel"), "noopener noreferrer");

    // Buttons, wheel and keys zoom. The scale tells.
    const scale = () => page.locator("#mapView text").last().textContent();
    const first = await scale();
    for (let i = 0; i < 4; i++) await page.click("#mapIn");
    await until(async () => await scale() !== first, "zoom in");
    await page.click("#mapAll");
    await until(async () => await scale() === first, "all in view again");
    await page.hover("#mapView");
    await page.mouse.wheel(0, -900);
    await until(async () => await scale() !== first, "the wheel zooms");
    await page.focus("#mapView");
    for (let i = 0; i < 40; i++) await page.keyboard.press("-");
    for (let i = 0; i < 60; i++) await page.keyboard.press("+");
    await page.keyboard.press("ArrowLeft");
    await page.waitForTimeout(100);
    assert.doesNotMatch(await page.innerHTML("#mapView"), /NaN|Infinity|undefined/);

    // Two dots on one place: a second click takes the other one.
    await page.click("#mapAll");
    await page.waitForTimeout(100);
    const own = await dotAt(page, ".own");
    const chosen = [];
    for (let i = 0; i < 2; i++) {
      await page.mouse.click(...own);
      chosen.push(await page.textContent("#mapInfo strong"));
    }
    assert.deepEqual(chosen.sort(), ["River","Trailhead"]);

    // Positions come from the mesh. A new node with an impossible one is not on the map.
    const node = (byte, name, lat, lon) => {
      const frame = Buffer.alloc(148);
      frame[0] = 0x8a;
      frame.fill(byte, 1, 33);
      frame[33] = 1;
      frame.write(name, 100);
      frame.writeUInt32LE(Math.floor(Date.now() / 1000), 132);
      frame.writeInt32LE(Math.round(lat * 1e6), 136);
      frame.writeInt32LE(Math.round(lon * 1e6), 140);
      return radio({push:frame.toString("hex")});
    };
    const count = async () => (await page.textContent("#mapCount")).match(/\d+/g).map(Number);
    const [before, without] = await count();
    await node(0xb1, "Nowhere", 2000, -2000);
    await until(async () => (await count())[1] === without + 1, "one more without a position");
    await node(0xb2, "<b>Hut</b>", 47.52, -122.2);
    await until(async () => (await count())[0] === before + 1, "one more on the map");
    await until(async () => (await names()).includes("<b>Hut</b>"), "the name as text");
    assert.equal(await page.locator("#mapView b").count(), 0);

    // From the map to the contact and back, with the keyboard.
    await page.mouse.click(...await dot(2));
    await page.click("#mapContact");
    assert(await page.isHidden("#map"));
    await page.locator("#contactsTitle").getByText("Summit", {exact:true}).waitFor();
    await page.locator("#contactInfo").getByText("Position · 47.56, -122.13 · 11 km NE", {exact:true}).waitFor();
    await page.focus("#showOnMap");
    await page.keyboard.press("Enter");
    await page.locator("#mapInfo strong").getByText("Summit", {exact:true}).waitFor();
    await page.keyboard.press("Escape");
    assert(await page.isHidden("#map"));
    assert.deepEqual(outside.filter(address => !address.startsWith("data:")), []);
  },

  async "map background only when asked"(page) {
    await freshRadio(page);
    const asked = [];
    let online = true;
    // Never the real server from a test.
    await page.route(address => address.origin !== new URL(url).origin, route => {
      asked.push({url:route.request().url(), referer:route.request().headers().referer});
      if (!online) return route.abort();
      return route.fulfill({contentType:"image/png", body:Buffer.from(
        "iVBORw0KGgoAAAANSUhEUgAAAAEAAAABCAYAAAAfFcSJAAAADUlEQVR42mNk+M9QDwADhgGAWjR9awAAAABJRU5ErkJggg==", "base64")});
    });
    await login(page);
    await page.click("[data-view=contacts]");
    await page.click("#openMap");
    await page.waitForTimeout(600);
    assert.deepEqual(asked, []);
    assert(!await page.isChecked("#mapBackground"));
    assert(await page.isHidden("#mapCredit"));

    await page.check("#mapBackground");
    await until(() => asked.length > 3, "pictures of the background");
    await page.locator("#mapCredit").getByText("© OpenStreetMap contributors", {exact:true}).waitFor();
    await page.locator("#mapNote").getByText(/The map server sees/).waitFor();
    await page.waitForTimeout(400);
    // The whole map is covered, without gaps or doubles.
    const {box, tiles} = await page.evaluate(() => {
      const rect = el => { const r = el.getBoundingClientRect(); return [r.left, r.top, r.right, r.bottom]; };
      return {box:rect(document.getElementById("mapView")), tiles:[...document.querySelectorAll("#mapTiles img")].map(rect)};
    });
    const area = tiles.reduce((sum, [left, top, right, bottom]) => sum + (right - left) * (bottom - top), 0);
    const edge = i => (i < 2 ? Math.min : Math.max)(...tiles.map(tile => tile[i]));
    assert(edge(0) <= box[0] && edge(1) <= box[1] && edge(2) >= box[2] && edge(3) >= box[3]);
    assert(Math.abs(area - (edge(2) - edge(0)) * (edge(3) - edge(1))) < 1);
    // The place of this radio is on the right picture.
    const own = await dotAt(page, ".own");
    const place = await page.evaluate(([x, y]) => {
      for (const img of document.querySelectorAll("#mapTiles img")) {
        const r = img.getBoundingClientRect();
        if (x < r.left || x >= r.right || y < r.top || y >= r.bottom) continue;
        const [z, i, j] = img.src.match(/(\d+)\/(\d+)\/(\d+)\.png$/).slice(1).map(Number), n = 2 ** z;
        const lon = (i + (x - r.left) / r.width) / n * 360 - 180;
        return [Math.atan(Math.sinh(Math.PI * (1 - 2 * (j + (y - r.top) / r.height) / n))) * 180 / Math.PI, lon];
      }
    }, own);
    assert(Math.abs(place[0] - 47.5) < .005 && Math.abs(place[1] + 122.25) < .005, String(place));

    // A long zoom asks for the pictures at its end, not for all the ones on the way.
    const before = asked.length;
    await page.evaluate(() => { for (let i = 0; i < 12; i++) document.getElementById("mapIn").click(); });
    await page.waitForTimeout(500);
    assert.equal(new Set(asked.slice(before).map(row => row.url.split("/")[3])).size, 1);
    for (const row of asked) {
      assert.match(row.url, /^https:\/\/tile\.openstreetmap\.org\/\d+\/\d+\/\d+\.png$/);
      assert.equal(row.referer, new URL(url).origin + "/");
    }

    // The browser remembers the choice, and forgets it as easily.
    await page.reload();
    await connected(page);
    let count = asked.length;
    await page.waitForTimeout(400);
    assert.equal(asked.length, count);
    await page.click("[data-view=contacts]");
    online = false;
    await page.click("#openMap");
    await page.locator("#mapNote").getByText(/needs internet/).waitFor();
    assert.equal(await page.locator("#mapTiles img:visible").count(), 0);
    assert(await page.locator("#mapView circle.own").isVisible());
    await page.uncheck("#mapBackground");
    assert.equal(await page.locator("#mapTiles img").count(), 0);
    assert(await page.isHidden("#mapCredit"));
    count = asked.length;
    await page.click("#mapAll");
    await page.waitForTimeout(500);
    assert.equal(asked.length, count);
  },

  async "map without the place of this radio"(page) {
    await freshRadio(page);
    await login(page);
    await page.click("[data-view=device]");
    await page.fill("#lat", "0");
    await page.fill("#lon", "0");
    await page.click("#identity .primary");
    await page.locator("#identity output").filter({hasText:"saved"}).waitFor();
    await page.click("[data-view=contacts]");
    await page.click("#openMap");
    await page.locator("#mapCount").getByText(/Set the position of this radio in Settings/).waitFor();
    await page.click("#mapIn");
    await page.waitForTimeout(100);
    assert.equal(await page.locator("#mapView circle.own, #mapView circle.ring").count(), 0);
    assert.doesNotMatch(await page.innerHTML("#mapView"), /NaN|Infinity|undefined/);
  }
};

runCases(cases);
