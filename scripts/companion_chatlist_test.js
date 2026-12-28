"use strict";

// The sections and the order of the chat list.
const assert = require("node:assert/strict");
globalThis.T = require("../webui/companion/text.js");
const {ChatList} = require("../webui/companion/chatlist.js");

const stored = {};
const options = {read:name => stored[name] && JSON.parse(stored[name]), write:(name, value) => !!(stored[name] = JSON.stringify(value))};
const row = (id, name, more = {}) => ({id, name, group:typeof id === "number", known:true, type:1, favorite:false, latest:0, unread:0, ...more});
const rows = [
  row(0, "Public", {latest:4, unread:2}), row(1, "#ridge"), row(2, "Alpine", {favorite:true}),
  row("a1", "River", {latest:9, unread:1}), row("a2", "anna", {latest:7}), row("a3", "Bert"), row("a4", "Zoe", {favorite:true}),
  row("b1", "Camp", {type:3, latest:3}), row("b2", "Quiet room", {type:3}),
  row("c1", "Summit", {type:2, latest:2}), row("c2", "Weather", {type:4, latest:8}), row("c3", "Tower", {type:2}),
  row("d1", "Unknown d1", {known:false, type:0, latest:5, unread:3})
];
const shape = sections => sections.map(({id, rows, count, unread, open}) => [id, rows.map(r => r.name).join(), count, unread, open]);
let list = new ChatList(options);

assert.deepEqual(shape(list.sections(rows)), [
  ["favorites", "Alpine,Zoe", 2, 0, true],
  ["channels", "Public,#ridge", 2, 2, true],
  ["direct", "River,anna", 2, 1, true],
  ["rooms", "Camp", 1, 0, true],
  ["nodes", "Weather,Summit", 2, 0, true],
  ["unknown", "Unknown d1", 1, 3, true],
  ["silent", "", 3, 0, false]
]);
assert.equal(list.sections(rows).at(-1).title, "Contacts without messages");
assert.deepEqual(list.sections([]), []);

// A heading opens and closes its section, and this browser remembers it.
list.toggle("silent");
list.toggle("channels");
list = new ChatList(options);
const find = (id, view) => shape(list.sections(rows, view)).find(section => section[0] === id);
assert.deepEqual(find("silent"), ["silent", "Bert,Quiet room,Tower", 3, 0, true]);
assert.deepEqual(find("channels"), ["channels", "", 2, 2, false]);
// The open chat stays in a closed section.
assert.deepEqual(find("channels", {active:1}), ["channels", "#ridge", 2, 2, false]);

// The search opens what it finds, and changes nothing that is remembered.
assert.deepEqual(shape(list.sections(rows, {search:"r"})), [
  ["channels", "#ridge", 1, 0, true], ["direct", "River", 1, 1, true],
  ["nodes", "Weather", 1, 0, true], ["silent", "Bert,Quiet room,Tower", 3, 0, true]]);
assert.deepEqual(find("channels"), ["channels", "", 2, 2, false]);

// Unread only, with the open chat.
list.toggle("channels");
assert.deepEqual(shape(list.sections(rows, {unreadOnly:true, active:"a2"})), [
  ["channels", "Public", 1, 2, true], ["direct", "River,anna", 2, 1, true], ["unknown", "Unknown d1", 1, 3, true]]);
assert.deepEqual(shape(list.sections(rows, {unreadOnly:true, search:"riv"})), [["direct", "River", 1, 1, true]]);

// The order within a section.
const people = [row("1", "b", {latest:1, unread:1}), row("2", "C", {latest:5}), row("3", "a", {latest:3, unread:2}),
  row("4", "é", {latest:9}), row("5", "10", {latest:2}), row("6", "9", {latest:4})];
const order = sort => {
  list.sort = sort;
  return list.sections(people)[0].rows.map(r => r.name).join("");
};
assert.equal(order("newest"), "éC9a10b");
assert.equal(order("unread"), "abéC910");
assert.equal(order("name"), "910abCé");
assert.equal(new ChatList(options).sort, "name");
// Not from this page, or damaged.
for (const value of ['{"sort":"x","open":7}', "null", '"x"', "[]"]) {
  stored.chatList = value;
  assert.equal(new ChatList(options).sort, "newest");
  assert.equal(new ChatList(options).sections(rows).at(-1).open, false);
}
// 350 contacts take no time.
const many = Array.from({length:350}, (_, i) => row("k" + i, "Contact " + i, {latest:i % 3 ? 0 : i}));
const start = performance.now();
for (let i = 0; i < 20; i++) list.sections(many);
assert(performance.now() - start < 1000);
console.log("Chat list passed.");
