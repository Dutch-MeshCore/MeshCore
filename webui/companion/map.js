// Where the contacts are. The background comes from OpenStreetMap, only after the user turned it on.
"use strict";

// A position is what a node says about itself, so it can be any number. 0, 0 is "not set".
const hasPosition = ({lat, lon}) => !!(lat || lon) && Math.abs(lat) <= 90 && Math.abs(lon) <= 180;
const radians = degrees => degrees * Math.PI / 180;

function kilometers(a, b) {
  const lat = radians(a.lat), end = radians(b.lat);
  const h = Math.sin((end - lat) / 2) ** 2 + Math.cos(lat) * Math.cos(end) * Math.sin(radians(b.lon - a.lon) / 2) ** 2;
  return 12742 * Math.asin(Math.min(1, Math.sqrt(h)));
}

const distanceText = km => km < 1 ? Math.round(km * 1000) + " m" : km < 9.95 ? km.toFixed(1) + " km" : Math.round(km) + " km";

function distanceFrom(a, b) {
  const km = kilometers(a, b);
  if (km < .001) return T`Same position`;
  const lat = radians(a.lat), end = radians(b.lat), turn = radians(b.lon - a.lon);
  const angle = Math.atan2(Math.sin(turn) * Math.cos(end), Math.cos(lat) * Math.sin(end) - Math.sin(lat) * Math.cos(end) * Math.cos(turn));
  return distanceText(km) + " " + ["N","NE","E","SE","S","SW","W","NW"][(Math.round(angle * 4 / Math.PI) + 8) % 8];
}

// The positions in a text, like "52.0908, 5.1222", with where they start and end. Three decimals or more, so that
// other numbers stay text.
function placesIn(text) {
  const places = [];
  for (const match of text.matchAll(/(-?\d{1,2}\.\d{3,}),\s?(-?\d{1,3}\.\d{3,})/g)) {
    const start = match.index, end = start + match[0].length, place = {lat:Number(match[1]), lon:Number(match[2]), start, end};
    // Part of a longer number or word.
    if (/[\w.,-]/.test(text[start - 1] || "") || /^(\w|[.,-]\d)/.test(text.slice(end)) || !hasPosition(place)) continue;
    places.push(place);
  }
  return places;
}

const mapLink = ({lat, lon}) =>
  "https://www.openstreetmap.org/?mlat=" + lat + "&mlon=" + lon + "#map=14/" + lat + "/" + lon;

// Mercator, in degrees. x is kept within half a turn of the middle, so that the map has no edge.
const mercatorY = lat => -Math.log(Math.tan(Math.PI / 4 + radians(Math.max(-85, Math.min(85, lat))) / 2)) * 180 / Math.PI;
const wrap = degrees => ((degrees + 540) % 360 + 360) % 360 - 180;

// points() gives {key, name, type, lat, lon, own, saved, first}, and between a repeater and its neighbors also `center`,
// or `to` (the point that hears this one), `snr` and `note` (behind the name). onselect gets the key of a dot,
// and returns the element that tells about it.
// ontiles hears whether the last picture of the background arrived.
function createMap(svg, box, points, onselect, ontiles) {
  let x = 0, y = 0, scale = 1, selected, frame, backdrop = false, settle;
  const tiles = new Map();
  const size = () => [svg.clientWidth, svg.clientHeight];
  const place = point => {
    const [width, height] = size();
    return [width / 2 + wrap(point.lon - x) * scale, height / 2 + (mercatorY(point.lat) - y) * scale];
  };
  function shape(tag, attributes, style, text = "") {
    const el = document.createElementNS(svg.namespaceURI, tag);
    for (const name in attributes) el.setAttribute(name, attributes[name]);
    el.setAttribute("class", style);
    el.textContent = text;
    svg.append(el);
  }

  function placeTiles() {
    const [width, height] = size();
    for (const [name, tile] of tiles) {
      const [z, i, j] = name.split("/").map(Number), span = 360 / 2 ** z;
      // Whole pixels, or lines show between the pictures.
      const left = n => Math.round(width / 2 + (n * span - 180 - x) * scale);
      const top = n => Math.round(height / 2 + (n * span - 180 - y) * scale);
      tile.style.left = left(i) + "px";
      tile.style.top = top(j) + "px";
      tile.style.width = left(i + 1) - left(i) + "px";
      tile.style.height = top(j + 1) - top(j) + "px";
    }
  }
  // Only what is in view, and only once the map stands still: the server is run by volunteers.
  function loadTiles() {
    const [width, height] = size(), wanted = new Set();
    if (backdrop && width) {
      const z = Math.max(0, Math.min(19, Math.round(Math.log2(scale * 360 / 256)))), n = 2 ** z;
      const index = (middle, offset) => Math.floor((middle + 180 + offset / scale) * n / 360);
      for (let i = index(x, -width / 2); i <= index(x, width / 2); i++)
        for (let j = Math.max(0, index(y, -height / 2)); j <= Math.min(n - 1, index(y, height / 2)); j++) wanted.add(z + "/" + i + "/" + j);
    }
    for (const [name, tile] of tiles) if (!wanted.has(name)) {
      tile.remove();
      tiles.delete(name);
    }
    for (const name of wanted) if (!tiles.has(name)) {
      const tile = document.createElement("img"), [z, i, j] = name.split("/"), n = 2 ** z;
      tile.alt = "";
      tile.draggable = false;
      // The page sends no referrer. This server asks for one: it gets the address of the radio, without a path.
      tile.referrerPolicy = "origin";
      tile.onload = () => ontiles(true);
      tile.onerror = () => {
        tile.hidden = true;
        if (tiles.get(name) === tile) ontiles(false);
      };
      tile.src = "https://tile.openstreetmap.org/" + z + "/" + (i % n + n) % n + "/" + j + ".png";
      tiles.set(name, tile);
      box.append(tile);
    }
    placeTiles();
  }

  function draw() {
    frame = 0;
    const [width, height] = size();
    // Closed, and then there may be no radio either.
    if (!width) return;
    const all = points(), own = all.find(point => point.own);
    svg.replaceChildren();
    // Pixels per kilometer, at the radio or else in the middle of the map.
    const middle = Math.atan(Math.sinh(radians(-y)));
    const perKm = scale / 111.19 / Math.cos(own ? radians(Math.max(-85, Math.min(85, own.lat))) : middle);
    const raw = 60 / perKm, power = 10 ** Math.floor(Math.log10(raw));
    const step = [1,2,5,10].find(n => n * power >= raw) * power;
    // Circles are only round on a map of a region.
    if (own && step <= 200) {
      const [cx, cy] = place(own);
      for (let i = 1; i < 5; i++) shape("circle", {cx, cy, r:i * step * perKm}, "ring");
    }
    placeTiles();
    clearTimeout(settle);
    settle = setTimeout(loadTiles, 200);
    for (const point of all) if (point.to) {
      const [x1, y1] = place(point.to), [x2, y2] = place(point);
      shape("path", {d:`M${x1} ${y1}L${x2} ${y2}`}, "link " + (point.snr >= 0 ? "good" : point.snr >= -10 ? "fair" : "poor"));
    }
    const taken = [];
    const rank = point => (point.key === selected) * 4 + !!(point.own || point.center) * 3 + !!point.first * 2 + !!point.saved;
    const sorted = all.sort((a, b) => rank(b) - rank(a)).map(point => [point, ...place(point)])
      .filter(([, px, py]) => px > -9 && py > -9 && px < width + 9 && py < height + 9);
    // The most important dot goes on top, and gets its name first.
    for (const [point, cx, cy] of [...sorted].reverse()) {
      const on = point.key === selected;
      if (on) shape("circle", {cx, cy, r:12}, "chosen");
      shape("circle", {cx, cy, r:point.own ? 8 : 6}, point.own ? "own" : "role-" + point.type + (point.saved ? " saved" : ""));
    }
    for (const [point, px, py] of sorted) {
      const name = (point.name.length > 24 ? point.name.slice(0, 23) + "…" : point.name) + (point.note || "");
      const box = [px + 10, py - 8, px + 17 + name.length * 7.5, py + 8];
      if (taken.some(other => box[0] < other[2] && box[2] > other[0] && box[1] < other[3] && box[3] > other[1])) continue;
      taken.push(box);
      shape("text", {x:px + 16, y:py + 4}, "", name);
    }
    const end = height - 12;
    shape("path", {d:"M12 " + (end - 6) + "v6h" + step * perKm + "v-6"}, "scale");
    shape("text", {x:16, y:end - 6}, "", distanceText(step));
  }
  const redraw = () => frame ||= requestAnimationFrame(draw);

  function zoom(factor, px, py) {
    const [width, height] = size(), before = scale;
    px = (px ?? width / 2) - width / 2;
    py = (py ?? height / 2) - height / 2;
    scale = Math.max(width / 360, Math.min(2e5, scale * factor));
    move(px / scale - px / before, py / scale - py / before);
  }
  function move(dx, dy) {
    x = wrap(x - dx);
    y = Math.max(-180, Math.min(180, y - dy));
    redraw();
  }

  // Without `everything`, a few far or wrong positions do not make the rest one dot.
  function fit(everything) {
    const all = points(), [width, height] = size();
    if (!all.length) return redraw();
    const half = list => list.sort((a, b) => a - b)[list.length >> 1];
    const center = all.find(point => point.center) || all.find(point => point.own) || {lat:half(all.map(point => point.lat)), lon:half(all.map(point => point.lon))};
    x = center.lon;
    y = mercatorY(center.lat);
    const spans = all.map(point => Math.max(Math.abs(wrap(point.lon - x)) / (width / 2 - 40),
      Math.abs(mercatorY(point.lat) - y) / (height / 2 - 30))).sort((a, b) => a - b);
    scale = Math.max(width / 360, Math.min(2e4, 1 / spans[everything ? spans.length - 1 : Math.ceil(spans.length * .9) - 1]));
    redraw();
  }

  function select(key, center) {
    selected = key;
    const point = center && points().find(point => point.key === key);
    if (point) {
      x = point.lon;
      y = mercatorY(point.lat);
    }
    // What onselect shows about a dot must not lie on top of it.
    const card = onselect(key)?.getBoundingClientRect(), dot = card?.width && points().find(point => point.key === key);
    if (dot) {
      const area = svg.getBoundingClientRect(), [px, py] = place(dot), left = card.left - area.left, top = card.top - area.top;
      if (px > left - 16 && px < left + card.width + 16 && py > top - 16 && py < top + card.height + 16) {
        if (card.width < area.width / 2) move((left + card.width + 40 - px) / scale, 0);
        else move(0, (top - 40 - py) / scale);
      }
    }
    redraw();
  }

  const fingers = new Map();
  let travel = 0;
  // The middle of the fingers, and how far apart they are.
  function grip() {
    const all = [...fingers.values()], [a, b] = all;
    return b ? [(a[0] + b[0]) / 2, (a[1] + b[1]) / 2, Math.hypot(a[0] - b[0], a[1] - b[1]) || 1] : [...a, 1];
  }
  const at = event => {
    const box = svg.getBoundingClientRect();
    return [event.clientX - box.left, event.clientY - box.top];
  };
  svg.onpointerdown = event => {
    if (event.button || fingers.size > 1) return;
    if (!fingers.size) travel = 0;
    else travel = 9;
    fingers.set(event.pointerId, at(event));
    svg.setPointerCapture(event.pointerId);
  };
  svg.onpointermove = event => {
    if (!fingers.has(event.pointerId)) return;
    const before = grip();
    fingers.set(event.pointerId, at(event));
    const after = grip(), dx = after[0] - before[0], dy = after[1] - before[1];
    travel += Math.hypot(dx, dy);
    // A click moves a little too.
    if (travel < 5) return;
    move(dx / scale, dy / scale);
    if (after[2] !== before[2]) zoom(after[2] / before[2], after[0], after[1]);
  };
  svg.onpointercancel = event => fingers.delete(event.pointerId);
  svg.onpointerup = event => {
    if (!fingers.delete(event.pointerId) || travel >= 5) return;
    const [px, py] = at(event);
    const near = points().map(point => {
      const [cx, cy] = place(point);
      return [Math.hypot(cx - px, cy - py), point.key];
    }).filter(([gap]) => gap < 20).sort((a, b) => a[0] - b[0]).map(([, key]) => key);
    // A second click on dots that lie together takes the next one.
    select(near[(near.indexOf(selected) + 1) % near.length]);
  };
  svg.onwheel = event => {
    event.preventDefault();
    zoom(2 ** (-event.deltaY * (event.deltaMode ? 20 : 1) / 300), ...at(event));
  };
  svg.onkeydown = event => {
    const step = {ArrowLeft:[1,0], ArrowRight:[-1,0], ArrowUp:[0,1], ArrowDown:[0,-1]}[event.key];
    if (step) move(step[0] * 60 / scale, step[1] * 60 / scale);
    else if (event.key === "+" || event.key === "=") zoom(1.5);
    else if (event.key === "-") zoom(1 / 1.5);
    else return;
    event.preventDefault();
  };
  new ResizeObserver(redraw).observe(svg);
  function background(on) {
    backdrop = on;
    loadTiles();
  }
  return {fit, zoom, select, redraw, background};
}

if (typeof module !== "undefined") module.exports = {placesIn};
