"use strict";

// A trace goes past the repeaters of a route, and each one adds how well it heard the one before it.

// Mesh::onRecvPacket keeps 63 signals, and the answer (MyMesh::onTraceRecv) has to fit a frame of 176 bytes.
const mostTraced = size => Math.min(63, Math.floor((176 - 13) / (size + 1)));

const traceRoute = (hashes, back) => back ? [...hashes, ...hashes.slice(0, -1).reverse()] : hashes;

// The parts of the route. there: how well `to` heard `from`. back: the other way, on a route that returns the same way.
// Without from or to it is this radio.
function traceLinks({hashes, snrs, snr}) {
  const heard = [...snrs, snr], last = hashes.length;
  const same = last % 2 === 1 && hashes.every((hash, i) => hash === hashes[last - 1 - i]);
  return heard.slice(0, same ? (last + 1) / 2 : last + 1).map((there, i) => ({...(i && {from:hashes[i - 1]}),
    ...(i < last && {to:hashes[i]}), there, ...(same && {back:heard[last - i]})}));
}

// The dialog for a trace and a ping. A ping is a trace over one hop.
function setupTrace({$, element, icon, repeaters, nameOf, ask}) {
  const answers = new Answers(), dialog = $("traceView"), route = $("traceRoute"), start = $("traceStart");
  const hops = createHops($("traceHops"), {$, element, icon, repeaters, nameOf});
  hops.sizes(2);
  // Resolves when the next trace may go out. Each one costs airtime on the whole route.
  let turn = 0, ping, before;

  const say = (text = "", problem = false) => {
    $("traceState").textContent = problem ? "" : text;
    $("traceError").textContent = problem ? text : "";
  };
  const place = hash => hash === undefined ? [T`This radio`] : [(nameOf(hash) || T`Unknown node`) + " ", element("code", hash)];

  function show(frame) {
    const links = traceLinks(frame), back = links[0].back !== undefined;
    $("traceRows").tBodies[0].replaceChildren(...links.map(link => {
      const row = element("tr", ""), between = element("td", "");
      between.append(...place(link.from), " → ", ...place(link.to));
      row.append(between, element("td", link.there + " dB"));
      if (back) row.append(element("td", link.back + " dB"));
      return row;
    }));
    $("traceRows").tHead.rows[0].lastElementChild.hidden = !back;
    $("traceResult").hidden = false;
  }

  function summary() {
    let names = "…";
    try { names = hops.read().hashes.map(hash => (nameOf(hash) || T`Unknown node`) + " " + hash).join(" → ") || names; } catch {}
    route.firstElementChild.textContent = T`Route: ${names}`;
  }

  async function run() {
    const mine = ++turn;
    $("traceResult").hidden = true;
    say();
    start.disabled = true;
    try {
      const {size, hashes} = ping ? {size:2, hashes:[ping.key.slice(0, 4)]} : hops.read();
      const path = traceRoute(hashes, $("traceBack").checked);
      if (!path.length) throw Error(T`Add a repeater first.`);
      if (path.length > mostTraced(size)) throw Error(T`Too long. With this size a trace has at most ${mostTraced(size)} hops, there and back together.`);
      route.open = false;
      if (before) {
        say(T`One moment. There is a pause between two traces.`);
        while (before) await before;
        if (mine !== turn) return;
      }
      let over;
      before = new Promise(resolve => over = resolve);
      try {
        const tag = crypto.getRandomValues(new Uint32Array(1))[0];
        say(T`Sending…`);
        const sent = await ask(Companion.cmd.trace(tag, path, size), 6);
        const from = performance.now(), seconds = Math.ceil(sent.timeout / 1000) + 1;
        if (mine === turn) say(T`Waiting for the answer, up to ${seconds} s.`);
        const frame = await answers.wait(answer => answer.code === 0x89 && answer.tag === tag, seconds * 1000);
        if (mine !== turn) return;
        if (!frame) {
          throw Error(T`No answer after ${seconds} s.` + " " + (ping ? T`${ping.name} did not hear it, or its answer did not reach this radio.` :
            T`A repeater on the route did not hear it, or this radio does not hear the last one.`) +
            (size > 1 ? " " + T`Repeaters older than version 1.11 only know 1 byte per hop.` : ""));
        }
        show(frame);
        say(T`Answer after ${((performance.now() - from) / 1000).toFixed(1)} s.`);
      } finally {
        setTimeout(() => {
          before = null;
          over();
        }, 2000);
      }
    } catch (error) {
      if (mine === turn) say(error.message, true);
    } finally {
      if (mine === turn) start.disabled = false;
      dialog.scrollTop = 0;
    }
  }

  $("traceForm").onsubmit = event => {
    event.preventDefault();
    if (!start.disabled) run();
  };
  route.ontoggle = summary;
  // The trace itself goes on, so the next one still waits for it.
  dialog.onclose = () => {
    turn++;
    start.disabled = false;
  };

  function open(title, label) {
    $("traceTitle").textContent = title;
    start.textContent = label;
    route.hidden = !!ping;
    $("traceResult").hidden = true;
    say();
    dialog.showModal();
  }
  return {
    receive:frame => answers.receive(frame),
    stop:() => answers.stop(),
    // Without a target, the person makes the route. hashes: its path as the radio has it, undefined for none.
    open(target, hashes, size) {
      ping = undefined;
      // A trace has hashes of 1, 2, 4 or 8 bytes.
      hops.set(target ? [...(hashes || []), target.key] : [], Math.min(size, 2));
      $("traceCut").hidden = size < 3;
      $("traceBack").checked = true;
      route.open = !target || !hashes;
      summary();
      open(target ? T`Trace to ${target.name}` : T`Trace`, T`Start trace`);
      if (target && !hashes) say(T`The path to this repeater is not known. Add the repeaters in between, or find its path first.`);
    },
    ping(target) {
      ping = target;
      open(T`Ping · ${target.name}`, T`Ping again`);
      run();
    }
  };
}

if (typeof module !== "undefined") module.exports = {mostTraced, traceRoute, traceLinks};
