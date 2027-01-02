"use strict";

// Ready-made filter settings, from the DutchMeshCore Toolbox or from a file. The Toolbox describes the format in
// FILTER_TEMPLATES.md. A template holds values and never commands: each value is checked here before it becomes a
// part of one.
const TEMPLATES = "https://toolbox.dutchmeshcore.nl/filter-templates/companion/";
const HASH_PLACES = 128;
// SenderRules.h, on an ESP32.
const placesOf = kind => kind === "sender" || kind === "text" ? 64 : 8;

const templateText = (text, lang) => typeof text === "string" ? text : text[lang] || text.en;

// The values of a filter, checked. need(ok) throws when one is not right. partly: some of them do not work here.
function filterSettings(source, need) {
  const {enabled, malformed = false, ageMins = 0, echoMins = 0, paths = [], pathFirst = 0, senders = [], texts = [], signatures = [], allows = [],
    keyRules = [], forgedHops = [], forgedRun = 3, ...others} = source;

  const number = (value, low, high) => {
    need(Number.isInteger(value) && value >= low && value <= high);
    return value;
  };
  const hex = (value, pattern) => {
    need(typeof value === "string" && pattern.test(value));
    return value.toUpperCase();
  };
  const word = (value, limit) => {
    need(typeof value === "string" && /^[^\s\x00-\x1f\x7f]+$/.test(value) && Companion.byteLength(value) <= limit);
    return value;
  };
  const list = (values, one) => {
    need(Array.isArray(values));
    return values.map(value => one(value ?? {}));
  };
  const rule = limit => ({pattern, secs = 0, prob = 100}) =>
    ({pattern:word(pattern, limit), secs:number(secs, 0, 65535), prob:number(prob, 1, 100)});

  // As the radio writes them: "sender=Bot* text=prize path=A1B2 hops=0-3", each part at most once.
  const signature = value => {
    need(typeof value === "string");
    const parts = value.split(" "), names = parts.map(part => part.split("=")[0]);
    need(new Set(names).size === names.length);
    for (const part of parts) {
      const [, name, text] = part.match(/^(sender|text|path|hops)=(.+)$/) || [];
      if (name === "path") hex(text, /^([0-9a-f]{2}){1,4}$/i);
      else if (name === "hops") need(/^\d{1,2}(-\d{1,2})?$/.test(text));
      else word(text, name === "text" ? 23 : 15);
    }
    return value;
  };

  need(typeof enabled === "boolean" && typeof malformed === "boolean");
  const settings = {enabled, malformed, ageMins:number(ageMins, 0, 10080), echoMins:number(echoMins, 0, 1440), pathFirst:number(pathFirst, 0, 3),
    senders:list(senders, rule(48)), texts:list(texts, rule(64)),
    signatures:list(signatures, signature),
    // This filter has no channels: an exception for one of them would count everywhere.
    allows:list(allows, ({sender, channel}) => channel ? "" : word(sender, 15)).filter(Boolean),
    paths:list(paths, path => hex(path, /^([0-9a-f]{2}){1,4}$/i)),
    keyRules:list(keyRules, ({prefix, secs = 0}) => ({prefix:hex(prefix, /^([0-9a-f]{2}){4,8}$/i), secs:number(secs, 0, 65535)})),
    forgedHops:[...new Set(list(forgedHops, hash => hex(hash, /^([0-9a-f]{2}){2,3}$/i)))], forgedRun:number(forgedRun, 2, 8)};
  return {settings, partly:settings.allows.length < allows.length || Object.keys(others).length > 0};
}

function readTemplate(source) {
  const damaged = Error(T`This is not a filter template, or it is damaged.`);
  const need = ok => { if (!ok) throw damaged; };
  let data;
  need(source.length < 65536);
  try { data = JSON.parse(source); } catch { throw damaged; }
  need(data?.type === "dmc-filter-template" && data.version === 1 && data.settings && typeof data.settings === "object");
  for (const text of [data.name, data.description, data.author]) need(typeof templateText(text || "", "en") === "string");
  const {settings, partly} = filterSettings(data.settings, need);
  const {malformed, ageMins, echoMins, senders, texts, signatures, allows, paths, keyRules, forgedHops} = settings;
  if (!malformed && !ageMins && !echoMins && ![senders, texts, signatures, allows, paths, keyRules, forgedHops].some(values => values.length)) {
    throw Error(T`Nothing in this template works on a companion.`);
  }
  return {name:data.name, description:data.description || "", author:templateText(data.author || "", "en"), settings, partly};
}

// The commands that add a template to what the radio has. have: the patterns of each kind that it has.
// Throws when they do not all fit, so that none of them is sent.
function templateLines(settings, have) {
  const lines = [];
  const missing = (kind, values, pattern, places, label) => {
    const rest = values.filter(value => !have[kind].includes(pattern(value)));
    const over = have[kind].length + rest.length - places;
    if (rest.length && over > 0) throw Error(T`${label}: the radio has room for ${places} and this is ${over} too many. Remove some of yours, or erase the filter first.`);
    return rest;
  };
  if (settings.malformed) lines.push("filter malformed on");
  if (settings.ageMins) lines.push("filter age " + settings.ageMins);
  if (settings.echoMins) lines.push("filter echo " + settings.echoMins);
  if (settings.pathFirst) lines.push("filter path first " + settings.pathFirst);
  for (const [kind, label] of [["sender", T`Senders`], ["text", T`Text`]]) {
    for (const {pattern, secs, prob} of missing(kind, settings[kind + "s"], rule => rule.pattern, placesOf(kind), label)) {
      lines.push(["filter", kind, "add", pattern, secs, prob].join(" "));
    }
  }
  for (const conditions of missing("sig", settings.signatures, one => one, placesOf("sig"), T`My signatures`)) lines.push("filter sig add " + conditions);
  for (const name of missing("allow", settings.allows, name => name, placesOf("allow"), T`Always show`)) lines.push("filter allow add " + name);
  for (const path of missing("path", settings.paths, path => path, placesOf("path"), T`Repeaters`)) lines.push("filter path add " + path);
  for (const {prefix, secs} of missing("key", settings.keyRules, rule => rule.prefix, placesOf("key"), T`Adverts of a node`)) {
    lines.push("filter key add " + prefix + " " + secs);
  }
  if (settings.forgedHops.length) {
    const hashes = missing("forged", settings.forgedHops, hash => hash, HASH_PLACES, T`Made-up hops`);
    lines.push("filter forged run " + settings.forgedRun);
    while (hashes.length) lines.push("filter forged add " + hashes.splice(0, 19).join());
  }
  if (settings.enabled) lines.push("filter on");
  return lines;
}

// What a template does, in words.
function templateRows({malformed, ageMins, echoMins, senders, texts, signatures, allows, paths, pathFirst, keyRules, forgedHops, forgedRun}) {
  const patterns = rules => rules.map(rule => rule.pattern.replace(/\\s/g, " ")).join(", ");
  return [
    [T`Hide broken messages`, malformed && T`Yes`],
    [T`Hide messages older than (minutes)`, ageMins], [T`Hide repeated messages for (minutes)`, echoMins],
    [T`Senders`, patterns(senders)], [T`Text`, patterns(texts)], [T`My signatures`, signatures.join(", ").replace(/\\s/g, " ")], [T`Always show`, allows.join(", ")],
    [T`Repeaters`, paths.join(", ") + (paths.length && pathFirst ? " · " + T`only in the first hops: ${pathFirst}` : "")],
    [T`Adverts of a node`, keyRules.map(rule => rule.prefix).join(", ")],
    [T`Made-up hops`, forgedHops.length && T`${forgedHops.length} hashes, ${forgedRun} in a row`]
  ].filter(([, value]) => value);
}

async function fetchTemplate(name, wait = 15000) {
  const response = await fetch(TEMPLATES + name, {credentials:"omit", referrerPolicy:"no-referrer", cache:"no-cache", signal:AbortSignal.timeout(wait)});
  if (!response.ok) throw Error(String(response.status));
  return response.text();
}

// The templates of the Toolbox, asked for only when the user wants them. One that does not load is left out.
async function fetchTemplates() {
  try {
    const names = JSON.parse(await fetchTemplate("index.json")).templates.filter(name => /^[a-z0-9-]+\.json$/.test(name)).slice(0, 40);
    const all = await Promise.allSettled(names.map(async name => readTemplate(await fetchTemplate(name))));
    const found = all.filter(one => one.status === "fulfilled").map(one => one.value);
    if (found.length) return found;
  } catch {}
  throw Error(T`The Toolbox cannot be reached. This device needs internet for it. Without internet, load a template from a file.`);
}

// have: tells which rules the radio has. reload: shows the filter again.
function setupTemplates({bind, $, element, readings, confirmAction, isCurrent, cli, have, reload}) {
  let templates = [], chosen;
  const show = () => {
    chosen = templates[$("templateList").value];
    $("template").hidden = !chosen;
    if (!chosen) return;
    $("templateAbout").textContent = templateText(chosen.description, T.language);
    $("templateAuthor").textContent = chosen.author && T`Made by ${chosen.author}`;
    $("templatePartly").hidden = !chosen.partly;
    readings($("templateRows"), templateRows(chosen.settings));
  };
  const offer = (list, at) => {
    templates = list;
    $("templateList").replaceChildren(...list.map((template, i) => {
      const option = element("option", templateText(template.name, T.language));
      option.value = i;
      return option;
    }));
    $("templateList").value = at;
    show();
  };
  $("templateOpen").onclick = () => {
    $("templateFile").value = "";
    $("templateFile").click();
  };
  $("templateFile").onchange = async () => {
    const file = $("templateFile").files[0], result = $("filterTemplates").querySelector("output");
    if (!file) return;
    try {
      const template = readTemplate(file.size < 65536 ? await file.text() : "");
      if (!isCurrent()) return;
      offer([...templates, template], templates.length);
      result.className = "";
      result.textContent = T`Check the template. Nothing changes until you apply it.`;
    } catch (error) {
      result.className = "error";
      result.textContent = error.message;
    }
  };
  $("templateList").onchange = show;
  $("templateErase").checked = false;
  offer([], 0);

  bind("templateGet", async () => {
    const found = await fetchTemplates();
    if (isCurrent()) offer(found, 0);
    return T`Choose a template. Nothing changes until you apply it.`;
  });
  bind("templateApply", async () => {
    const {settings} = chosen, erase = $("templateErase").checked;
    if (erase && !await confirmAction(T`Erase all filter settings and rules on this radio, and set this template?`, T`Erase and apply`)) return;
    const lines = templateLines(settings, erase ? {sender:[], text:[], sig:[], allow:[], path:[], key:[], forged:[]} : await have());
    try {
      if (erase) await cli("filter reset");
      for (const line of lines) await cli(line);
    } finally {
      // Also when the radio refuses one: the panel shows what it has.
      if (isCurrent()) await reload();
    }
    if (!$("filterOn").checked) return T`Template set. The filter itself is off.`;
    return $("filterDry").checked ? T`Template set. The filter only counts and hides nothing.` : T`Template set. The filter is on.`;
  });
}

if (typeof module !== "undefined") module.exports = {placesOf, filterSettings, readTemplate, templateLines, templateText, templateRows};
