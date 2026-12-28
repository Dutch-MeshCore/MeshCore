"use strict";

// The names of the days in a chat, and the marks on the rail.
const assert = require("node:assert/strict");
globalThis.T = require("../webui/companion/text.js");
T.locale = "en-US";
const {dayName, dayLevels, firstLetter, railMarks, spread} = require("../webui/companion/rail.js");

const at = (...parts) => new Date(...parts).getTime() / 1000;
const full = time => new Date(time * 1000).toLocaleDateString("en-US", {year:"numeric", month:"short", day:"numeric"});
// Wednesday 30 December 2026, just after midnight.
const now = at(2026, 11, 30, 0, 5);
for (const [time, name] of [[at(2026, 11, 30, 0, 1), "Today"], [at(2026, 11, 30, 23, 59), "Today"], [at(2026, 11, 29, 23, 59), "Yesterday"],
  [at(2026, 11, 29, 0, 0), "Yesterday"], [at(2026, 11, 28, 12), "Monday"], [at(2026, 11, 24, 12), "Thursday"],
  [at(2026, 11, 23, 23, 59), "Dec 23, 2026"], [at(2025, 11, 30), "Dec 30, 2025"],
  // A sender with a clock that is ahead.
  [at(2026, 11, 31, 1), "Dec 31, 2026"]]) assert.equal(dayName(time, now, full), name);
// The clock changes in these nights, in most of Europe and America.
for (const month of [2, 9, 10]) for (let day = 1; day < 31; day++) {
  assert.equal(dayName(at(2026, month, day, 23, 30), at(2026, month, day + 1, 0, 30), full), "Yesterday");
}
assert.deepEqual(dayLevels(at(2026, 11, 27, 9), now, full).map(level => level[1]),
  ["Sunday", "Week of Dec 21, 2026", "December 2026", "2026"]);
assert.equal(dayLevels(at(2026, 11, 21), now, full)[1][0], dayLevels(at(2026, 11, 27), now, full)[1][0]);
assert.notEqual(dayLevels(at(2026, 11, 28), now, full)[1][0], dayLevels(at(2026, 11, 27), now, full)[1][0]);

assert.deepEqual(["anna", "Émile", " Zoë", "3 bears", "🌲 tree", "ß", "Øyvind", ""].map(firstLetter), ["A", "E", "Z", "#", "#", "SS", "Ø", "#"].map(l => l.charAt(0)));

// A mark for each day while they fit, and then for each week, month or year.
const days = count => Array.from({length:count}, (_, i) => ({start:i * 100, levels:dayLevels(at(2025, 0, 6 + i, 12), now, full)}));
assert.deepEqual(railMarks(days(3), 40).map(mark => mark.label), ["Jan 6, 2025", "Jan 7, 2025", "Jan 8, 2025"]);
assert.equal(railMarks(days(40), 40).length, 40);
assert.deepEqual(railMarks(days(41), 40).map(mark => mark.label).slice(0, 2), ["Week of Jan 6, 2025", "Week of Jan 13, 2025"]);
assert.deepEqual(railMarks(days(400), 40).map(mark => mark.label).slice(0, 2), ["January 2025", "February 2025"]);
assert.equal(railMarks(days(400), 40)[1].start, 2600);
// The line with what is new has its own mark, and does not split a day.
const fresh = {start:150, label:"New", fresh:true};
assert.deepEqual(railMarks([...days(2), fresh], 40).map(mark => mark.label), ["Jan 6, 2025", "Jan 7, 2025", "New"]);
assert(railMarks([...days(400), fresh], 20).some(mark => mark.fresh));
// More than fits at any level.
const many = Array.from({length:100}, (_, i) => ({start:i, levels:[[i, String(i)]]}));
assert(railMarks(many, 30).length <= 30);
assert.deepEqual(railMarks([], 30), []);

assert.deepEqual(spread([0, 2, 50, 100], 100, 10), [0, 10, 50, 100]);
assert.deepEqual(spread([95, 98, 99], 100, 10), [80, 90, 100]);
console.log("Rail passed.");
