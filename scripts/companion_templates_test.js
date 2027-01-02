"use strict";

const assert = require("node:assert/strict");
globalThis.T = require("../webui/companion/text.js");
globalThis.Companion = require("../webui/companion/protocol.js");
const {placesOf, readTemplate, templateLines, templateText} = require("../webui/companion/templates.js");
globalThis.placesOf = placesOf;
const {filterRules} = require("../webui/companion/dmc.js");

const file = (settings, more = {}) => JSON.stringify({type:"dmc-filter-template", version:1, id:"x", name:{en:"Name", nl:"Naam"},
  description:"What it does", author:"Me", minFirmware:"v1.19.0.1-dev", tags:[], settings:{enabled:true, ...settings}, ...more});
const settings = (...args) => readTemplate(file(...args)).settings;
const empty = {sender:[], text:[], sig:[], allow:[], path:[], key:[], forged:[]};

assert.equal(templateText({en:"Name", nl:"Naam"}, "nl"), "Naam");
assert.equal(templateText({en:"Name", nl:"Naam"}, "de"), "Name");
assert.equal(templateText("Name", "nl"), "Name");

const all = readTemplate(file({malformed:true, ageMins:60, paths:["a1b2"], pathFirst:2, forgedRun:4, forgedHops:["011e", "A1B2C3", "011E"],
  senders:[{pattern:"Bot*", secs:0, prob:100}, {pattern:"Ann", secs:60, prob:50}], texts:[{pattern:"^!ping\\sme"}],
  allows:[{sender:"PA1XYZ", channel:""}], keyRules:[{prefix:"a1b2c3d4", secs:0}, {prefix:"1122334455667788", secs:3600}]}));
assert.equal(all.partly, false);
assert.equal(all.author, "Me");
assert.deepEqual(templateLines(all.settings, empty), ["filter malformed on", "filter age 60", "filter path first 2",
  "filter sender add Bot* 0 100", "filter sender add Ann 60 50", "filter text add ^!ping\\sme 0 100", "filter allow add PA1XYZ",
  "filter path add A1B2", "filter key add A1B2C3D4 0", "filter key add 1122334455667788 3600",
  "filter forged run 4", "filter forged add 011E,A1B2C3", "filter on"]);

// What the radio has already stays as it is, with its own times.
assert.deepEqual(templateLines(all.settings, {sender:["Bot*"], text:["^!ping\\sme"], sig:[], allow:["PA1XYZ"], path:["A1B2"],
  key:["A1B2C3D4", "1122334455667788"], forged:["011E"]}), ["filter malformed on", "filter age 60", "filter path first 2",
  "filter sender add Ann 60 50", "filter forged run 4", "filter forged add A1B2C3", "filter on"]);
// A template never turns off what the user turned on.
assert.deepEqual(templateLines(settings({enabled:false, malformed:false, ageMins:0, pathFirst:0, texts:[{pattern:"x"}]}), empty),
  ["filter text add x 0 100"]);

assert.deepEqual(templateLines(settings({echoMins:60}), empty), ["filter echo 60", "filter on"]);

// A signature goes over as the radio writes it.
const signed = settings({signatures:["sender=Bot* text=a=b\\sc path=A1B2 hops=0-3", "hops=0"]});
assert.deepEqual(templateLines(signed, {...empty, sig:["hops=0"]}), ["filter sig add sender=Bot* text=a=b\\sc path=A1B2 hops=0-3", "filter on"]);
for (const wrong of ["", "sender=", "who=me", "sender=a sender=b", "sender=a\nreboot", "text=" + "x".repeat(24), "path=A1B", "hops=a", "text=a  hops=1", 7]) {
  assert.throws(() => settings({signatures:[wrong]}), {message:"This is not a filter template, or it is damaged."}, JSON.stringify(wrong));
}

// No room: before anything is sent.
const own = length => Array.from({length}, (_, i) => "Own" + i);
assert.throws(() => templateLines(all.settings, {...empty, sender:own(63)}), /room for 64 .*1 too many/);
assert.throws(() => templateLines(settings({allows:[{sender:"Bob"}]}), {...empty, allow:own(8)}), /room for 8 .*1 too many/);
// Longer than before: 48 characters for a sender and 64 for a text. The other lists stay short.
assert.deepEqual(templateLines(settings({senders:[{pattern:"s".repeat(48)}], texts:[{pattern:"t".repeat(64)}]}), empty),
  ["filter sender add " + "s".repeat(48) + " 0 100", "filter text add " + "t".repeat(64) + " 0 100", "filter on"]);
assert.throws(() => settings({allows:[{sender:"x".repeat(16)}]}));
assert.throws(() => templateLines(settings({forgedHops:["FFFF"]}), {...empty, forged:Array.from({length:128}, (_, i) => String(1000 + i))}), /1 too many/);
const long = templateLines(settings({forgedHops:Array.from({length:128}, (_, i) => (0xA00000 + i).toString(16))}), empty);
for (const line of long) assert(line.length < 158);

// One for a repeater: only the parts that a companion has.
const repeater = readTemplate(file({perType:[{hops:24}], loopCheck:true, senders:[{pattern:"Bot*"}]}));
assert.equal(repeater.partly, true);
assert.deepEqual(templateLines(repeater.settings, empty), ["filter sender add Bot* 0 100", "filter on"]);
// An exception for one channel would count everywhere here.
const channel = readTemplate(file({malformed:true, allows:[{sender:"Bob", channel:"#test"}]}));
assert.equal(channel.partly, true);
assert.deepEqual(channel.settings.allows, []);
assert.throws(() => readTemplate(file({perType:[{hops:24}]})), {message:"Nothing in this template works on a companion."});

// Every value becomes a part of a command, so nothing else than a value gets through.
for (const wrong of [{senders:[{pattern:"a b"}]}, {senders:[{pattern:"a\nreboot"}]}, {senders:[{pattern:"x".repeat(49)}]}, {senders:[{pattern:""}]},
    {senders:[{pattern:"\u00e9".repeat(25)}]}, {senders:[{pattern:"a\u0000"}]}, {senders:[{pattern:"a\u007f"}]}, {senders:[{}]}, {senders:[null]}, {senders:"Bot*"}, {texts:[{pattern:"x".repeat(65)}]},
    {senders:[{pattern:"a", secs:-1}]}, {senders:[{pattern:"a", secs:"5 5"}]}, {senders:[{pattern:"a", prob:0}]}, {senders:[{pattern:"a", secs:1.5}]},
    {ageMins:10081}, {ageMins:"60"}, {echoMins:1441}, {echoMins:"60"}, {malformed:"on"}, {enabled:1}, {pathFirst:4}, {paths:["A1B"]}, {paths:["A1B2C3D4E5"]}, {paths:["A1\n"]}, {forgedHops:["01C"]}, {forgedHops:[7]},
    {forgedHops:["011E"], forgedRun:9}, {keyRules:[{prefix:"A1B2"}]}, {keyRules:[{prefix:"A1B2C3D4", secs:70000}]}, {allows:[{sender:"x y"}]}]) {
  assert.throws(() => readTemplate(file(wrong)), {message:"This is not a filter template, or it is damaged."}, JSON.stringify(wrong));
}
for (const wrong of ["", "{", "null", "[]", "<!doctype html>", JSON.stringify({type:"dmc-filter", version:1, settings:{enabled:true}}), file({}, {version:2}),
    file({}, {name:7}), file({}, {name:{nl:"Naam"}}), file({}, {settings:null}), " ".repeat(70000)]) {
  assert.throws(() => readTemplate(wrong), {message:"This is not a filter template, or it is damaged."}, wrong.slice(0, 60));
}

// Save and Restore erases the filter first, so it has to read every rule that the radio has.
(async () => {
  for (const [kind, most, used] of [["sender", 64, 64], ["text", 64, 9], ["text", 64, 0], ["allow", 8, 3], ["sig", 8, 8]]) {
    const asked = [], radio = async line => {
      asked.push(line);
      if (line === "filter rules") return `Rules: sender ${used}/64 max 48, text ${used}/64 max 64, cut short 0`;
      const at = Number(line.match(/^filter \w+ get (\d+)$/)[1]);
      assert(at <= most, line);
      return at > used ? "empty" : kind === "sender" || kind === "text" ? `0 100 5 0 Rule${at}` : `5 Rule${at}`;
    };
    const rules = await filterRules(radio, kind);
    assert.deepEqual(rules.map(rule => rule.pattern), Array.from({length:used}, (_, i) => "Rule" + (i + 1)), kind);
    assert(asked.length <= most + 1);
    if (kind !== "sender") continue;
    const again = settings({senders:rules.map(({pattern, secs, share}) => ({pattern, secs, prob:share}))});
    assert.equal(templateLines(again, empty).filter(line => line.startsWith("filter sender add ")).length, 64);
  }
  console.log("Filter templates passed.");
})();
