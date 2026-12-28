"use strict";

// The radio keeps a place in its message history for each client id.
function createClientId(storage = () => localStorage) {
  let kept;
  return () => {
    let id;
    try { id = storage().getItem("clientId"); } catch {}
    if (/^web-[0-9a-f]{16}$/.test(id)) return id;
    kept ??= "web-" + Array.from(crypto.getRandomValues(new Uint8Array(8)), b => b.toString(16).padStart(2, "0")).join("");
    try { storage().setItem("clientId", kept); } catch {}
    return kept;
  };
}

// Tabs of one browser share the client id and the stored messages, so only one may use the radio.
class ActiveTab {
  // leave: called when another tab is the active one. It resolves when this tab has stopped.
  constructor(name, leave, number = crypto.getRandomValues(new Uint32Array(1))[0]) {
    this.leave = leave;
    this.number = number;
    this.active = false;
    // Without a channel every page is on its own.
    try { this.channel = new BroadcastChannel(name); } catch { return; }
    this.channel.onmessage = ({data}) => this.receive(data);
  }

  post(type) {
    this.channel.postMessage({type, number:this.number});
  }

  claim() {
    if (!this.channel) return Promise.resolve(this.active = true);
    return new Promise(resolve => {
      const timer = setTimeout(() => this.decide(true), 300);
      this.decide = mine => {
        clearTimeout(timer);
        this.decide = null;
        this.active = mine;
        // Also stops an active tab that was too slow to answer.
        if (mine) this.post("take");
        else this.leave();
        resolve(mine);
      };
      this.post("ask");
    });
  }

  // Resolves when the other tab has stopped, or does not answer. False if another tab took over meanwhile.
  async take() {
    this.active = true;
    await new Promise(resolve => {
      this.free = resolve;
      setTimeout(resolve, 1500);
      this.post("take");
    });
    this.free = null;
    return this.active;
  }

  async receive({type, number}) {
    if (type === "ask") {
      if (this.active) this.post("active");
      // Two new tabs: the lower number wins. Ask again, the other one may have opened later.
      else if (this.decide && number < this.number) this.decide(false);
      else if (this.decide) this.post("ask");
    } else if (type === "active") this.decide?.(false);
    else if (type === "free") this.free?.();
    else if (this.decide) this.decide(false);
    // Two tabs take over at the same moment: the lower number wins. Tell the other one, it may have started later.
    else if (this.free && number > this.number) this.post("take");
    else if (this.free) {
      // This tab did not start yet. Only the tab that has the radio says "free".
      this.active = false;
      this.free();
    } else if (this.active) {
      this.active = false;
      await this.leave();
      this.post("free");
    }
  }
}

if (typeof module !== "undefined") module.exports = {createClientId, ActiveTab};
