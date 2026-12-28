"use strict";

// The sections of the chat list, and the order within them.
const chatSections = {
  favorites:() => T`Favorites`, channels:() => T`Channels`, direct:() => T`Direct messages`, rooms:() => T`Room servers`,
  nodes:() => T`Repeaters and sensors`, unknown:() => T`Unknown senders`, silent:() => T`Contacts without messages`
};

// A chat is in one section only.
function chatSection({group, known, favorite, type, latest}) {
  if (favorite) return "favorites";
  if (group) return "channels";
  if (!known) return "unknown";
  if (!latest) return "silent";
  return {2:"nodes", 3:"rooms", 4:"nodes"}[type] || "direct";
}

const chatNames = new Intl.Collator(undefined, {numeric:true});
const chatSorts = {
  // latest counts arrivals, because sender clocks can disagree. Without a message it is 0.
  newest:(a, b) => b.latest - a.latest || chatNames.compare(a.name, b.name),
  unread:(a, b) => !!b.unread - !!a.unread || chatSorts.newest(a, b),
  name:(a, b) => chatNames.compare(a.name, b.name)
};

class ChatList {
  // options keeps what somebody chose in this browser, see ChatOptions.
  constructor(options) {
    this.options = options;
    const kept = options.read("chatList");
    this.chosen = Object.hasOwn(chatSorts, kept?.sort ?? "") ? kept.sort : "newest";
    this.opened = {silent:false};
    for (const id in chatSections) if (typeof kept?.open?.[id] === "boolean") this.opened[id] = kept.open[id];
  }

  save() {
    this.options.write("chatList", {sort:this.chosen, open:this.opened});
  }

  get sort() {
    return this.chosen;
  }
  set sort(value) {
    this.chosen = value;
    this.save();
  }

  toggle(id) {
    this.opened[id] = this.opened[id] === false;
    this.save();
  }

  // rows: {id, name, group, known, type, favorite, latest, unread}. active is the open chat, which stays in the list.
  sections(rows, {search = "", unreadOnly = false, active} = {}) {
    const found = {};
    for (const row of rows) {
      if (!row.name.toLowerCase().includes(search) || unreadOnly && !row.unread && row.id !== active) continue;
      (found[chatSection(row)] ??= []).push(row);
    }
    return Object.keys(chatSections).filter(id => found[id]).map(id => {
      const all = found[id].sort(chatSorts[this.chosen]), open = !!search || this.opened[id] !== false;
      return {id, title:chatSections[id](), count:all.length, unread:all.reduce((sum, row) => sum + row.unread, 0), open,
        rows:open ? all : all.filter(row => row.id === active)};
    });
  }
}

// Puts these headings and rows in the list. The rows on screen and the keyboard stay where they are.
function fillChatList(list, nodes) {
  const top = list.scrollTop, focused = document.activeElement;
  const key = node => node.chatId ?? node.dataset.head;
  const inside = list.contains(focused) && key(focused.closest("#threads > *"));
  const view = list.getBoundingClientRect(), places = new Map();
  if (top) for (const row of list.children) {
    const {top:start, bottom} = row.getBoundingClientRect();
    if (row.chatId !== undefined && bottom > view.top && start < view.bottom) places.set(row.chatId, start);
  }
  list.replaceChildren(...nodes);
  list.scrollTop = top;
  if (top) {
    // One of them can have moved far away, so follow the row that moved the least.
    const moved = nodes.filter(node => places.has(node.chatId)).map(node => node.getBoundingClientRect().top - places.get(node.chatId));
    if (moved.length) list.scrollTop += moved.reduce((a, b) => Math.abs(b) < Math.abs(a) ? b : a);
  }
  if (inside === false) return;
  const node = nodes.find(node => key(node) === inside);
  (node?.querySelector("button") || node)?.focus({preventScroll:true});
}

if (typeof module !== "undefined") module.exports = {ChatList};
