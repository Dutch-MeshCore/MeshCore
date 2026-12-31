// Ported from agessaman/MeshCore (https://github.com/agessaman/MeshCore), observer-firmware-dev 28a57bb2, MIT License.
"use strict";

(() => {
  const {cmd, parse} = Companion;
  const $ = id => document.getElementById(id);
  const main = document.querySelector("main");
  const now = () => Math.floor(Date.now() / 1000);
  const stamp = time => new Date(time * 1000).toLocaleString(T.locale, {month:"short", day:"numeric", hour:"numeric", minute:"2-digit"});
  const contacts = new Map(), discovered = new Map(), pending = new Map();
  let slots = [], self, archive, sampler, device, firmware, active, link, reconnect, delay = 1, generation = 0;
  let roomChat = false;
  // worked: this radio accepted a WebSocket before, so a refusal now is not the last word.
  // waiting: why the radio is away. "restart", or "update" for one that another client started.
  let worked = false, waiting = "", waitingSince, goodbye = "";
  const clientId = createClientId();
  const options = new ChatOptions(), regions = new KnownRegions(), keptReports = new KeptReports();

  function element(tag, text, style = "") {
    const el = document.createElement(tag);
    el.textContent = text;
    el.className = style;
    return el;
  }

  function container(style, ...children) {
    const box = element("div","",style);
    box.append(...children);
    return box;
  }

  function readings(list, rows) {
    list.replaceChildren();
    for (const [label, value] of rows) list.append(element("dt", label), element("dd", value));
  }

  const paths = {
    pulse:"M2 12h5l3-8 4 16 3-8h5", feed:"M4 5h16M4 10h16M4 15h10M4 20h6",
    dish:"M4 5a10 10 0 0 0 14 14L4 5Zm6 12-3 5h10M11 12l4-4m-1 0a1 1 0 1 1 2 0 1 1 0 1 1-2 0m1-5a5 5 0 0 1 5 5m-5-8a8 8 0 0 1 8 8",
    chats:"M4 4h13v11H9l-5 4V4Zm16 4h1v13l-5-3h-4",
    people:"M12 8a4 4 0 1 1-8 0 4 4 0 1 1 8 0ZM1 21v-1a7 6 0 0 1 14 0v1m1-17a4 4 0 0 1 0 8m2 3q5 1 5 6",
    globe:"M21 12a9 9 0 1 1-18 0 9 9 0 1 1 18 0ZM3 12h18M12 3q-8 9 0 18 8-9 0-18Z",
    key:"M15 3a6 6 0 1 1-2 11.65L7 21H3v-4l6.35-6A6 6 0 0 1 15 3ZM17 7h.01",
    archive:"M3 4h18v4H3zM5 8v12h14V8m-9 5h4",
    hash:"M10 3 6 21M18 3l-4 18M4 9h17M3 15h17",
    settings:"M3 6h4m4 0h10M3 12h11m4 0h3M3 18h6m4 0h8M7 4h4v4H7zm7 6h4v4h-4zm-5 6h4v4H9z",
    logout:"M10 3H4v18h6m-1-9h12m-5-5 5 5-5 5",
    battery:"M2 6h17v12H2zM22 10v4M5 9v6m3-6v6m3-6v6",
    sun:"M17 12a5 5 0 1 1-10 0 5 5 0 1 1 10 0ZM12 1v2m0 18v2M1 12h2m18 0h2M4 4l2 2m12 12 2 2M4 20l2-2M18 6l2-2",
    moon:"M21 14A9 9 0 0 1 10 3a9 9 0 1 0 11 11Z",
    search:"M17 10a7 7 0 1 1-14 0 7 7 0 1 1 14 0Zm-2 5 6 6",
    back:"M20 12H4l7-7m-7 7 7 7", send:"M3 3l18 9-18 9 3-9-3-9Zm3 9h15",
    eye:"M2 12q4.5-7 10-7t10 7q-4.5 7-10 7T2 12Zm13 0a3 3 0 1 1-6 0 3 3 0 1 1 6 0Z",
    pin:"M12 21q-7-7-7-12a7 7 0 0 1 14 0q0 5-7 12Zm2-12a2 2 0 1 1-4 0 2 2 0 1 1 4 0Z",
    qr:"M4 4h6v6H4zM14 4h6v6h-6zM4 14h6v6H4zM14 14h2v2h-2zm4 4h2v2h-2zm0-4h2m-6 6h2",
    plus:"M4 12h16M12 4v16", minus:"M4 12h16", close:"M6 6l12 12M18 6 6 18", clock:"M21 12a9 9 0 1 1-18 0 9 9 0 1 1 18 0ZM12 7v5l3 2",
    mute:"M9 5a6 5 0 0 1 9 4v5m0 4H4q2-2 2-5V9m4 12h4M3 3l18 18",
    open:"m9 5 7 7-7 7", down:"m5 9 7 7 7-7",
    sort:"M7 4v16m-4-4 4 4 4-4M13 6h8m-8 6h6m-6 6h4",
    unread:"M3 5h18l-7 8v5l-4 2v-7Z",
    refresh:"M21 4v6h-6m6 0A9 9 0 1 0 20 16",
    star:"m12 2 3 6.5 7 1-5 5 1.2 7-6.2-3.4-6.2 3.4 1.2-7-5-5 7-1Z",
    person:"M16 8a4 4 0 1 1-8 0 4 4 0 1 1 8 0ZM4 21a8 6 0 0 1 16 0Z",
    tower:"m8 21 4-12 4 12M9 18h6M8 5q-4 4 0 8M5 2q-7 7 0 14M16 5q4 4 0 8m3-11q7 7 0 14M11 9h2",
    room:"M3 4h18v7H3zM3 14h18v7H3zM7 7.5h1m-1 10h1",
    sensor:"M10 14V5a3 3 0 1 1 6 0v9a5 5 0 1 1-6 0ZM13 17V8M4 5h2m-2 4h2m-2 4h2"
  };
  function icon(name) {
    const svg = document.createElementNS("http://www.w3.org/2000/svg", "svg");
    const path = document.createElementNS(svg.namespaceURI, "path");
    path.setAttribute("d", paths[name]);
    svg.setAttribute("viewBox", "0 0 24 24");
    svg.setAttribute("aria-hidden", "true");
    svg.append(path);
    return svg;
  }
  for (const el of document.querySelectorAll("[data-icon]")) el.prepend(icon(el.dataset.icon));
  setupSecrets(icon);
  // Name the tab after the radio so several companions are easy to tell apart.
  new MutationObserver(() => {
    const name = $("node").textContent.trim();
    document.title = name ? "MeshCore: " + name : "MeshCore Companion";
  }).observe($("node"),{childList:true,characterData:true,subtree:true});
  function setTheme(theme) {
    document.documentElement.dataset.theme = theme;
    document.querySelector("meta[name=theme-color]").content = theme === "light" ? "#ffffff" : "#0b0f11";
    const next = theme === "light" ? "dark" : "light";
    for (const button of document.querySelectorAll(".theme")) {
      button.title = T("Switch to " + next + " mode");
      button.setAttribute("aria-label", button.title);
      button.replaceChildren(icon(next === "light" ? "sun" : "moon"));
      if (!button.classList.contains("plain")) button.append(button.title);
      button.onclick = () => {
        setTheme(next);
        try { localStorage.setItem("theme", next); } catch {}
      };
    }
  }
  setTheme(document.documentElement.dataset.theme);

  const dirtyDialogs = new WeakSet();
  let pressedOutside;
  function backdrop(event) {
    const dialog = event.target;
    if (!(dialog instanceof HTMLDialogElement) || !dialog.open) return;
    const rect = dialog.getBoundingClientRect();
    if (event.clientX < rect.left || event.clientX > rect.right ||
        event.clientY < rect.top || event.clientY > rect.bottom) return dialog;
  }
  document.addEventListener("pointerdown", event => pressedOutside = backdrop(event), true);
  document.addEventListener("pointercancel", () => pressedOutside = null, true);
  document.addEventListener("click", event => {
    const dialog = pressedOutside;
    pressedOutside = null;
    if (!dialog || backdrop(event) !== dialog || dirtyDialogs.has(dialog)) return;
    if (dialog.requestClose) dialog.requestClose();
    else dialog.close();
  }, true);
  document.addEventListener("input", event => {
    const dialog = event.target.closest("dialog");
    if (dialog && event.target.form) dirtyDialogs.add(dialog);
  });
  document.addEventListener("cancel", event => {
    if (dirtyDialogs.has(event.target)) event.preventDefault();
  }, true);
  document.addEventListener("close", event => dirtyDialogs.delete(event.target), true);

  for (const button of document.querySelectorAll("dialog .close")) {
    button.onclick = () => button.closest("dialog").close();
  }
  setupAboutData($);

  function confirmAction(message, label) {
    const dialog = $("confirmTemplate").content.firstElementChild.cloneNode(true);
    T.page(dialog);
    dialog.querySelector("h2").textContent = message;
    dialog.querySelector(".danger").textContent = label;
    document.body.append(dialog);
    return new Promise(resolve => {
      // The native close event can arrive a frame after the next confirmation
      // opens. Retire this clone and its IDs as soon as it loses [open].
      const closed = new MutationObserver(() => {
        closed.disconnect();
        dialog.remove();
        resolve(dialog.returnValue === "yes");
      });
      dialog.showModal();
      closed.observe(dialog,{attributes:true,attributeFilter:["open"]});
    });
  }

  // keep: also after a reconnect, until the next action.
  let kept = false;
  function notice(message = "", error = false, keep = false) {
    kept = keep;
    $("notice").textContent = message;
    $("notice").classList.toggle("error", error);
  }

  async function run(button, action) {
    if (button.disabled) return;
    const focused = document.activeElement === button;
    button.disabled = true;
    if (!kept || !main.hidden) notice();
    try {
      await action();
    } catch (error) {
      notice(error.message, true);
    } finally {
      button.disabled = false;
      if (focused && document.activeElement === document.body) button.focus({preventScroll:true});
    }
  }

  function action(label, fn, style) {
    const button = element("button", label, style);
    button.onclick = () => run(button, fn);
    return button;
  }

  function submit(id, fn) {
    $(id).onsubmit = event => {
      event.preventDefault();
      run($(id).querySelector("button.primary"), fn);
    };
  }

  const apiErrors = {
    bad_password:T`Incorrect web password.`,
    password_unavailable:T`Web login is disabled. Check the radio’s USB console.`,
    ws_unavailable:T`The radio’s WebSocket listener is unavailable.`,
    tickets_full:T`Too many connection attempts. Wait 30 seconds and try again.`
  };

  async function api(endpoint, body) {
    const controller = new AbortController();
    const timer = setTimeout(() => controller.abort(), 10000);
    try {
      const response = await fetch("/api/" + endpoint, {
        method:endpoint === "session" ? "GET" : "POST", body, signal:controller.signal, cache:"no-store"
      });
      // Another server, like the update page, answers without JSON.
      const result = response.ok ? await response.json() : await response.json().catch(() => ({}));
      if (!response.ok || !result.ok) {
        const message = result.retry_s ? T`Too many attempts. Try again in ${result.retry_s} seconds.`
          : apiErrors[result.error] || (response.status === 404 ? T`The radio shows its update page.`
            : T`Session unavailable. Log in again.`);
        throw Object.assign(Error(message), {status:response.status, open:result.login === false});
      }
      return result;
    } finally {
      clearTimeout(timer);
    }
  }

  // Responses have no request ID. A timeout invalidates the entire connection.
  class Link {
    constructor(socket) {
      this.socket = socket;
      this.tail = Promise.resolve();
      this.rx = new Companion.ReceptionTracker();
      const long = new Companion.LongPackets();
      this.watching = new Set();
      // What is left to try for a direct message that is not confirmed yet. Not stored: after a reconnect nothing is
      // sent again by itself.
      this.tries = new Map();
      // The frame with the region of this page, see Temporary Region. At first that is the region of the radio.
      this.scope = cmd.sessionScope("");
      // The region and path hash size of each message, for its next tries. In memory: nothing is tried again after a reconnect.
      this.routing = new WeakMap();
      socket.onmessage = event => {
        if (link !== this) return;
        // A push can hold what somebody sent over the mesh. One that makes no sense must not end the connection.
        const pushed = new Uint8Array(event.data)[0] >= 128;
        try {
          const data = long.join(event.data, performance.now()), at = Date.now() - long.late;
          if (!data) return this.watch();
          const frame = parse(data);
          if (frame.code === 0x88) {
            frame.at = at;
            frame.offset = long.offset;
            sampler?.heard.hear(data,at,contacts.values());
          }
          if (frame.line !== undefined) return this.update(frame.line);
          if (this.updating) this.update();
          this.watch();
          if (frame.code === 0x8b && frame.prefix === self?.key.slice(0,12)) this.receive?.(frame);
          else if (frame.code >= 128) this.push(frame);
          else if (this.receive) this.receive(frame);
        } catch (error) {
          if (pushed) console.warn("Push ignored:", error.message);
          else this.fail(error);
        }
      };
    }

    // A restart does not close the socket, and another client's update can stop the radio without a word.
    // So ask for a sign of life when nothing arrives.
    watch() {
      clearTimeout(this.next);
      this.next = setTimeout(() => this.check(),this.updating ? 15000 : 60000);
    }

    async check() {
      if (link !== this || this.socket.readyState !== WebSocket.OPEN) return;
      // During an update this one waits in the radio, and its answer ends the notice.
      if (!this.receive) this.request(cmd.clock(),9).catch(() => {});
      if (!this.updating) return;
      try {
        await api("session");
      } catch (error) {
        // The radio has restarted: it does not know this session any more.
        if (error.status === 401 && link === this) return this.drop();
      }
      if (this.updating) this.watch();
    }

    // During an update the radio answers nothing. Only the client that started it gets these lines, until the
    // radio restarts or goes on. The others get one line at most.
    update(line) {
      const failed = line?.startsWith("ERR: ");
      this.updating = line !== undefined && !failed;
      this.other = line === "OTA: started by another client";
      this.watch();
      if (failed) notice(T`The update failed: ${line.slice(5)}`,true);
      this.arm?.();
      clearTimeout(this.quiet);
      const box = $("update"), [title, last, button] = box.children;
      box.hidden = !this.updating;
      if (!this.updating) return;
      title.textContent = T`Updating the radio`;
      last.textContent = line;
      button.hidden = true;
      // The radio may be gone, or still busy. Let the user decide.
      this.quiet = setTimeout(() => {
        if (link !== this) return;
        title.textContent = T`No news from the radio for 3 minutes`;
        button.hidden = false;
      },180000);
      // The last line of ESP32Board.cpp. The restart does not close the socket.
      if (line === "OTA: rebooting" && !this.rebooting) {
        this.rebooting = setTimeout(() => this.drop(),10000);
      }
    }

    // A radio that is gone does not answer a close either, so do not wait for that.
    drop() {
      const {socket} = this, closed = socket.onclose;
      socket.onclose = null;
      socket.close();
      if (link === this) closed?.({code:1006});
    }

    fail(error) {
      // A radio that goes down as asked does not close the socket. Then onclose needs `restart`.
      if (!this.restart || link !== this) this.abort?.(error);
      this.drop();
    }

    // One thing at a time. A task can hold several exchanges, with nothing of this page in between.
    queue(task) {
      const next = this.tail.then(task);
      this.tail = next.catch(() => {});
      return next;
    }

    request(data, ...expected) {
      return this.queue(async () => {
        const reply = await this.exchange(data,...expected);
        if (reply?.code === 24) sampler?.see(reply,Date.now());
        // The region of the radio and the one of this page, as Settings reads and changes them.
        if (reply?.code === 28) this.region = reply;
        if (data[0] === 63) this.region = parse(Uint8Array.of(28,...data.subarray(1)).buffer);
        if (data[0] === 54) this.scope = data;
        if (this.region?.name) regions.add(this.region.name.replace(/^#/,""));
        return reply;
      });
    }

    exchange(data, ...expected) {
      return new Promise((resolve, reject) => {
        if (link !== this || this.socket.readyState !== WebSocket.OPEN) {
          reject(Error(T`Radio disconnected.`));
          return;
        }
        const rows = [];
        let timer;
        const reset = () => {
          clearTimeout(timer);
          if (!this.updating) timer = setTimeout(() => this.fail(Error(T`Radio timed out.`)), 10000);
        };
        this.arm = reset;
        const finish = (error, value) => {
          clearTimeout(timer);
          this.receive = this.abort = this.restart = this.arm = null;
          if (error) reject(error);
          else resolve(value);
        };
        this.abort = finish;
        this.receive = frame => {
          if (frame.code === 1 || frame.code === 15) {
            const reason = ["", T`Unsupported command`, T`Entry not found`, T`Radio queue or storage full`,
              T`Radio busy`, T`Storage error`, T`Invalid setting or earlier device time`][frame.error];
            finish(Object.assign(Error(reason || T`Command rejected.`), {radio:frame.error, disabled:frame.code === 15}));
          } else if (data[0] === 4 && (frame.code === 2 || frame.code === 3)) {
            if (frame.code === 3) rows.push(frame);
            reset();
          } else if (expected.length ? expected.includes(frame.code) : frame.code === 0) {
            finish(null, data[0] === 4 ? rows : frame);
          }
        };
        reset();
        this.socket.send(data);
        // Only expect a disconnect once this request has actually left the queue.
        const disconnect = data[0] === 66 ? localCommand(new TextDecoder().decode(data.subarray(1))).disconnect :
          data[0] === 19 || data[0] === 51 ? data[0] : null;
        if (disconnect) this.restart = () => {
          finish(null);
          return disconnect;
        };
      });
    }

    // Sends a message with the region and path hash size of its chat. The radio has one of each for the whole
    // connection, so they go right before the message and back right after it. wanted: false if the message is no
    // longer to be sent when its turn comes. Then this resolves with nothing.
    transmit(message, data, expected, wanted = () => true) {
      return this.queue(async () => {
        if (!wanted()) return;
        const route = this.routing.get(message);
        route.scope ??= this.scope;
        const before = [], after = [];
        if (String(route.scope) !== String(this.scope)) {
          before.push(route.scope);
          after.push(this.scope);
        }
        if (this.sizes && route.size !== undefined) {
          before.push(cmd.chatPathMode(route.size));
          after.push(cmd.chatPathMode());
        }
        if (before.length) options.unfinished = true;
        try {
          for (const frame of before) await this.exchange(frame).catch(error => {
            if (error.radio !== undefined) error.message = T`The radio did not take the region or path hash size of this chat.`;
            throw error;
          });
          return await this.exchange(data,expected);
        } finally {
          if (before.length) await this.restore(after);
        }
      });
    }

    // Never goes on in the region of one chat: without an OK from the radio, a new connection starts clean.
    async restore(frames) {
      try {
        for (const frame of frames) await this.exchange(frame).catch(error => {
          if (link !== this || error.radio === undefined) throw error;
          return this.exchange(frame);
        });
        options.unfinished = false;
      } catch (error) {
        if (link === this) this.fail(error);
      }
    }

    // Names this browser to the radio. The reply holds the current settings.
    async start() {
      const settings = await this.request(cmd.start(clientId()), 5);
      if (device.version >= 8) await this.request(cmd.longPackets(), 24).catch(error => {
        if (error.radio === undefined) throw error;   // other firmware does not have it
      });
      return settings;
    }

    track(message) {
      const remaining = message.sentAt + Companion.repeatWindow - Date.now();
      if (message.outPath?.length !== 0 && remaining > 0 && remaining <= Companion.repeatWindow) {
        this.watching.add(message);
        setTimeout(() => {
          if (link === this && this.watching.delete(message)) refreshDelivery(message);
        },remaining);
      }
      if (message.ack && message.status === "Sent") {
        const wait = message.ackUntil - Date.now();
        if (wait <= 0) return archive.status(message,"Sent · no confirmation");
        const {ack} = message;
        pending.set(ack,message);
        setTimeout(() => {
          if (link !== this || message.ack !== ack || message.status !== "Sent") return;
          if (this.tries.get(message)?.length) return this.again(message);
          this.settle(message);
          archive.status(message,"Sent · no confirmation");
          refreshDelivery(message);
        },wait);
      }
    }

    // An answer to any of the tries counts, so they all stay until one arrived or the last one had its time.
    settle(message) {
      this.tries.delete(message);
      for (const [ack, waiting] of pending) if (waiting === message) pending.delete(ack);
    }

    // No next try. An answer to one that went out still counts.
    stop(message) {
      this.tries.delete(message);
      refreshDelivery(message);
    }

    // The next try: the same time and text with the next number, so that the other side shows the message once.
    async again(message) {
      const step = this.tries.get(message).shift();
      const attempt = (message.attempt || 0) + 1;
      try {
        let contact = messageContact(message);
        // Another message may have found a new path meanwhile. Then that one gets the try.
        if (step === "reset" && contact && String(storedPath(contact)) === String(message.outPath)) {
          await this.request(cmd.reset(contact.key));
          await this.refreshContact(contact.key);
          contact = messageContact(message);
        }
        if (!contact) throw Error(T`Contact no longer available.`);
        const path = storedPath(contact);
        const response = await this.transmit(message,cmd.direct(message.id,message.time,message.body,attempt),6,
          () => message.status === "Sent" && archive.order.has(message) && this.tries.has(message));
        // Confirmed, stopped or deleted meanwhile.
        if (!response) {
          this.settle(message);
          if (message.status === "Sent") await archive.status(message,"Sent · no confirmation");
          return refreshDelivery(message);
        }
        message.attempt = attempt;
        message.outPath = path;
        // Each try is a packet of its own.
        delete message.packetHash;
        this.sent(message,response);
        await archive.save(message);
      } catch (error) {
        if (link !== this) return;
        this.settle(message);
        if (message.status === "Sent") await archive.status(message,"Sent · no confirmation");
      }
      refreshDelivery(message);
    }

    // What the radio says about a direct message that it sends. Before the last try, wait as long as the radio expects
    // the answer to take, with some room.
    sent(message, response) {
      message.sentAt = Date.now();
      message.flood = response.flood;
      if (response.flood) delete message.outPath;
      if (message.outPath?.length !== 0 && Companion.cipherLength(message) <= 160) message.receptions ??= [];
      message.ack = response.ack;
      message.ackUntil = message.sentAt + (this.tries.get(message)?.length ? response.timeout * 1.2 + 1000 :
        Math.max(10000,response.timeout * 2));
      if (message.status === "Sent") this.track(message);
    }

    push(frame) {
      if (frame.code === 0x88) {
        packetLog.add(frame.raw, frame.at, frame.offset);
        if (!frame.rx) return;
        const at = Date.now();
        frame.rx.region = regions.find(frame.rx);
        const message = Companion.recordRepeat(this.watching,frame.rx,self,slots,at) ||
          this.rx.log(frame.rx,slots,at);
        if (message && archive.order.has(message)) {
          archive.save(message);
          refreshPath(message);
        }
      } else if (frame.code === 0x83) {
        this.rx.waiting(Date.now());
        this.drain();
      } else if (frame.code === 0x82) {
        const entry = pending.get(frame.ack);
        if (entry) {
          this.settle(entry);
          archive.status(entry, "Confirmed");
          refreshDelivery(entry);
        }
      } else if (frame.code === 0x89) {
        tracer.receive(frame);
      } else if (frame.code === 0x8d) {
        pathEditor.receive(frame);
      } else if (frame.code === 0x8e) {
        receiveNearby(frame);
      } else if (frame.code === 0x90) {
        notice(T`Contact storage full. Remove a contact to make space.`, true);
      } else if ([0x80,0x81,0x8a,0x8f].includes(frame.code)) {
        if (frame.code === 0x8a) {
          discovered.delete(frame.key);
          discovered.set(frame.key, frame);
          heardStore.changed();
        }
        this.refreshContact(frame.key).catch(error => notice(error.message, true));
      } else this.admin?.receive(frame);
    }

    async lookup(key) {
      try {
        const contact = await this.request(cmd.lookup(key), 3);
        if (contact.key !== key) throw Error(T`The radio returned a different public key.`);
        return contact;
      } catch (error) {
        if (error.radio !== 2) throw error;
      }
    }

    async refreshContact(key) {
      const contact = await this.lookup(key);
      const previous = contacts.get(key);
      // CMD_SEND_ANON_REQ may leave a type-zero scratch entry visible by key.
      if (previous && previous.type !== contact?.type) this.admin?.forget(key);
      if (contact?.type) {
        contacts.set(key, contact);
        discovered.delete(key);
      } else contacts.delete(key);
      if (this.ready) {
        renderContacts();
        renderChat(true);
      }
    }

    rememberSlots() {
      try {
        if (this.promoted.size) sessionStorage.setItem(this.slotStorage, [...this.promoted].join(","));
        else sessionStorage.removeItem(this.slotStorage);
      } catch {}
    }

    async drain() {
      if (this.draining) this.waiting = true;
      if (this.draining || !this.ready) return;
      this.draining = true;
      let done;
      this.drained = new Promise(resolve => done = resolve);
      const checked = new Set();
      try {
        while (!this.leaving) {
          if (this.waiting) checked.clear();
          this.waiting = false;
          const message = await this.request(cmd.next(), 7, 8, 10, 16, 17, 27);
          // Messages that arrived during this request may be of a later time than the slots that were read.
          if (this.waiting) checked.clear();
          if (message.code === 10) {
            if (this.waiting) continue;
            this.rx.synced();
            break;
          }
          let lost;
          // The message only has the number of its slot. Without its packet it is not certain that the slot still has
          // the channel that this page knows, so read it, once for all messages that were already waiting.
          if (message.body !== undefined && slots[message.id] && !checked.has(message.id) &&
              !this.rx.proves(message,slots)) {
            try {
              await checkSlot(message.id);
              checked.add(message.id);
            } catch (error) {
              // The radio will not send this message again, so store it first.
              if (error.radio == null) lost = error;
            }
          }
          this.rx.match(message,self,slots,Date.now());
          if (message.body === undefined) continue;
          if (this.rx.live) sampler?.heard.said(message);
          if (message.type === 1 && typeof message.id === "string") {
            this.admin.receive(message);
            continue;
          }
          const contact = messageContact(message);
          if (contact) {
            if (typeof message.id === "number") message.contactKey = contact.key;
            message.outPath = storedPath(contact);
          }
          await append(message);
          if (lost) throw lost;
        }
      } catch (error) {
        this.fail(error);
      } finally {
        this.draining = false;
        done();
      }
    }

    // From here on, messages stay in the radio until the next connection, and nothing is sent again.
    async hold() {
      while (this.draining) await this.drained;
      this.draining = true;
      this.tries.clear();
    }

    release() {
      this.draining = false;
      this.drain();
    }

    async restoreHistory(key) {
      const same = archive?.key === key;
      if (same && !archive.store) return;
      const next = new MessageHistory(key, () => {
        if (archive === next) $("volatile").hidden = false;
      });
      // Another tab may have received or cleared messages while disconnected.
      await next.load();
      if (link !== this) return next.store?.close();
      if (same) {
        if (!next.store) return archive.fallback();
        for (const [id, thread] of archive.chats) {
          if (!thread.draft) continue;
          const copy = next.chat(id);
          copy.draft = thread.draft;
          if (thread.archived) Object.assign(copy,{archived:true,label:thread.label});
        }
      } else {
        sampler = new Sampler(key);
        heardStore.open(key);
        resetDirectories();
        active = undefined;
        slots = [];
        $("body").value = $("filter").value = "";
        $("clearFilter").hidden = true;
      }
      archive?.store?.close();
      archive = next;
      $("volatile").hidden = !!archive.store;
    }

    // Radios without an RTC restart with a stale clock; remote nodes drop logins and requests stamped
    // earlier than ones they already saw, so move the clock forward like the official apps do.
    async syncClock() {
      try {
        const clock = await this.request(cmd.clock(), 9);
        if (now() - clock.time > 5) await this.request(cmd.time(now()));
      } catch (error) {
        console.warn("Clock sync skipped:", error.message);
      }
    }

    async initialize() {
      device = await this.request(cmd.query(), 13);
      self = await this.start();
      // An earlier connection ended between a message and its region. The radio can still have that one.
      if (options.unfinished && device.version >= 8) {
        await this.request(cmd.sessionScope(""));
        options.unfinished = false;
      }
      try {
        if (device.pathMode !== undefined) this.sizes = await this.request(cmd.chatPathMode());
      } catch (error) {
        // This firmware has one path hash size for everybody.
        if (error.radio === undefined) throw error;
      }
      await this.syncClock();
      await this.restoreHistory(self.key);
      $("status").textContent = T`Loading contacts and channels…`;
      const rows = await this.request(cmd.contacts(), 4);
      contacts.clear();
      for (const row of rows) {
        contacts.set(row.key, row);
        discovered.delete(row.key);
      }
      // Firmware 13+ can update an anonymous slot in place. GET_CONTACTS
      // skips these slots until a radio restart. Recheck only their keys.
      this.slotStorage = "contactSlots-" + self.key;
      this.promoted = new Set();
      let keys = [];
      try { keys = sessionStorage.getItem(this.slotStorage)?.split(",") || []; } catch {}
      for (const key of keys.slice(0,8)) {
        if (!/^[0-9a-f]{64}$/.test(key) || contacts.has(key)) continue;
        await this.refreshContact(key);
        if (contacts.has(key)) this.promoted.add(key);
      }
      this.rememberSlots();
      const channels = [];
      for (let i = 0; i < 256; i++) {
        try {
          const slot = await this.request(cmd.channel(i), 18);
          channels.push(slot);
        } catch (error) {
          if (error.radio === 2) break;
          throw error;
        }
      }
      const moved = [];
      for (const [id, thread] of archive.chats) {
        if (typeof id === "number" && (thread.messages[0]?.channel ?? slots[id]?.tag) !== channels[id]?.tag) {
          if (active === id || holds(thread) || thread.unread) moved.push(changedText(id) + (holds(thread) ? oldText : ""));
          await retireChannel(id,true);
        }
      }
      slots = channels;
      const at = Date.now();
      for (const message of archive.order) {
        if (message.sentAt) this.track(message);
        else if (message.packetHash && at - message.receptions[0].at < Companion.repeatWindow) {
          this.rx.track(message,message.receptions[0].at);
        }
      }
      const ui = {link:this, $, element, readings, now, confirmAction, notice, contacts};
      this.admin = setupAdmin({...ui, resolveHash, stamp, age, kept:keptReports, onMap:showNeighbors});
      this.loadDmc = await setupSettings({...ui, device, self, firmware, clearHistory, isCurrent:() => link === this, app:{contacts, checkSlots, addChannel,
        channels:() => slots.filter(channelUsed), freeSlots:() => slots.filter(slot => !channelUsed(slot)).length}});
      if (link !== this) return;
      this.loadOverview = setupOverview({...ui, sampler, device, self, firmware, isCurrent:() => link === this});
      $("discover").hidden = device.version < 8;
      renderLists();
      this.ready = true;
      delay = 1;
      waiting = "";
      $("update").hidden = !this.updating;
      if (moved.length) notice([...(kept ? [$("notice").textContent] : []), ...moved].join(" "),true,kept);
      else if (!kept) notice();
      $("status").textContent = T`Connected`;
      $("status").classList.add("online");
      document.querySelector("nav").hidden = false;
      show("chats");
      this.drain();
      if (device.version >= 8) {
        this.measureAir();
        followRadio({link:this, device, sampler, isCurrent:() => link === this});
      }
    }

    measureAir() {
      const meter = new AirMeter();
      const measure = async () => {
        if (link !== this) return clearInterval(timer);
        if (document.hidden || this.updating || this.receive) return;
        try {
          const air = meter.add(await this.request(cmd.stats(1), 24), Date.now());
          if (!air || link !== this) return;
          this.air = air;
          $("air").hidden = false;
          $("air").title = T`Air in use over the last ${countLabel(air.minutes,"minute")}: ${air.used}%. This radio sent ${air.sent}%.`;
          $("air").firstElementChild.textContent = T`Air ${air.used}%`;
          $("air").querySelector("b").style.width = air.used + "%";
          $("air").classList.toggle("busy",air.used >= 25);
        } catch (error) {
          // This firmware has no such numbers. Anything else ends the connection, which says so itself.
          if (error.radio !== undefined) clearInterval(timer);
        }
      };
      const timer = setInterval(measure,10000);
      measure();
    }
  }

  function request(...args) {
    if (!link) throw Error(T`Wait for the radio to reconnect.`);
    return link.request(...args);
  }

  function offline() {
    for (const dialog of document.querySelectorAll("dialog[open]:not(#aboutData)")) dialog.close();
    tracer.stop();
    link?.admin?.close();
    $("localConsoleForm").replaceChildren();
    $("localConsoleForm").onsubmit = null;
    $("status").classList.remove("online");
    $("voltage").hidden = $("air").hidden = $("tempNotice").hidden = true;
    document.querySelector("nav").hidden = true;
    main.querySelectorAll("section").forEach(section => section.hidden = true);
    endScan();
    $("secret").value = "";
    $("retry").hidden = true;
    $("update").hidden = waiting !== "update";
  }

  function showError(message) {
    waiting = "";
    offline();
    $("status").textContent = message;
    $("retry").hidden = false;
  }

  function signIn(message = "") {
    waiting = "";
    worked = false;
    offline();
    main.hidden = true;
    $("login").hidden = false;
    $("loginError").textContent = message;
  }

  const waitingText = () => ({restart:T`The radio is restarting`, update:T`Waiting for the radio`})[waiting];

  // reason: why the radio refused, if it answered.
  function retry(code, reason = T`Disconnected.`) {
    if (code === 1008) {
      const message = goodbye || T`Your session ended. Log in again.`;
      goodbye = "";
      return signIn(message);
    }
    if (code === 4001) {
      // The radio can take 40 s to notice that this browser's old connection died.
      showError(T`All browser places on this radio are in use. Trying again every 15 s.`);
      reconnect = setTimeout(connect, 15000);
      return;
    }
    // About a minute without the radio is no longer a restart. An update can take three.
    if (waiting === "restart" ? delay === 60 : Date.now() - waitingSince > 180000) waiting = "";
    offline();
    $("status").textContent = waitingText() || T`${reason} Retrying in ${delay} s…`;
    reconnect = setTimeout(connect, delay * 1000);
    delay = Math.min(waiting === "update" ? 15 : 60, delay * 2);
  }

  function upgradeFailed(retried) {
    if (!retried) connect(true);
    else if (worked) retry();
    else showError(T`Could not open a WebSocket to the radio.`);
  }

  // Another tab uses the radio now. Resolves when this one has stopped.
  async function leave() {
    const current = link;
    generation++;
    clearTimeout(reconnect);
    offline();
    main.hidden = $("login").hidden = true;
    $("elsewhere").hidden = false;
    if (!current) return;
    // The radio counts the message it is sending as read. Store it before the other tab reads the history.
    current.leaving = true;
    await Promise.race([current.drained, new Promise(resolve => setTimeout(resolve,1000))]);
    current.abort?.(Error(T`Radio disconnected.`));
    current.socket.close();
    pending.clear();
    if (link === current) link = null;
  }

  const tabs = new ActiveTab("meshcore-" + location.host, leave);
  $("elsewhere").querySelector("button").onclick = async event => {
    const button = event.target;
    button.disabled = true;
    const mine = await tabs.take();
    button.disabled = false;
    if (mine) connect(false, true);
  };

  async function connect(retried = false, resume = false) {
    const attempt = ++generation;
    clearTimeout(reconnect);
    $("login").hidden = $("elsewhere").hidden = true;
    main.hidden = false;
    offline();
    $("status").textContent = waitingText() || T`Connecting…`;
    try {
      const session = await api("session").catch(async error => {
        // This radio asks for no password. It still gives every browser a session of its own.
        if (error.status !== 401 || !error.open || attempt !== generation) throw error;
        await api("login", new URLSearchParams({password:""}));
        return api("session");
      });
      if (attempt !== generation) return;
      $("logout").hidden = session.login === false;
      $("node").textContent = session.node;
      firmware = session.fw;
      const {ticket} = await api("ws-ticket");
      if (attempt !== generation) return;
      const url = "ws://" + location.hostname + ":" + session.ws_port + session.ws_path + "?t=" + encodeURIComponent(ticket);
      let socket;
      try {
        socket = new WebSocket(url, "meshcore-companion-v1");
      } catch {
        return upgradeFailed(retried);
      }
      socket.binaryType = "arraybuffer";
      const current = link = new Link(socket);
      const timer = setTimeout(() => socket.close(), 12000);
      let opened = false;
      socket.onopen = () => {
        opened = worked = true;
        clearTimeout(timer);
        current.initialize().catch(error => current.fail(error));
      };
      socket.onclose = event => {
        clearTimeout(timer);
        current.admin?.close();
        const restart = current.restart?.();
        if (!restart) current.abort?.(Error(T`Radio disconnected.`));
        if (attempt !== generation) return;
        pending.clear();
        goodbye = current.goodbye;
        link = null;
        if (current.updating || current.rebooting) {
          waiting = current.other ? "update" : "restart";
          waitingSince = Date.now();
        }
        clearTimeout(current.rebooting);
        if (restart === 51) showError(T`Reset requested. Check the USB console before reconnecting.`);
        else if (restart === "poweroff") showError(T`Power off requested. Turn the radio on before reconnecting.`);
        else if (opened || event.code === 4001) retry(event.code);
        else upgradeFailed(retried);
      };
    } catch (error) {
      if (attempt !== generation) return;
      if (error.status === 401) {
        if (!resume) return location.reload();
        signIn();
      } else if (!worked && (error.status || retried)) showError(error.message);
      else retry(0, error.status && error.message);
    }
  }

  submit("login", async () => {
    if (location.protocol !== "http:") {
      $("loginError").textContent = T`Open the radio over HTTP on a trusted network.`;
      return;
    }
    $("loginError").textContent = "";
    await claimed;
    if (!tabs.active) return;
    try {
      await api("login", new URLSearchParams({password:$("password").value}));
      $("password").value = "";
      if (tabs.active) connect();
    } catch (error) {
      $("loginError").textContent = error.message;
      $("password").focus();
    }
  });
  $("retry").onclick = () => connect();
  $("update").querySelector("button").onclick = () => {
    if (link) {
      // Nobody knows if this is a restart, so do not say so.
      link.updating = false;
      link.drop();
    }
    connect();
  };
  $("logout").onclick = () => run($("logout"), async () => {
    generation++;
    clearTimeout(reconnect);
    waiting = "";
    offline();
    link?.socket.close();
    link = null;
    $("status").textContent = T`Logging out…`;
    try {
      await api("logout");
      location.reload();
    } catch (error) {
      // The update page of the radio has the port of the login and stays until a restart.
      $("status").textContent = error.status === 404
        ? T`Disconnected. The login could not be ended on the radio. It ends when the radio restarts.`
        : T`Could not end session. Try logging out again.`;
    }
  });

  function show(id) {
    if (id === "channels" && $(id).hidden) checkSlots();
    for (const section of main.querySelectorAll("section")) section.hidden = section.id !== id;
    for (const button of main.querySelectorAll("nav button")) {
      if (button.dataset.view === id) button.setAttribute("aria-current", "page");
      else button.removeAttribute("aria-current");
    }
    if (id === "chats") renderChat();
    if (id === "contacts") renderContacts();
    if (id === "channels") renderChannels();
    if (id === "packetLog") packetLog.open();
    if (id === "map") showMap();
    const load = {device:link?.loadDmc, overview:link?.loadOverview}[id];
    load?.().catch(error => {
      // A connection that ended says so itself, and may have more to say.
      if (link?.socket.readyState === WebSocket.OPEN) notice(error.message,true);
    });
  }
  for (const button of main.querySelectorAll("nav button")) {
    button.onclick = () => {
      notice();
      const page = button.dataset.view;
      // Narrow layouts show one pane, so tapping Chats again leaves the open thread.
      if (page === "chats" && button.getAttribute("aria-current") === "page" &&
          matchMedia("(max-width:46rem)").matches) return openChat(undefined);
      if (page === "contacts" || page === "channels") {
        $(page).classList.remove("showing");
        if (page === "contacts") contactOrder = [];
      }
      show(page);
      if (page === "channels") checkSlots();
      if (page === "map") leaveMap();
    };
  }

  const prefix = contact => contact.key.slice(0,12);
  const managed = contact => contact?.type === 2 || contact?.type === 3;
  function storedPath(contact) {
    const hashes = Companion.contactPath(contact);
    if (hashes.length || (contact.path < 192 && !(contact.path & 63))) return hashes;
  }
  const channelUsed = slot => slot.name || !/^0+$/.test(slot.secret);
  function targets() {
    const entries = new Map();
    for (const slot of slots.filter(channelUsed)) entries.set(slot.index, slot.name || T`Channel ${slot.index}`);
    for (const contact of [...contacts.values()].sort((a,b) => byFavorite(a,b) || byName(a,b))) entries.set(prefix(contact), contactNameOf(contact));
    return entries;
  }

  function append(message) {
    if (typeof message.id === "number") message.channel = slots[message.id]?.tag;
    const opened = active === message.id && !$("chats").hidden && $("admin").hidden;
    const saved = archive.append(message, opened && !document.hidden || isBlocked(message));
    if (opened) renderChat(true);
    else renderThreads();
    return saved;
  }

  const types = [T`Unknown`, T`Companion`, T`Repeater`, T`Room Server`, T`Sensor`];
  const contactNameOf = contact => contact.name || prefix(contact);
  const countLabel = T.count;
  const favorite = contact => !!(contact.flags & 1);
  const byFavorite = (a,b) => Number(favorite(b)) - Number(favorite(a));
  const byName = (a,b) => contactNameOf(a).localeCompare(contactNameOf(b));
  const timeFormat = new Intl.DateTimeFormat(T.locale, {hour:"numeric", minute:"2-digit"});
  const dateFormat = new Intl.DateTimeFormat(T.locale, {month:"short", day:"numeric", year:"numeric"});
  const timeOnly = time => timeFormat.format(time*1000);
  const day = time => dateFormat.format(time*1000);
  const hops = path => countLabel(path & 63, "hop");
  const route = contact => !storedPath(contact) ? T`Unknown` : contact.path & 63 ? hops(contact.path) : T`Direct`;
  function badge(type) {
    const channel = type === "channel";
    const name = channel ? T`Channel` : types[type] || types[0];
    const mark = element("span", "", "badge role-" + type);
    mark.title = name;
    mark.append(icon(channel ? "hash" : ["person","person","tower","room","sensor"][type] || "person"),
      element("span", name, "sr"));
    return mark;
  }

  // The settings of a chat are kept under its channel or contact, not under its place in the radio.
  const optionsKey = id => typeof id === "number" ? slots[id]?.tag : [...contacts.values()].find(c => prefix(c) === id)?.key;
  const chatOptions = id => options.get(optionsKey(id));
  const scopeOf = region => region === undefined ? undefined : cmd.sessionScope(region ? Companion.regionKey(region) : null);
  // The region of a message without one of its own: that of this page, or else the one of the radio.
  const usualScope = () => link.scope.length > 2 || link.scope[1] ? link.scope : cmd.sessionScope(link.region?.key || null);
  // What this chat has different from the radio.
  function differences(id) {
    const {region, size} = chatOptions(id), rows = [];
    if (region !== undefined && String(scopeOf(region)) !== String(usualScope())) rows.push(region || T`no region`);
    if (link.sizes && size !== undefined && size !== device.pathMode) rows.push($("chatSize").options[size + 1].textContent);
    return rows;
  }
  for (const {value} of $("regions").options) regions.add(value);
  for (const name of options.regions()) regions.add(name);
  const openBlocked = setupBlocked({$, options, changed() {
    renderChat(true);
    if (typeof selection.channels === "string") renderChannels();
  }});
  const openChatSettings = setupChatSettings({$, options, notice, blocked:openBlocked, saved() {
    for (const name of options.regions()) regions.add(name);
    renderChat(true);
  }});

  // What has a mark on the rail beside a chat: the first message of each day, and the line with what is new.
  const updateRail = createRail($("rail"),$("log"),{head:48, items:() => {
    const byRow = new Map(shownIn(archive.chat(active)).map(message => [String(message.seq),message]));
    return [...$("log").querySelectorAll(".date")].map(line => {
      let row = line;
      while (row && !row.dataset.seq) row = row.nextElementSibling;
      if (!row) return;
      return line.classList.contains("new") ? {row, label:T`New`, fresh:true} :
        {row, levels:dayLevels(byRow.get(row.dataset.seq)?.time ?? 0,now(),day)};
    }).filter(Boolean);
  }});
  // The last message that was there when the end of the chat was in view. What came after it is on the button.
  let seenTo = 0;
  function markEnd() {
    const log = $("log"), rows = active === undefined || $("logBox").hidden ? [] : shownIn(archive.chat(active));
    const end = !rows.length || log.scrollHeight - log.clientHeight - log.scrollTop < 50;
    if (end) seenTo = rows.at(-1)?.seq || 0;
    const count = rows.filter(message => !message.mine && message.seq > seenTo).length;
    $("newest").hidden = end;
    $("newestCount").textContent = count || "";
    const label = T`Go to the newest message` + (count ? " · " + T`${count} new` : "");
    if ($("newest").title !== label) {
      $("newest").title = label;
      $("newest").setAttribute("aria-label",label);
    }
  }
  $("log").addEventListener("scroll",markEnd);
  $("newest").onclick = () => {
    $("log").scrollTop = $("log").scrollHeight;
    $("log").focus({preventScroll:true});
    markEnd();
  };

  const chatList = new ChatList(options);
  const channelFavorite = index => !!options.get(slots[index]?.tag).favorite;
  $("chatSort").value = chatList.sort;
  $("chatSort").onchange = () => {
    chatList.sort = $("chatSort").value;
    $("threads").scrollTop = 0;
    renderThreads();
  };
  $("unreadOnly").onclick = () => {
    $("unreadOnly").setAttribute("aria-pressed",$("unreadOnly").getAttribute("aria-pressed") !== "true");
    $("threads").scrollTop = 0;
    renderThreads();
  };

  function renderThreads() {
    const entries = targets();
    const byId = new Map([...contacts.values()].map(c => [prefix(c), c]));
    const muted = id => options.get(typeof id === "number" ? slots[id]?.tag : byId.get(id)?.key).muted;
    let total = 0;
    for (const [id, thread] of archive.chats) {
      if (thread.archived) continue;
      if (!muted(id)) total += thread.unread;
      if (!entries.has(id) && thread.messages.length) entries.set(id, thread.label || T`Unknown ${id}`);
    }
    $("unread").textContent = total || "";
    $("clearFilter").hidden = !$("filter").value;
    const search = $("filter").value.trim().toLowerCase(), unreadOnly = $("unreadOnly").getAttribute("aria-pressed") === "true";
    const today = day(now());
    const rows = [...entries].map(([id,name]) => {
      const group = typeof id === "number", contact = byId.get(id), thread = archive.chats.get(id);
      return {id, name, group, contact, thread, known:!!contact, type:contact?.type || 0,
        favorite:group ? channelFavorite(id) : !!contact && favorite(contact),
        latest:lastShown(thread)?.seq || 0, unread:!muted(id) && thread?.unread || 0};
    });
    const nodes = [];
    for (const {id, title, count, unread, open, rows:shown} of chatList.sections(rows,{search, unreadOnly, active})) {
      const heading = element("h3", "");
      heading.dataset.head = id;
      // The search opens every section, so then there is nothing to open or close.
      const label = element(search ? "span" : "button", "", "fold");
      label.append(icon("open"),element("span",title),element("span",count,"number"));
      if (!open && unread) label.append(element("span",unread,"count"));
      if (!search) {
        label.dataset.section = id;
        label.setAttribute("aria-expanded",open);
        label.onclick = () => {
          chatList.toggle(id);
          renderThreads();
          $("threads").querySelector('[data-head="' + id + '"]')?.scrollIntoView({block:"nearest"});
        };
      }
      heading.append(label);
      nodes.push(heading,...shown.map(row => threadRow(row,today,muted(row.id))));
    }
    for (const id of threadRows.keys()) if (!entries.has(id)) threadRows.delete(id);
    if (!unreadOnly) nodes.push(...foundRows($("filter").value,today));
    if (!nodes.length) nodes.push(element("p", search ? T`Nothing found. Try a shorter text.` : unreadOnly ? T`No unread messages.` :
      T`Add a channel or wait for a contact advert.`));
    fillChatList($("threads"),nodes);
  }

  // What the search finds in the messages of all chats, also in archived threads.
  function foundRows(text, today) {
    const {found, more} = findMessages(archive.order,text,isBlocked);
    if (!found.length) return [];
    const names = targets();
    const heading = element("h3", ""), label = element("span", "", "fold");
    heading.dataset.head = "messages";
    label.append(icon("open"),element("span",T`Messages`),element("span",found.length + (more ? "+" : ""),"number"));
    heading.append(label);
    return [heading,...found.map(message => {
      const thread = archive.chats.get(message.id), row = element("button", "", "hit");
      row.chatId = "message-" + message.seq;
      const top = element("span", "", "line"), words = element("small", "");
      top.append(element("b", names.get(message.id) || thread.label || T`Unknown ${message.id}`),
        element("time", day(message.time) === today ? timeOnly(message.time) : day(message.time)));
      const [before, match, after] = excerpt(message.body,text);
      words.append((message.mine ? T`You · ` : "") + before,element("mark",match),after);
      row.append(container("grow",top,words));
      row.onclick = () => openAt(message);
      return row;
    })];
  }

  function openAt({id, seq}) {
    const archived = archive.chats.get(id)?.archived;
    if (archived) viewRecord("channels",id);
    else openChat(id);
    foundAt = seq;
    const row = $(archived ? "channelInfo" : "log").querySelector('[data-seq="' + seq + '"]');
    row?.classList.add("found");
    row?.scrollIntoView({block:"center"});
  }

  // The rows of the chat list. One that looks the same is used again, so that a long list stays quick.
  const threadRows = new Map();
  function threadRow({id, name, group, contact, thread, type, favorite:first, unread}, today, muted) {
    const last = lastShown(thread), slot = group && slots[id];
    const duplicate = slot && sameName(slot.name,id);
    const title = duplicate ? T`${name} · Slot ${id}` : name;
    const preview = last ? (last.mine ? T`You · ` : "") + last.body :
      contact ? types[type] + " · " + route(contact) : T`No messages yet`;
    const stamp = last && (day(last.time) === today ? timeOnly(last.time) : day(last.time));
    const looks = JSON.stringify([title, duplicate && slotIdentity(slot), type, first, preview, stamp, unread, muted, active === id]);
    const kept = threadRows.get(id);
    if (kept?.looks === looks) return kept.item;
    const item = element("button", "");
    item.chatId = id;
    const caption = element("span", "", "grow");
    const top = element("span", "", "line"), bottom = element("span", "", "line");
    top.append(element("strong", title));
    if (first) {
      const star = icon("star");
      star.classList.add("star");
      top.append(star, element("span", T`Favorite`, "sr"));
    }
    if (last) top.append(element("time", stamp));
    bottom.append(element("small", preview));
    if (muted) bottom.append(icon("mute"),element("span",T`Muted`,"sr"));
    else if (unread) bottom.append(element("span", unread, "count"));
    caption.append(top,bottom);
    item.append(duplicate ? channelBadge(slot) : badge(group ? "channel" : type),caption);
    if (duplicate) item.setAttribute("aria-label",slotIdentity(slot) + " · " + preview);
    if (active === id) item.setAttribute("aria-current", "true");
    item.onclick = () => openChat(id);
    threadRows.set(id,{looks,item});
    return item;
  }

  // The message that the search opened, marked until another chat opens.
  let foundAt;
  const closeQuick = setupQuick({$, options, insert, notice});
  function openChat(id, origin, manage = false) {
    foundAt = undefined;
    closeQuick();
    if (active !== id) firstNew = undefined;
    active = id;
    chatOrigin = origin;
    $("back").setAttribute("aria-label",origin ? T("Back to " + origin.page) : T`All chats`);
    roomChat = !manage;
    $("body").value = id === undefined ? "" : archive.chat(id).draft;
    $("names").replaceChildren();
    show("chats");
    if (!matchMedia("(pointer:coarse)").matches) {
      if (!$("admin").hidden) {
        $("admin").querySelector('form:not([hidden]) input, [aria-pressed="true"]')?.focus();
      } else if (!$("compose").hidden) $("body").focus();
      else if (id === undefined) $("filter").focus();
    }
  }

  const tag = (name, start) => insert("@[" + name + "]",start);
  function insert(text, start = $("body").selectionStart) {
    const input = $("body"), end = input.selectionEnd;
    const before = start && !/\s/.test(input.value[start-1]) ? " " : "";
    const after = /[\s.,!?:;)]/.test(input.value[end] || "") ? "" : " ";
    input.setRangeText(before + text + after,start,end,"end");
    input.oninput();
    input.focus();
  }
  function mention(name, style, text) {
    const button = element("button", text || name, "inline " + style);
    button.title = text ? T`Reply to ${name}` : T`Mention ${name}`;
    button.setAttribute("aria-label", button.title);
    button.onclick = () => tag(name);
    return button;
  }

  // Channel messages start with the name of their sender.
  const senderEnd = message => (typeof message.id === "number" || message.archived) && !message.mine ? message.body.indexOf(": ") : -1;
  const isBlocked = message => {
    const end = options.blocked.size ? senderEnd(message) : -1;
    return end > 0 && options.blocked.has(message.body.slice(0,end));
  };
  const shownIn = thread => options.blocked.size ? thread.messages.filter(m => !isBlocked(m)) : thread.messages;
  const lastShown = thread => thread && shownIn(thread).at(-1);
  // Names for the @ before the cursor: who wrote here last, then the contacts.
  function suggestNames() {
    const input = $("body"), box = $("names");
    box.replaceChildren();
    const typed = typeof active === "number" && input.value.slice(0,input.selectionEnd).match(/(?:^|\s)(@\[?([^\]@]*))$/);
    if (!typed) return;
    const writers = archive.chat(active).messages.filter(m => senderEnd(m) > 0 && !isBlocked(m)).map(m => m.body.slice(0,senderEnd(m))).reverse();
    const people = [...contacts.values()].filter(c => c.type === 1).sort(byName).map(contactNameOf);
    const found = [...new Set([...writers,...people])].filter(name => name !== self.name && !/[\]\r\n]/.test(name) &&
      name.toLowerCase().startsWith(typed[2].toLowerCase())).slice(0,6);
    for (const name of found) box.append(action(name,() => tag(name,input.selectionEnd - typed[1].length)));
  }

  // A position in a message opens the map there.
  function withPlaces(text) {
    const parts = [];
    let offset = 0;
    for (const {lat, lon, start, end} of placesIn(text)) {
      const button = action(text.slice(start,end),() => openMap("place",{key:"place", name:text.slice(start,end), type:0, lat, lon}),"inline place");
      button.title = T`Show on map`;
      button.setAttribute("aria-haspopup","dialog");
      parts.push(text.slice(offset,start),button);
      offset = end;
    }
    return [...parts,text.slice(offset)];
  }

  function messageText(text) {
    const body = element("div","");
    let offset = 0;
    for (const match of text.matchAll(/@\[([^\]\r\n]+)\]/g)) {
      const mine = match[1].toLowerCase() === self.name.toLowerCase();
      body.append(...withPlaces(text.slice(offset,match.index)),element("span","@" + match[1],mine ? "mention own" : "mention"));
      offset = match.index + match[0].length;
    }
    body.append(...withPlaces(text.slice(offset)));
    return body;
  }

  function messageContact(message) {
    if (message.contactKey) return contacts.get(message.contactKey);
    const group = typeof message.id === "number";
    const split = message.body.indexOf(": ");
    if (group && split <= 0) return;
    const matches = [...contacts.values()].filter(c => group ?
      c.name === message.body.slice(0,split) : prefix(c) === message.id);
    if (matches.length === 1) return matches[0];
  }

  function hashNames(hash) {
    const matches = [self,...contacts.values(),...discovered.values()]
      .filter(c => c.key.startsWith(hash));
    const names = matches.map(contactNameOf);
    return names.length > 1 ? T`Ambiguous · ${names.join(" / ")}` : names[0];
  }

  function resolveHash(hash) {
    const name = hashNames(hash);
    return name ? name + " · " + hash : hash;
  }

  function pathList(hashes) {
    if (!hashes.length) return element("small",T`Zero Hop`);
    const list = element("ol","");
    for (const hash of hashes) {
      const item = element("li","");
      item.append(element("code",hash),element("span",hashNames(hash) || T`Unknown node`));
      list.append(item);
    }
    return list;
  }

  function pathLabel(message) {
    const count = message.receptions?.length;
    const route = message.path === undefined ? "" : message.path === 255 ? T`Direct` : hops(message.path);
    // No count at all when no radio log matched the message.
    if (!(count > 1)) return route;
    // Hops are for the copy the radio delivered; the count covers every copy heard.
    return T`${(route ? route + " · " : "") + count} paths` + (typeof message.id === "string" ? T` (inferred)` : "");
  }

  function heardRoute({path,hop,direct}, mine) {
    const route = container("heardRoute"), hashes = path ? path.split(".") : [];
    if (direct && mine) {
      route.append(T`Via ${hop ? resolveHash(hop) : T`unknown node`}`);
      if (hashes.length) route.append(" → ");
    } else if (direct && hashes.length) route.append(T`Remaining route · `);
    else if (!hashes.length) route.append(direct ? T`Final leg · no hops left` : T`No repeaters`);
    for (const [i,hash] of hashes.entries()) {
      if (i) route.append(" → ");
      route.append(element("code",hash), " ", element("span",hashNames(hash) || T`Unknown node`));
    }
    return route;
  }

  function renderReceptions(message, box = container("received")) {
    const rows = message.receptions, group = typeof message.id === "number";
    if (!rows?.length) {
      if (message.rx) {
        box.append(element("h3",T`Saved path`),pathList(message.rx.hashes),
          element("small",T`Inferred from packet details and arrival time. No packet hash was saved.`));
      } else {
        box.append(element("p",message.offline ? T`Received while disconnected; no path data` :
          T`No matching RX log for this message.`));
      }
      return box;
    }

    let list = box.querySelector(".receptions");
    if (!list) {
      const heading = element("h3","");
      heading.setAttribute("aria-live","polite");
      box.replaceChildren(heading);
      if (message.packetHash) {
        const id = element("small",T`Message ID · `);
        id.append(element("code",message.packetHash,"packetHash"));
        box.append(id);
      }
      if (!group) {
        box.append(element("small",T`Inferred from address prefixes, packet length, route and timing. ${message.mine ? T`Only an acknowledgment confirms delivery.` : T`The radio omits the packet hash from the direct message.`}`));
      }
      list = element("ol","","receptions");
      box.append(list);
      if (group && message.mine) box.append(element("small",T`A repeat shows forwarding. It doesn’t confirm delivery.`));
    }
    // Keep the live heading, other routes and any fetched advert in place.
    box.querySelector("h3").textContent = T`Heard via ${countLabel(rows.length, "path")}`;
    for (let i = list.childElementCount; i < rows.length; i++) {
      const {direct,snr,rssi,at} = rows[i];
      const item = element("li",""), title = container("bar");
      title.append(element("strong",direct ? T`Direct` : T`Flood`,"grow"),
        element("small",i ? "+" + ((at-rows[0].at)/1000).toFixed(2) + " s" : T`First heard`));
      item.append(title,heardRoute(rows[i],message.mine),element("small","SNR " + snr + " dB · RSSI " + rssi + " dBm"));
      list.append(item);
    }
    return box;
  }

  function viewPath(message, sender) {
    const box = $("pathInfo"), contact = messageContact(message);
    const summary = [message.path === 255 ? T`Direct` : hops(message.path)];
    if (message.snr != null) summary.push(T`Final SNR ${message.snr} dB`);
    if (message.rx) summary.push("RSSI " + message.rx.rssi + " dBm");
    box.replaceChildren(element("p",(sender || contact?.name || message.id) + " → " + self.name),
      element("small",summary.join(" · ")),renderReceptions(message));
    const out = message.outPath || (contact && storedPath(contact));
    if (out || contact) {
      const name = contact?.name || sender || message.id;
      box.append(element("h3",T`Other routes · ${name}`));
      if (typeof message.id === "number") box.append(element("small",T`Contact matched by sender name only.`));
      if (out) box.append(element("small",message.outPath ? T`Outbound path when saved` : T`Current outbound path`),pathList(out));
      if (contact) {
        const info = element("div","");
        info.setAttribute("role","status");
        const button = action(T`Advert Path`,async () => {
          try {
            const data = await request(cmd.advertPath(contact.key),22);
            info.replaceChildren(element("small",T`Last advert · ${stamp(data.time)}`),pathList(data.hashes));
          } catch (error) {
            info.textContent = error.radio === 2 ? T`No recent advert path.` : error.message;
          }
        });
        box.append(button,info);
      }
    }
    openPath(message,T`Message path`);
  }

  function openPath(message, title) {
    const dialog = $("pathView");
    $("pathTitle").textContent = title;
    pathMessage = message;
    dialog.onclose = () => {
      if (dialog.open) return;
      pathMessage = null;
      // Only restore focus if a live update replaced the original button.
      // The close event can run after the user has moved to the composer.
      if (document.activeElement === document.body || dialog.contains(document.activeElement)) {
        $("log").querySelector('[data-seq="' + message.seq + '"] .path')?.focus({preventScroll:true});
      }
    };
    dialog.showModal();
    dialog.scrollTop = 0;
  }

  let pathMessage, firstNew;
  function refreshPath(message) {
    if (pathMessage === message && $("pathView").open) {
      renderReceptions(message,$("pathInfo").querySelector(".received"));
    }
    if (message.mine) return refreshDelivery(message);
    if (message.id !== active) return;
    const button = $("log").querySelector('[data-seq="' + message.seq + '"] .path');
    if (!button) return;
    button.textContent = pathLabel(message);
    if (!button.parentElement.querySelector(".region")) button.after(...regionMark(message));
  }

  // The region that a message came or went with, as far as it is known.
  function regionMark({region}) {
    if (region === undefined) return [];
    const mark = element("span",region || T`no region`,"region");
    mark.title = T`Region of this message`;
    return [" · ",mark];
  }

  function delivery(meta, message) {
    const {status,receptions:repeats,id} = message;
    meta.replaceChildren(timeOnly(message.time) + " · " + T(status));
    let retry = status === "Failed" || status === "Send uncertain";
    if (message.attempt) meta.append(T` · try ${message.attempt + 1}`);
    meta.append(...regionMark(message));
    if (repeats?.length) {
      const label = T`heard ${countLabel(repeats.length, "repeat")}`;
      const button = element("button",label + (typeof id === "string" ? T` (inferred)` : ""),"inline path");
      button.setAttribute("aria-haspopup","dialog");
      button.title = T`View repeat details`;
      button.onclick = () => {
        $("pathInfo").replaceChildren(renderReceptions(message));
        openPath(message,T`Heard repeats`);
      };
      meta.append(" · ",button);
    } else if (repeats) {
      const listening = link?.watching.has(message);
      meta.append(listening ? T` · listening for repeats…` : T` · no repeats heard`);
      retry = !listening && status !== "Confirmed";
    } else if (message.sentAt) {
      // A zero-hop DM has no repeater. Oversize packets get no RX log.
      if (message.outPath?.length !== 0) meta.append(T` · too long to track repeats`);
      retry = status !== "Confirmed" && !link?.watching.has(message) &&
        (typeof id === "number" || status === "Sent · no confirmation");
    }
    if (status === "Sent" && link?.tries.get(message)?.length) {
      meta.append(" · ",action(T`Stop trying`,() => link?.stop(message),"inline stop"));
    }
    if (retry && !$("compose").hidden) {
      meta.append(" · ",action(T`Resend`,() => send(id,message.body,true),"inline resend"));
    }
    meta.append(" · ",moreButton(message));
  }

  function moreButton(message) {
    const button = element("button","⋯","inline more");
    button.title = T`More about this message`;
    button.setAttribute("aria-label",button.title);
    button.setAttribute("aria-haspopup","dialog");
    button.onclick = () => openMessage(message);
    return button;
  }

  // Only for a sender that is no contact: such a chat is nowhere else.
  async function removeChat() {
    const id = active, dialog = $("removeChatView");
    dialog.returnValue = "";
    $("removeChatName").textContent = $("title").textContent;
    await new Promise(resolve => {
      dialog.onclose = resolve;
      dialog.showModal();
    });
    if (dialog.returnValue !== "remove" || active !== id) return;
    const saved = archive.forget(id);
    openChat(undefined);
    await saved;
  }

  function openMessage(message) {
    $("messageText").textContent = message.body;
    $("deleteMessage").onclick = () => run($("deleteMessage"),async () => {
      $("messageView").close();
      // One that waits for its turn does not go out any more.
      message.deleted = true;
      link?.settle(message);
      link?.watching.delete(message);
      const saved = archive.remove(message);
      renderChat(true);
      $("log").focus({preventScroll:true});
      await saved;
    });
    const end = senderEnd(message), name = message.body.slice(0,end);
    $("blockSender").hidden = end <= 0;
    $("blockSender").textContent = T`Block ${name}`;
    $("blockSender").onclick = () => {
      $("messageView").close();
      const kept = options.block(name);
      for (const thread of archive.chats.values()) archive.markRead(thread,isBlocked);
      renderChat(true);
      notice(kept ? T`${name} is blocked in this browser.` : T`Browser storage unavailable.`,!kept);
      $("log").focus({preventScroll:true});
    };
    $("messageView").showModal();
  }

  // Update just the affected bubble so new repeats don't rebuild the chat log.
  function refreshDelivery(message) {
    if (!archive.order.has(message)) return;
    if (message.id !== active) return;
    const log = $("log"), meta = log.querySelector('[data-seq="' + message.seq + '"] small');
    if (!meta) return;
    const nearEnd = log.scrollHeight - log.clientHeight - log.scrollTop < 50;
    const focused = meta.contains(document.activeElement);
    delivery(meta,message);
    if (focused) meta.querySelector("button")?.focus({preventScroll:true});
    if (nearEnd) log.scrollTop = log.scrollHeight;
  }

  function renderChat(scroll = false) {
    const log = $("log");
    const target = targets().get(active);
    const opened = active !== undefined;
    const contact = [...contacts.values()].find(c => prefix(c) === active);
    const admin = managed(contact) && !(roomChat && contact.type === 3);
    const previous = log.scrollTop;
    const nearEnd = log.scrollHeight - log.clientHeight - previous < 50;
    $("chats").classList.toggle("open", opened);
    $("chatBar").hidden = !opened;
    $("compose").hidden = !target || admin;
    $("logBox").hidden = admin;
    link?.admin?.select(admin ? contact : null);
    const focused = document.activeElement;
    const messageFocus = focused.closest(".message")?.dataset.seq;
    log.replaceChildren();
    if (opened) {
      const group = typeof active === "number";
      $("title").textContent = target || archive.chat(active).label || T`Unknown ${active}`;
      if (contact?.name && !admin) {
        const restore = $("title").contains(document.activeElement);
        $("title").replaceChildren(mention(contact.name,"contactName"));
        if (restore) $("title").firstChild.focus({preventScroll:true});
      }
      $("route").textContent = group ? (slots[active] ? slotLabel(slots[active]) : T`Channel · Slot ${active}`) :
        contact ? types[contact.type] + " · " + route(contact) : T`Contact unavailable`;
      const different = target && !admin && link ? differences(active) : [];
      if (different.length) $("route").append(" · ",element("b",different.join(" · ")));
      const actions = $("chatActions");
      const focus = [...actions.children].indexOf(document.activeElement);
      actions.replaceChildren();
      if (contact) actions.append(starButton(contact));
      else if (group && target) actions.append(channelStar(active,target));
      else if (!group) actions.append(control("removeChat",T`Remove chat`,$("title").textContent,removeChat));
      if (contact?.type === 3) actions.append(action(admin ? T`Chat` : T`Manage`,() => {
        roomChat = admin;
        renderChat();
        if (roomChat) $("body").focus();
      }));
      if (target) actions.append(control("chatInfo", group ? T`Channel info` : T`Contact info`, target,
        () => group ? viewRecord("channels",active) : viewRecord("contacts",contact.key)));
      if (target && !admin) {
        const settings = control("chatOptions","",target,() => openChatSettings({key:optionsKey(active),group,title:T`Chat settings · ${target}`},{
          region:regions.name(usualScope()), size:device.pathMode,
          scopes:device.version >= 8, unscoped:device.version >= 12, sizes:!!link.sizes}));
        settings.append(icon("settings"));
        settings.title = T`Chat settings`;
        settings.setAttribute("aria-label",settings.title + " · " + target);
        actions.append(settings);
      }
      if (focus >= 0) actions.children[focus]?.focus({preventScroll:true});
      if (admin) return renderThreads();
      const thread = archive.chat(active);
      const looking = !$("chats").hidden && !document.hidden;
      const fresh = looking && thread.unread ? thread.messages.find(m => m.unread).seq : undefined;
      if (fresh) firstNew = fresh;
      if (looking) archive.markRead(thread);
      let date;
      const shown = shownIn(thread);
      const hidden = thread.messages.length - shown.length;
      if (hidden) {
        const button = action(T`${hidden} hidden`,openBlocked,"inline hiddenCount");
        button.setAttribute("aria-label",button.textContent + " · " + T`Blocked senders`);
        $("route").append(" · ",button);
        if (focused.classList.contains("hiddenCount")) button.focus({preventScroll:true});
      }
      for (const message of shown) {
        const sent = day(message.time);
        if (sent !== date) {
          log.append(element("div", dayName(message.time,now(),day), "date"));
          date = sent;
        }
        if (message.seq === firstNew) log.append(element("div", T`New`, "date new"));
        const row = element("div", "", message.mine ? "message mine" : "message");
        row.dataset.seq = message.seq;
        if (message.seq === foundAt) row.classList.add("found");
        const split = senderEnd(message);
        const sender = split > 0 ? message.body.slice(0,split) : message.sender;
        if (sender) row.append(split > 0 && target ? mention(sender,"sender") : element("strong",sender));
        row.append(messageText(split > 0 ? message.body.slice(split+2) : message.body));
        const meta = element("small",timeOnly(message.time));
        if (message.status) delivery(meta,message);
        if (message.path !== undefined) {
          const path = element("button",pathLabel(message),"inline path");
          path.title = T`View message path`;
          path.setAttribute("aria-haspopup","dialog");
          path.onclick = () => viewPath(message,group ? sender : contact?.name);
          meta.append(" · ",path);
        }
        if (!message.status) meta.append(...regionMark(message));
        if (message.snr != null) meta.append(" · SNR " + message.snr + " dB");
        if (split > 0 && target) meta.append(" · ",mention(sender,"reply",T`Reply`));
        if (!message.status) meta.append(" · ",moreButton(message));
        row.append(meta);
        log.append(row);
        const kind = ["sender","reply","more"].find(name => focused.classList.contains(name));
        if (row.dataset.seq === messageFocus) row.querySelector(kind ? "." + kind : ".path, .resend")?.focus({preventScroll:true});
      }
      if (!shown.length) log.append(element("p", T`No messages yet.`));
    } else {
      log.append(container("empty", icon("chats"), element("h2", T`Choose a chat`), element("p", T`Select a channel or contact to read and send messages.`)));
    }
    log.scrollTop = !scroll || nearEnd ? log.scrollHeight : previous;
    // More new messages than fit: start at the first one.
    const line = log.querySelector(".new");
    if (line && !scroll && line.offsetTop - log.offsetTop < log.scrollTop) line.scrollIntoView({block:"start"});
    if (!scroll) seenTo = archive.seq;
    markEnd();
    updateRail();
    renderThreads();
  }

  function bindSearch(input, clear, update) {
    input.oninput = update;
    clear.onclick = () => {
      input.value = "";
      update();
      input.focus();
    };
    input.onkeydown = event => {
      if (event.key === "Escape" && input.value) {
        event.preventDefault();
        clear.onclick();
      }
    };
  }
  bindSearch($("filter"), $("clearFilter"), () => {
    $("threads").scrollTop = 0;
    renderThreads();
  });
  $("myPosition").onclick = () => {
    if (!hasPosition(self)) return notice(T`This radio has no position. Set it in Settings.`,true);
    closeQuick();
    insert(self.lat.toFixed(5) + "," + self.lon.toFixed(5));
  };
  $("back").onclick = () => chatOrigin ? returnToDirectory(chatOrigin) : openChat(undefined);
  $("body").oninput = () => {
    archive.chat(active).draft = $("body").value;
    suggestNames();
  };
  $("body").onkeydown = event => {
    const first = $("names").firstChild;
    if (!first || event.isComposing) return;
    if (event.key === "Tab" && !event.shiftKey) first.click();
    else if (event.key === "Escape") $("names").replaceChildren();
    else return;
    event.preventDefault();
  };
  document.onvisibilitychange = () => {
    if (!document.hidden && !main.hidden && !$("chats").hidden) renderChat();
  };

  submit("compose", () => {
    $("names").replaceChildren();
    return compose(active,$("body").value);
  });

  // The field is free for the next message at once. A send that fails before its bubble shows puts its text back in
  // front of that. After that the bubble keeps the text and has Resend.
  async function compose(id, body) {
    const thread = archive.chat(id);
    thread.sending = body;
    thread.draft = $("body").value = "";
    try {
      await send(id,body);
    } catch (error) {
      if (thread.sending !== undefined) {
        thread.draft = thread.draft ? body + " " + thread.draft : body;
        if (archive.chats.get(active) === thread) $("body").value = thread.draft;
      }
      throw error;
    } finally {
      delete thread.sending;
    }
  }

  async function send(id, body, resend = false) {
    const group = typeof id === "number";
    const change = group && await checkSlot(id);
    const current = link, {region, size} = chatOptions(id);
    if (change) {
      throw Error(T`${change.text} Nothing was sent.${change.renamed ? T` Check the name and send again.` : change.draft}`);
    }
    const thread = archive.chat(id);
    // Same-second copies otherwise produce identical packets and ACKs.
    let time = now();
    for (const prior of thread.messages) {
      if (prior.mine && prior.body === body && prior.time >= time) time = prior.time + 1;
    }
    const data = group ? cmd.group(id,time,body,self.name) : cmd.direct(id,time,body);
    const message = {id, time, body, mine:true, status:"Sending…", ...(region !== undefined && {region})};
    current?.routing.set(message,{scope:scopeOf(region),size});
    if (group) message.fromName = self.name;
    else {
      const contact = messageContact(message);
      if (contact) message.outPath = storedPath(contact);
    }
    firstNew = undefined;
    append(message);
    if (resend) {
      $("newest").onclick();
    } else delete thread.sending;
    try {
      if (!current) throw Error(T`Wait for the radio to reconnect.`);
      const response = await current.transmit(message,data,group ? 0 : 6,() => !message.deleted);
      if (!archive.order.has(message)) return;
      // Over a known path: twice, then forget it and flood twice. Without one: three floods.
      if (!group) current.tries.set(message,message.outPath && !response.flood ? ["same","reset","same"] : ["same","same"]);
      if (response.flood) delete message.outPath;
      message.sentAt = Date.now();
      // logRxRaw caps the entire push at 176 bytes, including the header.
      if (message.outPath?.length !== 0 && Companion.cipherLength(message) <= 160) message.receptions = [];
      message.status = "Sent";
      if (group) current.track(message);
      else current.sent(message,response);
      archive.save(message);
    } catch (error) {
      archive.status(message,error.radio != null || error.disabled ? "Failed" : "Send uncertain");
      // There is no Resend under Archived threads, so say where the message is.
      if (message.archived) error.message += T` Your message is with the old channel, under Archived threads.`;
      // The history was cleared meanwhile, so no bubble keeps the text.
      else if (!archive.order.has(message) && !message.deleted) {
        const current = archive.chat(id);
        current.draft = current.draft ? body + " " + current.draft : body;
        if (active === id) $("body").value = current.draft;
      }
      throw error;
    } finally {
      refreshDelivery(message);
    }
  }

  const updating = new Set();
  async function changeContact(key, make) {
    if (updating.has(key)) throw Error(T`Wait for the contact update to finish.`);
    const current = link;
    updating.add(key);
    try {
      const latest = await current.lookup(key);
      if (latest?.type && !contacts.has(key)) {
        // The user can rediscover a promoted key from another tab. Distinguish
        // it from a normal contact added while this dialog was open.
        const listed = await current.request(cmd.contacts(),4);
        if (!listed.some(row => row.key === key)) {
          current.promoted.add(key);
          current.rememberSlots();
        }
        await current.refreshContact(key);
      }
      const data = make(latest?.type ? latest : undefined);
      if (data) {
        // Promoted slots bypass the normal capacity check. The next boot
        // loads all saved records into the regular table, which must fit.
        if (!latest?.type && (latest || current.promoted.size) && device.maxContacts && contacts.size >= device.maxContacts) {
          throw Error(T`Contact storage full. Remove a contact to make space.`);
        }
        await current.request(data);
        if (latest?.type === 0) {
          current.promoted.add(key);
          current.rememberSlots();
        }
      }
      await current.refreshContact(key);
      if (!contacts.has(key)) throw Error(T`Contact could not be saved.`);
      return contacts.get(key);
    } finally {
      updating.delete(key);
    }
  }

  function updateFlags(key, mask, value) {
    return changeContact(key, latest => {
      if (!latest) throw Error(T`Contact no longer available.`);
      return cmd.flags(latest,mask,value);
    });
  }

  const permissionDrafts = new Map();
  const advertRoutes = new Map();
  const contactSearch = $("contactSearch");
  let selection = {}, chatOrigin;
  let contactOrder = [];

  function resetDirectories() {
    selection = {};
    chatOrigin = undefined;
    for (const page of ["contacts","channels"]) {
      $(page).firstElementChild.savedTop = 0;
      $(page).classList.remove("showing");
    }
    permissionDrafts.clear();
    advertRoutes.clear();
    contactOrder = [];
    contactSearch.value = $("type").value = "";
    $("found").replaceChildren();
    scanStatus.textContent = "";
    $("rescan").hidden = true;
    $("signalHelp").hidden = true;
    lastScan = null;
  }

  function control(id, label, name, fn, style) {
    const button = action(label, fn, style);
    button.id = id;
    button.setAttribute("aria-label", label + " · " + name);
    return button;
  }

  function focusControl(id, fallback) {
    const el = $(id);
    const target = el && !el.disabled && el.getClientRects().length ? el : $(fallback);
    target?.focus({preventScroll:true});
    target?.scrollIntoView({block:"nearest"});
  }

  function rememberListing(page) {
    const listing = $(page).firstElementChild;
    if (listing.clientHeight) listing.savedTop = listing.scrollTop;
  }

  function directoryChat(page, id, origin, manage = false) {
    rememberListing(page);
    const details = $(page).classList.contains("showing");
    openChat(id, {page, origin, details, selected:selection[page]}, manage);
  }

  function returnToDirectory({page, origin, details, selected}) {
    if (details) selection[page] = selected;
    $(page).classList.toggle("showing", details);
    show(page);
    const listing = $(page).firstElementChild;
    if (!details && listing.savedTop != null) listing.scrollTop = listing.savedTop;
    focusControl(origin, page === "contacts" ? "contactSearch" : "newChannel");
  }

  function viewRecord(page, id) {
    rememberListing(page);
    selection[page] = id;
    $(page).classList.add("showing");
    show(page);
    $(page).querySelector(".record").scrollTop = 0;
    focusControl(page + "Title", page === "contacts" ? "contactSearch" : "newChannel");
  }

  function recordHeader(page, name, subtitle, mark, origin) {
    const back = element("button", page === "contacts" ? T`Contacts` : T`Channels`, "return plain");
    back.id = page + "Back";
    back.setAttribute("aria-label","Back to " + page);
    back.prepend(icon("back"));
    back.onclick = () => returnToDirectory({page, origin, details:false});
    const title = element("h2", name);
    title.tabIndex = -1;
    title.id = page + "Title";
    const summary = container("grow", title, element("small",subtitle));
    return container("recordHeader", back, container("bar", mark, summary));
  }

  function emptyRecord(label, hint) {
    return container("empty", icon(label === "contact" ? "people" : "hash"),
      element("h2", T("Choose a " + label)), element("p", hint));
  }

  function entry(id, name, mark, title, subtitle, open, selected) {
    const row = element("li", "", "entry");
    row.id = id;
    row.setAttribute("aria-label",name);
    if (selected) row.setAttribute("aria-current","true");
    const button = element("button","","summary grow");
    button.id = id + "-open";
    button.setAttribute("aria-label", open.label + " · " + name + " · " + subtitle);
    button.onclick = open.fn;
    const text = element("span","","grow");
    const top = element("span","","line"), bottom = element("span","","line");
    top.append(element("strong",title));
    bottom.append(element("small",subtitle));
    text.append(top,bottom);
    button.append(mark,text);
    row.append(button);
    return row;
  }

  // The radio has no favorite channels, so this browser keeps them.
  function channelStar(index, name) {
    const key = slots[index].tag, on = channelFavorite(index);
    return favoriteButton("channelStar",on,name,() => {
      const kept = options.set(key,{...options.get(key),favorite:!on});
      notice(kept ? "" : T`Browser storage unavailable.`,!kept);
      renderChat(true);
      $("channelStar")?.focus({preventScroll:true});
    });
  }

  function starButton(contact, location = "chat") {
    const {key} = contact, on = favorite(contact), name = contactNameOf(contact);
    const id = location + "-star-" + key;
    return favoriteButton(id, on, name, async () => {
      await updateFlags(key, 1, on ? 0 : 1);
      notice(name + (on ? T` removed from favorites. ` : T` added to favorites. `));
      const undo = control("undoFavorite",T`Undo`,name,async () => {
        await updateFlags(key, 1, on ? 1 : 0);
        notice(T`Favorite change undone for ${name}.`);
        focusControl(id,"type");
      });
      $("notice").append(undo);
      focusControl(id,"undoFavorite");
    });
  }

  function favoriteButton(id, on, name, fn) {
    const label = (on ? T`Remove from favorites` : T`Add to favorites`) + " · " + name;
    const button = action("", fn, "plain favorite");
    button.id = id;
    button.title = label;
    button.setAttribute("aria-label", label);
    button.setAttribute("aria-pressed", on);
    button.append(icon("star"));
    return button;
  }

  function routeNames(path) {
    return path.length ? path.map(hash => (hashNames(hash) || T`Unknown`) + " · " + hash).join(" → ") : T`Direct`;
  }

  function outPath(contact) {
    const path = storedPath(contact);
    return T`Outbound path · ${path ? routeNames(path) : T`Unknown (flood)`}`;
  }

  // Repeaters that the page knows, saved or only heard.
  const repeaters = () => located().filter(c => c.type === 2).map(c => ({key:c.key, name:contactNameOf(c), advert:c.advert}));
  const routeTools = {$, element, icon, repeaters, nameOf:hashNames, ask:request, busy:() => link.admin.busy(), notice};
  const pathEditor = setupPath({...routeTools, async save(key, route) {
    if (route) return changeContact(key, latest => {
      if (!latest) throw Error(T`Contact no longer available.`);
      return cmd.contact(latest,{route});
    });
    await request(cmd.reset(key));
    await link.refreshContact(key);
  }});
  function editPath(contact, search) {
    const path = storedPath(contact);
    pathEditor.open({key:contact.key, name:contactNameOf(contact), type:contact.type}, path,
      1 + (path?.length ? contact.path >> 6 : device.pathMode || 0), search);
  }

  const tracer = setupTrace(routeTools);
  $("overviewTrace").onclick = () => tracer.open(undefined,undefined,1 + (device.pathMode || 0));
  const packetLog = setupPacketLog({$, element, readings, nameOf:hashNames, regions, pathList, changed:() => heardStore.changed(), cleared:() => heardStore.clear("packets"),
    channelOf:hash => slots.filter(slot => channelUsed(slot) && slot.tag.startsWith(hash)).map(slotName).join(" / ")});
  const heardStore = new Kept({packets:packetLog, heard:{
    save:() => sampler.heard.save(), load:value => sampler.heard.load(value), clear() { if (sampler) sampler.heard = new Heard(sampler.key); }
  }, found:{
    save:() => [...discovered.values()].slice(-200).map(frame => packBytes(frame.raw)),
    // "Newly heard" is for a week, by the clock of this radio: that of the node can be wrong.
    load:list => list.map(text => parse(unpackBytes(text).buffer)).forEach(frame => { if (now() - frame.modified < 7 * 86400) discovered.set(frame.key,frame); }),
    clear:() => discovered.clear()
  }});
  addEventListener("pagehide", () => heardStore.flush());
  document.addEventListener("visibilitychange", () => { if (document.hidden) heardStore.flush(); });
  // Its path has no repeaters, or it answered the last scan.
  const hearsUs = contact => storedPath(contact)?.length === 0 || lastScan?.results.has(contact.key);

  const contactEditor = $("contactEditor"), contactKey = $("contactKey"), contactName = $("contactName");
  const contactType = $("contactType"), fetchName = $("fetchName"), saveContact = $("saveContact");
  const ownerInfo = $("ownerInfo"), contactError = $("contactError");
  function checkbox(id, title) {
    const label = element("label",title,"check");
    const input = element("input","");
    input.type = "checkbox";
    input.id = id;
    label.prepend(input);
    return label;
  }

  const exceptions = document.querySelector("#exceptions .pair");
  for (let i = 1; i < types.length; i++) {
    contactType.add(new Option(types[i],i));
    $("type").add(new Option(types[i],i));
    exceptions.append(checkbox("auto" + i, types[i]));
  }
  $("newContact").onclick = () => editContact();
  $("contactForm").oninput = () => contactError.textContent = "";

  function editContact(original, nearbyFrame, onSaved) {
    const current = link, source = original || nearbyFrame;
    const origin = original ? "editContact" : "newContact";
    let committed = false;
    contactEditor.onclose = () => {
      if (!committed && !nearbyFrame) focusControl(origin,"contactSearch");
    };
    const base = original || discovered.get(source?.key) || {path:nearbyFrame ? 0 : 255};
    const key = () => source?.key || contactKey.value.trim().toLowerCase();
    const validKey = value => /^[0-9a-f]{64}$/.test(value) && !/^0+$/.test(value) && value !== self.key;
    const activeEditor = () => link === current && contactEditor.open && fetchName.onclick === fetchDraft;
    let fetchedName;
    notice();
    $("contactHeading").textContent = original ? T`Edit contact` : source ? T`Add contact` : T`Add contact by public key`;
    contactKey.value = source?.key || "";
    contactKey.readOnly = !!source;
    contactName.value = base.name || "";
    contactType.value = source?.type || 1;
    $("contactFavorite").checked = !!original && favorite(original);
    $("contactPath").textContent = outPath(base);
    $("resetPath").checked = false;
    $("resetPath").parentElement.hidden = base.path === 255;
    $("contactFields").disabled = saveContact.disabled = $("cancelContact").disabled = false;
    ownerInfo.textContent = contactError.textContent = "";

    function options() {
      const login = current.admin.loginFor(key());
      const repeater = contactType.value === "2";
      const room = contactType.value === "3" && original?.type === 3 && login?.admin;
      fetchName.hidden = !repeater && !room;
      const unavailable = !original && device.version < 13 ? T`Save this contact first on this radio.` :
        !login && original?.path === 255 ? T`Log in to fetch a name over a flood path.` :
        !login && device.version < 8 ? T`This radio does not support anonymous requests.` :
        login && !login.admin && !(login.level >= 2) ? T`Log in as an admin to read this node’s name.` : "";
      fetchName.disabled = !validKey(key()) || !!unavailable;
      $("fetchHelp").textContent = !repeater ? "" : unavailable ||
        (!login && !original ? T`Name lookup only works for repeaters within direct radio range.` : "");
    }

    async function fetchDraft() {
      if (fetchName.disabled || fetchName.hidden || $("contactFields").disabled) return;
      contactError.textContent = ownerInfo.textContent = "";
      $("contactFields").disabled = saveContact.disabled = true;
      try {
        const saved = contacts.get(key());
        if (!original && saved) throw Error(T`This key is already saved. Edit the existing contact.`);
        const contact = {...saved, key:key(), type:Number(contactType.value)};
        const result = await current.admin.fetchName(contact, label => {
          if (activeEditor()) ownerInfo.textContent = label;
        });
        if (!activeEditor()) return;
        contactName.value = fetchedName = result.name;
        $("fetchHelp").textContent = "";
        dirtyDialogs.add(contactEditor);
        ownerInfo.textContent = [
          result.firmware && T`Firmware · ${result.firmware}`,
          result.owner !== undefined && T`Owner info · ${result.owner || T`None provided`}`,
          T`Review the name before saving.`
        ].filter(Boolean).join("\n");
      } catch (error) {
        if (!activeEditor()) return;
        ownerInfo.textContent = "";
        contactError.textContent = error.message;
      } finally {
        if (activeEditor()) {
          $("contactFields").disabled = saveContact.disabled = false;
          contactName.focus();
        }
      }
    }

    contactKey.oninput = contactType.onchange = event => {
      if (event.target === contactKey && contactName.value === fetchedName) contactName.value = "";
      ownerInfo.textContent = contactError.textContent = "";
      options();
    };
    fetchName.onclick = fetchDraft;
    $("contactForm").onsubmit = async event => {
      event.preventDefault();
      if (saveContact.disabled) return;
      const id = key(), type = Number(contactType.value), name = contactName.value;
      const star = $("contactFavorite").checked, reset = $("resetPath").checked;
      contactError.textContent = "";
      $("contactFields").disabled = saveContact.disabled = $("cancelContact").disabled = true;
      dirtyDialogs.add(contactEditor);
      try {
        if (!validKey(id)) throw Error(T`Enter another node’s nonzero public key using 64 hex characters.`);
        if (!original && [...contacts.values()].some(c => prefix(c) === id.slice(0,12) && c.key !== id)) {
          throw Error(T`Another contact shares this key prefix. The radio can’t address them separately.`);
        }
        const saved = await changeContact(id, latest => {
          if (original && !latest) throw Error(T`Contact no longer available.`);
          if (!original && latest) throw Error(T`This key is already saved. Edit the existing contact.`);
          const changes = {reset};
          if (!original || type !== original.type) changes.type = type;
          if (!original || name !== original.name) changes.name = name;
          if (!original || star !== favorite(original)) changes.favorite = star;
          return cmd.contact(latest || discovered.get(id) || {key:id,path:base.path}, changes);
        });
        if (!activeEditor()) return;
        committed = true;
        contactEditor.close();
        notice(contactNameOf(saved) + (original ? T` saved.` : T` added to contacts.`));
        if (onSaved) return onSaved(saved);
        viewRecord("contacts",id);
      } catch (error) {
        if (!activeEditor()) return;
        $("contactFields").disabled = saveContact.disabled = $("cancelContact").disabled = false;
        contactError.textContent = error.message;
        contactError.scrollIntoView({block:"nearest"});
        (validKey(id) ? contactName : contactKey).focus({preventScroll:true});
      }
    };
    options();
    contactEditor.showModal();
    (source ? contactName : contactKey).focus();
    if (nearbyFrame) fetchDraft();
  }

  function age(time) {
    if (!time) return T`No advert`;
    const seconds = now() - time;
    if (seconds < -60) return T`Clock ahead`;
    if (seconds < 60) return T`Just now`;
    if (seconds < 3600) return T`${Math.floor(seconds / 60)}m ago`;
    if (seconds < 86400) return T`${Math.floor(seconds / 3600)}h ago`;
    return T`${Math.floor(seconds / 86400)}d ago`;
  }

  function permissions(contact, box) {
    const {key, flags} = contact;
    const name = contactNameOf(contact);
    const choices = container("permissions");
    let bits = permissionDrafts.get(key) ?? (flags & 14);
    const description = element("small","");
    description.setAttribute("role","status");
    const names = [T`Base`,T`Location`,T`Environment`];
    names.forEach((title,i) => {
      const mode = (self.telemetry >> (2*i)) & 3;
      const label = checkbox("permit-" + i, title);
      const input = label.control;
      input.checked = !!(bits & (2 << i));
      input.onchange = () => {
        bits ^= 2 << i;
        if (bits === (flags & 14)) permissionDrafts.delete(key);
        else permissionDrafts.set(key,bits);
        update();
      };
      label.append(element("small",[T`Device denies all`,T`Per contact`,T`Device allows all`,T`Device denies all`][mode]));
      choices.append(label);
    });
    const save = control("savePermissions",T`Save permissions`,name,async () => {
      const submitted = bits;
      const saved = await updateFlags(key,14,submitted);
      if (permissionDrafts.get(key) === submitted) permissionDrafts.delete(key);
      renderContacts();
      notice(T`Permissions saved for ${contactNameOf(saved)}. ${effective(saved.flags)}`);
      focusControl("permit-0","contactSearch");
    },"primary");
    const discard = control("discardPermissions",T`Discard`,name,() => {
      permissionDrafts.delete(key);
      renderContacts();
      focusControl("permit-0","contactSearch");
    });
    const settings = control("telemetrySettings",T`Telemetry settings`,name,() => {
      show("device");
      $("jump").value = "other";
      $("jump").onchange();
    },"link");
    const actions = container("actions",save,discard,settings);
    function effective(value) {
      const allowed = Companion.telemetryAccess(self.telemetry,value);
      return allowed[0] ? T`Effective access · ${names.filter((_,i) => allowed[i]).join(", ")}.` :
        T`No telemetry replies. Base access is required.`;
    }
    function update() {
      const dirty = permissionDrafts.has(key);
      save.disabled = discard.disabled = !dirty;
      description.textContent = effective(flags) + (dirty ? T` After saving · ${effective(bits)}` : "");
    }
    update();
    box.append(element("h3",T`Telemetry permissions`), description, choices, actions);
  }

  function contactDetails(contact, saved) {
    const {key} = contact, name = contactNameOf(contact), id = "contact-" + key;
    const header = recordHeader("contacts", name, types[contact.type] || types[0], badge(contact.type), id + "-open");
    const box = container("recordContent", header);
    const actions = container("actions");
    if (saved) {
      header.lastChild.append(starButton(contact,"record"));
      if (contact.type !== 2) actions.append(control("contactChat",T`Chat`,name,() =>
        directoryChat("contacts",prefix(contact),"contactChat"),"primary"));
      if (managed(contact)) actions.append(control("manageContact",T`Manage`,name,() =>
        directoryChat("contacts",prefix(contact),"manageContact",true),contact.type === 2 ? "primary" : ""));
      const edit = control("editContact",T`Edit contact`,name,() => editContact(contact));
      edit.setAttribute("aria-haspopup","dialog");
      actions.append(edit);
    } else actions.append(control("addHeard",T`Add contact`,name,() => addHeard(contact),"primary"));
    if (types[contact.type] && contact.type) actions.append(shareButton("shareContact",name,contactLink({...contact,name}),
      T`Whoever opens this link or scans the code can add this contact.`));
    box.append(actions,element("h3",T`Identity`),element("small",T`Public key`),element("code",key));
    if (contact.lat || contact.lon) box.append(element("small", T`Position · ${contact.lat}, ${contact.lon}${fromHere(contact)}`));
    if (hasPosition(contact)) box.append(container("actions", control("showOnMap",T`Show on map`,name,() => openMap(key)), mapAnchor(contact)));
    box.append(element("small",T`Last advert · ${contact.advert ? stamp(contact.advert) : T`Unknown`}`));
    if (!saved) return box;

    const result = element("small",advertRoutes.get(key) || "");
    result.setAttribute("role","status");
    const routing = container("actions");
    const reset = control("clearPath",T`Reset path`,name,async () => {
      if (!await confirmAction(T`Clear the saved route to ${name}? The radio will flood messages until it learns a new route.`, T`Reset path`)) return;
      await request(cmd.reset(key));
      await link.refreshContact(key);
      notice(T`Path reset for ${name}. The next message will use flood routing.`);
      focusControl("advertPath","contactSearch");
    });
    reset.disabled = !storedPath(contact);
    for (const [id, label, search] of [["setPath",T`Set path`], ["searchPath",T`Find path`,true]]) {
      const button = control(id,label,name,() => editPath(contacts.get(key),search));
      button.setAttribute("aria-haspopup","dialog");
      routing.append(button);
    }
    if (contact.type === 2) {
      const trace = control("traceContact",T`Trace`,name,() => {
        const latest = contacts.get(key), path = storedPath(latest);
        tracer.open({key,name},path,1 + (path?.length ? latest.path >> 6 : device.pathMode || 0));
      });
      const ping = control("pingContact",T`Ping`,name,() => tracer.ping({key,name}));
      trace.setAttribute("aria-haspopup","dialog");
      ping.setAttribute("aria-haspopup","dialog");
      routing.append(trace,...(hearsUs(contact) ? [ping] : []));
    }
    routing.append(control("advertPath",T`Last advert path`,name,async () => {
      let text;
      try {
        const data = await request(cmd.advertPath(key), 22);
        text = T`Last advert path · ${routeNames(data.hashes)} · ${stamp(data.time)}`;
      } catch (error) {
        if (error.radio !== 2) throw error;
        text = T`Last advert path · Unknown`;
      }
      advertRoutes.set(key,text);
      result.textContent = text;
    }),reset);
    box.append(element("h3",T`Routing`),element("small",outPath(contact)),routing,result);
    if (device.version >= 5) permissions(contact,box);

    const maintenance = container("actions maintenance");
    maintenance.append(control("broadcastContact",T`Broadcast contact nearby`,name,async () => {
      if (!await confirmAction(T`Broadcast ${name}’s advert? Anyone in direct radio range can receive it, including any position in the advert.`, T`Broadcast`)) return;
      await request(cmd.share(key));
      notice(T`Broadcast ${name} to nearby nodes.`);
    }),control("removeContact",T`Remove contact`,name,async () => {
      // Removing a reserved slot shifts another contact out of the radio's iterator.
      if (link.promoted.has(key)) throw Error(T`This contact is still in a temporary slot. Use Reboot in Settings before removing it.`);
      if (!await confirmAction(T`Remove ${name} from this radio? Messages stay in this browser.`, T`Remove`)) return;
      await request(cmd.remove(key));
      link.admin.forget(key);
      contacts.delete(key);
      permissionDrafts.delete(key);
      advertRoutes.delete(key);
      await archive.labelThread(prefix(contact),name + " (removed)");
      $("contacts").classList.remove("showing");
      renderLists();
      notice(T`${name} removed from contacts.`);
      focusControl("contact-" + selection.contacts + "-open","contactSearch");
    },"link danger"));
    box.append(maintenance);
    return box;
  }

  async function addHeard(contact) {
    const saved = await changeContact(contact.key, latest => latest ? null : cmd.add(contact));
    notice(T`${contactNameOf(saved)} added to contacts.`);
    viewRecord("contacts",saved.key);
  }

  function renderContacts() {
    const focused = document.activeElement;
    const filter = $("type").value, query = contactSearch.value.trim().toLowerCase();
    $("clearContact").hidden = !contactSearch.value;
    const matches = c => (!filter || (filter === "fav" ? contacts.has(c.key) && favorite(c) : Number(filter) === c.type)) &&
      (!query || c.name?.toLowerCase().includes(query) || c.key.startsWith(query));
    // Hold the current order until the user leaves the directory or changes filters.
    const order = new Map(contactOrder.map((key,i) => [key,i]));
    const by = $("order").value;
    // The time is the node's own. One that is ahead would stay on top forever.
    const time = c => c.advert > now() + 60 ? 0 : c.advert || 0;
    const away = c => hasPosition(self) && hasPosition(c) ? kilometers(self,c) : 1e9;
    const sort = list => list.sort((a,b) =>
      (order.get(a.key) ?? 1e9) - (order.get(b.key) ?? 1e9) || byFavorite(a,b) ||
      (by === "heard" ? time(b) - time(a) : by === "near" ? away(a) - away(b) : 0) || byName(a,b));
    const all = sort([...contacts.values()]), found = sort([...discovered.values()]);
    contactOrder = [...all,...found].map(c => c.key);
    const saved = all.filter(matches), heard = found.filter(matches);
    const count = saved.length + heard.length;
    const filtered = filter || query;
    $("resultCount").textContent = filtered ? countLabel(count, "result") : countLabel(saved.length, "saved contact");
    $("heardHeading").hidden = !heard.length;
    $("heardHeading").textContent = T`Newly heard · ${heard.length}`;
    $("noContacts").hidden = !!(filtered ? count : saved.length + heard.length);
    $("noContacts").firstElementChild.textContent = query ? T`No matches. Try a shorter name or key prefix.` :
      filter === "fav" ? T`Star a saved contact to see it here.` :
      T`No contacts yet. Add a public key${device.version >= 8 ? T` or discover nearby devices.` : T` or wait for an advert.`}`;
    $("showAll").hidden = !filtered;

    let selected = contacts.get(selection.contacts) || discovered.get(selection.contacts);
    if (!selected || (!matches(selected) && !$("contacts").classList.contains("showing"))) {
      selected = saved[0] || heard[0];
      selection.contacts = selected?.key;
      if (!selected) $("contacts").classList.remove("showing");
      $("contactInfo").scrollTop = 0;
    }
    for (const [list, rows] of [[$("people"),saved],[$("heard"),heard]]) {
      list.replaceChildren();
      for (const contact of rows) {
        const key = contact.key, id = "contact-" + key, name = contactNameOf(contact);
        const ageText = age(contact.advert);
        const label = name + " · " + (types[contact.type] || types[0]) + " · " + prefix(contact);
        const row = entry(id,label,badge(contact.type),name,
          route(contact) + (by === "near" ? fromHere(contact) || T` · No distance` : " · " + ageText),
          {label:T`Contact info`,fn:() => viewRecord("contacts",key)}, key === selection.contacts);
        if (contact.advert) row.querySelector("small").title = T`Last advert · ${stamp(contact.advert)}`;
        const manage = contact.type === 2;
        if (contacts.has(key)) {
          row.append(starButton(contact,"list"));
          row.append(control(id + "-chat",manage ? T`Manage` : T`Chat`,label,
            () => directoryChat("contacts",prefix(contact),id + "-chat",manage),"link"));
        } else row.append(control(id + "-add",T`Add contact`,label,() => addHeard(contact),"link"));
        list.append(row);
      }
    }
    const info = $("contactInfo");
    info.replaceChildren(selected ? contactDetails(selected,contacts.has(selection.contacts)) :
      emptyRecord("contact",T`Select a name to see routes and permissions.`));
    if (focused.id && !focused.isConnected) focusControl(focused.id,"contactSearch");
    if (!$("map").hidden) updateMap();
    updateContactRail();
  }
  // By name: the favorites, the letters of the other contacts, and those of what is only heard.
  const updateContactRail = createRail($("contactRail"),$("contacts").firstElementChild,{letters:true, items:() => {
    if ($("order").value !== "name") return [];
    return [...$("people").children,...$("heard").children].map(row => {
      const heard = row.parentElement.id === "heard", letter = firstLetter(row.querySelector("strong").textContent);
      const star = !heard && row.querySelector('.favorite[aria-pressed="true"]');
      const part = star ? ["*","★ " + T`Favorites`] : heard ? ["heard " + letter,letter + " · " + T`Not saved`] : [letter,letter];
      return {row, levels:[part,heard ? ["heard","+ " + T`Not saved`] : part]};
    });
  }});

  const fromHere = contact => hasPosition(self) && hasPosition(contact) ? " · " + distanceFrom(self,contact) : "";
  function mapAnchor(contact) {
    const link = element("a","OpenStreetMap");
    link.href = mapLink(contact);
    link.target = "_blank";
    link.rel = "noopener noreferrer";
    link.title = T`Opens openstreetmap.org, which then sees this position`;
    return link;
  }
  const located = () => [...contacts.values(),...discovered.values()];
  // The position from a message, while the map shows it. The page that the map was opened from.
  let mapPlace, mapFrom;
  const hiddenTypes = new Set();
  const heardBy = () => {
    const key = $("mapSource").value, report = key && link?.admin?.neighbors().get(key);
    return report ? {...report, key, node:contacts.get(key)} : undefined;
  };
  const mapDot = c => ({key:c.key, name:contactNameOf(c), type:c.type, lat:c.lat, lon:c.lon, saved:contacts.has(c.key), first:favorite(c)});
  // A neighbor is known here by the start of its key.
  const neighborOf = row => located().find(c => c.key.startsWith(row.prefix)) || (self.key.startsWith(row.prefix) ? self : undefined);
  const map = createMap($("mapView"), $("mapTiles"), () => {
    const heard = heardBy();
    let points = located().filter(hasPosition).map(mapDot);
    if (hasPosition(self)) points.push({key:self.key, name:self.name, lat:self.lat, lon:self.lon, own:true});
    if (heard) {
      const center = points.find(point => point.key === heard.key), rows = new Map(heard.rows.map(row => [neighborOf(row)?.key, row]));
      points = points.filter(point => point === center || point.own || rows.has(point.key));
      for (const point of points) {
        const row = rows.get(point.key);
        if (row && center && point !== center) Object.assign(point, {to:center, snr:row.snr, note:` ${row.snr} dB`});
      }
      if (center) center.center = true;
    } else points = points.filter(point => point.own || !hiddenTypes.has(point.saved ? point.type : "new"));
    if (mapPlace) points.push(mapPlace);
    return points;
  }, key => {
    const contact = contacts.get(key) || discovered.get(key), box = $("mapInfo"), heard = heardBy();
    const row = heard?.rows.find(one => neighborOf(one)?.key === key);
    const signal = row && [T`Heard by ${contactNameOf(heard.node)}: ${row.snr} dB`, age(heard.time - row.age),
      hasPosition(heard.node) && distanceFrom(heard.node, contact || self)].filter(Boolean).join(" · ");
    const about = (name, text, ...actions) => {
      const close = element("button", "", "plain close");
      close.append(icon("close"));
      close.title = T`Close`;
      close.setAttribute("aria-label", close.title);
      close.onclick = () => map.select();
      box.append(container("bar", element("strong", name, "grow"), close), element("small", text));
      if (signal) box.append(element("small", signal));
      box.append(container("actions", ...actions));
    };
    box.replaceChildren();
    if (key === self.key) about(self.name, T`This radio`, mapAnchor(self));
    if (mapPlace && key === mapPlace.key) about(mapPlace.name, T`From a message` + fromHere(mapPlace), mapAnchor(mapPlace));
    if (contact) about(contactNameOf(contact), (types[contact.type] || types[0]) + fromHere(contact) + " · " + age(contact.advert),
      control("mapContact",T`Contact info`,contactNameOf(contact),() => viewRecord("contacts",key)),
      ...(contacts.has(key) ? [control("mapChat",managed(contact) ? T`Manage` : T`Chat`,contactNameOf(contact),() =>
        directoryChat("contacts",prefix(contact),"mapChat",managed(contact)))] : []), mapAnchor(contact));
    return box;
  }, arrived => $("mapNote").textContent = arrived ? mapPrivacy : T`No background. This device needs internet for it.`);
  const mapPrivacy = T`The map server sees your internet address, this page’s address and the area you view.`;
  const background = $("mapBackground");
  background.onchange = () => {
    $("mapNote").textContent = mapPrivacy;
    $("mapCredit").hidden = !background.checked;
    $("mapBox").classList.toggle("backed",background.checked);
    map.background(background.checked);
    try { localStorage.setItem("mapBackground",background.checked ? "on" : "off"); } catch {}
  };
  try { background.checked = localStorage.getItem("mapBackground") === "on"; } catch {}
  // The nodes that told their neighbors, as far as they are still contacts.
  function mapSources() {
    const pick = $("mapSource"), before = pick.value, nodes = [...link?.admin?.neighbors().keys() || []].filter(key => contacts.has(key));
    pick.replaceChildren(new Option(T`All contacts`,""),...nodes.map(key => new Option(T`Neighbors of ${contactNameOf(contacts.get(key))}`,key)));
    pick.value = nodes.includes(before) ? before : "";
  }
  function updateMap() {
    mapSources();
    const heard = heardBy();
    $("mapTypes").hidden = !!heard;
    if (heard) {
      const known = heard.rows.filter(row => {
        const node = neighborOf(row);
        return node && hasPosition(node);
      }).length;
      $("mapCount").textContent = T`${known} of ${heard.rows.length} neighbors on the map. The others are not known here or have no position.` +
        (hasPosition(heard.node) ? "" : " " + T`${contactNameOf(heard.node)} has no position itself, so there are no lines.`) +
        (heard.rows.length < heard.total ? " " + T`Load more in Manage to see all ${heard.total}.` : "") + " " + T`Updated ${stamp(heard.time)}`;
    } else {
      const all = located(), shown = all.filter(hasPosition).length;
      $("mapCount").textContent = T`${countLabel(shown,"contact")} on the map · ${all.length - shown} without a position${hasPosition(self) ? "" : T`. Set the position of this radio in Settings to see distances.`}`;
    }
    map.redraw();
  }
  let mapFitted;
  function showMap() {
    updateMap();
    if (!mapFitted) map.fit();
    mapFitted = true;
    background.onchange();
  }
  // From the menu the map stays as it was, without what another page put on it.
  function leaveMap() {
    mapFrom = undefined;
    $("mapBack").hidden = true;
    if (mapPlace) {
      mapPlace = undefined;
      map.select();
    }
  }
  function openMap(key, place, source = "") {
    mapFrom = main.querySelector("nav [aria-current]")?.dataset.view;
    mapPlace = place;
    show("map");
    $("mapBack").hidden = false;
    $("mapSource").value = source;
    updateMap();
    map.fit(!!source);
    map.select(key,!source);
    $("mapView").focus();
  }
  function showNeighbors(key) {
    openMap(undefined,undefined,key);
  }
  $("mapBack").onclick = () => {
    const page = mapFrom;
    leaveMap();
    show(page);
  };
  $("mapSource").onchange = () => {
    updateMap();
    map.select();
    map.fit(!!$("mapSource").value);
  };
  for (const [type,name] of [...types.entries()].slice(1).concat([["new",T`Not saved`]])) {
    const button = element("button",name,type === "new" ? "heard" : "role-" + type);
    button.setAttribute("aria-pressed","true");
    button.onclick = () => {
      if (!hiddenTypes.delete(type)) hiddenTypes.add(type);
      button.setAttribute("aria-pressed",!hiddenTypes.has(type));
      map.redraw();
    };
    $("mapTypes").append(button);
  }
  $("mapIn").onclick = () => map.zoom(1.6);
  $("mapOut").onclick = () => map.zoom(1 / 1.6);
  $("mapAll").onclick = () => map.fit(true);

  function filterContacts() {
    contactOrder = [];
    $("contacts").classList.remove("showing");
    $("contacts").firstElementChild.savedTop = $("contacts").firstElementChild.scrollTop = 0;
    renderContacts();
  }
  $("type").onchange = filterContacts;
  try { $("order").value = localStorage.getItem("contactOrder") || "heard"; } catch {}
  $("order").onchange = () => {
    filterContacts();
    try { localStorage.setItem("contactOrder",$("order").value); } catch {}
  };
  bindSearch(contactSearch, $("clearContact"), filterContacts);
  $("showAll").onclick = () => {
    $("type").value = "";
    $("clearContact").onclick();
  };

  const nearby = $("nearby"), scanStatus = $("scanStatus");
  const scanButtons = [...$("discoverTypes").children];
  const scanDuration = 5000;
  let scan, lastScan;

  function endScan() {
    clearTimeout(scan?.timer);
    scan = null;
    for (const button of scanButtons) button.disabled = false;
  }
  $("discover").onclick = () => {
    $("found").replaceChildren();
    for (const result of lastScan?.results.values() || []) nearbyRow(result);
    nearby.showModal();
  };
  $("rescan").onclick = () => lastScan?.button.click();
  for (const button of scanButtons) button.onclick = async () => {
    if (scan) return;
    const tag = crypto.getRandomValues(new Uint32Array(1))[0];
    const mask = Number(button.dataset.mask);
    const current = scan = lastScan = {tag, mask, button, time:stamp(now()), until:0, results:new Map()};
    $("rescan").hidden = $("signalHelp").hidden = true;
    $("found").replaceChildren();
    $("closeNearby").focus({preventScroll:true});
    for (const option of scanButtons) option.disabled = true;
    scanStatus.className = "";
    scanStatus.textContent = T`Sending request…`;
    try {
      await request(cmd.discover(mask,tag));
      if (scan !== current) return;
      scanStatus.textContent = T`Listening for nearby ${mask === 20 ? T`nodes` : T.lower(button.textContent)}…`;
      current.until = performance.now() + scanDuration;
      current.timer = setTimeout(() => {
        const count = current.results.size;
        scanStatus.textContent = current.time + " · " + (count ? T`${countLabel(count, "node")} replied.` :
          T`No replies. Try again closer to the node.`);
        $("rescan").hidden = false;
        endScan();
      },scanDuration);
    } catch (error) {
      if (scan !== current) return;
      endScan();
      scanStatus.className = "error";
      scanStatus.textContent = error.message;
    }
  };

  function saveNearby(frame) {
    const {key,type} = frame;
    return changeContact(key, latest => {
      // An advert may have added this contact since the response arrived.
      if (latest) return;
      const advert = discovered.get(key);
      const name = types[type] + " " + key.slice(0,8);
      return advert ? cmd.add(advert) : cmd.addNearby(frame,name);
    });
  }

  function nearbyRow(result) {
    const {frame,time} = result;
    const {key,type} = frame;
    const row = container("nearbyRow"), info = container("grow");
    const name = element("strong",key.slice(0,16),"mono"), action = element("button",T`Add contact`);
    const identity = element("small",types[type] + " · " + time);
    const signal = element("small","","signal"), status = element("small","","added"), error = element("small","","error");
    status.setAttribute("role","status");
    error.setAttribute("role","alert");
    info.append(name,identity,signal,status,error);
    const buttons = container("buttons",action);
    row.append(badge(type),info,buttons);
    $("signalHelp").hidden = false;
    $("found").append(row);

    function showContact(contact, added = false) {
      if (added) result.added = true;
      name.className = "";
      name.textContent = contactNameOf(contact);
      identity.textContent = (types[contact.type] || types[type]) + " · " + key.slice(0,8);
      status.textContent = result.added ? T`Added to contacts` : T`In contacts`;
      action.textContent = T`View contact`;
      action.setAttribute("aria-label",T`View contact · ${name.textContent}`);
      action.onclick = () => {
        nearby.close();
        viewRecord("contacts",contact.key);
      };
    }
    const matches = [...contacts.values()].filter(c => c.key.startsWith(key));
    if (type === 2 && key.length === 64 && (device.version >= 13 || contacts.has(key))) {
      const fetch = element("button",T`Fetch name`);
      fetch.setAttribute("aria-haspopup","dialog");
      fetch.setAttribute("aria-label",T`Fetch name for ${key.slice(0,16)}`);
      fetch.onclick = () => editContact(contacts.get(key),frame, contact => {
        showContact(contact,!matches.length);
        action.focus();
      });
      buttons.append(fetch);
    }
    if (matches.length === 1) showContact(matches[0]);
    else if (key.length !== 64) {
      buttons.remove();
      status.className = "";
      status.textContent = T`Prefix only. A full key is needed to add this device. Wait for an advert or rescan.`;
    } else {
      action.setAttribute("aria-label",T`Add contact ${name.textContent}`);
      action.onclick = async () => {
        action.disabled = true;
        error.textContent = "";
        try {
          showContact(await saveNearby(frame),true);
        } catch (err) {
          error.textContent = err.message;
        } finally {
          action.disabled = false;
          if (document.activeElement === document.body || document.activeElement === nearby) action.focus();
        }
      };
    }
    result.signal = signal;
    showSignal(result);
  }

  function showSignal({signal,frame}) {
    signal.textContent = T`Your radio · ${frame.snrIn} dB\nTheir radio · ${frame.snrOut} dB`;
  }

  function receiveNearby(frame) {
    const {tag,key,type,path} = frame;
    if (!scan || tag !== scan.tag || performance.now() >= scan.until ||
        ![2,4].includes(type) || !(scan.mask & (1 << type)) || (path & 63) ||
        self.key.startsWith(key) || /^0+$/.test(key)) return;
    const previous = scan.results.get(key);
    if (previous) {
      previous.frame = frame;
      showSignal(previous);
    } else {
      const result = {frame,time:timeOnly(now())};
      scan.results.set(key,result);
      nearbyRow(result);
    }
  }

  const channelEditor = $("channelEditor"), channelName = $("channelName"), secret = $("secret");
  const freeSlot = () => slots.find(slot => !channelUsed(slot));
  const slotName = slot => slot.name || T`Unnamed channel`;
  const slotLabel = slot => T`${T(Companion.channelAccess(slot))} · Slot ${slot.index}`;
  const slotIdentity = slot => slotName(slot) + " · " + slotLabel(slot);
  const sameName = (name,except) => slots.find(s => channelUsed(s) && s.index !== except &&
    s.name.toLowerCase() === name.toLowerCase());

  function channelBadge(slot) {
    const access = slot && Companion.channelAccess(slot);
    const mark = element("span","","badge " + (access === "Shared key" ? "role-4" : access === "Public" ? "role-3" : "role-channel"));
    mark.append(icon(!slot ? "archive" : access === "Public" ? "globe" : access === "Hashtag" ? "hash" : "key"));
    return mark;
  }

  function renderChannels() {
    const free = freeSlot(), used = slots.filter(channelUsed);
    const archived = [...archive.chats].filter(([,thread]) => thread.archived).reverse();
    const focused = document.activeElement;
    $("capacity").textContent = T`${used.length} of ${slots.length} slots used${free ? "" : T`. Remove a channel to free a slot.`}`;
    $("newChannel").disabled = $("restorePublic").disabled = !free;
    $("restorePublic").hidden = used.some(slot => slot.secret === Companion.publicChannelKey);
    $("archivedHeading").hidden = !archived.length;
    if (!used.some(s => s.index === selection.channels) && !archived.some(([id]) => id === selection.channels)) {
      selection.channels = used[0]?.index ?? archived[0]?.[0];
      if (selection.channels == null) $("channels").classList.remove("showing");
    }
    $("groups").replaceChildren();
    $("archived").replaceChildren();
    for (const slot of used) {
      const name = slotIdentity(slot), index = slot.index, id = "channel-" + index;
      const row = entry(id,name,channelBadge(slot),slotName(slot),slotLabel(slot),
        {label:T`Open chat`,fn:() => directoryChat("channels",index,id + "-open")}, index === selection.channels);
      row.append(control(id + "-details",T`Details`,name,() => viewRecord("channels",index),"link"));
      $("groups").append(row);
    }
    for (const [id,thread] of archived) {
      const count = thread.messages.length;
      const description = countLabel(count, "message") + (thread.draft ? T` · Draft` : "");
      const row = entry(id,thread.label,channelBadge(),thread.label,description,
        {label:T`View archive`,fn:() => viewRecord("channels",id)}, id === selection.channels);
      $("archived").append(row);
    }
    const info = $("channelInfo");
    if (typeof selection.channels === "number") info.replaceChildren(channelDetails(slots[selection.channels]));
    else if (selection.channels) info.replaceChildren(archivedDetails(selection.channels));
    else info.replaceChildren(emptyRecord("channel",T`Join by hashtag or use a shared key.`));
    if (focused.id && !focused.isConnected) focusControl(focused.id,"newChannel");
  }

  function archivedDetails(id) {
    const thread = archive.chats.get(id);
    const box = container("recordContent",
      recordHeader("channels",thread.label,T`Archived · Read only`,channelBadge(),id + "-open"));
    if (thread.draft) box.append(element("h3",T`Unsent draft · This tab only`),element("p",thread.draft));
    box.append(element("h3",T`Messages`));
    const entries = element("ol","","transcript");
    for (const m of thread.messages) {
      if (isBlocked(m)) continue;
      const item = element("li","");
      item.dataset.seq = m.seq;
      const small = m.mine ? T`You · ${stamp(m.time)} · ${T(m.status)}` : stamp(m.time);
      item.append(element("small",small),element("p",m.body));
      entries.append(item);
    }
    box.append(entries.childElementCount ? entries : element("small",T`No messages.`));
    return box;
  }

  function channelDetails(slot) {
    const access = Companion.channelAccess(slot), name = slotIdentity(slot);
    const header = recordHeader("channels",slotName(slot),slotLabel(slot),channelBadge(slot),"channel-" + slot.index + "-details");
    const actions = container("actions",
      control("channelChat",T`Open chat`,name,() => directoryChat("channels",slot.index,"channelChat"),"primary"),
      control("editChannel",T`Edit channel`,name,() => edit(slot)));
    const box = container("recordContent", header, actions, element("h3",T`Access`));
    const description = access === "Public" ? T`This is the default Public channel. Anyone can join.` :
      access === "Hashtag" ? T`Anyone who knows this exact hashtag can join. Changing the hashtag changes the key.` :
      T`This channel uses a shared key. The name alone won’t let someone join.`;
    box.append(element("p",description));
    const collision = sameName(slot.name,slot.index);
    if (collision) box.append(element("p",T`Also named ${slot.name} · ${slotLabel(collision)}. Check the slot before sending.`,"warning"));
    const share = container("actions"), {region} = options.get(slot.tag);
    if (access === "Hashtag") share.append(control("copyHashtag",T`Copy hashtag`,name,() => shareChannel(slot,true)));
    share.append(shareButton("shareChannel",slotName(slot),channelLink({...slot,name:slotName(slot)},region),
      T`Anyone with this link can read the channel.` + (region ? " " + T`It also holds the region of this chat: ${region}.` : "")));
    if (access !== "Public") share.append(control("shareKey",T`Share key`,name,() => shareChannel(slot,false)));
    box.append(share);
    box.append(container("actions maintenance",
      control("removeGroup",T`Remove channel`,name,() => removeChannel(slot),"link danger")));
    return box;
  }

  // A link and its QR code.
  function shareButton(id, name, link, note) {
    const button = control(id,T`Share link`,name,() => links.share(name,link,note));
    button.prepend(icon("qr"));
    button.setAttribute("aria-haspopup","dialog");
    return button;
  }

  // What a link would add to this radio, or what the radio has already.
  function checkLink(link) {
    const contact = contacts.get(link.key), {kind, name, secret, region} = link;
    if (kind === "contact") {
      const {key, type} = link;
      const rows = [[types[type],name],[T`Public key`,key]];
      if (key === self.key) throw Error(T`This link is to this radio itself.`);
      if (contact) return {rows, note:T`You have this contact: ${contactNameOf(contact)}.`, label:T`View contact`,
        go:() => () => viewRecord("contacts",key)};
      if ([...contacts.values()].some(c => prefix(c) === key.slice(0,12))) {
        throw Error(T`Another contact shares this key prefix. The radio can’t address them separately.`);
      }
      if (device.maxContacts && contacts.size >= device.maxContacts) throw Error(T`Contact storage full. Remove a contact to make space.`);
      return {rows, label:T`Add contact`, async go() {
        const saved = await changeContact(key,latest => latest ? null :
          cmd.contact(discovered.get(key) || {key}, {name, type, favorite:false}));
        return () => {
          notice(T`${contactNameOf(saved)} added to contacts.`);
          viewRecord("contacts",key);
        };
      }};
    }
    const rows = [[T`Channel`,name],[T`Channel key`,secret],...(region ? [[T`Region`,region]] : [])];
    const known = slots.find(slot => channelUsed(slot) && slot.secret === secret);
    if (known) return {rows, note:T`Already joined · ${slotIdentity(known)}.`, label:T`Open chat`,
      go:() => () => openChat(known.index)};
    if (!freeSlot()) throw Error(T`All slots are full. Remove a channel first.`);
    const collision = sameName(name);
    const notes = [region && T`The region goes into the settings of this chat, in this browser.`,
      collision && T`Another channel has this name · ${slotLabel(collision)}. Use the slot to tell them apart.`];
    return {rows, note:notes.filter(Boolean).join(" "), label:T`Add channel`, async go() {
      const slot = await addChannel(name,secret), {tag} = slots[slot];
      const kept = !region || options.set(tag,{...options.get(tag),region});
      if (region) regions.add(region);
      return () => {
        renderLists();
        viewRecord("channels",slot);
        notice(T`${name}${T` joined`} in slot ${slot}.` + (kept ? "" : " " + T`Browser storage unavailable.`),!kept);
      };
    }};
  }
  // Resolves with the slot that it got.
  async function addChannel(name, secret) {
    const slot = freeSlot();
    if (!slot) throw Error(T`All slots are full. Remove a channel first.`);
    await changeChannel(slot,cmd.setChannel(slot.index,name,secret),true,secret);
    return slot.index;
  }
  const links = setupShare({$, readings, check:checkLink});
  $("pasteContact").onclick = $("pasteChannel").onclick = links.paste;
  $("shareSelf").onclick = () => links.share(self.name,contactLink(self),T`Whoever opens this link or scans the code can add this radio as a contact.`);

  async function shareChannel(slot, hashtag) {
    const dialog = $("sharing"), field = $("shareValue"), copy = $("copyValue");
    const value = hashtag ? slot.name : slot.secret;
    const origin = hashtag ? "copyHashtag" : "shareKey";
    field.hidden = true;
    field.value = "";
    field.setAttribute("aria-label",hashtag ? T`Hashtag` : T`Channel key`);
    $("sharingTitle").textContent = (hashtag ? T`Copy hashtag` : T`Share key`) + " · " + slotIdentity(slot);
    $("shareHelp").textContent = T`Anyone with this key can read and send messages on this channel. Copy it only to share privately with someone you trust.`;
    $("closeSharing").textContent = T`Cancel`;
    const current = link;
    dialog.onclose = () => {
      field.value = "";
      copy.onclick = null;
      focusControl(origin,"newChannel");
    };
    copy.hidden = hashtag;
    copy.onclick = async () => {
      try {
        // Clipboard API is unavailable on most HTTP radio origins.
        if (navigator.clipboard) await navigator.clipboard.writeText(value);
        else {
          if (!dialog.open) dialog.showModal();
          field.hidden = false;
          field.value = value;
          field.select();
          if (!document.execCommand("copy")) throw Error();
        }
        if (link !== current || (!hashtag && !dialog.open)) return;
        if (dialog.open) dialog.close();
        notice(T`${hashtag ? T`Hashtag` : T`Key`} copied for ${slotName(slot)}.`);
      } catch {
        if (link !== current || (!hashtag && !dialog.open)) return;
        $("shareHelp").textContent = T`Automatic copy is unavailable. Copy the selected text manually.`;
        $("closeSharing").textContent = T`Done`;
        copy.hidden = true;
        if (!dialog.open) dialog.showModal();
        field.value = value;
        field.hidden = false;
        field.focus();
        field.select();
      }
    };
    if (hashtag) await copy.onclick();
    else dialog.showModal();
  }

  async function removeChannel(slot) {
    const dialog = $("removeChannel"), keep = $("keepThread");
    $("removeTitle").textContent = T`Remove ${slotIdentity(slot)}?`;
    keep.checked = true;
    keep.onchange = () => {
      $("removeHint").textContent = keep.checked ?
        T`The slot will be freed. Messages stay in Archived threads on this browser. The draft stays in this tab.` :
        T`This permanently deletes the messages and draft for this slot from this browser.`;
    };
    keep.onchange();
    dialog.returnValue = "";
    await new Promise(resolve => {
      dialog.onclose = resolve;
      dialog.showModal();
    });
    if (dialog.returnValue !== "remove") {
      $("removeGroup").disabled = false;
      return focusControl("removeGroup","newChannel");
    }
    await changeChannel(slot,cmd.clearChannel(slot.index),keep.checked);
    $("channels").classList.remove("showing");
    renderLists();
    notice(T`${slotName(slot)} removed from slot ${slot.index}.`);
    focusControl("channel-" + selection.channels + "-details","newChannel");
  }

  // Detach the old identity before the slot can receive new messages.
  function retireChannel(index, keep) {
    for (const message of link.watching) {
      if (message.id === index) link.watching.delete(message);
    }
    if (active === index) {
      active = undefined;
      $("body").value = "";
      chatOrigin = undefined;
    }
    const old = slots[index];
    const label = old ? slotIdentity(old) : T`Previous channel · Slot ${index}`;
    return keep ? archive.archiveChannel(index,label) : archive.forget(index);
  }

  async function readSlot(index) {
    const slot = await request(cmd.channel(index), 18);
    if (slot.index !== index) throw Error(T`The radio returned a different slot. Reconnect and check your channels.`);
    return slot;
  }

  const changedText = (index, renamed) =>
    renamed ? T`Another app renamed the channel in slot ${index}.` : T`Another app changed the channel in slot ${index}.`;
  const oldText = T` Your text is with the old channel, under Archived threads.`;
  // A text that is only in this thread: a draft, one being sent, or a message that may not have gone out.
  const holds = thread => !!thread && !!(thread.draft || thread.sending ||
    thread.messages.some(m => m.mine && ["Sending…","Send uncertain","Failed"].includes(m.status)));

  // The slots that this page is writing itself.
  const changing = new Set();

  // Other apps write the same slots, and the radio does not tell. Takes over what the radio has now, and returns
  // what to say about it if that was different.
  async function checkSlot(index) {
    // From before the read: another check can take over the change while this one waits.
    const old = slots[index], thread = archive.chats.get(index), typed = holds(thread);
    const slot = await readSlot(index);
    // A slot that was replaced during the read counts as changed, also when it now reads as before.
    if (!old || (slots[index] === old && old.name === slot.name && old.secret === slot.secret)) return;
    const renamed = old.secret === slot.secret && slots[index]?.secret === old.secret && !thread?.archived;
    // Also after the read: a message can go out during it.
    const change = {renamed, text:changedText(index,renamed), draft:!renamed && (typed || holds(thread)) ? oldText : ""};
    if (slots[index] !== old || changing.has(index)) return change;
    if (!renamed && (active === index || change.draft || archive.chats.get(index)?.unread)) notice(change.text + change.draft,true);
    const saved = !renamed && retireChannel(index,true);
    slots[index] = slot;
    renderLists();
    await saved;
    return change;
  }

  let checking;
  async function checkSlots() {
    const current = link;
    if (!current?.ready || checking === current) return;
    checking = current;
    try {
      for (let i = 0; i < slots.length && link === current; i++) await checkSlot(i);
    } catch (error) {
      if (link === current) notice(error.message,true);
    } finally {
      if (checking === current) checking = undefined;
    }
  }

  async function changeChannel(original, data, keep = true, expectedKey = "0".repeat(32)) {
    const index = original.index;
    const change = slots[index] === original && await checkSlot(index);
    if (change) throw Error(T`${change.text} Nothing was saved. Check it and try again.`);
    if (slots[index] !== original) throw Error(T`The channel has changed. Reopen it to try again.`);
    let slot, saved;
    changing.add(index);
    try {
      await request(data);
      slot = await readSlot(index);
      saved = original.secret !== slot.secret && retireChannel(index,keep);
      slots[index] = slot;
    } finally {
      changing.delete(index);
    }
    await saved;
    if (slot.secret !== expectedKey) {
      renderLists();
      throw Error(T`The radio did not apply the new key. Check the channel and try again.`);
    }
  }

  $("newChannel").onclick = () => edit();
  $("restorePublic").onclick = () => edit(null,true);

  function edit(original, restore = false) {
    const shared = original && Companion.channelAccess(original) !== "Hashtag";
    const origin = original ? "editChannel" : restore ? "restorePublic" : "newChannel";
    const save = $("saveChannel"), replace = $("replaceChannel");
    let byKey = !!shared;
    notice();
    $("slot").textContent = original ? T`Edit ${slotName(original)}` : restore ? T`Restore Public channel` : T`Join a channel`;
    channelName.value = restore ? "Public" : original?.name || "";
    channelName.readOnly = restore;
    secret.value = "";
    $("channelFields").disabled = false;
    $("byTag").parentElement.hidden = restore;
    $("newChannel").hidden = true;
    let committed = false;
    channelEditor.onclose = () => {
      $("newChannel").hidden = false;
      secret.value = "";
      $("editor").onsubmit = null;
      $("editor").oninput = replace.onclick = $("byTag").onclick = $("byKey").onclick = null;
      if (!committed) focusControl(origin,"newChannel");
    };

    function validate(submitting = false) {
      const raw = channelName.value.trim();
      const name = byKey || restore || raw.startsWith("#") || !raw ? raw : "#" + raw;
      const bytes = Companion.byteLength(name);
      let key = restore ? Companion.publicChannelKey : secret.value.trim().toLowerCase();
      let nameError = "", keyError = "";
      if (raw || submitting) {
        if (!raw || raw === "#" || raw.includes("\0")) nameError = T`Enter a channel name.`;
        else if (bytes > 31) nameError = T`Shorten the name to 31 UTF-8 bytes or fewer.`;
        else if (!byKey && !restore) {
          try { key = Companion.hashtag(name); }
          catch (error) { nameError = error.message; }
        }
      }
      if (byKey && !key && shared) key = original.secret;
      if (byKey && (key || submitting)) {
        if (!/^[0-9a-f]{32}$/.test(key)) keyError = T`Enter the 32 hex characters from the sender.`;
        else if (/^0+$/.test(key)) keyError = T`A channel secret cannot be all zeros.`;
      }
      $("byteCount").textContent = T`${bytes} of 31 UTF-8 bytes${name !== raw ? " · " + name : ""}`;
      $("nameError").textContent = nameError;
      $("keyError").textContent = keyError;
      channelName.setAttribute("aria-invalid",!!nameError);
      secret.setAttribute("aria-invalid",!!keyError);
      $("channelError").textContent = "";
      const duplicate = !nameError && !keyError && key && slots.find(s => s !== original && s.secret === key);
      const collision = sameName(name,original?.index);
      $("collision").textContent = duplicate ? T`Already joined · ${slotIdentity(duplicate)}.` :
        collision ? T`Another channel has this name · ${slotLabel(collision)}. Use the slot to tell them apart.` : "";
      const changed = original && !duplicate && !nameError && !keyError && raw && key && key !== original.secret;
      $("identityChange").textContent = changed ?
        T`A different key means a different channel. ${freeSlot() ? T`Add it in another slot to keep both. ` : T`All slots are full. `}Replace frees slot ${original.index} for ${name} and archives ${slotName(original)} here. Its draft stays in this tab.` : "";
      replace.hidden = !changed;
      save.disabled = !!changed && !freeSlot();
      save.textContent = duplicate ? T`Open existing channel` : changed ? T`Add as new channel` :
        original ? T`Save channel` : restore ? T`Restore Public` : T`Join channel`;
      return {name,key,duplicate,changed,invalid:nameError ? channelName : keyError ? secret : null};
    }

    function method(useKey) {
      byKey = useKey;
      $("byTag").setAttribute("aria-pressed",!byKey);
      $("byKey").setAttribute("aria-pressed",byKey);
      $("nameLabel").textContent = byKey || restore ? T`Channel name` : T`Hashtag`;
      $("methodHelp").textContent = restore ? T`Anyone can join this default channel. It will use slot ${freeSlot().index}.` :
        byKey ? T`Give the channel a name on this radio. A shared key determines who can join.` :
        T`Anyone who knows the hashtag can join. We’ll add # if you leave it out. Capitalization matters.`;
      $("keyField").hidden = !byKey;
      $("keyHelp").textContent = shared ? T`Leave blank to keep the current key.` : T`Ask a channel member for the key.`;
      channelName.placeholder = byKey ? T`Channel name` : "#ridge";
      validate();
    }
    $("byTag").onclick = () => method(false);
    $("byKey").onclick = () => method(true);
    $("editor").oninput = () => validate();
    method(byKey);

    async function submitChannel(replacing) {
      if ($("channelFields").disabled) return;
      const {name,key,duplicate,changed,invalid} = validate(true);
      if (invalid) return invalid.focus();
      if (duplicate) {
        committed = true;
        channelEditor.close();
        return viewRecord("channels",duplicate.index);
      }
      if (replacing && !changed) return;
      const slot = original && (!changed || replacing) ? original : freeSlot();
      if (!slot) {
        $("channelError").textContent = T`All slots are full. Remove a channel first.`;
        return;
      }
      dirtyDialogs.add(channelEditor);
      $("channelFields").disabled = true;
      try {
        await changeChannel(slot,cmd.setChannel(slot.index,name,key),true,key);
        committed = true;
        channelEditor.close();
        renderLists();
        viewRecord("channels",slot.index);
        notice(T`${name}${original && !changed ? T` saved` : T` joined`} in slot ${slot.index}.`);
      } catch (error) {
        $("channelFields").disabled = false;
        $("channelError").textContent = error.message;
        (replacing ? replace : save).focus();
      }
    }
    $("editor").onsubmit = event => {
      event.preventDefault();
      submitChannel(false);
    };
    replace.onclick = () => submitChannel(true);
    channelEditor.showModal();
    (restore ? save : channelName).focus();
  }

  function renderLists() {
    renderContacts();
    renderChannels();
    renderChat(true);
  }

  async function clearHistory() {
    if (!await confirmAction(T`Clear all messages, packets, newly heard nodes and graphs of this radio on this browser? The last answers of repeaters and rooms go too. Chat settings, blocked senders and quick messages stay.`, T`Clear history`)) return;
    pending.clear();
    link.watching.clear();
    link.rx = new Companion.ReceptionTracker();
    link.rx.synced();
    link.admin.forgetReports();
    sampler.samples.clear();
    heardStore.clear();
    const saved = archive.clear();
    renderContacts();
    renderChannels();
    renderChat();
    await saved;
    if (!archive.store) throw Error(T`Cleared this tab only. Browser storage unavailable.`);
    return T`Message history cleared.`;
  }

  const resume = location.protocol === "http:" && performance.getEntriesByType("navigation")[0]?.type === "reload";
  $("login").hidden = true;
  if (resume) {
    main.hidden = false;
    $("status").textContent = T`Connecting…`;
  }
  const claimed = tabs.claim().then(mine => {
    if (mine && resume) return void connect(false, true);
    if (!mine) return;
    // Asks first, since a radio without a password needs no form.
    const attempt = generation;
    const form = open => {
      if (attempt !== generation) return;
      if (open) connect(false, true);
      else $("login").hidden = false;
    };
    if (location.protocol === "http:") api("session").then(session => form(session.login === false), error => form(error.open));
    else form();
  });
})();
