"use strict";

// The Status page: how the radio is doing, at a glance. The settings themselves are under Settings.

// "3 d 4 h", "4 h 5 min" or "5 min".
function duration(seconds) {
  const minutes = Math.floor(seconds / 60), hours = Math.floor(minutes / 60), days = Math.floor(hours / 24);
  return days ? T`${days} d ${hours % 24} h` : hours ? T`${hours} h ${minutes % 60} min` : T`${minutes} min`;
}

// What the radio did not answer is undefined, and its row is left out.
function overviewRows({core, radio, packets, battery, clock, contacts, maxContacts, web, wifi, ip, duty, filter, forged, echoes, key, air, sampler}) {
  const mv = battery?.mv || core?.mv;
  const known = rows => rows.filter(([, value]) => value !== undefined && value !== false && value !== "");
  const free = web?.match(/ free=(\d+)/), browsers = web?.match(/ browsers=(\d+)/);
  const counts = filter && [...filter.counts.map(([name, count]) => [name, Number(count)]), ["Forged", forged], ["Echo", echoes], ["Key", key]];
  const labels = {Malformed:T`Hidden as broken`, Age:T`Hidden by age`, Path:T`Hidden by repeater`, Sender:T`Hidden by sender`,
    Text:T`Hidden by text`, Forged:T`Hidden by made-up hops`, Echo:T`Hidden as repeated`, Key:T`Hidden adverts`};
  return {
    // 0 mV means the board reports no battery.
    tiles:known([[T`Battery`, mv ? (mv / 1000).toFixed(2) + " V" : undefined], [T`On for`, core && duration(core.uptime)],
      [T`Air in use`, air && air.used + "%"], [T`Noise floor`, radio && radio.noise + " dBm"]]),
    signal:known([[T`Last signal`, radio && packets?.received !== 0 && radio.rssi + " dBm · SNR " + radio.snr + " dB"],
      [T`This radio sent`, air && T`${air.sent}% of the time`], [T`Most it may send`, duty && T`${duty.replace(/ .*/, "")} of the time`],
      [T`Waiting to be sent`, core?.queue], [T`Repeaters heard directly in the last hour`, sampler?.heard.repeaters(Date.now())]]),
    traffic:known([[T`Received`, packets?.received], [T("Sent"), packets?.sent],
      [T`Flood RX / TX`, packets && packets.rxFlood + " / " + packets.txFlood],
      [T`Direct RX / TX`, packets && packets.rxDirect + " / " + packets.txDirect], [T`Receive errors`, packets?.errors],
      [T`Packets with errors`, packets && (packets.errors / (packets.received + packets.errors || 1) * 100).toFixed(1) + "%"],
      [T`Time on air RX / TX`, radio && duration(radio.rxAir) + " / " + duration(radio.txAir)],
      [T`Since this page opened` + " · RX / TX", packets && sampler && sampler.opened.received + " / " + sampler.opened.sent]]),
    senders:sampler?.heard.senders() || [],
    network:known([[T`Wi-Fi`, wifi && T(wifi)], [T`Address`, ip], [T`Open pages`, browsers?.[1]]]),
    device:known([[T`Contacts`, maxContacts ? T`${contacts} of ${maxContacts}` : contacts],
      [T`Storage`, battery?.total ? T`${battery.used} of ${battery.total} KB` : undefined],
      [T`Free memory`, free && Math.round(free[1] / 1024) + " KB"], [T`Device time`, clock && new Date(clock.time * 1000).toLocaleString(T.locale)],
      [T`Error flags`, core?.errors ? "0x" + core.errors.toString(16) : undefined]]),
    filter:!filter ? [] : known([[T`Message Filter`, !filter.on ? T`Off` : filter.dry ? T`Only counts` : T`On`],
      ...counts.filter(([, count]) => count).map(([name, count]) => [labels[name] || name, count])])
  };
}

// Returns what loads the page. While it is open the numbers of the radio follow every 10 s.
function setupOverview({link, sampler, device, self, firmware, contacts, $, element, readings, confirmAction, notice, isCurrent}) {
  const {cmd} = Companion, draw = setupGraphs({sampler, $, element, confirmAction, isCurrent});
  let slow = {}, timer, busy;
  // An answer that says no leaves out a row. A connection that ended is for the caller.
  const read = (...args) => readRadio(link, ...args);
  const ask = async line => {
    const reply = device.version >= 14 && await read(cmd.localCli(line), 29);
    try { return reply ? cliReply(reply.body) : undefined; } catch {}
  };

  async function load(all) {
    if (busy) return;
    busy = true;
    draw(parseFloat(slow.duty));
    $("overviewRefresh").disabled = true;
    try {
      if (all) {
        const filter = filterSummary(await ask("filter") || "");
        slow = {wifi:await ask("get wifi.status"), ip:await ask("get wifi.ip"), web:await ask("get web.status"), duty:await ask("get dutycycle"), filter,
          forged:filter && Number((await ask("filter stats forged"))?.match(/dropped (\d+)/)?.[1] || 0),
          echoes:filter && Number(echoCounts(await ask("filter echo"))[2] || 0),
          key:filter && keyRules(await ask("filter stats key") || "").reduce((sum, rule) => sum + rule.hidden, 0)};
      }
      const battery = await read(cmd.battery(), 12), clock = await read(cmd.clock(), 9), stats = [];
      if (device.version >= 8) for (const type of [0, 1, 2]) stats.push(await read(cmd.stats(type), 24));
      if (!isCurrent()) return;
      const [core, radio, packets] = stats;
      const {tiles, ...lists} = overviewRows({...slow, core, radio, packets, battery, clock, contacts:contacts.size, maxContacts:device.maxContacts, air:link.air, sampler});
      $("tiles").replaceChildren(...tiles.map(([label, value]) => {
        const tile = element("div", "", "panel");
        tile.append(element("small", label), element("strong", value));
        return tile;
      }));
      $("sendersSince").textContent = T`Since ${new Date(sampler.heard.since).toLocaleString(T.locale, {day:"numeric", month:"short", hour:"2-digit", minute:"2-digit"})}`;
      for (const [name, rows] of Object.entries(lists)) {
        readings($(name + "Now"), rows);
        $(name + "Now").parentElement.hidden = !rows.length;
      }
      draw(parseFloat(slow.duty));
    } finally {
      busy = false;
      $("overviewRefresh").disabled = false;
    }
  }

  $("overviewName").textContent = self.name;
  $("overviewModel").textContent = [device.model, firmware || device.firmware].filter(Boolean).join(" · ");
  $("overviewRadio").textContent = self.freq + " MHz · " + self.bw + " kHz · SF" + self.sf + " · 4/" + self.cr + " · " + self.power + " dBm";
  $("overviewRefresh").onclick = () => load(true).catch(error => {
    if (isCurrent()) notice(error.message, true);
  });
  return async () => {
    clearInterval(timer);
    timer = setInterval(() => {
      if (!isCurrent() || $("overview").hidden) return clearInterval(timer);
      if (!document.hidden && !link.updating) load().catch(() => clearInterval(timer));
    }, 10000);
    await load(true);
  };
}

if (typeof module !== "undefined") module.exports = {duration, overviewRows};
