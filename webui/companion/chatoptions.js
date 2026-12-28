"use strict";

// What this browser keeps about its chats. Each chat is under the hash of its channel key or the public key of its
// contact, so never under a secret.
class ChatOptions {
  constructor(storage = () => localStorage) {
    this.storage = storage;
    const kept = this.read("chatSettings");
    this.chats = new Map(Object.entries(kept && typeof kept === "object" ? kept : {}).map(([key, value]) => [key, this.valid(value ?? {})]));
    this.mark = this.read("regionUnfinished") === true;
  }

  read(name) {
    try { return JSON.parse(this.storage().getItem(name)); } catch {}
  }

  // False if this browser does not keep it. Then it counts until the page closes.
  write(name, value) {
    try {
      this.storage().setItem(name, JSON.stringify(value));
      return true;
    } catch {
      return false;
    }
  }

  // region: a name, or "" for none. size: 0, 1 or 2 for 1, 2 or 3 bytes. What is missing follows the radio.
  valid({region, size, muted, favorite}) {
    return {...(typeof region === "string" && !region.startsWith("$") && {region}),
      ...([0, 1, 2].includes(size) && {size}), ...(muted === true && {muted}), ...(favorite === true && {favorite})};
  }

  get(key) {
    return this.chats.get(key) || {};
  }

  set(key, settings) {
    const value = this.valid(settings);
    if (Object.keys(value).length) this.chats.set(key, value);
    else this.chats.delete(key);
    return this.write("chatSettings", Object.fromEntries(this.chats));
  }

  regions() {
    return [...new Set([...this.chats.values()].map(chat => chat.region).filter(Boolean))];
  }

  // True while the radio may still have the region of one chat, also when the page closed in between.
  get unfinished() {
    return this.mark;
  }
  set unfinished(value) {
    this.mark = value;
    this.write("regionUnfinished", value);
  }
}

// The dialog with the settings of one chat. saved() hears that something changed.
function setupChatSettings({$, options, notice, saved}) {
  const region = $("chatRegion"), name = $("chatRegionName"), size = $("chatSize"), error = $("chatError");
  let key;
  region.onchange = () => {
    name.parentElement.hidden = region.value !== "custom";
    error.textContent = "";
  };
  $("chatForm").onsubmit = event => {
    event.preventDefault();
    const typed = name.value.trim();
    const settings = {region:{none:"", custom:typed}[region.value], size:size.value === "radio" ? undefined : Number(size.value), muted:$("chatMuted").checked};
    try {
      if (region.value === "custom") {
        if (!typed) throw Error(T`Enter a region.`);
        // Says what is wrong with the name.
        Companion.regionKey(typed);
      }
    } catch (problem) {
      error.textContent = problem.message;
      return name.focus();
    }
    const kept = options.set(key, {...options.get(key), ...settings});
    $("chatSettings").close();
    notice(kept ? "" : T`Browser storage unavailable.`, !kept);
    saved();
  };

  // chat: {key, title}. radio: the names of what the radio has, and what its firmware can do.
  return (chat, radio) => {
    key = chat.key;
    const settings = options.get(key);
    $("chatSettingsTitle").textContent = chat.title;
    region.options[0].textContent = T`As the radio · ${radio.region}`;
    size.options[0].textContent = T`As the radio · ${size.options[radio.size + 1]?.textContent}`;
    region.querySelector('[value="none"]').disabled = !radio.unscoped;
    region.value = settings.region === undefined ? "radio" : settings.region ? "custom" : "none";
    name.value = settings.region || "";
    size.value = settings.size ?? "radio";
    size.parentElement.hidden = !radio.sizes;
    $("chatRouting").hidden = !radio.scopes;
    $("chatMuted").checked = !!settings.muted;
    region.onchange();
    $("chatSettings").showModal();
  };
}

if (typeof module !== "undefined") module.exports = {ChatOptions};
