"use strict";

const assert = require("node:assert/strict");
globalThis.T = require("../webui/companion/text.js");
const {duration, overviewRows} = require("../webui/companion/overview.js");

assert.equal(duration(59), "0 min");
assert.equal(duration(3900), "1 h 5 min");
assert.equal(duration(273600), "3 d 4 h");

// All that the radio can say.
const all = overviewRows({core:{mv:4100, uptime:3900, errors:2, queue:1}, radio:{noise:-117, rssi:-88, snr:6.25, rxAir:600, txAir:120},
  packets:{received:300, sent:20, rxFlood:290, txFlood:5, rxDirect:10, txDirect:15, errors:4}, battery:{mv:4123, used:80, total:1400},
  clock:{time:1798480000}, contacts:12, maxContacts:350, web:"web=on http://192.0.2.1 name=dmc-companion.local browsers=2 free=235520 block=1 lowest=1",
  wifi:"connected", ip:"192.0.2.1", duty:"10.0% (auto)", air:{used:14, sent:1}, forged:17, echoes:12, key:0,
  sampler:{opened:{received:9, sent:2}, heard:{since:0, repeaters:() => 3, senders:() => [["Anna", 5]]}},
  filter:{on:true, counts:[["Malformed", "3"], ["Age", "0"], ["Path", "0"], ["Sender", "41"], ["Text", "0"]]}});
assert.deepEqual(all.tiles, [["Battery", "4.12 V"], ["On for", "1 h 5 min"], ["Air in use", "14%"], ["Noise floor", "-117 dBm"]]);
assert.deepEqual(all.signal, [["Last signal", "-88 dBm · SNR 6.25 dB"], ["This radio sent", "1% of the time"],
  ["Most it may send", "10.0% of the time"], ["Waiting to be sent", 1], ["Repeaters heard directly in the last hour", 3]]);
assert.deepEqual(all.traffic.slice(4), [["Receive errors", 4], ["Packets with errors", "1.3%"],
  ["Time on air RX / TX", "10 min / 2 min"], ["Since this page opened · RX / TX", "9 / 2"]]);
assert.deepEqual(all.senders, [["Anna", 5]]);
assert.deepEqual(all.network, [["Wi-Fi", "connected"], ["Address", "192.0.2.1"], ["Open pages", "2"]]);
assert.deepEqual(all.device.filter(([name]) => name !== "Device time"), [["Contacts", "12 of 350"], ["Storage", "80 of 1400 KB"],
  ["Free memory", "230 KB"], ["Error flags", "0x2"]]);
// Only the rules that hid something.
assert.deepEqual(all.filter, [["Message Filter", "On"], ["Hidden as broken", 3], ["Hidden by sender", 41], ["Hidden by made-up hops", 17], ["Hidden as repeated", 12]]);

assert.deepEqual(overviewRows({contacts:0, filter:{on:true, dry:true, counts:[]}}).filter, [["Message Filter", "Only counts"]]);

// The signal of the last packet means nothing before there was one.
const radio = {noise:-85, rssi:-127, snr:28.25};
assert.deepEqual(overviewRows({contacts:0, radio, packets:{received:0}}).signal, []);
assert.equal(overviewRows({contacts:0, radio, packets:{received:1}}).signal.length, 1);

// An older radio answers less. No battery is no row, not 0 V.
const little = overviewRows({core:{mv:0, uptime:0, errors:0, queue:0}, battery:{mv:0}, contacts:0});
assert.deepEqual(little.tiles, [["On for", "0 min"]]);
assert.deepEqual(little.signal, [["Waiting to be sent", 0]]);
assert.deepEqual([little.traffic, little.network, little.filter], [[], [], []]);
assert.deepEqual(little.device, [["Contacts", 0]]);

console.log("Status page parts passed.");
