"use strict";

// The settings of the board itself: buzzer, screen, GPS and battery. The page asks for them when Settings opens, and
// only shows what this radio answers.

// "15 seconds", "always on (-1)", "0 (continuous)": the value to send back.
const boardValue = text => /^always on/.test(text) ? "-1" : /^disabled/.test(text) ? "-2" : text.split(" ")[0];

// "on, active, 7 sats 3s ago, continuous" and "Fix 12m ago (5 sat), acq 3s: 52.090800, 5.122200".
function gpsRows(state, fix = "") {
  const activity = state.split(", ")[1], [, age, sats, place] = fix.match(/^Fix (?:(\w+) ago )?\((\d+) sat\).*?: (.+)$/) || [];
  if (!state.startsWith("on")) return [[T`Status`, T`Off`]];
  const words = {active:T`Active`, waiting:T`Waiting for the next time`, "off(hw)":T`Off with the switch on the device`};
  return [[T`Status`, words[activity] || activity], [T`Position`, place || T`Not found yet`],
    ...(place ? [[T`Satellites`, sats]] : []), ...(age ? [[T`Age`, age]] : [])];
}

// The multiplier that makes the radio show what a meter shows.
function calibrated(multiplier, mv, volts) {
  if (!mv) throw Error(T`No battery`);
  const factor = volts * 1000 / mv;
  if (!(factor > .5 && factor < 2)) throw Error(T`That is too far from the ${(mv / 1000).toFixed(2)} V that the radio measures. Check the voltage.`);
  return (multiplier * factor).toFixed(3);
}

// Returns what loads the panels.
function setupHardware({link, read, bind, $, readings, isCurrent}) {
  const {cmd} = Companion;
  const cli = async line => cliReply((await link.request(cmd.localCli(line), 29)).body);
  // undefined: this radio does not have it.
  const answer = async line => {
    const reply = await read(cmd.localCli(line), 29);
    try { return reply ? cliReply(reply.body) : undefined; } catch {}
  };
  // Each field with its command, and for a check box the words for on and off.
  const screen = {buzzerOn:["buzzer", "on", "off"], screenOff:["ui.auto_off_delay"], screenClock:["ui.show_clock", "1", "0"],
    screenNames:["ui.nd_name", "1", "0"], screenGps:["ui.gps_action"], lightTime:["ui.backlight_delay"], lightKeys:["ui.backlight_on_keys", "1", "0"],
    lightMessages:["ui.backlight_on_msgs", "1", "0"], paperBlank:["ui.auto_off_blank", "1", "0"], paperKeep:["ui.auto_off_keep_msgs", "1", "0"],
    paperPartial:["ui.max_partial"]};
  let had = {};
  $("lightTime").replaceChildren(...[["-2", T`Off`], ["0", T`Only with its button`], ...[5, 15, 60].map(n => [n, T`${n} seconds`]), ["-1", T`Always on`]]
    .map(([value, name]) => new Option(name, value)));

  // Resolves with whether the radio has this one.
  function fill(id, text) {
    const el = $(id);
    el.closest("label").hidden = el.disabled = text === undefined;
    if (text === undefined) return;
    const value = boardValue(text);
    if (el.type === "checkbox") el.checked = value === "on" || value === "1";
    else {
      if (el.options && ![...el.options].some(option => option.value === value)) el.add(new Option(T`${value} seconds`, value));
      el.value = value;
    }
    had[id] = value;
  }
  async function loadScreen() {
    for (const id in screen) fill(id, await answer("get " + screen[id][0]));
    if (!isCurrent()) return;
    $("screenMore").hidden = $("lightTime").disabled;
    $("screen").hidden = Object.keys(screen).every(id => $(id).disabled);
  }
  bind("screen", async () => {
    for (const [id, [key, on, off]] of Object.entries(screen)) {
      const el = $(id), value = on ? el.checked ? on : off : el.value;
      if (!el.disabled && value !== had[id]) await cli("set " + key + " " + value);
    }
    await loadScreen();
    return T`Saved.`;
  });

  async function loadGps() {
    const state = await answer("gps");
    const fix = state && await answer("gps fix"), every = state && await answer("gps period"), limit = state && await answer("gps firstfix");
    if (!isCurrent()) return;
    $("gps").hidden = !state;
    if (!state) return;
    fill("gpsOn", /^on/.test(state) ? "on" : "off");
    fill("gpsPeriod", every);
    fill("gpsLimit", limit);
    readings($("gpsState"), gpsRows(state, fix));
    // The same settings, as plain values.
    for (const name of ["gps", "gps_interval"]) $("variables").querySelector('[data-name="' + name + '"]')?.remove();
    if (!$("variables").childElementCount) $("custom").hidden = true;
  }
  bind("gps", async () => {
    const on = $("gpsOn").checked ? "on" : "off", period = $("gpsPeriod").value, limit = $("gpsLimit").value;
    if (!$("gpsLimit").disabled && limit !== had.gpsLimit) await cli("gps firstfix " + limit);
    // This one turns the GPS on.
    const changed = period !== had.gpsPeriod;
    if (changed) await cli("gps period " + period);
    if (changed || on !== had.gpsOn) await cli("gps " + on);
    await loadGps();
    return T`GPS saved.`;
  });
  bind("gpsOnce", async () => {
    await cli("gps once");
    await loadGps();
    return T`The GPS looks for the position. Refresh to see it.`;
  });
  bind("gpsRefresh", async () => {
    await loadGps();
  });

  const voltage = async () => (await read(cmd.battery(), 12))?.mv;
  async function loadBattery() {
    const multiplier = await answer("get adc.multiplier"), mv = multiplier && await voltage();
    if (!isCurrent()) return;
    $("battery").hidden = !multiplier;
    if (multiplier) readings($("batteryState"), [[T`Voltage now`, mv ? (mv / 1000).toFixed(2) + " V" : T`No battery`], [T`Multiplier`, multiplier]]);
    $("batteryVolts").value = "";
    return mv;
  }
  bind("battery", async () => {
    const volts = Number($("batteryVolts").value);
    await cli("set adc.multiplier " + calibrated(Number(await cli("get adc.multiplier")), await voltage(), volts));
    const mv = await loadBattery();
    return T`Calibrated. The radio now measures ${(mv / 1000).toFixed(2)} V.`;
  });
  bind("batteryReset", async () => {
    await cli("set adc.multiplier 0");
    await loadBattery();
    return T`Back to the value of the board.`;
  });

  return async () => {
    await loadScreen();
    await loadGps();
    await loadBattery();
  };
}

if (typeof module !== "undefined") module.exports = {boardValue, gpsRows, calibrated};
