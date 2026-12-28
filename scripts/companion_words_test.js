"use strict";

// Every text of the page has its Dutch and German, and every translation is in use.
const assert = require("node:assert/strict");
const fs = require("node:fs");
const path = require("node:path");
const T = require("../webui/companion/text.js");
const WORDS = require("../webui/companion/words.js");
const folder = path.join(__dirname, "../webui/companion");
const read = name => fs.readFileSync(path.join(folder, name), "utf8");

const keys = new Set();
for (const row of WORDS) {
  assert.equal(row.length, 3, row[0]);
  assert(!keys.has(row[0]), "twice: " + row[0]);
  keys.add(row[0]);
  for (const text of row) {
    assert.equal(text.split("{}").length, row[0].split("{}").length, "values: " + row[0]);
    assert.equal(text.startsWith(" "), row[0].startsWith(" "), "space in front: " + row[0]);
    assert.equal(text.endsWith(" "), row[0].endsWith(" "), "space behind: " + row[0]);
    assert(!text.includes("—"), row[0]);
  }
}

// The key of each T`...`, also of the ones inside another.
function used(source) {
  const found = [];
  function template(at) {
    let key = "";
    for (; source[at] !== "`"; at++) {
      if (source[at] === "\\") key += source[++at] === "n" ? "\n" : source[at];
      else if (source.startsWith("${", at)) {
        key += "{}";
        at = code(at + 2);
      } else key += source[at];
    }
    return [key, at];
  }
  // Up to the } that ends the value.
  function code(at) {
    for (let depth = 0; at < source.length; at++) {
      const c = source[at];
      if (c === "}" && !depth--) return at;
      if (c === "{") depth++;
      if (c === '"') while (source[++at] !== '"') if (source[at] === "\\") at++;
      // A pattern starts where a value can start.
      if (c === "/" && /[(,=:\[!&|?{};\n]\s*$|return $/.test(source.slice(Math.max(0, at - 12), at))) {
        for (let set = false; source[++at] !== "/" || set;) {
          if (source[at] === "\\") at++;
          else if (source[at] === "[") set = true;
          else if (source[at] === "]") set = false;
        }
      }
      if (c === "`") {
        const tagged = /\bT$/.test(source.slice(at - 2, at));
        const [key, end] = template(at + 1);
        if (tagged) found.push(key);
        at = end;
      }
    }
    return at;
  }
  code(0);
  return found;
}
const scripts = fs.readdirSync(folder).filter(name => name.endsWith(".js") && !["text.js", "words.js"].includes(name));
const source = scripts.map(read).join("\n");
const inScripts = scripts.flatMap(name => {
  // Comments can hold a loose quote.
  return used(read(name).replace(/^\s*\/\/.*$/gm, "").replace(/\/\/ .*$/gm, ""));
});
assert(inScripts.length > 400);
assert.deepEqual(inScripts.filter(key => !keys.has(key)), []);

const page = read("index.html").replace(/<!--[\s\S]*?-->|<(script|style)[\s\S]*?<\/\1>/g, "");
const plain = text => text.replace(/\s+/g, " ").replace(/&amp;/g, "&").trim();
const inPage = new Set([...page.matchAll(/>([^<]+)</g), ...page.matchAll(/(?:placeholder|title|aria-label)="([^"]*)"/g)].map(m => plain(m[1])));
// The same in each language, or an example of what to type.
const same = /^$|^[^A-Za-z]*$|DutchMeshCore|MeshCore Companion|^dmc$|^\/ companion$|MHz ·|^get web\.password$|^(stable|dev|help|copy|clear|run|Bluetooth|GPS|SNMP|&gt;)$|^(Quick action|Console output|Command suggestions|Run command)$|^A1B2(C3D4)?$|^011E,|^Bot\*$|^\^!ping$|^#|OpenStreetMap contributors|^pool\.ntp\.org$|^meshcore:\/\/$/;
assert.deepEqual([...inPage].filter(text => !keys.has(text) && !same.test(text)), []);

// Made of parts, so not found above: T("..."), T.count and the words that are kept with a message.
const built = /^\{\} (minute|rule|message|node|result|hop|repeat|path|saved contact|contact)s?$|^(Switch to|Back to|Choose a) |^(Sent|Confirmed|Failed|Send uncertain|Sending…|Sent · no confirmation|connected|disconnected|Hashtag|Public|Shared key)$/;
const all = new Set([...inScripts, ...inPage]);
assert.deepEqual([...keys].filter(key => !all.has(key) && !built.test(key)), []);
for (const [, noun] of source.matchAll(/(?:countLabel|T\.count)\([^"()]*(?:\([^)]*\))?[^"()]*"([a-z ]+)"\)/g)) {
  assert(keys.has("{} " + noun) && keys.has("{} " + noun + "s"), noun);
}

// A value can hold anything.
assert.equal(T`Hidden: ${"{} $& $1"}`, "Hidden: {} $& $1");
T.words = new Map(WORDS.map(row => [row[0], row[1]]));
assert.equal(T`Hidden: ${"{} $& $1"}`, "Verborgen: {} $& $1");
assert.equal(T.count(1, "hop") + T.count(2, "path"), "1 hop2 paden");
assert.equal(T("Not a text of the page"), "Not a text of the page");

console.log("Page texts passed.");
