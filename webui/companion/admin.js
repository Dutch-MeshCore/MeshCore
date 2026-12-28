// Ported from agessaman/MeshCore (https://github.com/agessaman/MeshCore), observer-firmware-dev 28a57bb2, MIT License.
"use strict";

function remoteCommands(room) {
  const table = [
    ["ver","Firmware version"], ["board","Board and hardware"], ["clock","Device time in UTC"],
    ["clock sync","Sync to the companion clock"], ["time ","Set time in epoch seconds"],
    ["memory","Free memory"], ["power","Power status"], ["region","Configured region"],
    ["advert","Send a flood advert"], ["advert.zerohop","Send a local advert"],
    ["neighbors","Recently heard nodes"], ["neighbor.remove ","Remove a neighbor by public key"],
    ["discover.neighbors","Ask nearby repeaters to respond"], ["discover.scopes","Collect neighbor scopes"],
    ["setperm ","Public key and permissions"], ["password ","Change admin password"],
    ["set guest.password ","Change guest password"], ["set ro.password ","Change read-only password"],
    ["tempradio ","Temporary radio settings (MHz,kHz,SF,CR,minutes)"], ["clear stats","Reset counters"],
    ["sensor list","List sensor settings"], ["sensor get ","Read a sensor setting by key"],
    ["sensor set ","Sensor key and value"], ["gps on","Enable GPS"], ["gps off","Disable GPS"],
    ["gps sync","Sync time and location"], ["gps setloc","Save GPS location"],
    ["powersaving","Power saving mode"], ["powersaving on","Enable power saving"], ["powersaving off","Disable power saving"],
    ["log start","Start packet logging"], ["log stop","Stop packet logging"], ["log erase","Erase packet logs"],
    ["get public.key","Node public key"], ["get role","Node role"], ["get freq","Frequency in MHz"],
    ["get mqtt.status","Broker connections"], ["ping","Ping the gateway"], ["ota check","Check for updates"],
    ["ota branch","Release channel"], ["ota update","Install update and restart"],
    ["reboot","Restart the node"], ["clkreboot","Reset clock and restart"],
    ["poweroff","Power off"], ["shutdown","Power off"]
  ];
  if (room) table.push(["room.post ","Post a system message"]);
  const keys = [
    ["name","Node name"], ["lat","Latitude"], ["lon","Longitude"], ["owner.info","Owner information"],
    ...radioKeys, ["advert.interval","Local advert interval in minutes"],
    ["flood.advert.interval","Flood advert interval in hours"], ["advert.loc","Advert location","none prefs share"],
    ["allow.read.only","Read-only access","on off"], ["adc.multiplier","Battery calibration"]
  ];
  if (!room) keys.push(["repeat","Repeat traffic","on off"], ["flood.max","Flood hop limit"],
    ["flood.max.advert","Advert hop limit"], ["flood.max.unscoped","Unscoped hop limit"],
    ["loop.detect","Loop detection","off minimal moderate strict"]);
  return addSettings(table,keys);
}

function setupAdmin({link, $, element, readings, now, contacts, resolveHash, stamp, age, kept, confirmAction, onMap}) {
  const {cmd} = Companion;
  const sessions = new Map();
  const role = bits => [T`Guest`, T`Read only`, T`Read/write`, T`Admin`][bits & 3];
  const result = $("remoteResult");
  const panels = [...$("remotePanels").children];
  const panelButton = name => panels.find(button => button.dataset.panel === name);
  let current, pending, closed = false;
  // What a guest may ask is the same as for an admin, but for the sensors.
  const reportOf = session => session.guest && session.panel === "telemetry" ? "guestTelemetry" : session.panel;
  const readReport = (panel, {time, data}, room) => panel === "status" ?
    {time, columns:statusRows({remote:Companion.remoteStatus(data, room)})} : {time, rows:Companion.telemetry(data)};
  const showAge = () => {
    const report = current?.login && current.reports[reportOf(current)];
    if (!report) return;
    const count = report.total === undefined ? "" : T` · ${report.rows.length} of ${report.total}`;
    $("reportTime").textContent = T`Updated ${stamp(report.time)}` + " · " + age(report.time) + count + (report.columns || report.rows.length ? "" : T` · No entries`);
  };
  const ages = setInterval(showAge, 30000);
  let sequence = crypto.getRandomValues(new Uint16Array(1))[0];
  const nextToken = () => (++sequence % 1296).toString(36).padStart(2,"0") + "|";
  const cli = setupConsole({
    form:$("consoleForm"), limit:157, element, confirmAction,
    actions:[
      ["Set TX power", "set tx ", "Power (dBm)", "Use a value supported by the remote radio."],
      ["Set advert interval", "set advert.interval ", "Minutes", "60–240 in steps of 2, or 0 to turn off"],
      ["Set flood limit", "set flood.max ", "Maximum hops", "0–64"],
      ["Enable repeat", "set repeat on"],
      ["Disable repeat", "set repeat off"],
      ["Change admin password", "password ", "New password", "Up to 15 UTF-8 bytes"],
      ["Send advert", "advert"],
      ["Reboot", "reboot"]
    ],
    active:() => !closed && !pending && current?.login?.admin,
    question(line,secret) {
      if (secret || /^(reboot|clkreboot|poweroff|shutdown|set (radio |repeat off|freq |wifi\.ssid )|tempradio |ota update|log erase|setperm )/.test(line)) {
        return T`Send ${secret ? T`this private command` : line} to ${$("remoteTarget").textContent}?`;
      }
    },
    send(line,secret,record) {
      const restart = /^(reboot|clkreboot|poweroff|shutdown)/.test(line);
      const token = nextToken();
      send(key => {
        if (/^password /.test(line) && Companion.byteLength(line.slice(9)) > 15) throw Error(T`Password exceeds 15 UTF-8 bytes.`);
        const data = cmd.cli(key.slice(0,12),now(),token + line);
        record();
        return data;
      }, restart ? null : "cli",(session,frame) => {
        const reply = frame?.body.slice(3).replace(/^>\s?/,"");
        if (restart) cli.reply(session,(/^(poweroff|shutdown)/.test(line) ? "Shutdown" : "Reboot") + " sent. The node won’t confirm it.");
        else if (/^password now: /i.test(reply)) cli.reply(session,"Password changed.");
        else cli.reply(session,reply,secret);
      },token);
    }
  });

  function select(contact) {
    $("admin").hidden = !contact;
    if (contact) $("remoteTarget").textContent = (contact.name || T`Remote node`) + " · " + contact.key.slice(0,12);
    if (contact?.key === current?.key) return;
    current = null;
    $("remotePassword").value = "";
    if (!contact) return cli.select(null);
    const room = contact.type === 3;
    if (!sessions.has(contact.key)) {
      const reports = {};
      for (const [panel, report] of Object.entries(kept.get(contact.key))) {
        try { reports[panel] = readReport(panel, report, room); } catch {}
      }
      sessions.set(contact.key, {key:contact.key, panel:"status", reports, lines:[], history:[]});
    }
    current = sessions.get(contact.key);
    cli.select(current,{
      table:remoteCommands(room), firmware:"remote firmware",
      title:() => (room ? T`Room Server` : T`Repeater`) + " · " + $("remoteTarget").textContent,
      hide:line => room && /^set (repeat|flood)/.test(line),
      about:"ver / board / clock    Firmware, hardware and time",
      examples:["advert                 Send a flood advert", room ? "room.post <text>       Post a system message" :
        "neighbors              Show nearby nodes"]
    });
    draw();
    if (current.panel === "cli") cli.show();
    $("admin").scrollTop = 0;
  }

  function draw() {
    if (!current || closed) return;
    const {key,login,panel,reports,error,notice} = current;
    const room = contacts.get(key)?.type === 3;
    result.className = !pending && error ? "error" : "";
    result.textContent = pending ? pending.label : error || notice || "";
    for (const button of $("admin").querySelectorAll("button")) button.disabled = !!pending;
    $("remoteLogin").hidden = !!login;
    $("remoteTools").hidden = !login;
    if (!login) {
      $("consoleForm").hidden = true;
      $("reportRows").replaceChildren();
      return;
    }
    const admin = login.admin && !current.guest;
    $("access").textContent = (current.guest ? T`What a guest sees` : admin ? T`Admin` : role(login.permissions)) + " · " + key.slice(0,12);
    $("asGuest").hidden = room || !login.admin;
    $("asGuest").textContent = current.guest ? T`Back to admin` : T`View as guest`;
    $("asGuest").setAttribute("aria-pressed", !!current.guest);
    for (const button of panels) {
      const name = button.dataset.panel;
      button.hidden = (room && name === "neighbors") || (name === "about" && (room || !(login.level >= 2))) ||
        (!admin && (name === "acl" || name === "cli"));
      button.setAttribute("aria-pressed", name === panel);
    }
    $("report").hidden = panel === "cli";
    $("consoleForm").hidden = panel !== "cli";
    if (panel === "cli") {
      cli.busy(pending?.label || "");
      return;
    }
    const report = reports[reportOf(current)];
    const title = panel === "acl" ? T`Access list` : panelButton(panel).textContent;
    $("reportName").textContent = title;
    $("refreshRemote").setAttribute("aria-label",T`Refresh ${T.lower(title)}`);
    $("reportRows").replaceChildren();
    $("moreNeighbors").hidden = !report?.more;
    $("neighborsMap").hidden = panel !== "neighbors" || !report?.rows.length;
    if (!report) {
      $("reportTime").textContent = T`Choose Refresh to request ${T.lower(title)} from this node.`;
      return;
    }
    showAge();
    for (const [heading,rows] of report.columns || [["",report.rows]]) {
      const column = element("div","");
      if (heading) column.append(element("h4",heading));
      const list = element("dl","");
      readings(list, rows);
      column.append(list);
      $("reportRows").append(column);
      if (panel === "neighbors" && admin) rows.forEach((row, i) => {
        const button = element("button", T`Remove`, "inline");
        button.setAttribute("aria-label", T`Remove ${row[0]}`);
        button.disabled = !!pending;
        button.onclick = () => removeNeighbor(row);
        list.children[2*i + 1].append(" ", button);
      });
    }
  }

  async function removeNeighbor(row) {
    const session = current, [name,,prefix] = row;
    if (!await confirmAction(T`Remove ${name} from the neighbors of this node? It comes back when the node hears it again.`, T`Remove`)) return;
    if (current !== session) return;
    const token = nextToken();
    send(key => cmd.cli(key.slice(0,12), now(), token + "neighbor.remove " + prefix), "cli", (session, frame) => {
      const reply = frame.body.slice(token.length).replace(/^> /, "");
      if (!reply.startsWith("OK")) throw Error(T`The node did not remove it: ${reply}`);
      const report = session.reports.neighbors;
      report.rows = report.rows.filter(other => other !== row);
      report.total--;
      session.notice = T`Removed ${name}.`;
    }, token);
  }

  $("asGuest").onclick = () => {
    current.guest = !current.guest;
    if (["acl", "cli"].includes(current.panel)) current.panel = "status";
    current.error = current.notice = "";
    draw();
  };

  for (const button of panels) button.onclick = () => {
    current.panel = button.dataset.panel;
    current.error = current.notice = "";
    draw();
    if (current.panel === "cli") {
      cli.show();
      if (matchMedia("(pointer:fine)").matches) cli.focus();
    }
  };

  // Reserve one remote transaction across contacts without blocking local commands or message drains.
  async function exchange(contact, make, expected, token, progress) {
    if (pending) throw Error(T`Wait for the current remote request to finish.`);
    if (closed) throw Error(T`Radio disconnected.`);
    const {key} = contact;
    const name = contact.name || key.slice(0,12);
    if ([...contacts.keys()].some(k => k !== key && k.startsWith(key.slice(0,12)))) {
      throw Error(T`Two contacts share this key prefix. Cannot identify replies safely.`);
    }
    const data = make(key);
    pending = {label:T`Sending to ${name}…`};
    try {
      progress?.(pending.label);
      draw();
      const sent = await link.request(data, expected === 0 ? 0 : 6);
      if (closed) throw Error(T`Radio disconnected.`);
      if (expected != null && expected !== 0) {
        const minimum = sent.flood || contact.path === 255 ? 30 : 10 + (contact.path & 63)*2;
        const seconds = Math.min(180,Math.ceil(Math.max(sent.timeout/800, minimum)));
        pending.label = T`Waiting for ${name} · up to ${seconds} s`;
        progress?.(pending.label);
        draw();
        return await new Promise((resolve,reject) => {
          pending.reject = reject;
          pending.timer = setTimeout(() => reject(Error(T`No reply after ${seconds} s. Check the path and access, then try again.`)), seconds*1000);
          pending.receive = frame => {
            if (token) {
              if (frame.type === 1 && frame.id === key.slice(0,12) && frame.body?.startsWith(token)) resolve(frame);
            } else if (expected === 0x8c) {
              if (frame.code === expected && frame.tag === sent.ack) resolve(frame);
            } else if (frame.prefix === key.slice(0,12)) {
              if (frame.code === expected) resolve(frame);
              else if (expected === 0x85 && frame.code === 0x86) reject(Error(T`Login rejected. Check the password and try again.`));
            }
          };
        });
      }
    } finally {
      clearTimeout(pending.timer);
      pending = null;
      if (progress) draw();
    }
  }

  async function send(make, expected, apply, token) {
    if (pending || !current || closed) return;
    const session = current, contact = contacts.get(session.key);
    session.error = session.notice = "";
    const focus = document.activeElement;
    try {
      const frame = await exchange(contact,make,expected,token);
      if (!closed) apply(session,frame,contact);
    } catch (error) {
      session.error = error.message;
      if (token && session.panel === "cli") cli.echo(session,error.message,"error");
    } finally {
      draw();
      if (current === session && !closed && document.activeElement === document.body) {
        const next = session.login ? panelButton(session.panel) : $("remotePassword");
        const fallback = focus?.offsetWidth ? focus : next;
        if (token && session.panel === "cli" && matchMedia("(pointer:fine)").matches) cli.focus(fallback);
        else fallback.focus({preventScroll:true});
      }
    }
  }

  async function fetchName(contact, progress) {
    const login = sessions.get(contact.key)?.login;
    if (login && (contact.type === 3 || !(login.level >= 2))) {
      if (!login.admin) throw Error(T`This node requires an admin login to read its name.`);
      const token = nextToken();
      const frame = await exchange(contact, key =>
        cmd.cli(key.slice(0,12),now(),token + "get name"), "cli", token, progress);
      if (!frame.body.startsWith(token + "> ")) throw Error(T`The node did not return a name.`);
      return {name:frame.body.slice(token.length + 2)};
    }
    if (contact.type !== 2) throw Error(T`Log in as an admin to fetch a room name.`);
    const frame = await exchange(contact, login ? cmd.owner : () => cmd.anonOwner(contact), 0x8c, null, progress);
    return Companion.ownerInfo(frame.data,!login);
  }

  $("remoteLogin").onsubmit = event => {
    event.preventDefault();
    send(key => {
      const password = $("remotePassword").value;
      $("remotePassword").value = "";
      return cmd.login(key,password);
    }, 0x85, (session,login) => {
      session.login = login;
      session.guest = false;
      session.panel = "status";
    });
  };
  $("remoteLogout").onclick = () => send(cmd.logout,0,session => {
    session.login = null;
    session.reports = {};
    kept.forget(session.key);
    session.lines = [];
    session.history = [];
    session.notice = T`Login forgotten here. The node’s access list is unchanged.`;
    if (current === session) cli.reset();
  });

  function refresh(more) {
    const {panel,reports,guest} = current, slot = reportOf(current);
    const previous = more ? reports.neighbors.rows : [];
    const [make,code] = {
      status:[cmd.status,0x87], telemetry:guest ? [cmd.guestTelemetry,0x8c] : [cmd.remoteTelemetry,0x8b], about:[cmd.owner,0x8c],
      neighbors:[key => cmd.neighbors(key,previous.length),0x8c], acl:[cmd.acl,0x8c]
    }[panel];
    send(make,code,(session,frame,contact) => {
      const report = {time:now()};
      if (panel === "status" || panel === "telemetry") {
        Object.assign(report, readReport(panel, {...report, data:frame.data}, contact.type === 3));
        if (!guest) kept.put(session.key, panel, report.time, frame.data);
      }
      if (panel === "about") {
        const {firmware,name,owner} = Companion.ownerInfo(frame.data);
        report.rows = [[T`Firmware`,firmware], [T`Name`,name], [T`Owner info`,owner || T`None provided`]];
      }
      if (panel === "acl") report.rows = Companion.acl(frame.data).map(row =>
        [resolveHash(row.prefix),role(row.permissions) + " (" + row.permissions + ")"]);
      if (panel === "neighbors") {
        const {rows,total} = Companion.neighbors(frame.data);
        report.total = total;
        report.rows = previous.concat(rows.map(row => [resolveHash(row.prefix),T`${row.snr} dB · ${row.age} s ago`, row.prefix, row]));
        report.more = rows.length > 0 && report.rows.length < total;
      }
      session.reports[slot] = report;
    });
  }
  $("refreshRemote").onclick = () => refresh(false);
  $("moreNeighbors").onclick = () => refresh(true);
  $("neighborsMap").onclick = () => onMap(current.key);

  return {
    select, fetchName,
    loginFor:key => sessions.get(key)?.login,
    busy:() => !!pending,
    // Of every node that told its neighbors: by key when it did, how many it has, and {prefix, snr, age}.
    neighbors:() => new Map([...sessions].filter(([, {reports}]) => reports.neighbors?.rows.length).map(([key, {reports}]) =>
      [key, {time:reports.neighbors.time, total:reports.neighbors.total, rows:reports.neighbors.rows.map(row => row[3])}])),
    forget(key) {
      if (current?.key === key) select(null);
      sessions.delete(key);
      kept.forget(key);
    },
    forgetReports() {
      kept.clear();
      for (const session of sessions.values()) session.reports = {};
      draw();
    },
    receive:frame => pending?.receive?.(frame),
    close() {
      if (closed) return;
      closed = true;
      clearInterval(ages);
      pending?.reject?.(Error(T`Radio disconnected.`));
      sessions.clear();
      select(null);
      $("reportRows").replaceChildren();
    }
  };
}
