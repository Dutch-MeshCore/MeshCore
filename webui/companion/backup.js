"use strict";

// Save and Restore: the configuration of the radio as a file. A file that someone else made is only values: each one is
// checked here before it becomes a part of a command. Passwords never go in, and the private key only when asked for.
const BACKUP_FORMAT = "dmc-companion-config", BACKUP_LIMIT = 1 << 20;
const HAS_SECRET = /passw|pwd|passphrase|^(\w+_)?pin$|community|(private|prv)_?key/i;

const backupLabels = () => ({name:T`Name`, region:T`Default Region`, filter:T`Message Filter`, contacts:T`Contacts`, channels:T`Channels`,
  tuning:T`Tuning`, radio:T`Radio Settings`});

// identity: {name, publicKey, privateKey}, or nothing.
const backupFile = (settings, identity) =>
  JSON.stringify({format:BACKUP_FORMAT, version:1, saved:new Date().toISOString(), settings, identity}, null, 1);

// Resolves a file into {settings, identity, notes}, or throws why it cannot be used.
function readBackup(source) {
  const damaged = Error(T`This file is damaged, or it was not saved by this page.`), notes = [];
  const need = ok => { if (!ok) throw damaged; };
  let data, others = false;
  try {
    data = JSON.parse(source, function(name, value) {
      if (!HAS_SECRET.test(name) || name === "privateKey" && "publicKey" in this) return value;
      others = true;
    });
  } catch { throw damaged; }
  const object = value => {
    need(value && typeof value === "object" && !Array.isArray(value));
    return value;
  };
  const number = (value, low, high, whole = true) => {
    need(Number.isFinite(value) && value >= low && value <= high && (!whole || Number.isInteger(value)));
    return value;
  };
  const text = (value, pattern) => {
    need(typeof value === "string" && pattern.test(value));
    return value;
  };
  const list = (values, one) => {
    need(Array.isArray(values));
    return values.map(value => one(object(value)));
  };
  // Lengths are for the radio, which says which one it did not take.
  const anyName = /^[^\x00]*$/, some = /[1-9a-f]/;
  const hex = (value, size) => {
    need(some.test(value));
    return text(value, RegExp("^[0-9a-f]{" + size + "}$"));
  };

  need(object(data).format === BACKUP_FORMAT && Number.isInteger(data.version));
  if (data.version !== 1) throw Error(T`This file was saved by a newer version of this page.`);
  const checks = {
    name(value) {
      text(value, /^[^\x00-\x1f]*\S[^\x00-\x1f]*$/);
      need(Companion.byteLength(value) < 32);
      return value;
    },
    radio({freq, bw, sf, cr, power, pathMode, repeat}) {
      need(repeat === undefined || typeof repeat === "boolean");
      return {freq:number(freq, 150, 2500, false), bw:number(bw, 7, 500, false), sf:number(sf, 5, 12), cr:number(cr, 5, 8),
        power:number(power, -9, 40), ...(pathMode !== undefined && {pathMode:number(pathMode, 0, 2)}), ...(repeat !== undefined && {repeat})};
    },
    tuning({rx, airtime, auto = false}) {
      need(typeof auto === "boolean");
      return {rx:number(rx, 0, 20, false), airtime:number(airtime, 0, 1000, false), auto};
    },
    region(name) {
      if (text(name, anyName)) Companion.regionKey(name);
      return name;
    },
    channels:values => list(values, ({name, secret}) => ({name:text(name, anyName), secret:hex(secret, 32)})),
    contacts:values => list(values, ({key, name, type, flags, path, lat, lon, advert}) => {
      if (path) {
        const hashes = text(path, /^[0-9a-f]+(,[0-9a-f]+)*$/).split(","), size = hashes[0].length;
        need([2, 4, 6].includes(size) && hashes.every(hash => hash.length === size) && hashes.length * size <= 128 && hashes.length < 64);
      } else need(path === undefined || path === "");
      return {key:hex(key, 64), name:text(name, anyName), type:number(type, 0, 255), flags:number(flags, 0, 255),
        ...(path !== undefined && {path}), lat:number(lat, -90, 90, false), lon:number(lon, -180, 180, false), advert:number(advert, 0, 0xffffffff)};
    }),
    filter(values) {
      const {dry, ...rules} = object(values);
      need(typeof dry === "boolean" && Array.isArray(rules.allows));
      // A template has an object for each of these.
      return {...filterSettings({...rules, allows:rules.allows.map(sender => ({sender}))}, need).settings, dry};
    }
  };
  const given = object(data.settings), settings = {};
  for (const part in checks) if (given[part] !== undefined) {
    if (["radio", "tuning"].includes(part)) object(given[part]);
    settings[part] = checks[part](given[part]);
  }

  let identity;
  if (data.identity !== undefined) try {
    const {name, publicKey, privateKey} = object(data.identity);
    identity = {name:text(name, anyName), publicKey:hex(publicKey, 64), privateKey:hex(privateKey, 128)};
  } catch {
    // Without the key itself: an error must not show it.
    notes.push(T`The private key in this file is not right. It is left out.`);
  }
  if (others) notes.push(T`This file also holds passwords or other keys. They are left out.`);
  if (!Object.keys(settings).length && !identity) throw Error(notes[0] || T`There is nothing in this file to restore.`);
  return {settings, identity, notes};
}

// A contact as the file has it. Without a path when the radio has none.
function savedContact(contact) {
  const {key, name, type, flags, path, lat, lon, advert} = contact;
  return {key, name, type, flags, ...(path < 192 && {path:Companion.contactPath(contact).join()}), lat, lon, advert};
}

const newOnes = (values, now, id, self) => {
  const known = new Set([self, ...now.map(value => value[id])]);
  return values.filter(value => !known.has(value[id]) && known.add(value[id]));
};

// What each part of a file would change: [{id, same, text}]. room: free places, and the key of this radio.
function backupChanges(settings, now, room) {
  const show = {
    name:name => name,
    region:name => name || T`no region`,
    radio({freq, bw, sf, cr, power, pathMode, repeat}, other) {
      const parts = [freq + " MHz", bw + " kHz", "SF" + sf, "4/" + cr, power + " dBm"];
      if (pathMode !== other.pathMode) parts.push(T`path hash ${T.count(pathMode + 1,"byte")}`);
      if (repeat !== other.repeat) parts.push(repeat ? T`repeat on` : T`repeat off`);
      return parts.join(" · ");
    },
    tuning:({rx, airtime, auto}) => T`RX delay ${rx}, airtime factor ${auto ? T`automatic` : airtime}`,
    filter({enabled, senders, texts, allows, paths, keyRules, forgedHops}) {
      const count = [senders, texts, allows, paths, keyRules, forgedHops].reduce((sum, rules) => sum + rules.length, 0);
      return (enabled ? T`On` : T`Off`) + ", " + T.count(count,"rule");
    }
  };
  // Only what both have: older firmware has fewer settings.
  const same = (a, b) => typeof a !== "object" || Array.isArray(a) ? JSON.stringify(a) === JSON.stringify(b) :
    Object.keys(a).every(key => b[key] === undefined || same(a[key], b[key]));
  return Object.keys(backupLabels()).filter(id => settings[id] !== undefined).map(id => {
    const next = settings[id], old = now[id];
    if (id === "contacts" || id === "channels") {
      const fresh = newOnes(next, old, id === "contacts" ? "key" : "secret", room.self).length;
      const text = T`${fresh} new, ${next.length - fresh} already on this radio` + (fresh > room[id] ? ". " + T`There is room for ${room[id]}.` : "");
      return {id, same:!fresh, text};
    }
    // The airtime factor of the automatic limit follows from the frequency.
    const equal = id === "tuning" && next.auto && old?.auto ? next.rx === old.rx : old !== undefined && same(next, old);
    return {id, same:equal, text:old === undefined ? show[id](next, next) : show[id](old, next) + " → " + show[id](next, old)};
  });
}

// app: the contacts and channels of the page. readAgain: resolves with the settings that the radio has now.
function setupBackup({link, read, bind, $, element, readings, confirmAction, notice, isCurrent, self, device, tuning, readAgain, app}) {
  const {cmd} = Companion, request = link.request.bind(link), labels = backupLabels();
  const cli = async line => cliReply((await request(cmd.localCli(line), 29)).body);
  const hasFilter = !$("messageFilter").hidden, output = $("backup").querySelector("output");
  const say = text => { if (isCurrent()) output.textContent = text; };
  // The loaded file. It can hold a private key, so nothing else on the page gets it.
  let file, chosen;

  const parts = Object.keys(labels).filter(id => id === "filter" ? hasFilter : id === "tuning" ? tuning : id === "region" ? !$("scope").hidden : true);
  const tick = (box, id, text = "", disabled = false) => {
    const label = element("label", "", "check"), input = element("input", ""), words = element("span", labels[id]);
    Object.assign(input, {type:"checkbox", id:box + "-" + id, checked:!disabled, disabled});
    if (text) words.append(element("small", text));
    label.append(input, words);
    return label;
  };
  const ticked = box => Object.keys(labels).filter(id => $(box + "-" + id)?.checked);

  // What the radio has now, of these parts.
  async function present(ids) {
    const now = {}, has = id => ids.includes(id);
    if (has("name") || has("radio") || has("tuning")) {
      const {name, freq, bw, sf, cr, power, pathMode, repeat, rx, airtime} =
        await readAgain(new Set([self, device, ...(tuning ? [tuning] : [])]));
      now.name = name;
      now.radio = {freq, bw, sf, cr, power, ...(pathMode !== undefined && {pathMode}), ...(repeat !== undefined && {repeat})};
      if (tuning) {
        const duty = device.version >= 14 && await read(cmd.localCli("get dutycycle"), 29);
        now.tuning = {rx, airtime, auto:/\(auto/.test(duty?.body)};
      }
    }
    if (has("region")) {
      const scope = await read(cmd.scope(), 28), name = scope?.name.replace(/^#/, "");
      let key = "";
      try { key = name && Companion.regionKey(name); } catch {}
      // One with a key of its own cannot come back from its name.
      if (scope && scope.key === key) now.region = name;
    }
    if (has("channels")) {
      await app.checkSlots();
      now.channels = app.channels().map(({name, secret}) => ({name, secret}));
    }
    if (has("contacts")) now.contacts = [...app.contacts.values()].map(savedContact);
    if (has("filter")) now.filter = await readFilter(cli);
    return Object.fromEntries(ids.filter(id => now[id] !== undefined).map(id => [id, now[id]]));
  }

  // ---- Save
  $("saveParts").replaceChildren(...parts.map(id => tick("save", id)));
  const wantsKey = $("savePrivate");
  wantsKey.checked = wantsKey.disabled = false;
  $("savePrivateNo").hidden = true;
  bind("backupSave", async () => {
    const ids = ticked("save"), withKey = wantsKey.checked;
    if (!ids.length && !withKey) throw Error(T`Choose what to save.`);
    if (withKey && !await confirmAction(T`Save the private key of this radio in the file? Whoever has the file can pose as this radio and read its direct messages.`, T`Save with private key`)) return;
    const settings = await present(ids);
    let identity;
    if (withKey) {
      // Only now, and only in this function.
      const reply = await request(cmd.privateKey(), 14).catch(error => {
        if (!error.disabled && error.radio === undefined) throw error;
      });
      wantsKey.checked = false;
      if (!reply?.secret) {
        wantsKey.disabled = true;
        $("savePrivateNo").hidden = false;
        throw Error(T`This firmware does not give its private key. Nothing was saved.`);
      }
      identity = {name:self.name, publicKey:self.key, privateKey:Array.from(reply.secret, byte => byte.toString(16).padStart(2, "0")).join("")};
      reply.secret.fill(0);
    }
    if (!isCurrent()) return;
    const url = URL.createObjectURL(new Blob([backupFile(settings, identity)], {type:"application/json"}));
    const place = element("a", "");
    place.href = url;
    place.download = "meshcore-" + (self.name.replace(/[^\p{L}\p{N}]+/gu, "-").replace(/^-|-$/g, "") || "radio") + "-" +
      new Date().toISOString().slice(0, 10) + (withKey ? "-with-private-key" : "") + ".json";
    place.click();
    setTimeout(() => URL.revokeObjectURL(url), 10000);
    const left = ids.filter(id => !(id in settings)).map(id => labels[id]);
    return T`Saved as ${place.download}.` + (left.length ? " " + T`Not in the file: ${left.join(", ")}.` : "");
  });

  // ---- Restore
  const field = $("restoreFile"), wantsIdentity = $("restorePrivate");
  function forget() {
    file = chosen = undefined;
    wantsIdentity.checked = false;
    $("restore").hidden = true;
    $("restoreParts").replaceChildren();
    $("restoreKeys").replaceChildren();
  }
  forget();
  $("restoreOpen").onclick = () => {
    field.value = "";
    field.click();
  };
  field.onchange = () => {
    chosen = field.files[0];
    if (chosen) $("restoreRead").click();
  };
  const room = () => ({self:self.key, contacts:Math.max(0, (device.maxContacts || Infinity) - app.contacts.size), channels:app.freeSlots()});
  bind("restoreRead", async () => {
    const source = chosen;
    forget();
    if (source.size > BACKUP_LIMIT) throw Error(T`This file is larger than 1 MB. A saved configuration is never that large.`);
    const next = readBackup(await source.text());
    // What this radio does not have.
    const usable = Object.fromEntries(Object.entries(next.settings).filter(([id]) => parts.includes(id)));
    const now = await present(Object.keys(usable));
    if (!isCurrent()) return;
    file = {...next, settings:usable};
    $("restoreParts").replaceChildren(...backupChanges(usable, now, room()).map(({id, same, text}) =>
      tick("restore", id, same ? T`The same as now` : text, same)));
    const {identity, notes} = file, known = identity?.publicKey === self.key;
    $("restoreIdentity").hidden = !identity || known;
    if (identity && !known) readings($("restoreKeys"), [[T`This radio now`, self.name + " · " + self.key],
      [T`In the file`, identity.name + " · " + identity.publicKey]]);
    $("restoreNotes").textContent = [...notes, known && T`The file has the private key that this radio already uses.`].filter(Boolean).join(" ");
    if (known) file.identity = undefined;
    $("restore").hidden = false;
    return T`Check the file. Nothing changes until you restore it.`;
  });

  bind("restore", async () => {
    const ids = ticked("restore"), {settings} = file, identity = wantsIdentity.checked ? file.identity : undefined;
    if (!ids.length && !identity) throw Error(T`Choose what to restore.`);
    if (ids.length && !await confirmAction(T`Change this on the radio: ${ids.map(id => labels[id]).join(", ")}?` +
      (ids.includes("filter") ? " " + T`Its own filter rules are erased first.` : "") +
      (ids.includes("radio") ? " " + T`With other radio settings it no longer hears those who stay on the present ones.` : ""), T`Restore`)) return;
    if (identity && !await confirmAction(T`Make this radio the node “${identity.name}”? Its present identity is lost unless you saved it first. Two radios with the same key at the same time cause trouble.`,
      T`Take over identity`)) return;

    const failed = new Map();
    // Goes on after something that the radio refuses, but not without a connection.
    const attempt = async (label, task) => {
      try {
        await task();
        return true;
      } catch (error) {
        if (!isCurrent()) throw error;
        const {count, reasons} = failed.get(label) || {count:0, reasons:new Set()};
        failed.set(label, {count:count + 1, reasons:reasons.add(error.message)});
      }
    };
    const steps = {
      region:value => attempt(labels.region, () => request(cmd.setScope(value, value && Companion.regionKey(value)))),
      async filter({dry, ...rules}) {
        if (!await attempt(labels.filter, () => cli("filter reset"))) return;
        const lines = templateLines(rules, {sender:[], text:[], allow:[], path:[], key:[], forged:[]});
        if (dry) lines.unshift("filter dryrun on");
        for (const line of lines) await attempt(labels.filter, () => cli(line));
      },
      async contacts(values) {
        const fresh = newOnes(values, [...app.contacts.values()], "key", self.key).filter(({key}) => key !== identity?.publicKey);
        let done = 0;
        for (const contact of fresh) {
          say(T`Contacts: ${++done} of ${fresh.length}`);
          await attempt(labels.contacts, async () => {
            // With a full list some radios put a new contact in the place of an old one.
            if (!room().contacts) throw Error(T`Contact storage full. Remove a contact to make space.`);
            await request(cmd.whole(contact));
            await link.refreshContact(contact.key);
          });
        }
      },
      async channels(values) {
        for (const {name, secret} of newOnes(values, app.channels(), "secret")) await attempt(labels.channels, () => app.addChannel(name, secret));
      },
      name:value => attempt(labels.name, () => request(cmd.name(value))),
      tuning:({rx, airtime, auto}) => attempt(labels.tuning, async () => {
        // The factor in force does not end the automatic limit.
        await request(cmd.setTuning(rx, auto ? (await request(cmd.tuning(), 23)).airtime : airtime));
        if (auto) await cli("set dutycycle auto");
      }),
      async radio({freq, bw, sf, cr, power, pathMode, repeat}) {
        await attempt(labels.radio, () => request(cmd.power(power)));
        if (pathMode !== undefined && device.pathMode !== undefined) await attempt(labels.radio, () => request(cmd.pathMode(pathMode)));
        await attempt(labels.radio, () => request(cmd.radio(freq, bw, sf, cr, device.repeat === undefined ? undefined : !!repeat)));
      }
    };
    try {
      for (const id in labels) if (id !== "radio" && ids.includes(id)) {
        say(T`Restoring: ${labels[id]}`);
        await steps[id](settings[id]);
      }
      const taken = identity && await attempt(T`Private key`, () => takeOver(identity, attempt));
      if (ids.includes("radio")) await steps.radio(settings.radio);

      const problems = [...failed].map(([label, {count, reasons}]) => label + (count > 1 ? " (" + count + ")" : "") + ": " + [...reasons].join(" "));
      // Kept while the page connects again. That reads everything, and opens the messages of the identity it finds.
      notice([taken && T`This radio is now “${identity.name}”. Messages of its old identity stay in this browser, under that identity.`,
        problems.length ? T`Restored, except for:` + " " + problems.join(" · ") : T`Restored.`].filter(Boolean).join(" "), problems.length > 0, true);
    } finally {
      if (isCurrent()) forget();
      else file = undefined;
    }
    link.drop();
  });

  // The radio loads its contacts from storage again when it gets another key, and it stores them five seconds after the
  // last change. So wait first, and then put back what was not stored yet.
  async function takeOver({publicKey, privateKey}, attempt) {
    const rows = () => request(cmd.contacts(), 4);
    say(T`Waiting until the radio has stored its contacts…`);
    await new Promise(resolve => setTimeout(resolve, 6000));
    // New messages wait in the radio, or they would end up with those of the old identity.
    await link.hold();
    let done = false;
    try {
      const before = await rows(), frame = cmd.setPrivateKey(privateKey);
      try {
        await request(frame).catch(error => {
          if (error.disabled || error.radio === 1) throw Error(T`This firmware does not take another private key.`);
          if (error.radio === 6) throw Error(T`The radio does not accept this private key.`);
          if (error.radio === 5) throw Error(T`The radio could not store the private key and keeps the one it has.`);
          throw error;
        });
        done = true;
      } finally {
        frame.fill(0);
      }
      const state = row => String(row.raw.slice(1, 144)), after = new Set((await rows()).map(state));
      for (const row of before) if (!after.has(state(row))) await attempt(T`Contacts`, () => request(cmd.add(row)));
      const {key} = await link.start();
      if (key !== publicKey) throw Error(T`The radio has another public key now than the file says: ${key}`);
    } finally {
      if (!done) link.release();
    }
  }
}

if (typeof module !== "undefined") module.exports = {backupFile, readBackup, backupChanges, savedContact};
