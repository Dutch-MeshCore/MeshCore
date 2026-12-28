"use strict";

// The days in a chat, and the rail beside a long list to go to one of its parts.

// The number of a day in local time, also when the clock changes that night.
const dayNumber = time => {
  const date = new Date(time * 1000);
  return Date.UTC(date.getFullYear(), date.getMonth(), date.getDate()) / 864e5;
};
const capital = text => text.charAt(0).toUpperCase() + text.slice(1);

// Today, Yesterday, the weekday within the last week, or else the date as full(time) gives it.
function dayName(time, now, full) {
  const ago = dayNumber(now) - dayNumber(time);
  if (ago === 0) return T`Today`;
  if (ago === 1) return T`Yesterday`;
  return ago > 1 && ago < 7 ? capital(new Date(time * 1000).toLocaleDateString(T.locale, {weekday:"long"})) : full(time);
}

// What a day belongs to, from fine to coarse: itself, its week from Monday, its month and its year.
function dayLevels(time, now, full) {
  const date = new Date(time * 1000), number = dayNumber(time), weekday = (date.getDay() + 6) % 7;
  const monday = new Date(date.getFullYear(), date.getMonth(), date.getDate() - weekday).getTime() / 1000;
  return [[number, dayName(time, now, full)], [number - weekday, T`Week of ${full(monday)}`],
    [date.getFullYear() * 12 + date.getMonth(), capital(date.toLocaleDateString(T.locale, {month:"long", year:"numeric"}))],
    [date.getFullYear(), String(date.getFullYear())]];
}

// The first letter of a name, without accents. "#" for a digit or a sign.
const firstLetter = name => name.trim().normalize("NFD").charAt(0).toUpperCase().match(/\p{L}/u)?.[0] || "#";

// The marks for a rail with room for so many. items: {start, levels:[[key, label], ...]} in the order of the list, or
// {start, label, fresh:true} for one that always has its own mark. Takes the finest level that fits.
function railMarks(items, room) {
  const depth = Math.max(0, ...items.map(item => item.levels?.length || 0));
  let marks = [];
  for (let level = 0; level < depth; level++) {
    let last;
    marks = [];
    for (const {start, levels, label, fresh} of items) {
      if (fresh) marks.push({start, label, fresh});
      else if (levels[level][0] !== last) {
        last = levels[level][0];
        marks.push({start, label:levels[level][1]});
      }
    }
    if (marks.length <= room) return marks;
  }
  const step = Math.ceil(marks.length / Math.max(1, room - 1));
  return marks.filter((mark, i) => mark.fresh || i % step === 0);
}

// Moves places apart, so that each has its room and all stay between 0 and height.
function spread(places, height, gap) {
  const result = [...places];
  for (let i = 1; i < result.length; i++) result[i] = Math.max(result[i], result[i - 1] + gap);
  for (let i = result.length - 1, limit = height; i >= 0; i--, limit -= gap) result[i] = Math.max(0, Math.min(result[i], limit));
  return result;
}

// rail is an empty element in the same box as list, which scrolls. items() gives {row, ...} for railMarks, where row is the
// element to go to. head is how much of the top of the list stays covered.
function createRail(rail, list, {items, head = 0, letters = false}) {
  const wide = matchMedia("(min-width:1024px) and (hover:hover) and (pointer:fine)");
  let marks = [], still;
  const where = row => row.getBoundingClientRect().top - list.getBoundingClientRect().top + list.scrollTop - head;
  const buttons = () => [...rail.children];

  function follow() {
    if (rail.hidden) return;
    const end = list.scrollHeight - list.clientHeight - list.scrollTop < 2;
    const current = end ? marks.length - 1 : Math.max(0, marks.findLastIndex(mark => mark.start <= list.scrollTop + 2));
    buttons().forEach((button, i) => {
      if (i === current) button.setAttribute("aria-current", "true");
      else button.removeAttribute("aria-current");
      // One stop for the Tab key, and the arrows go on from there.
      if (!rail.contains(document.activeElement)) button.tabIndex = i === current ? 0 : -1;
    });
  }

  function update() {
    const long = wide.matches && list.clientHeight && list.scrollHeight > 2 * list.clientHeight;
    const height = list.clientHeight - 24;
    marks = long ? railMarks(items().map(item => ({...item, start:where(item.row)})), Math.floor(height / 10)) : [];
    const focused = rail.contains(document.activeElement) && document.activeElement.getAttribute("aria-label");
    rail.hidden = marks.length < 2;
    list.classList.toggle("railed", !rail.hidden);
    if (rail.hidden) return rail.replaceChildren();
    rail.style.left = list.offsetLeft + list.clientLeft + list.clientWidth - 20 + "px";
    rail.style.top = list.offsetTop + 12 + "px";
    rail.style.height = height + "px";
    const places = spread(marks.map(mark => Math.max(0, mark.start) / list.scrollHeight * height), height - 10, 10);
    rail.replaceChildren(...marks.map((mark, i) => {
      const button = document.createElement("button"), label = document.createElement("span");
      button.setAttribute("aria-label", mark.label);
      button.tabIndex = -1;
      button.style.top = places[i] + "px";
      button.classList.toggle("fresh", !!mark.fresh);
      if (letters) button.append(mark.label.charAt(0));
      label.textContent = mark.label;
      button.append(label);
      button.onclick = () => {
        list.scrollTop = mark.start;
        follow();
      };
      return button;
    }));
    follow();
    if (focused !== false) buttons().find(button => button.getAttribute("aria-label") === focused)?.focus({preventScroll:true});
  }

  rail.onkeydown = event => {
    const all = buttons(), at = all.indexOf(document.activeElement);
    const next = {ArrowUp:at - 1, ArrowDown:at + 1, Home:0, End:all.length - 1}[event.key];
    if (next === undefined) return;
    event.preventDefault();
    const to = all[Math.max(0, Math.min(all.length - 1, next))];
    for (const button of all) button.tabIndex = button === to ? 0 : -1;
    to.focus({preventScroll:true});
  };
  rail.classList.add("still");
  list.addEventListener("scroll", () => {
    follow();
    rail.classList.remove("still");
    clearTimeout(still);
    still = setTimeout(() => rail.classList.add("still"), 1500);
  });
  new ResizeObserver(update).observe(list);
  wide.addEventListener("change", update);
  return update;
}

if (typeof module !== "undefined") module.exports = {dayName, dayLevels, firstLetter, railMarks, spread};
