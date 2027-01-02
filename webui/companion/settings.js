// Ported from agessaman/MeshCore (https://github.com/agessaman/MeshCore), observer-firmware-dev 28a57bb2, MIT License.
"use strict";

// Local stats arrive in three optional frames. Remote status combines them.
function statusRows({remote, core = remote, radio = remote, packets = remote}) {
  const device = [], traffic = [];
  const flags = core && [T`Error flags`, "0x" + core.errors.toString(16)];
  if (remote?.mv) device.push([T`Battery`, (remote.mv/1000).toFixed(3) + " V"]);
  if (core) {
    device.push([T`Uptime`, T`${Math.floor(core.uptime/3600)} h ${Math.floor(core.uptime/60)%60} min`],
      [T`TX queue`, core.queue]);
    if (!remote) device.push(flags);
  }
  if (radio) {
    device.push([T`Noise floor`, radio.noise + " dBm"], [T`Last RSSI`, radio.rssi + " dBm"],
      [T`Last SNR`, radio.snr + " dB"], [T`TX airtime`, radio.txAir + " s"]);
    if (radio.rxAir !== undefined) device.push([T`RX airtime`, radio.rxAir + " s"]);
  }
  if (packets) traffic.push([T`Received`, packets.received], [T("Sent"), packets.sent],
    [T`Flood RX / TX`, packets.rxFlood + " / " + packets.txFlood],
    [T`Direct RX / TX`, packets.rxDirect + " / " + packets.txDirect]);
  if (remote) {
    traffic.push(flags);
    if (remote.directDups !== undefined) traffic.push([T`Duplicates (flood / direct)`,remote.floodDups + " / " + remote.directDups]);
    if (remote.rxErrors !== undefined) traffic.push([T`Receive errors`,remote.rxErrors]);
    if (remote.posted !== undefined) traffic.push([T`Posts / pushes`,remote.posted + " / " + remote.pushes]);
    return [[T`Device and radio`,device],[T`Packets`,traffic]];
  }
  if (packets) traffic.push([T`Receive errors`, packets.errors]);
  return device.concat(traffic);
}

// The radio settings per country, from the list of the MeshCore apps (api.meshcore.nz/api/v1/config).
const RADIOS = `NL,HU,SK 869.618 62.5 7 5
EU,GB,CH 869.618 62.5 8 8 Limburg
CZ 869.432 62.5 7 5
PT 869.618 62.5 7 6
PT 433.375 62.5 9 6
EU 433.65 62.5 8 8
EU 433.65 250 11 5
US,CA 910.525 62.5 7 5
US 927.875 62.5 7 5 Southern California
CR 910.525 125 11 5
BR 923.125 62.5 8 8 South Australia, Western Australia
AU 923.125 62.5 8 5 Queensland
AU 916.575 62.5 7 7
AU 915.075 125 9 5
AU 915.8 250 10 5
NZ 917.375 62.5 7 5
NZ 917.375 250 11 5 Gisborne
TH 921 62.5 7 5
VN 920.25 62.5 8 5`;

// Fills a list of countries and keeps it in step with its four fields. start: the values of the radio itself.
function setupPreset(select, fields, start, changed) {
  const country = new Intl.DisplayNames(T.locale, {type:"region"});
  const rows = RADIOS.split("\n").map(row => {
    const [, codes, freq, bw, sf, cr, place] = row.match(/^(\S+) (\S+) (\S+) (\S+) (\S+) ?(.*)$/);
    return [[...codes.split(",").map(code => country.of(code)), ...(place ? [place] : [])].join(", ") + " · " + freq + " MHz · SF" + sf, [freq, bw, sf, cr].join()];
  });
  // The Netherlands first, the rest by name.
  const [ours, limburg, ...others] = rows;
  select.replaceChildren(...[ours, limburg, ...others.sort((a, b) => a[0].localeCompare(b[0], T.locale)), [T`Own values`, ""]].map(row => new Option(...row)));
  const show = () => {
    const now = fields.map(field => Number(field.value)).join();
    select.value = rows.some(([, value]) => value === now) ? now : "";
    changed?.(select.value);
  };
  for (const field of fields) field.oninput = show;
  select.onchange = () => {
    const own = !select.value, values = own ? start : select.value.split(",");
    fields.forEach((field, i) => field.value = values[i]);
    show();
    if (own) changed?.("", true);
  };
  show();
}

async function setupSettings({link, device, self, firmware, $, element, readings, now, clearHistory, confirmAction, notice, isCurrent, app}) {
  const {cmd} = Companion;
  const request = link.request.bind(link);
  const version = device.version;
  const check = id => $(id).checked;
  const panels = $("panels");
  for (const panel of panels.querySelectorAll(".panel")) {
    if (["localConsole","filterQuick","messageFilter","filterTemplates","wifi","clock","firmwareUpdate","snmp","tempRadio","screen","gps","battery"].includes(panel.id)) {
      // The last three show up when the radio answers.
      panel.hidden = version < 14 || ["screen","gps","battery"].includes(panel.id);
      continue;
    }
    panel.hidden = false;
    const output = panel.querySelector("output");
    output.textContent = "";
    panel.oninput = () => output.textContent = "";
  }

  // Command errors hide optional controls. Transport errors still invalidate the link.
  async function read(data, code) {
    try {
      return await request(data, code);
    } catch (error) {
      if (error.radio !== undefined || error.disabled) return null;
      throw error;
    }
  }

  let saving = false;
  function bind(id, task) {
    const el = $(id);
    const panel = el.closest(".panel, dialog");
    const result = panel.querySelector("output");
    const submit = el.tagName === "FORM";
    const button = submit ? el.querySelector("button") : el;
    el[submit ? "onsubmit" : "onclick"] = async event => {
      event.preventDefault();
      if (button.disabled || panel.hidden || !isCurrent()) return;
      if (saving) {
        result.className = "error";
        result.textContent = T`Wait for the current operation to finish, then try again.`;
        return;
      }
      saving = true;
      const focused = document.activeElement === button;
      button.disabled = true;
      notice();
      result.className = "";
      result.textContent = T`Working…`;
      try {
        const message = await task();
        if (isCurrent()) result.textContent = message || "";
      } catch (error) {
        if (isCurrent()) {
          result.className = "error";
          result.textContent = error.message;
        } else if (submit && id !== "danger") {
          // The panel starts empty after a reconnect, so this stays in the header.
          notice(error.unsaved ? error.message : T`The connection ended while saving. Check the settings.`, true, true);
        }
      } finally {
        saving = false;
        button.disabled = id === "danger" && $("confirmReset").value !== "RESET";
        if (focused && document.activeElement === document.body) button.focus({preventScroll:true});
      }
    };
  }

  async function refresh() {
    const battery = await read(cmd.battery(), 12);
    const clock = await read(cmd.clock(), 9);
    const [core, radio, packets] = version >= 8
      ? await Promise.all([0,1,2].map(type => read(cmd.stats(type), 24))) : [];
    if (!isCurrent()) return;
    const mv = battery?.mv || core?.mv;
    $("voltage").hidden = !mv;
    $("voltage").lastElementChild.textContent = mv ? (mv/1000).toFixed(2) + " V" : "";
    $("sync").hidden = !clock;
    // 0 mV means the board reports no battery.
    const voltage = mv ? [[T`Battery`, mv + " mV"]] : [];
    readings($("details"), [
      [T`Model`, device.model], [T`Firmware`, firmware || device.firmware], [T`Build`, device.build],
      [T`Protocol`, version], [T`Contact capacity`, device.maxContacts], [T`Channel slots`, device.maxChannels],
      ...voltage,
      [T`Storage`, battery?.total ? T`${battery.used} of ${battery.total} KB` : undefined],
      [T`Device time`, clock ? new Date(clock.time*1000).toLocaleString(T.locale) : undefined]
    ].filter(([,value]) => value !== undefined && value !== ""));
    const rows = statusRows({core, radio, packets});
    readings($("stats"), rows.length ? rows : voltage);
    if (!battery && !core && !radio && !packets) return T`Stats unavailable.`;
    return T`Stats updated.`;
  }

  await refresh();
  const tuning = await read(cmd.tuning(), 23);
  const auto = await read(cmd.autoAdd(), 25);
  const custom = await read(cmd.variables(), 21);
  const scope = await read(cmd.scope(), 28);
  const repeat = device.repeat === undefined ? null : await read(cmd.repeatRanges(), 26);
  if (!isCurrent()) return;
  if (version >= 14) {
    // Only a board with a switchable front-end amplifier answers this with on or off.
    const probe = await read(cmd.localCli("get radio.fem.rxgain"),29);
    if (!isCurrent()) return;
    const fem = /^> (on|off)$/.test(probe?.body);
    const buzzer = await read(cmd.localCli("get buzzer"),29), screen = await read(cmd.localCli("get ui.show_clock"),29);
    if (!isCurrent()) return;
    const has = {fem, buzzer:/^> (on|off)$/.test(buzzer?.body), screen:/^> \d/.test(screen?.body)};
    setupLocalConsole({link, $, element, confirmAction, isCurrent, has});
  }
  $("key").value = self.key;
  $("key").onclick = () => $("key").select();
  $("sensors").replaceChildren();
  $("readSensors").hidden = version < 14;
  bind("readSensors", async () => {
    const data = await request(cmd.telemetry(), 0x8b);
    readings($("sensors"), data.readings);
    return data.readings.length ? T`Sensors updated.` : T`No sensor readings.`;
  });
  bind("refresh", refresh);
  bind("sync", async () => {
    await request(cmd.time(now()));
    await refresh();
    return T`Device time synced.`;
  });
  $("reboot").hidden = $("danger").hidden = version < 14;
  bind("reboot", async () => {
    if (await confirmAction(T`Reboot the radio and log out all sessions?`, T`Reboot`)) {
      await request(cmd.reboot());
      return T`Reboot requested.`;
    }
  });
  const resetButton = $("danger").querySelector("button");
  $("confirmReset").value = "";
  resetButton.disabled = true;
  $("confirmReset").oninput = () => resetButton.disabled = $("confirmReset").value !== "RESET";
  bind("danger", async () => {
    if ($("confirmReset").value === "RESET" && await confirmAction(T`Erase everything on this radio? This cannot be undone.`, T`Factory reset`)) {
      $("confirmReset").value = "";
      await request(cmd.factoryReset());
      return T`Factory reset requested. Check the USB console.`;
    }
  });

  for (const id of ["name","lat","lon","freq","bw","sf","cr","power"]) $(id).value = self[id];
  function publicInfo() {
    $("node").textContent = self.name;
    $("advertInfo").textContent = self.name + (version < 7 ? "" : self.policy ? T` · Includes position` : T` · No position`);
  }
  publicInfo();
  for (const id of ["local","flood"]) bind(id, async () => {
    await request(cmd.advert(id === "flood"));
    return T`Advert sent.`;
  });

  // Other clients can change these too. Each control: the last read values, a field, and the bits it owns.
  const controls = {manual:[self,"manual",1], base:[self,"telemetry",3], location:[self,"telemetry",12],
    environment:[self,"telemetry",48], policy:[self,"policy",255], multi:[self,"multi",255],
    repeat:[device,"repeat"], pathMode:[device,"pathMode"], rx:[tuning,"rx"], airtime:[tuning,"airtime"],
    hops:[auto,"limit"]};
  for (const id of ["name","lat","lon","freq","bw","sf","cr","power"]) controls[id] = [self,id];
  for (let i = 0; i < 5; i++) controls["auto" + i] = [auto,"flags",1 << i];
  const reads = new Map([[self,() => link.start()], [device,() => request(cmd.query(),13)],
    [tuning,() => request(cmd.tuning(),23)], [auto,() => request(cmd.autoAdd(),25)]]);

  // The value of a control for a set of fields. A hop limit of 0 means none.
  function shown(id, values = controls[id][0]) {
    const [,field,mask] = controls[id], value = values[field];
    if (id === "hops") return value ? value - 1 : "";
    const part = mask ? (value & mask) / (mask & -mask) : value;
    return $(id).type === "checkbox" ? !!part : part;
  }
  function chosen(id) {
    const el = $(id);
    if (el.type === "checkbox") return el.checked;
    if (id === "name") return el.value.trim();
    return el.value === "" ? "" : Number(el.value);
  }
  // The name counts without outer spaces, as it is saved.
  const current = id => id === "name" ? shown(id).trim() : shown(id);
  const edited = id => chosen(id) !== current(id);
  // The firmware keeps some numbers as floats, so the last digit can differ.
  function same(id, value) {
    const now = current(id);
    return now === value || Math.abs(now - value) < 1.5 * $(id).step;
  }
  const label = id => [...$(id).parentElement.childNodes].find(node => node.nodeType === 3).textContent.trim();
  function fill(id) {
    const el = $(id), value = shown(id);
    if (el.type === "checkbox") el.checked = value;
    else {
      // Only the telemetry modes have two bits.
      if (controls[id][2] && value === 3 && !el.querySelector('[value="3"]')) el.add(new Option(T`Device value (3)`,3));
      el.value = value;
    }
  }
  // Read what the radio has now, and show it where the user has no open edit.
  async function readAgain(sources) {
    const replies = [];
    for (const source of sources) replies.push([source, await reads.get(source)()]);
    const untouched = Object.keys(controls).filter(id => sources.has(controls[id][0]) && !edited(id));
    for (const [source, reply] of replies) Object.assign(source, reply);
    untouched.forEach(fill);
    $("manual").onchange();
    publicInfo();
    return Object.assign({}, ...replies.map(([,reply]) => reply));
  }
  // Put the edits into fresh values and let write() send them. Its second argument tells if a field differs
  // from the radio. If another client changed the same field, the edit wins.
  async function save(ids, write) {
    const edits = ids.filter(edited).map(id => [id, chosen(id)]);
    if (!edits.length) return;
    const sources = new Set(ids.map(id => controls[id][0]));
    let fresh;
    try {
      fresh = await readAgain(sources);
    } catch {
      throw Object.assign(Error(T`Could not read the current settings from the radio. Nothing was saved.`), {unsaved:true});
    }
    const next = {...fresh};
    for (const [id, value] of edits) {
      const [,field,mask] = controls[id];
      next[field] = id === "hops" ? (value === "" ? 0 : value + 1) :
        mask ? next[field] & ~mask | value * (mask & -mask) : value;
    }
    try {
      await write(next, (...fields) => fields.some(field => next[field] !== fresh[field]));
    } catch (error) {
      // One of several writes may have succeeded.
      if (isCurrent()) await readAgain(sources).catch(() => {});
      throw error;
    }
    try {
      await readAgain(sources);
    } catch {
      throw Error(T`Saved, but the radio did not return its settings.`);
    }
    const refused = edits.filter(([id,value]) => !same(id,value)).map(([id]) => label(id));
    for (const [id, value] of edits) if (chosen(id) === value) fill(id);
    if (refused.length) throw Error(T`The radio did not take: ${refused.join(", ")}. The page shows what the radio has.`);
  }
  // The form checks what the user typed. This also covers values that another client set.
  function checkLimits(next, ...ids) {
    for (const id of ids) {
      const {min, max} = $(id), value = shown(id, next);
      if (value === "" || (value >= Number(min) && value <= Number(max))) continue;
      throw Error(T`${label(id)} must be from ${min} to ${max}. The radio has ${value}.`);
    }
  }
  // CMD_SET_OTHER_PARAMS writes these fields in this order, up to the last one sent.
  async function writeOther(next, differs) {
    const fields = ["manual","telemetry","policy","multi"];
    while (fields.length && !differs(fields.at(-1))) fields.pop();
    if (fields.length) await request(cmd.other(...fields.map(field => next[field])));
  }
  $("policy").parentElement.hidden = version < 7;
  fill("policy");
  bind("identity", async () => {
    await save(["name","lat","lon", ...(version >= 7 ? ["policy"] : [])], async (next, differs) => {
      // All checks come before the first write.
      if (differs("lat","lon")) checkLimits(next,"lat","lon");
      if (differs("name")) await request(cmd.name(next.name));
      if (differs("lat","lon")) await request(cmd.position(next.lat,next.lon));
      await writeOther(next,differs);
    });
    return T`Public info saved.`;
  });

  setupPreset($("preset"), ["freq","bw","sf","cr"].map($), [self.freq, self.bw, self.sf, self.cr], (value, own) => {
    $("presetNone").hidden = !!value;
    if (own) $("moreRadio").open = true;
  });
  $("power").max = self.maxPower;
  $("pathMode").parentElement.hidden = device.pathMode === undefined;
  $("pathMode").value = device.pathMode;
  $("repeatSettings").hidden = !repeat?.ranges.length;
  $("repeat").checked = !!device.repeat;
  if (repeat) $("ranges").textContent = T`Allowed frequencies in MHz · ${repeat.ranges.map(([lo,hi]) => lo === hi ? lo : lo + "–" + hi).join(", ")}`;
  bind("radio", async () => {
    const ids = ["freq","bw","sf","cr","power"];
    if (device.repeat !== undefined) ids.push("repeat");
    if (device.pathMode !== undefined) ids.push("pathMode");
    await save(ids, async (next, differs) => {
      if (differs("power")) checkLimits(next,"power");
      if (differs("freq","bw","sf","cr","repeat")) {
        checkLimits(next,"freq","bw","sf","cr");
        if (next.repeat && !repeat?.ranges.some(([lo,hi]) => next.freq >= lo && next.freq <= hi)) {
          throw Error(T`Choose an allowed repeat frequency or turn off Client Repeat.`);
        }
        if (version >= 9 && next.repeat === undefined) throw Error(T`Radio didn’t report its repeat state.`);
        await request(cmd.radio(next.freq,next.bw,next.sf,next.cr,next.repeat));
      }
      if (differs("power")) await request(cmd.power(next.power));
      if (differs("pathMode")) await request(cmd.pathMode(next.pathMode));
    });
    await link.checkTempRadio?.();
    return T`Radio saved.`;
  });
  $("tuning").hidden = !tuning;
  if (tuning) {
    $("rx").value = tuning.rx;
    $("airtime").value = tuning.airtime;
    bind("tuning", async () => {
      await save(["rx","airtime"], async (next, differs) => {
        if (!differs("rx","airtime")) return;
        checkLimits(next,"rx","airtime");
        await request(cmd.setTuning(next.rx,next.airtime));
      });
      return T`Tuning saved.`;
    });
  }

  $("adding").hidden = version < 5 && !auto;
  $("manual").parentElement.hidden = version < 5;
  fill("manual");
  $("manual").onchange = () => $("exceptions").hidden = !check("manual");
  $("manual").onchange();
  $("autoConfig").hidden = !auto;
  if (auto) {
    for (let i = 0; i < 5; i++) fill("auto" + i);
    $("hops").parentElement.hidden = $("hopHint").hidden = auto.limit === undefined;
    fill("hops");
  }
  bind("adding", async () => {
    const ids = version >= 5 ? ["manual"] : [];
    if (auto) ids.push("auto0","auto1","auto2","auto3","auto4");
    if (auto && auto.limit !== undefined) ids.push("hops");
    await save(ids, async (next, differs) => {
      if (differs("flags","limit")) {
        checkLimits(next,"hops");
        await request(cmd.setAutoAdd(next.flags,next.limit));
      }
      await writeOther(next,differs);
    });
    return T`Contact settings saved.`;
  });
  $("other").hidden = version < 5;
  const modes = ["base","location","environment"];
  for (const id of modes) {
    $(id).replaceChildren(...[T`Deny`,T`Selected contacts`,T`Allow all`].map((name,n) => new Option(name,n)));
    fill(id);
  }
  $("multi").parentElement.hidden = version < 7;
  fill("multi");
  bind("other", async () => {
    await save([...modes, ...(version >= 7 ? ["multi"] : [])], writeOther);
    return T`Preferences saved.`;
  });

  $("scope").hidden = !scope;
  $("scopeName").value = scope?.name.replace(/^#/, "") || "";
  bind("scope", async () => {
    const name = $("scopeName").value.trim();
    await request(cmd.setScope(name, name && Companion.regionKey(name)));
    return T`Region saved.`;
  });
  $("override").hidden = version < 8;
  $("scopeMode").querySelector('[value="none"]').disabled = version < 12;
  $("scopeMode").value = "default";
  $("sessionRegion").value = "";
  $("scopeMode").onchange = () => $("sessionRegion").parentElement.hidden = $("scopeMode").value !== "custom";
  $("scopeMode").onchange();
  bind("override", async () => {
    const mode = $("scopeMode").value, name = $("sessionRegion").value.trim();
    if (mode === "custom" && !name) throw Error(T`Enter a region.`);
    if (mode === "none" && version < 12) throw Error(T`This firmware cannot send without a region.`);
    await request(cmd.sessionScope(mode === "default" ? "" : mode !== "custom" ? null : Companion.regionKey(name)));
    return T`Region applied until this connection ends.`;
  });

  $("bluetooth").hidden = device.pin === undefined;
  $("pin").value = $("pin").defaultValue = device.pin ?? "";
  const bluetooth = async command => (await read(cmd.localCli(command), 29))?.body.replace(/^> /, "");
  // Only builds with this page can switch it. A build without Bluetooth does not know the command.
  let ble = version >= 14 ? await bluetooth("get ble.enabled") : undefined;
  if (!isCurrent()) return;
  $("bleSwitch").hidden = !/^[01]$/.test(ble);
  if (!$("bleSwitch").hidden) {
    $("bleOn").checked = ble === "1";
    $("bleSave").textContent = T`Save Bluetooth`;
  }
  bind("bluetooth", async () => {
    const pin = $("pin").value, on = $("bleOn").checked ? "1" : "0";
    if ($("bleSwitch").hidden || pin !== $("pin").defaultValue) {
      await request(cmd.pin(Number(pin)));
      $("pin").defaultValue = pin;
      if ($("bleSwitch").hidden) return T`PIN saved. Reboot to apply.`;
    }
    if (on !== ble) {
      const reply = await bluetooth("set ble.enabled " + on);
      ble = await bluetooth("get ble.enabled");
      $("bleOn").checked = ble === "1";
      if (ble !== on) throw Error(reply);
    }
    return T`Bluetooth saved. A new PIN works after a reboot.`;
  });
  $("custom").hidden = !custom?.variables.size;
  $("variables").replaceChildren();
  const inputs = new Map();
  for (const [key,value] of custom?.variables || []) {
    const label = element("label", key);
    label.dataset.name = key;
    const input = element("input", "");
    input.required = true;
    if (key === "gps") {
      label.textContent = T`GPS (0 off, 1 on)`;
      input.pattern = "[01]";
    } else if (key === "gps_interval") {
      label.textContent = T`GPS interval (seconds)`;
      Object.assign(input, {type:"number", min:0, max:86400});
    }
    input.value = value;
    inputs.set(key, input);
    label.append(input);
    $("variables").append(label);
  }
  bind("custom", async () => {
    for (const [key,input] of inputs) {
      if (input.disabled) continue;
      const value = input.value;
      if (value === custom.variables.get(key)) continue;
      await request(cmd.setVariable(key, value));
      const reply = await request(cmd.variables(), 21);
      const current = reply.variables.get(key);
      custom.variables.set(key, current);
      if (current !== value) {
        input.value = current ?? "";
        input.disabled = current === undefined;
        throw Error(T`The radio did not apply ${key}.`);
      }
    }
    return T`Variables saved.`;
  });

  const loadDmc = version >= 14 ? await setupDmc({link, read, bind, $, element, readings, confirmAction, isCurrent, tuning}) : null;
  if (version >= 14) await setupTempRadio({link, read, bind, $, self, notice, isCurrent});
  if (!isCurrent()) return;

  const loadHardware = version >= 14 && setupHardware({link, read, bind, $, readings, isCurrent});
  setupBackup({link, read, bind, $, element, readings, confirmAction, notice, isCurrent, self, device, tuning, readAgain, app});

  $("language").replaceChildren(...Object.entries(T.languages).map(([id, name]) => new Option(name, id, false, id === T.language)));
  $("language").onchange = () => {
    // Without storage the choice would be gone after the reload.
    try { localStorage.setItem("language", $("language").value); } catch { return notice(T`Browser storage unavailable.`, true); }
    location.reload();
  };
  $("endSession").onclick = () => $("logout").click();
  bind("clear", clearHistory);
  // Opens what a field or a panel is folded in.
  const unfold = el => { while (el = el.parentElement?.closest("details")) el.open = true; };
  function jump(panel) {
    unfold(panel);
    panel.scrollIntoView({block:"start"});
    panel.querySelector("h3, summary").focus({preventScroll:true});
  }
  $("filterEdit").onclick = () => jump($("messageFilter"));
  $("wifiReboot").onclick = () => $("reboot").click();
  // A field that is not right cannot be shown while it is folded away.
  panels.addEventListener("invalid", event => unfold(event.target), true);

  // The browser keeps which parts are open.
  const folds = [...panels.querySelectorAll("details")];
  try {
    const open = JSON.parse(localStorage.getItem("open")) || [];
    for (const fold of folds) fold.open = open.includes(fold.id);
  } catch {}
  for (const fold of folds) fold.ontoggle = () => {
    try { localStorage.setItem("open", JSON.stringify(folds.filter(one => one.open).map(one => one.id))); } catch {}
    showSections();
    highlight();
  };
  const showSections = () => { for (const button of $("sections").children) button.hidden = !!button.group && !button.group.open; };
  function listPanels() {
    $("sections").replaceChildren();
    $("jump").replaceChildren(new Option(T`Jump to…`, ""));
    const add = (panel, title, group, list) => {
      const shortcut = element("button", title.textContent);
      title.tabIndex = -1;
      Object.assign(shortcut, {panel, group, onclick:() => jump(panel)});
      if (group) shortcut.className = "sub";
      $("sections").append(shortcut);
      list.append(new Option(title.textContent, panel.id));
    };
    for (const part of panels.children) {
      if (part.matches(".panel")) {
        if (!part.hidden) add(part, part.querySelector("h3"), null, $("jump"));
      } else if (part.matches(".group")) {
        const inside = [...part.querySelectorAll(".panel")].filter(panel => !panel.hidden), list = document.createElement("optgroup");
        part.hidden = !inside.length;
        if (part.hidden) continue;
        const title = part.querySelector("summary"), shortcut = element("button", title.textContent);
        list.label = title.textContent;
        Object.assign(shortcut, {panel:part, onclick() {
          part.open = true;
          jump(part);
        }});
        $("sections").append(shortcut);
        for (const panel of inside) add(panel, panel.querySelector("h3"), part, list);
        $("jump").append(list);
      }
    }
    showSections();
  }
  listPanels();
  $("jump").onchange = () => {
    if ($("jump").value) jump($($("jump").value));
    $("jump").value = "";
  };
  function highlight() {
    const top = panels.getBoundingClientRect().top + 32;
    const links = [...$("sections").children].filter(button => !button.hidden);
    const atEnd = panels.scrollTop + panels.clientHeight >= panels.scrollHeight - 1;
    let current = links[0];
    for (const button of links) {
      button.removeAttribute("aria-current");
      if (atEnd || button.panel.getBoundingClientRect().top <= top) current = button;
    }
    current?.setAttribute("aria-current", "location");
  }
  panels.onscroll = highlight;
  panels.scrollTop = 0;
  $("sections").firstChild?.setAttribute("aria-current", "location");
  let known = !loadHardware;
  return async () => {
    if (!known) {
      known = true;
      try {
        await loadHardware();
      } catch (error) {
        known = false;
        if (isCurrent()) throw error;
      }
      if (!isCurrent()) return;
      listPanels();
      highlight();
    }
    await loadDmc?.();
  };
}

// Only what MyMesh::handleCommand and the board answer. The USB rescue console has commands of its own.
function localCommands({fem, buzzer, screen} = {}) {
  const table = [
    ["ver","Firmware version"], ["board","Board and hardware"], ["get freq","Frequency in MHz"],
    ["get mac","Wi-Fi and Bluetooth address"], ["get wifi.status","Wi-Fi connection"],
    ["get wifi.ip","Wi-Fi address"], ["set wifi.pwd ","Change Wi-Fi password"],
    ["set wifi.clear","Erase Wi-Fi settings"],
    ["set pin ","Change Bluetooth PIN"],
    ["get snmp.status","SNMP agent state"], ["set snmp.community ","Change SNMP community"],
    ["get ntp.status","Is the time server answering"], ["set ntp.server none","Use the default time server"],
    ["clock mesh","Time from the mesh"], ["clock mesh on","Set the clock from the mesh"], ["clock mesh off","Do not use the time of the mesh"],
    ["get web.status","Web server state"], ["get web.enabled","Is the web server on"],
    ["set web.enabled 0","Turn the web server off"], ["set web.enabled 1","Turn the web server on"],
    ["get web.login","Does the page ask for the password"], ["set web.login 0","Open the page without a password"],
    ["set web.login 1","Ask for the web password"],
    ["get tempradio","Temporary radio settings, and the minutes left"], ["tempradio ","MHz,kHz,SF,CR,minutes"],
    ["tempradio off","Back to the normal radio settings"],
    ["ota check","Look for new firmware"], ["ota update","Install new firmware"],
    ["ota status","State of the update"], ["ota branch","Update channel"],
    ["ota branch stable","Use tested releases"], ["ota branch dev","Use test builds"], ["ota branch default","As built"],
    ["filter","Receive filter summary"], ["filter help","Receive filter help"],
    ["filter on","Enable the receive filter"], ["filter off","Disable the receive filter"],
    ["filter reset","Erase the filter settings"], ["filter stats","Hidden packet counts"],
    ["filter stats malformed","Hidden as malformed"], ["filter stats age","Hidden by age"],
    ["filter stats path","Hidden by path"], ["filter stats sender","Hidden by sender"],
    ["filter stats text","Hidden by text"], ["filter malformed on","Hide malformed packets"],
    ["filter malformed off","Keep malformed packets"], ["filter age ","Minutes, or off"], ["filter echo ","Minutes, or off"],
    ["filter path list","Blocked path hashes"], ["filter path add ","Block a path hash"],
    ["filter path remove ","Unblock a path hash"], ["filter sender list","Blocked senders"],
    ["filter sender add ","Block a sender"], ["filter sender remove ","Unblock a sender"], ["filter sender get ","One rule in full, 1 to 64"],
    ["filter text list","Blocked text"], ["filter text add ","Block a text"],
    ["filter text remove ","Unblock a text"], ["filter text get ","One rule in full, 1 to 64"],
    ["filter dryrun","Count only, or hide too"], ["filter dryrun on","Only count, hide nothing"],
    ["filter dryrun off","Hide what the rules match"],
    ["filter sig list","My signatures"], ["filter sig add ","Add signature"], ["filter sig remove ","Remove signature"],
    ["filter allow list","Senders that always show"], ["filter allow add ","Always show a sender"],
    ["filter allow remove ","No longer always show a sender"], ["filter path first","Hops that path rules look at"],
    ["filter path first ","1 to 3, or off"], ["filter forged list","Made-up hops"],
    ["filter forged add ","Add made-up hops, with commas"], ["filter forged remove ","Remove made-up hops"],
    ["filter forged run ","Hops in a row, 2 to 8"], ["filter forged clear","Erase the made-up hops"],
    ["filter key list","Nodes with hidden adverts"], ["filter key add ","Hide the adverts of a node"],
    ["filter key remove ","Show the adverts of a node"], ["filter key clear","Erase the key rules"],
    ["filter stats forged","Hidden by made-up hops"], ["filter stats echo","Hidden as repeated"], ["filter stats key","Hidden adverts per node"],
    ["filter stats allow","Shown per allowed sender"],
    ["reboot","Restart the radio"], ["poweroff","Power off"], ["shutdown","Power off"]
  ];
  // Not the radioKeys of the repeater console: that node runs other firmware.
  const keys = [
    ["name","Node name"], ["radio","MHz,kHz,SF,CR"], ["tx","TX power in dBm"], ["af","Airtime factor"],
    ["dutycycle","Duty cycle percent"], ["cad","Listen before transmit","on off"],
    ["int.thresh","Interference threshold"], ["radio.rxgain","Boost RX gain","on off"], ["rxdelay","RX delay base"],
    ["multi.acks","Extra acknowledgments"], ["path.hash.mode","Path hash mode","0 1 2"],
    ["wifi.ssid","Wi-Fi network"], ["wifi.enabled","Wi-Fi at startup","0 1"], ["ble.enabled","Bluetooth","0 1"],
    ["tz.offset","UTC offset in hours"], ["snmp","SNMP agent","on off"],
    ["ntp","Time over Wi-Fi","on off"], ["ntp.server","Time server, or none"]
  ];
  if (fem) keys.push(["radio.fem.rxgain","Front-end RX gain","on off"]);
  if (buzzer) keys.push(["buzzer","Buzzer","on off"]);
  if (screen) {
    keys.push(["ui.auto_off_delay","Seconds before the display turns off"], ["ui.auto_off_keep_msgs","Keep the display on for messages","0 1"],
      ["ui.auto_off_blank","Blank page before the display turns off","0 1"], ["ui.show_clock","Clock on the display","0 1"],
      ["ui.backlight_delay","Seconds before the backlight turns off"], ["ui.backlight_on_keys","Backlight on a key press","0 1"],
      ["ui.backlight_on_msgs","Backlight on a message","0 1"], ["ui.gps_action","What the GPS button does","toggle once"]);
  }
  return addSettings(table,keys);
}

// The firmware recognizes a caller-supplied two-byte tag before dispatch.
function localCommand(line) {
  const command = line.replace(/^(?:[\x01-\x7f]{2}|[\u0080-\u07ff])\|/,"");
  const disconnect = /^(poweroff|shutdown)$/.test(command) ? "poweroff" : command === "reboot" ? "reboot" : null;
  return {command, disconnect, tag:line.slice(0,line.length - command.length)};
}

function setupLocalConsole({link, $, element, confirmAction, isCurrent, has}) {
  const session = {lines:[], history:[]};
  const actions = [
    ["Read name","get name"], ["Read radio","get radio"],
    ["Wi-Fi status","get wifi.status"],
    ["Set TX power","set tx ","Power (dBm)","Use a value supported by this radio."],
    ["Reboot","reboot"]
  ];
  const cli = setupConsole({
    form:$("localConsoleForm"), prefix:"local", limit:175, element, confirmAction, actions, active:isCurrent,
    isPrivate:line => /set pin /i.test(line),
    question(line,secret) {
      const {command,disconnect} = localCommand(line);
      // The CLI accepts 150 MHz and up, but this radio starts at 300.
      if (command.startsWith("set radio ") && !(parseFloat(command.slice(10)) >= 300)) {
        throw Error("Check frequency, bandwidth, SF and coding rate.");
      }
      if (command === "set web.enabled 0") {
        return T`Turn off the web page? This page stops working. Turn it on again from another app, or over USB or Bluetooth.`;
      }
      if (disconnect === "poweroff") return T`Power off this radio and disconnect all sessions?`;
      if (disconnect === "reboot") return T`Reboot this radio and disconnect all sessions?`;
      if (secret) return command.startsWith("get ") ? T`Show the private reply on this screen?` : T`Send this private command to your radio?`;
      if (/^(set (radio |wifi\.)|tempradio \d|wifi\.clear|ota update$|filter (reset|forged clear|key clear)$)/.test(command)) {
        return T`Run “${command}” on this radio?`;
      }
    },
    async send(line,secret,record) {
      const {command,tag} = localCommand(line);
      try {
        const data = Companion.cmd.localCli(line);
        record();
        cli.busy(T`Sending to this radio…`);
        const frame = await link.request(data,29);
        if (!isCurrent() || !frame) return;
        const body = frame.body.startsWith(tag) ? frame.body.slice(tag.length) : frame.body;
        const reply = body.replace(/^>\s?/,"");
        if (secret && command.startsWith("get ") && body.startsWith("> ")) {
          const dialog = $("privateReply"), value = dialog.querySelector("code");
          value.textContent = reply;
          dialog.onclose = () => {
            value.textContent = "";
            if (isCurrent()) cli.focus();
          };
          dialog.showModal();
          return cli.reply(session,"Private reply shown separately.");
        }
        cli.reply(session,reply,secret);
      } catch (error) {
        if (isCurrent()) cli.echo(session,error.message,"error");
      } finally {
        if (isCurrent()) {
          cli.busy("");
          if (document.activeElement === document.body && matchMedia("(pointer:fine)").matches) cli.focus();
        }
      }
    }
  });
  cli.select(session,{
    title:() => "Local radio · " + $("node").textContent, table:localCommands(has), firmware:"board and firmware",
    about:"ver / board            Firmware and hardware",
    examples:["get radio              Radio settings",
      "get wifi.status        Wi-Fi connection",
      "filter                 Receive filter summary"]
  });
  cli.show();
}
