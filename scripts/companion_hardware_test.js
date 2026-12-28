"use strict";

// The settings of the board: what its answers mean, and the calculation for the battery.
const assert = require("node:assert/strict");
globalThis.T = require("../webui/companion/text.js");
const {boardValue, gpsRows, calibrated} = require("../webui/companion/hardware.js");

for (const [answer, value] of Object.entries({"on":"on", "0":"0", "15 seconds":"15", "always on (-1)":"-1", "disabled (<-1)":"-2",
  "toggle":"toggle", "0 (continuous)":"0", "0 (no limit)":"0", "300":"300"})) assert.equal(boardValue(answer), value, answer);

assert.deepEqual(gpsRows("on, active, 7 sats 3s ago, continuous", "Fix (7 sat): 52.090800, 5.122200"),
  [["Status", "Active"], ["Position", "52.090800, 5.122200"], ["Satellites", "7"]]);
assert.deepEqual(gpsRows("on, waiting, 5 sats 12m ago, periodic (3600s)", "Fix 12m ago (5 sat), acq 3s: 52.090800, 5.122200"),
  [["Status", "Waiting for the next time"], ["Position", "52.090800, 5.122200"], ["Satellites", "5"], ["Age", "12m"]]);
assert.deepEqual(gpsRows("on, off(hw), no fix, continuous", "No fix, acq 5s"),
  [["Status", "Off with the switch on the device"], ["Position", "Not found yet"]]);
assert.deepEqual(gpsRows("off, periodic (60s)", "No fix"), [["Status", "Off"]]);

// The radio shows 3.91 V and the meter 4.10 V.
assert.equal(calibrated(1.5, 3910, 4.1), "1.573");
assert.equal(calibrated(4.9, 4200, 4.2), "4.900");
assert.throws(() => calibrated(1.5, 0, 4.1), {message:"No battery"});
for (const volts of [1.9, 8, NaN]) assert.throws(() => calibrated(1.5, 3910, volts), {message:"That is too far from the 3.91 V that the radio measures. Check the voltage."});

console.log("Board settings passed.");
