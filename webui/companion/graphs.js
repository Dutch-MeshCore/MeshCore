"use strict";

// The graphs of the Status page, as SVG. Each has one axis.

// How long a graph is and how long each of its 60 steps or so, in minutes.
const GRAPH_RANGES = [[60,1], [1440,30], [10080,180], [43200,720]];

// The first minute, and a row for each step up to now, undefined where nothing is known.
function graphSteps(rows, [span, step], now) {
  const last = now - now % step, first = last - span + step, steps = Array(span / step).fill();
  for (const row of mergeSamples(rows, step)) if (row.t >= first && row.t <= last) steps[(row.t - first) / step] = row;
  return [first, steps];
}

// The values of the lines behind a graph, from low to high. least: a smaller difference than this looks small.
function graphScale(values, least, zero) {
  let low = zero ? 0 : Math.min(...values), high = Math.max(...values);
  const more = Math.max(0, least - (high - low)) / (zero ? 1 : 2);
  high += more;
  if (!zero) low -= more;
  const rough = (high - low) / 4, ten = 10 ** Math.floor(Math.log10(rough));
  const step = high - low <= 1 && zero ? 1 : ten * [1, 2, 5, 10].find(n => n * ten >= rough);
  const from = Math.floor(low / step + 1e-9), to = Math.ceil(high / step - 1e-9);
  return Array.from({length:to - from + 1}, (_, i) => Number(((from + i) * step).toFixed(6)));
}

// Returns what draws them. limit: the part of the time that this radio may send, in percent.
function setupGraphs({sampler, $, element, confirmAction, isCurrent}) {
  const {samples} = sampler, height = 132, left = 40, top = 8, bottom = 110;
  const set = (el, attributes) => { for (const name in attributes) el.setAttribute(name, attributes[name]); };
  const svg = (tag, attributes, text = "") => {
    const el = document.createElementNS("http://www.w3.org/2000/svg", tag);
    set(el, attributes);
    el.textContent = text;
    return el;
  };
  // What all graphs show now: steps from the minute first, each so many pixels wide.
  let limit, range, steps, resets, first, slot;

  // Its name, unit, values, digits behind the point, and least: see graphScale.
  const graphs = [
    [T`Air in use`, "%", ["used", "own"], 1, 1],
    [T`Noise floor`, " dBm", ["noise"], 0, 10],
    [T`Last signal` + " (RSSI)", " dBm", ["rssi"], 0, 10],
    [T`Last signal` + " (SNR)", " dB", ["snr"], 1, 5],
    [T`Packets` + ": " + T.lower(T`Received`), "", ["received"], 0, 1],
    [T`Packets` + ": " + T.lower(T("Sent")), "", ["sent"], 0, 1],
    [T`Packets by type`, "", PACKET_KINDS, 0, 1],
    [T`Receive errors`, "", ["errors"], 0, 1],
    [T`Battery`, " V", ["mv"], 2, .2],
    [T`Free memory`, " KB", ["free"], 0, 20]
  ].map(([title, unit, names, digits, least], i) => {
    const bars = !unit, graph = {unit, names, digits, least, bars, stacked:bars && names.length > 1, zero:bars || !i, scale:digits > 1 ? .001 : 1};
    const box = element("div", "", "panel"), head = element("div", "", "line"), value = element("strong", "");
    const plot = element("div", "", "plot"), about = element("small", "");
    about.id = "graphAbout" + i;
    if (graph.stacked) box.classList.add("wide");
    head.append(element("h4", title), value);
    set(plot, {tabindex:0, role:"slider", "aria-label":title, "aria-describedby":about.id});
    box.append(head, plot, about);
    const point = event => {
      const place = event.clientX - plot.getBoundingClientRect().left - left;
      choose(graph, Math.floor(place / slot));
    };
    plot.onpointerdown = plot.onpointermove = point;
    plot.onpointerleave = event => { if (event.pointerType === "mouse") choose(graph); };
    plot.onblur = () => choose(graph);
    plot.onkeydown = event => {
      const last = steps.length - 1, at = graph.at ?? last;
      const to = {ArrowLeft:at - 1, ArrowDown:at - 1, ArrowRight:at + 1, ArrowUp:at + 1, Home:0, End:last}[event.key];
      if (to === undefined) return;
      event.preventDefault();
      choose(graph, to);
    };
    return Object.assign(graph, {box, value, plot, about});
  });

  const show = (graph, value) => (value * graph.scale).toFixed(graph.digits) + graph.unit;
  // "14:30 – 15:00", with the day when the graph is longer than one.
  const dates = more => new Intl.DateTimeFormat(T.locale, more);
  const clock = {hour:"2-digit", minute:"2-digit"}, day = {day:"numeric", month:"short"};

  // The packets of each kind, as amount and part of all.
  const kinds = {channels:T`Channel messages`, directs:T`Direct messages`, adverts:T`Adverts`, acks:T`Confirmations and paths`, requests:T`Requests and answers`, others:T`Other`};
  const sum = list => list.reduce((all, value) => all + value, 0);
  const amounts = (graph, rows) => {
    const all = graph.names.map(name => sum(rows.map(row => row?.[name] || 0))), whole = sum(all);
    return graph.names.map((name, i) => element("span", kinds[name] + ": " + show(graph, all[i]) + (whole ? " · " + Math.round(all[i] / whole * 100) + "%" : ""), "key " + name));
  };
  const stack = (graph, row) => row?.[graph.names[0]] === undefined ? undefined : sum(graph.names.map(name => row[name]));

  // The step under the pointer or the arrow keys. Without one, the newest value.
  function choose(graph, at) {
    const {plot} = graph, last = steps.length - 1;
    graph.at = at = at === undefined ? undefined : Math.max(0, Math.min(last, at));
    const shown = at ?? steps.findLastIndex(row => row), row = steps[shown], step = range[1];
    const known = row && graph.names.filter(name => row[name] !== undefined);
    const values = known?.length ? known.map(name => element("span", show(graph, row[name]), graph.names[1] && "key " + name)) : [element("span", T`Unknown`)];
    if (graph.stacked && known?.length) values.splice(0, values.length, element("span", sum(graph.names.map(name => Math.round(row[name])))));
    // A step that is not over yet, or in which the page was closed for a while.
    if (graph.bars && row?.n < step) values.push(element("small", row.n + " / " + step + " min"));
    const start = first + shown * step;
    if (resets.some(t => t >= start && t < start + step)) values.push(element("small", T`The radio restarted`));
    values.push(element("small", dates({...clock, ...(range[0] > 1440 && day)}).formatRange(start * 60000, (start + step) * 60000)));
    graph.value.replaceChildren(...values);
    set(plot, {"aria-valuemax":last, "aria-valuenow":shown, "aria-valuetext":[...values, ...(graph.stacked && known?.length ? amounts(graph, [row]) : [])].map(el => el.textContent).join(" · ")});
    if (graph.stacked) graph.about.replaceChildren(...amounts(graph, at === undefined ? steps : [row]));
    const cursor = plot.querySelector(".cursor");
    cursor.replaceChildren();
    if (at === undefined) return;
    const x = left + at * slot + slot / 2;
    cursor.append(svg("path", {d:"M" + x + " " + top + "V" + bottom}));
    if (!graph.bars) for (const name of known || []) cursor.append(svg("circle", {cx:x, cy:graph.y(row[name]), r:4, class:name}));
  }

  function drawOne(graph) {
    const {names, plot, scale} = graph, width = plot.clientWidth, step = range[1];
    const values = steps.flatMap(row => graph.stacked ? stack(graph, row) : names.map(name => row?.[name])).filter(value => value !== undefined);
    graph.box.hidden = !values.length;
    if (!values.length) return;
    slot = (width - left - 4) / steps.length;
    const limited = names.length > 1 && !graph.bars && limit < 100;
    const ticks = graphScale((limited ? [...values, limit] : values).map(value => value * scale), graph.least, graph.zero);
    const y = graph.y = value => bottom - (value * scale - ticks[0]) / (ticks.at(-1) - ticks[0]) * (bottom - top);
    const x = i => left + i * slot;
    const image = svg("svg", {viewBox:"0 0 " + width + " " + height, "aria-hidden":true});
    const across = (at, name) => svg("path", {class:name, d:"M" + left + " " + at + "H" + (width - 4)});
    for (const tick of ticks) image.append(across(y(tick / scale), "grid"), svg("text", {x:left - 6, y:y(tick / scale) + 4, "text-anchor":"end"}, tick));
    [0, .5, 1].forEach((part, i) => {
      image.append(svg("text", {x:left + part * steps.length * slot, y:height - 4, "text-anchor":["start", "middle", "end"][i]}, dates(range[0] > 1440 ? day : clock).format((first + part * range[0]) * 60000)));
    });
    for (const t of resets) image.append(svg("path", {class:"reset", d:"M" + x((t - first) / step) + " " + top + "V" + bottom}));
    if (limited) image.append(across(y(limit), "limit"));
    const under = Array(steps.length).fill(0);
    for (const name of names) {
      let line = "";
      steps.forEach((row, i) => {
        const value = row?.[name];
        if (value === undefined) return;
        if (graph.bars) {
          // Also 0 is something that is known.
          const gap = Math.min(2, slot * .3);
          const from = y(under[i]), to = y(under[i] += value);
          if (graph.stacked && !value) return;
          // Between two kinds a line of the background, where there is room for it.
          const foot = from - (from < bottom && from - to > 3);
          line += "M" + (x(i) + gap / 2) + " " + foot + "V" + Math.min(from - 1, to) + "h" + (slot - gap) + "V" + foot + "z";
          return;
        }
        // With a length, however small, also a value between two gaps shows.
        line += (steps[i - 1]?.[name] === undefined ? "M" : "L") + x(i + .5) + " " + y(value) + "h.01";
      });
      image.append(svg("path", {class:(graph.bars ? "bars " : "") + name, d:line}));
    }
    image.append(svg("g", {class:"cursor"}));
    plot.replaceChildren(image);

    if (graph.stacked) return choose(graph, graph.at);
    const about = name => {
      const known = steps.filter(row => row?.[name] !== undefined), whole = known.filter(row => !graph.bars || row.n >= step * .8);
      // A step that is not over yet is not the lowest.
      const all = (whole[0] ? whole : known).map(row => row[name]), mean = sum(all) / all.length;
      return T`lowest ${show(graph, Math.min(...all))} · average ${show(graph, mean)} · highest ${show(graph, Math.max(...all))}`;
    };
    const lines = names.length < 2 ? [["", (graph.bars ? T`total ${show(graph, sum(values))}` + " · " : "") + about(names[0])]]
      : [["key used", T`Air in use` + ": " + about("used")], ["key own", T`This radio sent` + ": " + about("own")], ...(limited ? [["key limit", T`Most it may send` + ": " + limit + "%"]] : [])];
    graph.about.replaceChildren(...lines.map(([style, text]) => element("div", capital(text), style)));
    choose(graph, graph.at);
  }

  function draw() {
    if (!isCurrent() || $("overview").hidden) return;
    const {rows} = samples, now = Math.floor(Date.now() / 60000);
    // Until somebody chooses: an hour as long as there is not much more.
    const chosen = sampler.range ?? Number(rows.length > 0 && now - rows[0].t > 180);
    range = GRAPH_RANGES[chosen];
    [...$("graphRange").children].forEach((button, i) => button.setAttribute("aria-pressed", i === chosen));
    [first, steps] = graphSteps(rows, range, now);
    const few = rows.filter(row => row.t >= first).length < 3;
    resets = rows.map(row => row.reset).filter(t => t >= first);
    $("graphNone").hidden = !few;
    $("graphs").hidden = few;
    $("graphResets").hidden = few || !resets.length;
    $("graphNote").textContent = sampler.alone === false
      ? T`The radio keeps the last 24 hours. This browser keeps up to 30 days, while the page is open.`
      : T`Only collected while a page of this radio is open. This browser keeps up to 30 days.`;
    if (!few) for (const graph of graphs) {
      graph.box.hidden = false;
      drawOne(graph);
    }
  }

  $("graphs").replaceChildren(...graphs.map(graph => graph.box));
  $("graphRange").replaceChildren(...[T`1 hour`, T`24 hours`, T`7 days`, T`30 days`].map((text, i) => {
    const button = element("button", text);
    button.onclick = () => {
      sampler.range = i;
      draw();
    };
    return button;
  }));
  $("graphClear").onclick = async () => {
    if (await confirmAction(T`Clear graphs` + "?", T`Clear graphs`)) samples.clear();
  };
  onresize = samples.changed = draw;
  return now => {
    limit = now;
    draw();
  };
}

if (typeof module !== "undefined") module.exports = {graphSteps, graphScale};
