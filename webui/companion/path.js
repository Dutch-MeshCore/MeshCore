"use strict";

// The way that packets take to a contact: the repeaters in between, each as the first 1, 2 or 3 bytes of its key.

// Packet::isValidPathLen: 6 bits for the number of hops, and 64 bytes for all of them.
const mostHops = size => Math.min(63, Math.floor(64 / size));

// The hashes of a typed or pasted path. A longer one stays whole, for when the size changes.
function readHashes(text, size) {
  return text.toLowerCase().split(/[\s,;→>]+/).filter(Boolean).map(part => {
    if (!/^([0-9a-f]{2}){1,32}$/.test(part) || part.length < size * 2) {
      throw Error(T`“${part}” is not a hash of this size. It needs ${size * 2} hex characters.`);
    }
    return part;
  });
}

const fitting = (repeaters, hash) => repeaters.filter(repeater => repeater.key.startsWith(hash));

// Waits for what the mesh answers.
class Answers {
  constructor() {
    this.waiting = new Set();
  }

  // The first frame that fits, or nothing after that many ms.
  wait(fits, ms) {
    return new Promise(resolve => {
      const entry = {fits, end:frame => {
        clearTimeout(timer);
        this.waiting.delete(entry);
        resolve(frame);
      }};
      const timer = setTimeout(() => entry.end(), ms);
      this.waiting.add(entry);
    });
  }

  receive(frame) {
    for (const {fits, end} of this.waiting) if (fits(frame)) end(frame);
  }

  stop() {
    for (const {end} of this.waiting) end();
  }
}

// Radios serve plain HTTP, where the clipboard of the browser may be missing. `box` is where a field can have the focus.
async function copyText(text, box) {
  if (navigator.clipboard?.writeText) return navigator.clipboard.writeText(text);
  const field = document.createElement("textarea"), before = document.activeElement;
  field.className = "sr";
  field.value = text;
  box.append(field);
  try {
    field.select();
    if (!document.execCommand("copy")) throw Error();
  } finally {
    field.remove();
    before?.focus({preventScroll:true});
  }
}

// The part of a dialog where a person makes a path. repeaters() gives the known ones, nameOf(hash) a name from all contacts.
function createHops(box, {$, element, icon, repeaters, nameOf}) {
  const part = $("hopsTemplate").content.firstElementChild.cloneNode(true);
  T.page(part);
  box.append(part);
  const [pick, list, none, find, found, typed, error] = ["size", "list", "none", "find", "found", "add", "error"].map(name => part.querySelector(".hops-" + name));
  // Each hop as hex, at least as long as was typed. A known repeater has its whole key.
  let hops = [];
  const size = () => Number(pick.value);
  const cut = hop => hop.slice(0, size() * 2);

  function draw() {
    list.replaceChildren(...hops.map((hop, i) => {
      const hash = cut(hop), known = fitting(repeaters(), hash);
      const row = element("li", ""), text = element("span", "", "grow");
      const name = known.length > 1 ? "" : known[0]?.name || nameOf(hash) || T`Unknown node`;
      text.append(element("code", hash), " ", name);
      if (known.length > 1) text.append(element("small", T`Fits ${known.length} known repeaters: ${known.map(r => r.name).join(", ")}`, "warning"));
      if (hop.length < size() * 2) text.append(element("small", T`Too short for this size. Remove it and add it again.`, "error"));
      const button = (kind, label, shape, to) => {
        const el = element("button", "", "plain " + kind);
        el.type = "button";
        el.append(icon(shape));
        el.title = label;
        el.setAttribute("aria-label", label + " · " + hash);
        el.disabled = to < 0 || to >= hops.length;
        el.onclick = () => {
          const [moved] = hops.splice(i, 1);
          if (to !== undefined) hops.splice(to, 0, moved);
          draw();
          const next = list.children[to ?? Math.min(i, hops.length - 1)];
          (next?.querySelector("." + kind + ":enabled") || next?.querySelector("button:enabled") || find).focus();
        };
        return el;
      };
      row.append(text, button("up", T`Move up`, "down", i - 1), button("down", T`Move down`, "down", i + 1), button("remove", T`Remove`, "close"));
      return row;
    }));
    none.hidden = !!hops.length;
  }

  function add(more) {
    error.textContent = "";
    if (hops.length + more.length > mostHops(size())) {
      error.textContent = T`Too long. With this size a path has at most ${mostHops(size())} hops.`;
      return;
    }
    hops.push(...more);
    find.value = "";
    draw();
    suggest();
    find.focus();
  }

  // By name or by the start of the key. Without a text the ones that were heard last.
  function suggest() {
    const text = find.value.trim().toLowerCase();
    typed.hidden = !text;
    const rows = repeaters().filter(r => !text || r.name.toLowerCase().includes(text) || r.key.startsWith(text))
      .sort((a, b) => (b.advert || 0) - (a.advert || 0)).slice(0, 6);
    found.replaceChildren(...rows.map(({key, name}) => {
      const button = element("button", name + " · " + cut(key));
      button.type = "button";
      button.onclick = () => add([key]);
      return button;
    }));
  }

  function enter() {
    const text = find.value.trim();
    if (!text) return;
    try {
      add(readHashes(text, size()));
    } catch (problem) {
      const first = found.querySelector("button");
      if (first) first.click();
      else error.textContent = problem.message;
    }
  }
  find.oninput = () => {
    error.textContent = "";
    suggest();
  };
  find.onkeydown = event => {
    if (event.key !== "Enter" || event.isComposing) return;
    event.preventDefault();
    enter();
  };
  typed.onclick = enter;
  pick.onchange = () => {
    // A hash that fits one known repeater can grow with it.
    hops = hops.map(hop => {
      const known = hop.length < size() * 2 ? fitting(repeaters(), hop) : [];
      return known.length === 1 ? known[0].key : hop;
    });
    error.textContent = "";
    draw();
    suggest();
  };

  return {
    set(hashes, bytes) {
      hops = [...hashes];
      pick.value = bytes;
      error.textContent = find.value = "";
      draw();
      suggest();
    },
    // Sizes that a trace does not have are left out.
    sizes(most) {
      for (const option of pick.options) option.hidden = option.disabled = Number(option.value) > most;
    },
    read() {
      if (find.value.trim()) enter();
      if (error.textContent) throw Error(error.textContent);
      if (hops.some(hop => hop.length < size() * 2)) throw Error(T`One of the hops is too short for this size.`);
      if (hops.length > mostHops(size())) throw Error(T`Too long. With this size a path has at most ${mostHops(size())} hops.`);
      return {size:size(), hashes:hops.map(cut)};
    }
  };
}

// The dialog with the path to one contact. ask(frame, code) is a request to the radio. save(key, route) stores a path,
// or forgets it without one. busy() is true while a remote request waits, for the radio keeps one at a time.
function setupPath({$, element, icon, repeaters, nameOf, ask, save, busy, notice}) {
  const answers = new Answers(), dialog = $("pathEditor"), state = $("pathState"), error = $("pathError");
  const hops = createHops($("pathHops"), {$, element, icon, repeaters, nameOf});
  let contact, turn = 0;

  const say = (text = "", problem = false) => {
    state.textContent = problem ? "" : text;
    error.textContent = problem ? text : "";
  };
  const names = hashes => hashes.map(hash => (nameOf(hash) || T`Unknown node`) + " " + hash).join(" → ") || T`Direct`;
  function wait(on) {
    for (const button of dialog.querySelectorAll(".path-act")) button.disabled = on;
  }

  async function find() {
    const mine = ++turn, {key, name, type} = contact;
    $("pathFound").hidden = true;
    say();
    wait(true);
    try {
      if (busy()) throw Error(T`Wait for the current remote request to finish.`);
      const sent = await ask(Companion.cmd.findPath(key), 6);
      const seconds = Math.ceil(Math.max(10000, sent.timeout * 2) / 1000);
      if (mine !== turn) return;
      say(T`Looking for the path to ${name}. This takes up to ${seconds} s.`);
      const frame = await answers.wait(answer => answer.code === 0x8d && key.startsWith(answer.prefix), seconds * 1000);
      if (mine !== turn) return;
      if (!frame) {
        throw Error(T`No answer after ${seconds} s.` + " " + (type === 2 || type === 3 ? T`This node only answers after you have logged in to it.` :
          T`This contact only answers when it shares its telemetry with you.`));
      }
      $("pathThere").textContent = names(frame.out.hashes);
      $("pathReturn").textContent = names(frame.back.hashes);
      $("pathFound").hidden = false;
      hops.set(frame.out.hashes, 1 + (frame.out.path >> 6));
      say(frame.out.hashes.length ? T`Path found. Choose Save path to use it.` : T`Found without repeaters. Choose Direct to use it.`);
    } catch (problem) {
      if (mine === turn) say(problem.message, true);
    } finally {
      if (mine === turn) wait(false);
    }
  }

  async function store(route, text) {
    const mine = turn;
    wait(true);
    try {
      if (route) {
        route = route();
        if (!route.hashes.length && route.size) throw Error(T`Add a repeater first, or choose Direct.`);
      }
      say();
      await save(contact.key, route && {size:1, ...route});
      if (mine !== turn) return;
      dialog.close();
      notice(text);
    } catch (problem) {
      if (mine === turn) say(problem.message, true);
    } finally {
      if (mine === turn) wait(false);
    }
  }
  $("routeForm").onsubmit = event => {
    event.preventDefault();
    store(hops.read, T`Path saved for ${contact.name}.`);
  };
  $("pathDirect").onclick = () => store(() => ({hashes:[]}), T`Messages to ${contact.name} now go direct, without repeaters.`);
  $("pathForget").onclick = () => store(undefined, T`Path reset for ${contact.name}. The next message will use flood routing.`);
  $("findPath").onclick = find;

  async function copy(reverse) {
    let text;
    try {
      const {hashes} = hops.read();
      if (!hashes.length) throw Error(T`There are no hops to copy.`);
      text = (reverse ? hashes.reverse() : hashes).join(",");
    } catch (problem) {
      return say(problem.message, true);
    }
    try {
      await copyText(text, dialog);
      say(T`Copied: ${text}`);
    } catch {
      say(T`Copy is not possible here. The path is ${text}`);
    }
  }
  $("copyPath").onclick = () => copy(false);
  $("copyBack").onclick = () => copy(true);
  dialog.onclose = () => {
    // Nobody waits any more, and the radio answers the next question first.
    turn++;
    answers.stop();
    wait(false);
  };

  return {
    receive:frame => answers.receive(frame),
    // hashes: the path that the radio has now, undefined for none.
    open(target, hashes, size, search) {
      contact = target;
      $("pathEditorTitle").textContent = T`Path to ${target.name}`;
      $("pathNow").textContent = hashes ? T`Now: ${names(hashes)}` : T`Now: not known, messages go as a flood.`;
      $("pathFound").hidden = true;
      $("pathForget").hidden = !hashes;
      say();
      hops.set(hashes || [], size);
      dialog.showModal();
      if (search) find();
    }
  };
}

if (typeof module !== "undefined") module.exports = {mostHops, readHashes, fitting, Answers};
