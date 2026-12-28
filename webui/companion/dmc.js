"use strict";

// What a DMC companion has on top of the standard companion settings: the receive filter, Wi-Fi, updates and SNMP.
// All of it goes through the command line of the radio, see docs/companion_filter_reference.md.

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
  return {on:match[1] === "on", counts:match[2].split(" | ").map(part => part.split(": "))};
}

// Returns what loads the panels. Settings calls it when the user opens them, so that they do not slow a connection down.
async function setupDmc({link, read, bind, $, element, readings, confirmAction, isCurrent}) {
  const {localCli} = Companion.cmd;
  const cli = async line => cliReply((await link.request(localCli(line), 29)).body);
  // undefined: this firmware does not have it.
  const probe = async line => {
    const reply = await read(localCli(line), 29);
    try { return reply ? cliReply(reply.body) : undefined; } catch {}
  };
  const loaders = [];

  // ---- Receive filter
  const RULES = 8;
  const filter = filterSummary(await probe("filter") || "");
  $("messageFilter").hidden = !filter;

  function ruleRow(kind, rule) {
    const name = patternIn(rule.pattern), row = element("li", ""), text = element("div", "", "grow");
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
    remove.id = kind + "-remove-" + rule.pattern;
    return [row, () => bind(remove.id, async () => {
      await cli("filter " + kind + " remove " + rule.pattern);
      await loadRules(kind);
      return T`Rule removed.`;
    })];
  }

  async function loadRules(kind) {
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
    } else for (let i = 1; i <= RULES; i++) {
      const reply = await cli("filter " + kind + " get " + i);
      const allowed = kind === "allow" && reply.match(/^(\d+) (.+)$/);
      const rule = allowed ? {passed:Number(allowed[1]), pattern:allowed[2]} : filterRule(reply);
      if (rule) rules.push(rule);
    }
    if (!isCurrent()) return;
    const list = $(kind + "Rules"), rows = rules.map(rule => ruleRow(kind, rule));
    list.replaceChildren(...rows.map(([row]) => row));
    // They need their place in the page first.
    for (const [, ready] of rows) ready();
    if (!rows.length) list.append(element("li", T`No rules.`, "none"));
    $(kind + "Form").hidden = rules.length >= RULES;
    $(kind + "Full").hidden = rules.length < RULES;
  }

  const FORGED = 128;
  let forged = [];
  // Resolves with the number of messages that this rule matched.
  async function loadForged() {
    const hashes = [], run = (await cli("filter forged run")).match(/\d+/)[0];
    const hidden = Number((await cli("filter stats forged")).match(/dropped (\d+)/)?.[1] || 0);
    for (let from = 1; from;) {
      const page = await cli("filter forged list " + from);
      if (page !== "None") hashes.push(...page.replace(/,more: \d+$/, "").split(","));
      from = pageEnd(page);
    }
    if (!isCurrent()) return;
    forged = hashes;
    $("forgedRun").value = run;
    $("forgedCount").textContent = (hashes.length ? T`${hashes.length} of ${FORGED} places in use.` : T`No hashes.`) +
      " " + T`Hidden: ${hidden}`;
    $("forgedWarning").textContent = T`These are real repeaters, so a real sender whose route starts with ${run} of them is hidden too.`;
    $("forgedList").textContent = hashes.join(" ");
    $("forgedClear").hidden = !hashes.length;
    return hidden;
  }

  async function loadFilter() {
    const summary = await cli("filter"), {on, counts} = filterSummary(summary);
    const malformed = await cli("filter malformed"), age = await cli("filter age");
    const first = await cli("filter path first"), madeUp = await loadForged();
    if (!isCurrent()) return;
    $("filterOn").checked = on;
    $("filterMalformed").checked = / on$/.test(malformed);
    $("filterAge").value = age.match(/max (\d+)m/)?.[1] || "";
    $("pathFirst").value = first.match(/first (\d)/)?.[1] || "0";
    $("filterDry").checked = / \(dry-run\)$/.test(summary);
    $("filterDryNote").hidden = !$("filterDry").checked;
    const labels = {Malformed:T`Hidden as broken`, Age:T`Hidden by age`, Path:T`Hidden by repeater`, Sender:T`Hidden by sender`, Text:T`Hidden by text`};
    readings($("filterCounts"), [...counts.map(([name, count]) => [labels[name] || name, count]), [T`Hidden by made-up hops`, madeUp]]);
    for (const kind of ["sender", "text", "allow", "path"]) await loadRules(kind);
    await loadRules("key");
  }

  if (filter) {
    loaders.push(loadFilter);
    bind("filterMain", async () => {
      const age = $("filterAge").value;
      await cli("filter malformed " + ($("filterMalformed").checked ? "on" : "off"));
      await cli("filter age " + (age || "off"));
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
    const added = () => $("filterOn").checked ? T`Rule added.` : T`Rule added. The filter itself is off.`;
    for (const kind of ["sender", "text", "allow"]) bind(kind + "Form", async () => {
      const field = $(kind + "Pattern"), secs = $(kind + "Secs"), share = $(kind + "Share"), limit = Number(field.dataset.bytes);
      const pattern = patternOut(field.value);
      if (!pattern) throw Error(T`Enter a name or text.`);
      if (Companion.byteLength(pattern) > limit) throw Error(T`Too long. The radio keeps up to ${limit} bytes, and a space takes two.`);
      await cli("filter " + kind + " add " + pattern + (secs ? " " + (secs.value || 0) + " " + (share.value || 100) : ""));
      field.value = "";
      if (secs) secs.value = share.value = "";
      await loadRules(kind);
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
      if (what === "add" && new Set([...forged, ...lists.join().split(",")]).size > FORGED) {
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
      readings($("wifiState"), [[T`Status`, T(status)], [T`Address`, ip], ...(names ? [[T`Hardware address`, names]] : [])]);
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

if (typeof module !== "undefined") module.exports = {AirMeter, cliReply, patternOut, patternIn, filterRule, filterSummary, keyRules, hashLists, pageEnd, FORGED_NL};
