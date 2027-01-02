"use strict";

// What a DMC companion has on top of the standard companion settings: the receive filter, Wi-Fi, updates and SNMP.
// All of it goes through the command line of the radio, see docs/companion_filter_reference.md.

// The answers to `get ntp.status` and `clock mesh`, for people.
function clockRows(ntp, mesh) {
  const [, secs] = ntp.match(/^synced (\d+)s ago/) || [], [, heard, needed] = mesh.match(/^on, waiting, src (\d+)\/(\d+)/) || [];
  const words = {off:T`Off`, "no Wi-Fi":T`No Wi-Fi`, "waiting for an answer":T`Waiting for an answer`, "wrong time from the server":T`The server gives a wrong time`};
  return [[T`Over Wi-Fi`, secs ? T`In step, last answer ${duration(secs)} ago` : words[ntp] || ntp],
    [T`From the mesh`, mesh.startsWith("off") ? T`Off` : needed ? T`Waiting, ${heard} of ${needed} nodes heard`
      : mesh.startsWith("on, synced") ? T`The mesh set the clock` : T`Not needed, the clock was set already`]];
}

// Without the mark that starts a reply. An answer that says no is an error.
function cliReply(body) {
  const text = body.replace(/^>\s?/, "").trim();
  if (/^(err(or)?\b|failed$|unknown command|filter: (error|syntax error|command error))/i.test(text)) {
    throw Error(text.replace(/^(filter: )?(syntax )?err(or)?[:,]?\s*/i, "") || text);
  }
  return text;
}

// The command line splits at spaces, so a space in a pattern goes as \s.
const patternOut = text => text.trim().replace(/\s/g, "\\s");
const patternIn = text => text.replace(/\\s/g, " ");

// "> <secs> <prob> <hidden> <let through> <pattern>", or "> empty".
function filterRule(text) {
  const match = text.match(/^(\d+) (\d+) (\d+) (\d+) (.+)$/);
  return match && {secs:Number(match[1]), share:Number(match[2]), hidden:Number(match[3]), passed:Number(match[4]), pattern:match[5]};
}

// "A1B2C3D4 block: 3, 1122334455667788 600s: 12, more: 7"
const keyRules = text => [...text.matchAll(/([0-9A-F]+) (?:block|(\d+)s): (\d+)/g)]
  .map(([,pattern,secs,hidden]) => ({pattern, secs:Number(secs || 0), hidden:Number(hidden)}));

// The hops that the Dutch spam generator makes up. The only copy in the page. It must follow FORGED_HOPS_NL in the
// Toolbox (src/lib/config/filterCommands.ts); docs/packet_filter_reference.md has the same list.
const FORGED_NL = `011E,01C8,0490,055F,0990,0C1E,1113,133E,238F,2519,3131,38C9,4747,47DD,54B7,5531,57BA,5A1C,
64D4,66C2,6767,6A61,7167,77A8,79E9,7D01,7E57,8364,8888,89E4,8B47,94F0,9633,985D,9A31,A299,
A303,AD3F,B133,B464,B4F5,BF0C,CCE5,D2AF,D2DE,DED4,E280,F0CB,F1E4,F4CD,F6C1,FB74`;

// Hashes as people paste them: with commas, spaces or lines between them, or as the commands of the manual.
// Returns lists that each fit one command of 157 characters.
function hashLists(text) {
  const hashes = text.replace(/filter\s+forged\s+add/gi, " ").split(/[\s,;]+/).filter(Boolean).map(hash => hash.toUpperCase());
  const wrong = hashes.find(hash => !/^([0-9A-F]{4}|[0-9A-F]{6})$/.test(hash));
  if (wrong) throw Error(T`“${wrong}” is not a hash. A hash has 4 or 6 hex characters.`);
  const unique = [...new Set(hashes)], lists = [];
  while (unique.length) lists.push(unique.splice(0, 19).join());
  return lists;
}

// "011E,01C8,more: 40": goes on at number 40.
const pageEnd = text => Number(text.match(/more: (\d+)$/)?.[1] || 0);

function filterSummary(text) {
  const match = text.match(/^Filter (on|off): Hidden \[ (.*) \]/);
  if (!match) return null;
  return {on:match[1] === "on", dry:text.endsWith(" (dry-run)"), counts:match[2].split(" | ").map(part => part.split(": "))};
}

const RULE_KINDS = ["sender", "text", "sig", "allow", "path", "key"];

// A signature in words: "sender=Bot* hops=0-3" -> "Name: Bot* · Number of hops: 0-3".
function signatureText(conditions) {
  const names = {sender:T`Name`, text:T`Text`, path:T`Repeater`, hops:T`Number of hops`};
  return conditions.split(" ").map(part => names[part.split("=")[0]] + ": " + patternIn(part.slice(part.indexOf("=") + 1))).join(" · ");
}

// The rules of one kind, with their counts. cli: sends a line and resolves with the answer.
async function filterRules(cli, kind) {
  const rules = [];
  if (kind === "path") {
    const list = await cli("filter path list");
    // With large numbers this one can be cut off, the list cannot.
    const counts = new Map((await cli("filter stats path")).split(", ").map(part => part.split(": ")));
    if (list !== "None") for (const pattern of list.split(",")) rules.push({pattern, hidden:Number(counts.get(pattern) || 0)});
  } else if (kind === "key") {
    for (let from = 1; from;) {
      const page = await cli("filter stats key " + from);
      rules.push(...keyRules(page));
      from = pageEnd(page);
    }
  } else {
    const used = placesOf(kind) > 8 ? Number((await cli("filter rules")).match(RegExp(kind + " (\\d+)/"))[1]) : 8;
    for (let i = 1; i <= placesOf(kind) && rules.length < used; i++) {
      const reply = await cli("filter " + kind + " get " + i);
      if (kind === "sig") {
        const [, hidden, pattern] = reply.match(/^(\d+) (.+)$/) || [];
        if (pattern) rules.push({slot:i, pattern, hidden:Number(hidden)});
        continue;
      }
      const allowed = kind === "allow" && reply.match(/^(\d+) (.+)$/);
      const rule = allowed ? {passed:Number(allowed[1]), pattern:allowed[2]} : filterRule(reply);
      if (rule) rules.push(rule);
    }
  }
  return rules;
}

async function forgedHops(cli) {
  const hashes = [], run = Number((await cli("filter forged run")).match(/\d+/)[0]);
  for (let from = 1; from;) {
    const page = await cli("filter forged list " + from);
    if (page !== "None") hashes.push(...page.replace(/,more: \d+$/, "").split(","));
    from = pageEnd(page);
  }
  return {hashes, run};
}

// "Echo: max 60m, hidden 12", or that it is off.
const echoCounts = text => text?.match(/max (\d+)m, hidden (\d+)/) || [];

// The switches of the filter, as the radio has them.
async function filterSwitches(cli) {
  const {on, dry, counts} = filterSummary(await cli("filter"));
  const malformed = await cli("filter malformed"), age = await cli("filter age"), first = await cli("filter path first");
  const [, echo = 0, echoes = 0] = echoCounts(await cli("filter echo"));
  return {on, dry, counts, malformed:/ on$/.test(malformed), age:Number(age.match(/max (\d+)m/)?.[1] || 0), echo:Number(echo), echoes:Number(echoes),
    first:Number(first.match(/first (\d)/)?.[1] || 0)};
}

// The whole filter with the names and the order of a template, and whether it only counts.
async function readFilter(cli) {
  const switches = await filterSwitches(cli), rules = {};
  for (const kind of RULE_KINDS) rules[kind] = await filterRules(cli, kind);
  return wholeFilter(switches, rules, await forgedHops(cli));
}

function wholeFilter({on, dry, malformed, age, echo, first}, rules, {hashes, run}) {
  const pattern = rule => rule.pattern, timed = ({pattern, secs, share}) => ({pattern, secs, prob:share});
  return {enabled:on, malformed, ageMins:age, echoMins:echo, pathFirst:first, senders:rules.sender.map(timed), texts:rules.text.map(timed),
    signatures:rules.sig.map(pattern), allows:rules.allow.map(pattern), paths:rules.path.map(pattern), keyRules:rules.key.map(({pattern, secs}) => ({prefix:pattern, secs})),
    forgedHops:hashes, forgedRun:run, dry};
}

// The ready-made choices as this firmware has them, for a page without internet. The Toolbox has the latest of each.
const NAMES_NL = ["DeBaron*", "VluggeJapie*", "Robin[0-9]*", "ClownBassie*", "Adriaan[0-9]*", "B2-[0-9]*"].map(pattern => ({pattern}));
const FILTER_CHOICES = {
  "broken-and-late":{enabled:true, malformed:true, ageMins:60},
  "spam-persona-names":{enabled:true, senders:NAMES_NL},
  "spam-dutch-channels":{enabled:true, malformed:true, senders:NAMES_NL, texts:[{pattern:"\\s\\s$"}, {pattern:"^[^!-~]{9,64}$"}],
    forgedHops:FORGED_NL.split(/,\s*/)}
};

// Equal for filters that do the same.
const filterPrint = filter => JSON.stringify([!!filter.dry, filter.malformed, filter.ageMins, filter.echoMins, filter.pathFirst, filter.forgedHops.length && filter.forgedRun,
  ...["senders", "texts", "signatures", "allows", "paths", "keyRules", "forgedHops"].map(kind => filter[kind].map(rule => JSON.stringify(rule)).sort())]);
const hasRules = filter => ["senders", "texts", "signatures", "allows", "paths", "keyRules", "forgedHops"].some(kind => filter[kind].length);
// Which choice the radio has. last: {id, print} of the one that this browser set, for a list that changed since.
function filterChoice(filter, last) {
  const print = filterPrint(filter);
  if (last?.print === print && FILTER_CHOICES[last.id]) return last.id;
  return Object.keys(FILTER_CHOICES).find(id => filterPrint(filterSettings(FILTER_CHOICES[id], () => {}).settings) === print) || "own";
}

// Returns what loads the panels. Settings calls it when the user opens them, so that they do not slow a connection down.
async function setupDmc({link, read, bind, $, element, readings, confirmAction, isCurrent, tuning}) {
  const {localCli} = Companion.cmd;
  const cli = async line => cliReply((await link.request(localCli(line), 29)).body);
  // undefined: this firmware does not have it.
  const probe = async line => {
    const reply = await read(localCli(line), 29);
    try { return reply ? cliReply(reply.body) : undefined; } catch {}
  };
  const loaders = [];

  // ---- Receive filter
  const filter = filterSummary(await probe("filter") || "");
  $("filterQuick").hidden = $("messageFilter").hidden = $("filterTemplates").hidden = !filter;
  const known = {}, full = {};

  const lastChoice = () => { try { return JSON.parse(localStorage.getItem("filterChoice")); } catch {} };
  const aboutChoice = () => $("filterAbout").textContent = {
    "broken-and-late":T`Hides damaged messages, and messages more than an hour old or ahead. Senders with a wrong clock go missing too.`,
    "spam-persona-names":T`Hides the names that the Dutch spam uses, such as DeBaron and VluggeJapie.`,
    "spam-dutch-channels":T`Hides those names, damaged messages, and messages with made-up hops. Now and then a real sender goes missing too.`,
    own:T`Uses the rules that you made yourself.`
  }[$("filterChoice").value] || "";
  const nowFilter = () => wholeFilter(full.switches, full, full.forged);
  function showChoice() {
    if (!full.switches || !full.forged || RULE_KINDS.some(kind => !full[kind])) return;
    $("filterChoice").value = full.switches.on ? filterChoice(nowFilter(), lastChoice()) : "off";
    $("filterChoice").disabled = false;
    aboutChoice();
    $("filterHidden").textContent = full.switches.on ? T`Hidden: ${full.switches.counts.reduce((sum, [, count]) => sum + Number(count), full.forged.hidden + full.switches.echoes)}` : "";
  }

  function ruleRow(kind, rule) {
    const name = rule.slot ? signatureText(rule.pattern) : patternIn(rule.pattern), row = element("li", ""), text = element("div", "", "grow");
    const parts = [];
    if (rule.secs !== undefined) parts.push(rule.secs ? T`Shows one per ${rule.secs} s` : T`Hides all`,
      ...(rule.share < 100 ? [T`${rule.share}% of the matches`] : []));
    if (rule.hidden !== undefined) parts.push(T`Hidden: ${rule.hidden}`);
    if (rule.passed || rule.hidden === undefined) parts.push(T`Shown: ${rule.passed}`);
    text.append(element("code", name), element("small", parts.join(" · ")));
    const remove = element("button", T`Remove`);
    remove.type = "button";
    remove.setAttribute("aria-label", T`Remove ${name}`);
    row.append(text, remove);
    row.className = "bar";
    remove.id = kind + "-remove-" + (rule.slot || rule.pattern);
    return [row, () => bind(remove.id, async () => {
      await cli("filter " + kind + " remove " + (rule.slot || rule.pattern));
      await loadRules(kind);
      return T`Rule removed.`;
    })];
  }

  async function loadRules(kind) {
    const rules = await filterRules(cli, kind);
    if (!isCurrent()) return;
    full[kind] = rules;
    known[kind] = rules.map(rule => rule.pattern);
    const list = $(kind + "Rules"), rows = rules.map(rule => ruleRow(kind, rule));
    list.replaceChildren(...rows.map(([row]) => row));
    // They need their place in the page first.
    for (const [, ready] of rows) ready();
    if (!rows.length) list.append(element("li", T`No rules.`, "none"));
    $(kind + "Form").hidden = rules.length >= placesOf(kind);
    $(kind + "Full").hidden = rules.length < placesOf(kind);
    showChoice();
  }

  const FORGED = 128;
  // Resolves with the number of messages that this rule matched.
  async function loadForged() {
    const {hashes, run} = await forgedHops(cli);
    const hidden = Number((await cli("filter stats forged")).match(/dropped (\d+)/)?.[1] || 0);
    if (!isCurrent()) return;
    known.forged = hashes;
    full.forged = {hashes, run, hidden};
    $("forgedRun").value = run;
    $("forgedCount").textContent = (hashes.length ? T`${hashes.length} of ${FORGED} places in use.` : T`No hashes.`) +
      " " + T`Hidden: ${hidden}`;
    $("forgedWarning").textContent = T`These are real repeaters, so a real sender whose route starts with ${run} of them is hidden too.`;
    $("forgedList").textContent = hashes.join(" ");
    $("forgedClear").hidden = !hashes.length;
    showChoice();
    return hidden;
  }

  async function loadFilter() {
    const switches = await filterSwitches(cli), {on, dry, counts, malformed, age, echo, echoes, first} = switches;
    full.switches = switches;
    const madeUp = await loadForged();
    if (!isCurrent()) return;
    $("filterOn").checked = on;
    $("filterMalformed").checked = malformed;
    $("filterAge").value = age || "";
    $("filterEcho").value = echo || "";
    $("pathFirst").value = first;
    $("filterDry").checked = dry;
    $("filterDryNote").hidden = !$("filterDry").checked;
    const labels = {Malformed:T`Hidden as broken`, Age:T`Hidden by age`, Path:T`Hidden by repeater`, Sender:T`Hidden by sender`, Text:T`Hidden by text`};
    readings($("filterCounts"), [...counts.map(([name, count]) => [labels[name] || name, count]), [T`Hidden by made-up hops`, madeUp], [T`Hidden as repeated`, echoes]]);
    for (const kind of RULE_KINDS) await loadRules(kind);
  }

  if (filter) {
    loaders.push(loadFilter);
    $("filterChoice").disabled = true;
    $("filterChoice").onchange = aboutChoice;
    bind("filterQuick", async () => {
      const id = $("filterChoice").value, start = FILTER_CHOICES[id];
      if ($("filterChoice").disabled) throw Error(T`Wait for the current operation to finish, then try again.`);
      if (!start) {
        await cli("filter " + (id === "own" ? "on" : "off"));
        await loadFilter();
        if (id === "off") return T`The filter is off. Your rules stay on the radio.`;
        return hasRules(nowFilter()) ? T`Filter saved.` : T`The filter is on, but it has no rules yet.`;
      }
      const now = nowFilter();
      if (hasRules(now) && filterChoice(now, lastChoice()) === "own" &&
        !await confirmAction(T`This replaces the filter rules that are on this radio now. To keep them, save them first with Save and Restore.`, T`Replace rules`)) return showChoice();
      let settings, latest = true;
      try {
        settings = readTemplate(await fetchTemplate(id + ".json", 5000)).settings;
      } catch {
        latest = false;
        settings = filterSettings(start, () => {}).settings;
      }
      if (!isCurrent()) return;
      const lines = templateLines(settings, {sender:[], text:[], sig:[], allow:[], path:[], key:[], forged:[]});
      try {
        await cli("filter reset");
        for (const line of lines) await cli(line);
      } finally {
        if (isCurrent()) await loadFilter();
      }
      try { localStorage.setItem("filterChoice", JSON.stringify({id, print:filterPrint(nowFilter())})); } catch {}
      showChoice();
      return latest ? T`Filter saved.` : T`Filter saved, with the list from this firmware. With internet you get the latest list.`;
    });
    bind("filterMain", async () => {
      const age = $("filterAge").value;
      await cli("filter malformed " + ($("filterMalformed").checked ? "on" : "off"));
      await cli("filter age " + (age || "off"));
      await cli("filter echo " + ($("filterEcho").value || "off"));
      await cli("filter path first " + (Number($("pathFirst").value) || "off"));
      await cli("filter forged run " + $("forgedRun").value);
      // Before the filter goes on, so that nothing is hidden in between.
      await cli("filter dryrun " + ($("filterDry").checked ? "on" : "off"));
      await cli("filter " + ($("filterOn").checked ? "on" : "off"));
      await loadFilter();
      return T`Filter saved.`;
    });
    bind("filterRefresh", async () => {
      await loadFilter();
      return T`Filter updated.`;
    });
    const short = field => {
      const pattern = patternOut(field.value), limit = Number(field.dataset.bytes);
      if (Companion.byteLength(pattern) > limit) throw Error(T`Too long. The radio keeps up to ${limit} bytes, and a space takes two.`);
      return pattern;
    };
    const added = () => $("filterOn").checked ? T`Rule added.` : T`Rule added. The filter itself is off.`;
    for (const kind of ["sender", "text", "allow"]) bind(kind + "Form", async () => {
      const field = $(kind + "Pattern"), secs = $(kind + "Secs"), share = $(kind + "Share"), pattern = short(field);
      if (!pattern) throw Error(T`Enter a name or text.`);
      await cli("filter " + kind + " add " + pattern + (secs ? " " + (secs.value || 0) + " " + (share.value || 100) : ""));
      field.value = "";
      if (secs) secs.value = share.value = "";
      await loadRules(kind);
      return added();
    });
    bind("sigForm", async () => {
      const fields = {sender:$("sigSender"), text:$("sigText"), path:$("sigPath"), hops:$("sigHops")};
      const values = {sender:short(fields.sender), text:short(fields.text), path:fields.path.value.trim(), hops:fields.hops.value.trim()};
      const conditions = Object.entries(values).filter(([, value]) => value).map(pair => pair.join("="));
      if (!conditions.length) throw Error(T`Fill in at least one field.`);
      await cli("filter sig add " + conditions.join(" "));
      for (const field of Object.values(fields)) field.value = "";
      await loadRules("sig");
      return added();
    });
    bind("keyForm", async () => {
      const field = $("keyPattern"), secs = $("keySecs");
      // The radio compares up to 16 characters of a key.
      await cli("filter key add " + field.value.trim().slice(0, 16) + " " + (secs.value || 0));
      field.value = secs.value = "";
      await loadRules("key");
      return added();
    });
    const changeHashes = async (what, text, done) => {
      const lists = hashLists(text);
      if (!lists.length) throw Error(T`Enter a hash.`);
      if (what === "add" && new Set([...known.forged, ...lists.join().split(",")]).size > FORGED) {
        throw Error(T`That is more than the ${FORGED} hashes that fit. Nothing was added.`);
      }
      try {
        for (const list of lists) await cli("filter forged " + what + " " + list);
      } finally {
        // Also when a later part is refused: the list shows what the radio has.
        if (isCurrent()) await loadForged();
      }
      return done;
    };
    const addHashes = text => changeHashes("add", text, $("filterOn").checked ? T`Hashes added.` : T`Hashes added. The filter itself is off.`);
    const pasted = async change => {
      const done = await change($("forgedHashes").value);
      $("forgedHashes").value = "";
      return done;
    };
    bind("forgedForm", () => pasted(addHashes));
    bind("forgedRemove", () => pasted(text => changeHashes("remove", text, T`Hashes removed.`)));
    $("forgedDutch").textContent = T`Add the list for the Dutch spam generator (${FORGED_NL.split(",").length})`;
    bind("forgedDutch", () => addHashes(FORGED_NL));
    bind("forgedClear", async () => {
      if (!await confirmAction(T`Erase the list of made-up hops on this radio?`, T`Clear list`)) return;
      await cli("filter forged clear");
      await loadForged();
      return T`List cleared.`;
    });
    bind("pathForm", async () => {
      const field = $("pathPattern");
      await cli("filter path add " + field.value.trim());
      field.value = "";
      await loadRules("path");
      return added();
    });
    // The patterns of each kind on the radio.
    const have = async () => {
      for (const kind of RULE_KINDS) await loadRules(kind);
      await loadForged();
      return known;
    };
    setupTemplates({bind, $, element, readings, confirmAction, isCurrent, cli, have, reload:loadFilter});
    bind("filterReset", async () => {
      if (!await confirmAction(T`Erase all filter settings and rules on this radio?`, T`Reset filter`)) return;
      await cli("filter reset");
      await loadFilter();
      return T`Filter reset.`;
    });
  }

  // ---- Wi-Fi
  const ssid = await probe("get wifi.ssid");
  $("wifi").hidden = ssid === undefined;
  if (ssid !== undefined) {
    const known = ssid === "(not set)" ? "" : ssid;
    $("wifiName").value = known;
    $("wifiPassword").value = "";
    loaders.push(async () => {
      const status = await cli("get wifi.status"), ip = await cli("get wifi.ip");
      const names = await probe("get mac");
      const mac = /^wifi (\S+), ble (\S+)$/.exec(names) || [];
      readings($("wifiState"), [[T`Status`, T(status)], [T`Address`, ip], [T`MAC address, Wi-Fi`, mac[1]], [T`MAC address, Bluetooth`, mac[2]]]
        .filter(([, value]) => value));
    });
    bind("wifi", async () => {
      const name = $("wifiName").value, password = $("wifiPassword").value;
      if (Companion.byteLength(name) > 32) throw Error(T`The network name can have up to 32 bytes.`);
      if (password && (Companion.byteLength(password) < 8 || Companion.byteLength(password) > 63)) {
        throw Error(T`A Wi-Fi password has 8 to 63 characters.`);
      }
      if (name !== known && !await confirmAction(T`Use the network “${name}” after the next restart? This page then only works on that network.`, T`Save Wi-Fi`)) return;
      await cli("set wifi.ssid " + name);
      if (password) await cli("set wifi.pwd " + password);
      $("wifiPassword").value = "";
      return T`Wi-Fi saved. Reboot to apply.`;
    });
  }

  // ---- Clock
  const ntp = await probe("get ntp");
  $("clock").hidden = !/^(on|off)$/.test(ntp);
  if (!$("clock").hidden) {
    let had;
    const load = async () => {
      const server = await cli("get ntp.server"), mesh = await cli("clock mesh"), state = await cli("get ntp.status");
      had = {ntp:await cli("get ntp") === "on", server:server === "pool.ntp.org" ? "" : server, mesh:mesh.startsWith("on")};
      if (!isCurrent()) return;
      readings($("clockState"), clockRows(state, mesh));
      $("ntpOn").checked = had.ntp;
      $("ntpServer").value = had.server;
      $("meshTimeOn").checked = had.mesh;
    };
    loaders.push(load);
    bind("clock", async () => {
      const on = $("ntpOn").checked, server = $("ntpServer").value.trim(), mesh = $("meshTimeOn").checked;
      if (server && !/^[a-z\d]+([.-][a-z\d]+)*$/i.test(server)) throw Error(T`Enter a server name such as ${"time.example.org"}, or an IPv4 address.`);
      if (server !== had.server) await cli("set ntp.server " + (server || "none"));
      if (on !== had.ntp) await cli("set ntp " + (on ? "on" : "off"));
      if (mesh !== had.mesh) await cli("clock mesh " + (mesh ? "on" : "off"));
      await load();
      // The first answer takes a moment.
      if (on) setTimeout(async () => {
        try {
          const rows = clockRows(await cli("get ntp.status"), await cli("clock mesh"));
          if (isCurrent()) readings($("clockState"), rows);
        } catch {}
      }, 4000);
      return T`Clock saved.`;
    });
  }

  // ---- Updates
  const branch = await probe("ota branch");
  $("firmwareUpdate").hidden = branch === undefined;
  if (branch !== undefined) {
    const show = text => {
      $("updateChannel").value = / \(build default\)$/.test(text) ? "default" : text;
      $("updateDefault").textContent = T`As built${/ \(build default\)$/.test(text) ? " (" + text.replace(/ \(.*/, "") + ")" : ""}`;
    };
    show(branch);
    bind("updateSave", async () => {
      await cli("ota branch " + $("updateChannel").value);
      show(await cli("ota branch"));
      return T`Update channel saved.`;
    });
    bind("updateCheck", () => cli("ota check"));
    bind("updateNow", async () => {
      if (!await confirmAction(T`Install the newest firmware? The radio restarts and is away for a few minutes.`, T`Install`)) return;
      const reply = await cli("ota update");
      // It starts three seconds after this reply. From then on the radio answers nothing until it restarts.
      if (/installing/.test(reply)) setTimeout(() => {
        if (isCurrent()) link.update(T`Downloading and installing. The radio restarts when it is done.`);
      }, 4000);
      return reply;
    });
  }

  // ---- SNMP
  const snmp = await probe("get snmp");
  $("snmp").hidden = !/^(on|off)$/.test(snmp);
  if (!$("snmp").hidden) {
    $("snmpOn").checked = snmp === "on";
    $("snmpCommunity").value = "";
    loaders.push(async () => {
      const status = await cli("get snmp.status");
      readings($("snmpState"), [[T`Status`, status]]);
    });
    bind("snmp", async () => {
      const community = $("snmpCommunity").value;
      if (/\s/.test(community)) throw Error(T`A community has no spaces.`);
      if (community) await cli("set snmp.community " + community);
      await cli("set snmp " + ($("snmpOn").checked ? "on" : "off"));
      $("snmpCommunity").value = "";
      return T`SNMP saved.`;
    });
  }

  // ---- Listening and sending
  const onOff = on => on ? "on" : "off";
  $("listening").hidden = await probe("get cad") === undefined;
  if (!$("listening").hidden) {
    let known = {};
    const load = async () => {
      const amplifier = await probe("get radio.fem.rxgain"), duty = await cli("get dutycycle");
      known = {cad:await cli("get cad"), "int.thresh":await cli("get int.thresh"), "radio.rxgain":await cli("get radio.rxgain"),
        "radio.fem.rxgain":amplifier, dutycycle:onOff(/auto/.test(duty))};
      if (!isCurrent()) return;
      $("cad").checked = known.cad === "on";
      $("noiseLimit").value = Number(known["int.thresh"]) || "";
      $("rxBoost").checked = known["radio.rxgain"] === "on";
      $("rxAmplifier").checked = amplifier === "on";
      $("rxAmplifier").parentElement.hidden = amplifier === undefined;
      $("dutyAuto").checked = known.dutycycle === "on";
      const part = duty.replace(/ .*/, "");
      $("dutyState").textContent = known.dutycycle === "on" ? T`Now: at most ${part} of the time.`
        : T`Now: at most ${part} of the time, from the airtime factor under Tuning.`;
    };
    loaders.push(load);
    bind("listening", async () => {
      const next = {cad:onOff($("cad").checked), "int.thresh":$("noiseLimit").value || "0", "radio.rxgain":onOff($("rxBoost").checked),
        "radio.fem.rxgain":known["radio.fem.rxgain"] && onOff($("rxAmplifier").checked), dutycycle:onOff($("dutyAuto").checked)};
      for (const [key, value] of Object.entries(next)) {
        if (value === known[key]) continue;
        // Off keeps the limit of this moment. The airtime factor then changes it.
        if (key === "dutycycle") await cli(value === "on" ? "set dutycycle auto" : "set af " + await cli("get af"));
        else await cli("set " + key + " " + value);
      }
      if (tuning && next.dutycycle !== known.dutycycle) {
        tuning.airtime = (await link.request(Companion.cmd.tuning(), 23)).airtime;
        if (isCurrent()) $("airtime").value = tuning.airtime;
      }
      await load();
      return T`Saved.`;
    });
  }

  // ---- Web password
  const asks = await probe("get web.login");
  $("webPassword").hidden = asks === undefined;
  if (asks !== undefined) {
    const show = on => {
      $("webPasswordState").textContent = on ? T`On: this page asks for the web password.`
        : T`Off: anyone on this network can open this page, read the messages and send.`;
      $("webPasswordOff").parentElement.hidden = $("logout").hidden = !on;
      $("endSession").hidden = !on;
    };
    show(asks === "1");
    $("newPassword").value = "";
    bind("webPassword", async () => {
      const password = $("newPassword").value, bytes = Companion.byteLength(password);
      if (bytes < 8 || bytes > 64 || password !== password.trim()) {
        throw Error(T`A web password has 8 to 64 characters, and no space at the start or end.`);
      }
      // It ends every session, this one too, and maybe before its reply.
      link.goodbye = T`The web password is set. Log in with it.`;
      try {
        await cli("set web.password " + password);
      } catch (error) {
        if (isCurrent()) link.goodbye = "";
        throw error;
      }
      $("newPassword").value = "";
      return link.goodbye;
    });
    bind("webPasswordOff", async () => {
      if (!await confirmAction(T`Open this page without a password? Anyone on this network can then read the messages and send.`, T`Turn off`)) return;
      await cli("set web.login 0");
      show(false);
      return T`This page no longer asks for a password.`;
    });
  }

  let loaded = false;
  return async () => {
    if (loaded) return;
    loaded = true;
    try {
      for (const load of loaders) await load();
    } catch (error) {
      loaded = false;
      if (isCurrent()) throw error;
    }
  };
}

// How busy the air is: the part of the last minutes in which the radio sent a packet or heard one. The radio counts
// whole seconds since its start, so a short time says nothing.
class AirMeter {
  constructor(span = 300000, least = 30000) {
    Object.assign(this,{span, least, samples:[]});
  }

  // Returns {used, sent} in percent, or undefined as long as it cannot tell.
  add({txAir, rxAir}, at) {
    const last = this.samples.at(-1);
    // The radio has restarted.
    if (last && (txAir < last.txAir || rxAir < last.rxAir)) this.samples = [];
    this.samples.push({txAir, rxAir, at});
    while (this.samples.length > 2 && at - this.samples[1].at >= this.span) this.samples.shift();
    const first = this.samples[0], time = (at - first.at) / 1000;
    if (at - first.at < this.least) return;
    const part = seconds => Math.min(100, Math.round(seconds / time * 100));
    return {used:part(txAir + rxAir - first.txAir - first.rxAir), sent:part(txAir - first.txAir), minutes:Math.max(1, Math.round(time / 60))};
  }
}

if (typeof module !== "undefined") module.exports = {AirMeter, clockRows, cliReply, patternOut, patternIn, filterRule, filterRules, filterSummary, keyRules, hashLists, pageEnd, FORGED_NL};
