"use strict";

// The file of Save and Restore: what goes in, what is refused, and what restoring it would change.
const assert = require("node:assert/strict");
globalThis.T = require("../webui/companion/text.js");
globalThis.Companion = require("../webui/companion/protocol.js");
Object.assign(globalThis, require("../webui/companion/templates.js"));
const {backupFile, readBackup, backupChanges, savedContact} = require("../webui/companion/backup.js");
const {cmd, parse} = Companion;

const secret = "ab".repeat(16), key = "5a".repeat(32);
const settings = {name:"Trailhead",
  radio:{freq:869.618, bw:62.5, sf:8, cr:8, power:22, pathMode:1, repeat:false},
  tuning:{rx:0, airtime:9, auto:true}, region:"nl-ut",
  channels:[{name:"Public", secret:Companion.publicChannelKey}, {name:"The crew", secret}],
  contacts:[{key, name:"Caf\u00e9", type:2, flags:3, path:"a1b2,c3d4", lat:52.09, lon:-5.12, advert:1700000000}],
  filter:{enabled:true, malformed:true, ageMins:60, echoMins:30, pathFirst:1, senders:[{pattern:"spam*", secs:0, prob:100}], texts:[], signatures:["text=win hops=0-3"],
    allows:["River"], paths:["A1"], keyRules:[{prefix:"A1B2C3D4", secs:60}], forgedHops:["011E"], forgedRun:3, dry:true}};

// What goes in comes out, without anything about a key.
const source = backupFile(settings);
assert.deepEqual(readBackup(source), {settings, identity:undefined, notes:[]});
assert(!/private|identity/i.test(source));
assert.equal(JSON.parse(source).format, "dmc-companion-config");
for (const part of Object.keys(settings)) assert.deepEqual(readBackup(backupFile({[part]:settings[part]})).settings, {[part]:settings[part]});
assert.deepEqual(readBackup(backupFile({region:""})).settings, {region:""});

// The private key, only as a choice of its own.
const identity = {name:"Trailhead", publicKey:"63".repeat(32), privateKey:"c5".repeat(64)};
assert.deepEqual(readBackup(backupFile(settings, identity)).identity, identity);
for (const privateKey of ["", "00".repeat(64), "c5".repeat(63), "zz" + "c5".repeat(63), 5, null]) {
  const file = readBackup(backupFile(settings, {...identity, privateKey}));
  assert.equal(file.identity, undefined);
  assert.deepEqual(file.settings, settings);
  assert.deepEqual(file.notes, ["The private key in this file is not right. It is left out."]);
}
assert.equal(readBackup(backupFile(settings, {...identity, publicKey:"12"})).identity, undefined);

// Other secrets are never used, wherever they are, and the page says so.
const data = JSON.parse(source);
for (const more of [{web_password:"x"}, {wifi:{ssid:"x", pwd:"x"}}, {pin:123456}, {ble_pin:1}, {snmpCommunity:"x"}, {admin:[{password:"x"}]},
  {private_key:"c5".repeat(64)}, {privateKey:"c5".repeat(64)}]) {
  const file = readBackup(JSON.stringify({...data, ...more, settings:{...settings, ...more}}));
  assert.deepEqual(file, {settings, identity:undefined, notes:["This file also holds passwords or other keys. They are left out."]}, JSON.stringify(more));
}

// Damaged files.
const refused = (text, message) => assert.throws(() => readBackup(text), {message}, String(text).slice(0, 80));
const damaged = "This file is damaged, or it was not saved by this page.";
for (const text of ["", "{", "[]", "null", "5", "{}", source.slice(0, -5), JSON.stringify({...data, format:"other"}),
  JSON.stringify({...data, version:"1"}), JSON.stringify({...data, settings:undefined}), JSON.stringify({...data, settings:[]})]) refused(text, damaged);
refused(JSON.stringify({...data, version:2}), "This file was saved by a newer version of this page.");
refused(JSON.stringify({...data, settings:{}}), "There is nothing in this file to restore.");
const wrong = {name:["", 5, "x".repeat(32), "a\nb"], region:[5, "$club", "x".repeat(31)],
  radio:[null, {}, {...settings.radio, sf:13}, {...settings.radio, freq:"869"}, {...settings.radio, pathMode:3}, {...settings.radio, repeat:1}],
  tuning:[{rx:-1, airtime:1}, {rx:0}, {rx:0, airtime:1, auto:"x"}],
  channels:[{}, [5], [{name:"x", secret:"12"}], [{name:"x", secret:"00".repeat(16)}], [{name:5, secret}]],
  contacts:[{}, [null], ...[{key:"12"}, {key:"00".repeat(32)}, {name:5}, {type:256}, {flags:-1}, {path:"a1,b2c3"}, {path:"xx"}, {path:"a1b2c3d4"},
    {path:Array(40).fill("a1b2").join()}, {lat:2200}, {lon:"x"}, {advert:-1}].map(change => [{...settings.contacts[0], ...change}])],
  filter:[{}, {...settings.filter, paths:["xyz"]}, {...settings.filter, dry:1}, {...settings.filter, senders:[{pattern:"a b"}]}]};
for (const [part, values] of Object.entries(wrong)) for (const value of values) {
  assert.throws(() => readBackup(JSON.stringify({...data, settings:{...settings, [part]:value}})), Error, part + JSON.stringify(value));
}

// A contact goes back whole.
const frame = (code, bytes) => parse(Uint8Array.from([code, ...bytes.slice(1), 0, 0, 0, 0]).buffer);
for (const path of ["a1b2,c3d4", "a1", "", undefined, "a1b2c3,d4e5f6"]) {
  const contact = {...settings.contacts[0], ...(path === undefined ? {} : {path})};
  if (path === undefined) delete contact.path;
  assert.deepEqual(savedContact(frame(3, cmd.whole(contact))), contact);
}

// An advert can say anything, and another app can set more than this page. That must not spoil the whole file.
const odd = {...settings, tuning:{rx:50, airtime:99, auto:false}, contacts:[{...settings.contacts[0], name:"", type:9, lat:2147.483647, lon:-2147.483648, advert:0xffffffff}]};
assert.deepEqual(readBackup(backupFile(odd)).settings, odd);

// What would change.
const none = {name:"Trailhead", radio:settings.radio, tuning:settings.tuning, region:"nl-ut", channels:settings.channels, contacts:settings.contacts, filter:settings.filter};
const rows = (file, now, room = {contacts:10, channels:4, self:"63".repeat(32)}) =>
  Object.fromEntries(backupChanges(file, now, room).map(({id, same, text}) => [id, same ? "same" : text]));
assert.deepEqual(rows(settings, none), Object.fromEntries(Object.keys(settings).map(id => [id, "same"])));
assert.deepEqual(rows({name:"New"}, none), {name:"Trailhead \u2192 New"});
assert.deepEqual(rows({region:""}, none), {region:"nl-ut \u2192 no region"});
assert.deepEqual(rows({radio:{...settings.radio, sf:9, power:10}}, none),
  {radio:"869.618 MHz \u00b7 62.5 kHz \u00b7 SF8 \u00b7 4/8 \u00b7 22 dBm \u2192 869.618 MHz \u00b7 62.5 kHz \u00b7 SF9 \u00b7 4/8 \u00b7 10 dBm"});
assert.equal(rows({tuning:{rx:0, airtime:1}}, none).tuning, "RX delay 0, airtime factor automatic \u2192 RX delay 0, airtime factor 1");
assert.equal(rows({channels:[...settings.channels, {name:"#new", secret:"cd".repeat(16)}]}, none).channels, "1 new, 2 already on this radio");
assert.equal(rows({contacts:[...settings.contacts, {...settings.contacts[0], key:"6b".repeat(32)}]}, none, {contacts:0, channels:4}).contacts,
  "1 new, 1 already on this radio. There is room for 0.");
// This radio is no contact of itself.
assert.equal(rows({contacts:[{...settings.contacts[0], key:"63".repeat(32)}]}, none).contacts, "same");
assert.equal(rows({filter:{...settings.filter, enabled:false, texts:settings.filter.senders}}, none).filter, "On, 6 rules \u2192 Off, 7 rules");

console.log("Save and Restore passed.");
