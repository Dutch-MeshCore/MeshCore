"use strict";

// The last packets that the radio heard while this page was open. See kept.js for how they stay.

// Packet.h, PAYLOAD_TYPE_.
const typeName = type => ({0:T`Request`, 1:T`Answer`, 2:T`Direct message`, 3:T`Confirmation`, 4:T`Advert`, 5:T`Channel message`,
  6:T`Channel data`, 7:T`Anonymous request`, 8:T`Path`, 9:T`Trace`, 10:T`Part of a packet`, 11:T`Control`, 15:T`Other data`})[type] || T`Unknown type ${type}`;
const packetTypes = [5, 2, 4, 3, 0, 1, 7, 8, 9, 11, 6, 10, 15];

// A push of MyMesh::logRxRaw, which comes before any check, so it can hold anything.
function readPacket(push) {
  const {hex, pathHashes} = Companion, signed = n => n < 128 ? n : n - 256;
  const raw = push.subarray(3), route = raw[0] & 3, type = raw[0] >> 2 & 15, coded = route === 0 || route === 3;
  const packet = {raw, snr:signed(push[1]) / 4, rssi:signed(push[2]), size:raw.length, type, direct:route >= 2, hashes:[]};
  const at = coded ? 5 : 1, path = raw[at], start = at + 1 + (path & 63) * (1 + (path >> 6));
  if (!(start < raw.length) || raw[0] >> 6 || path >= 192 || start - at > 65) return {...packet, broken:true};
  const body = raw.subarray(start), part = (from, to) => hex(body.subarray(from, to));
  Object.assign(packet, {code:coded ? raw[1] | raw[2] << 8 : 0, path, hashes:pathHashes(path, raw.subarray(at + 1)), body});
  if ([0, 1, 2, 8].includes(type)) Object.assign(packet, {to:part(0, 1), from:part(1, 2)});
  if (type === 7) Object.assign(packet, {to:part(0, 1), from:part(1, 33)});
  if (type === 3) packet.check = part(0, 4);
  if (type === 5 || type === 6) packet.channel = part(0, 1);
  if (type === 4) {
    packet.from = part(0, 32);
    if (body.length > 35) packet.time = new DataView(body.buffer, body.byteOffset).getUint32(32, true);
    const flags = body[100], name = 101 + (flags & 16 ? 8 : 0) + (flags & 32 ? 2 : 0) + (flags & 64 ? 2 : 0);
    if (flags & 128) packet.name = new TextDecoder().decode(body.subarray(name)).split("\0")[0];
  }
  if (type === 9) {
    if (body.length < 9) return {...packet, broken:true};
    const width = 1 << (body[8] & 3);
    // The path of a trace holds the signals so far.
    packet.snrs = Array.from(raw.subarray(at + 1, start), n => signed(n) / 4);
    packet.hashes = [];
    for (let i = 9; i + width <= body.length; i += width) packet.hashes.push(part(i, i + width));
  }
  return packet;
}

class PacketLog {
  constructor(most = 500) {
    this.most = most;
    this.clear();
  }

  // Cheap: a packet is only read when somebody looks at it.
  add(push, at, offset) {
    if (this.packets.length === this.most) this.packets.shift();
    this.packets.push({push, at, offset, text:packBytes(push)});
    this.fresh++;
  }

  save() {
    return this.packets.map(({at, text, offset}) => offset === undefined ? [at, text] : [at, text, offset]);
  }

  load(list) {
    this.packets = list.slice(-this.most).map(([at, text, offset]) => {
      if (!Number.isFinite(at)) throw Error("No time");
      return {push:unpackBytes(text), at, text, offset:Number.isFinite(offset) ? offset : undefined};
    });
    this.update();
  }

  // From now on the list has what came in meanwhile.
  update() {
    this.seen = [...this.packets].reverse();
    this.fresh = 0;
  }

  shown(type) {
    for (const packet of this.seen) if (packet.push) {
      Object.assign(packet, readPacket(packet.push));
      delete packet.push;
    }
    return type === undefined ? this.seen : this.seen.filter(packet => packet.type === type);
  }

  clear() {
    this.packets = [];
    this.update();
  }
}

// The Packets page. channelOf(hash) and nameOf(hash) give names.
function setupPacketLog({$, element, readings, nameOf, channelOf, regions, pathList, changed, cleared}) {
  const log = new PacketLog(), list = $("packetRows"), pick = $("packetType"), pause = $("packetPause"), dialog = $("packetView");
  const clock = new Intl.DateTimeFormat(T.locale, {hour:"2-digit", minute:"2-digit", second:"2-digit"});
  const today = new Date().toDateString(), day = new Intl.DateTimeFormat(T.locale, {day:"numeric", month:"short"});
  const clockOf = at => (new Date(at).toDateString() === today ? "" : day.format(at) + " ") + clock.format(at);
  const paused = () => pause.getAttribute("aria-pressed") === "true";
  const visible = () => !document.hidden && list.getClientRects().length > 0;
  // Nothing moves under somebody who reads: not when the list is scrolled, and not under the mouse or the focus.
  const reading = () => list.childElementCount > 0 && (list.scrollTop > 4 || dialog.open || list.contains(document.activeElement) || list.matches(":hover") && matchMedia("(hover:hover)").matches);
  let timer;

  const regionOf = packet => {
    if (packet.region === undefined && packet.code) packet.region = regions.find(packet) || "";
    return packet.code ? packet.region || T`another region` : packet.direct ? undefined : T`no region`;
  };
  const kind = packet => packet.broken ? T`Not readable` : typeName(packet.type);
  const routeOf = packet => packet.direct ? T`Direct` : T`Flood`;
  const named = hash => (nameOf(hash) ? nameOf(hash) + " " : "") + hash;

  function row(packet) {
    if (packet.row) return packet.row;
    const button = element("button", ""), top = element("span", "", "line"), text = element("small", "");
    const who = packet.name || packet.channel && channelOf(packet.channel);
    top.append(element("time", clockOf(packet.at)), element("strong", kind(packet)), element("small", who || ""),
      element("span", packet.snr + " dB · " + packet.rssi + " dBm", "strength"));
    const hops = packet.hashes.map(named).join(" → ") || !packet.direct && !packet.broken && T`No repeaters`;
    text.textContent = [...(packet.broken ? [] : [routeOf(packet), regionOf(packet), hops]), T`${packet.size} bytes`].filter(Boolean).join(" · ");
    button.append(top, text);
    button.setAttribute("aria-haspopup", "dialog");
    button.onclick = () => open(packet);
    return packet.row = button;
  }

  function open(packet) {
    const {from, to, channel, name, check, time, snrs, raw} = packet;
    const rows = [[T`Time`, new Date(packet.at).toLocaleString(T.locale)], [T`Type`, kind(packet)], [T`Name`, name],
      [T`From`, from && named(from)], [T`To`, to && named(to)], [T`Channel`, channel && [channelOf(channel), channel].filter(Boolean).join(" · ")],
      [T`Confirms`, check], [T`Clock of the sender`, time && new Date(time * 1000).toLocaleString(T.locale)],
      ...(packet.broken ? [] : [[T`Route`, routeOf(packet)], [T`Region`, regionOf(packet)],
        [T`Message ID`, Companion.packetHash(packet.type, packet.body, packet.path)]]),
      [T`Signals so far`, snrs?.length && snrs.join(", ") + " dB"], [T`Size`, T`${packet.size} bytes`], ["SNR", packet.snr + " dB"], ["RSSI", packet.rssi + " dBm"],
      [T`Frequency error`, packet.offset !== undefined && packet.offset + " Hz"]];
    readings($("packetFields"), rows.filter(([, value]) => value));
    $("packetHops").replaceChildren(...(packet.hashes.length ? [element("h3", packet.direct ? T`Remaining route` : T`Hops`), pathList(packet.hashes)] : []));
    $("packetRaw").textContent = Companion.hex(raw);
    $("packetCopied").textContent = "";
    dialog.showModal();
    dialog.scrollTop = 0;
  }
  $("packetCopy").onclick = async () => {
    let done = T`Copied.`;
    try { await copyText($("packetRaw").textContent, dialog); } catch { done = T`Copy is not possible here. Select the text to copy it.`; }
    $("packetCopied").textContent = done;
  };

  function draw(all) {
    clearTimeout(timer);
    timer = undefined;
    if (!visible()) return;
    if (!paused() && !reading()) log.update();
    const rows = log.shown(pick.value ? Number(pick.value) : undefined).map(row), keep = new Set(rows);
    if (all) list.replaceChildren(...rows);
    else {
      for (const old of [...list.children]) if (!keep.has(old)) old.remove();
      list.prepend(...rows.filter(one => !one.isConnected));
    }
    $("packetNone").hidden = rows.length > 0;
    $("packetNone").textContent = pick.value ? T`No packets of this type.` : T`Nothing heard yet.`;
    $("packetNew").hidden = !log.fresh;
    $("packetNew").textContent = T`Show ${log.fresh} new`;
  }
  const later = () => timer ??= setTimeout(() => draw(), 500);

  pick.append(...packetTypes.map(type => new Option(typeName(type), type)));
  pick.onchange = () => {
    list.scrollTop = 0;
    draw(true);
  };
  for (const event of ["scroll", "mouseleave", "focusout"]) list.addEventListener(event, () => { if (log.fresh) later(); });
  document.addEventListener("visibilitychange", () => draw());
  $("packetNew").onclick = () => {
    list.scrollTop = 0;
    log.update();
    draw();
    pick.focus({preventScroll:true});
  };
  pause.onclick = () => {
    pause.setAttribute("aria-pressed", !paused());
    pause.textContent = paused() ? T`Continue` : T`Pause`;
    draw();
  };
  $("packetClear").onclick = () => cleared();

  return {
    add(push, at, offset) {
      log.add(push, at, offset);
      changed();
      if (!timer && visible()) later();
    },
    // The page opens. Names and regions can be known by now.
    open() {
      for (const packet of log.seen) delete packet.row;
      draw(true);
    },
    save:() => log.save(),
    load(list) {
      log.load(list);
      draw(true);
    },
    clear() {
      log.clear();
      draw(true);
    }
  };
}

if (typeof module !== "undefined") module.exports = {readPacket, PacketLog, typeName};
