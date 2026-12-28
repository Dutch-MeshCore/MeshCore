"use strict";

// A QR code of a short text, made on this page: nothing goes to another server. Byte mode, error correction M,
// versions 1 to 12, so up to 287 bytes. The longest link of this page has 268.

// For error correction M: the check bytes of each block, and the number of blocks, per version.
const QR_CHECKS = [10, 16, 26, 18, 24, 16, 18, 22, 22, 26, 30, 22], QR_BLOCKS = [1, 1, 1, 2, 2, 4, 4, 4, 5, 5, 5, 8];

// All bytes of a version, data and checks.
function qrBytes(version) {
  const marks = version > 1 ? Math.floor(version / 7) + 2 : 0;
  return (16 * version + 128) * version + 64 - (marks && (25 * marks - 10) * marks - 55) - (version > 6 ? 36 : 0) >> 3;
}

// Products in GF(256) with polynomial 0x11d.
function qrTimes(a, b) {
  let sum = 0;
  for (; b; b >>= 1, a = a << 1 ^ (a & 128 ? 0x11d : 0)) if (b & 1) sum ^= a;
  return sum;
}

function qrChecks(data, count) {
  let generator = [1];
  for (let i = 0, root = 1; i < count; i++, root = qrTimes(root, 2)) {
    generator = [...generator, 0].map((value, at) => value ^ (at ? qrTimes(generator[at - 1], root) : 0));
  }
  const rest = [...data, ...Array(count).fill(0)];
  for (let i = 0; i < data.length; i++) {
    const first = rest[i];
    generator.forEach((value, at) => rest[i + at] ^= qrTimes(value, first));
  }
  return rest.slice(data.length);
}

// The value with its check bits behind it: for the format and the version.
function qrMarked(value, bits, generator) {
  let rest = value;
  for (let i = 0; i < bits; i++) rest = rest << 1 ^ (rest >> bits - 1) * generator;
  return value << bits | rest;
}

const QR_MASKS = [(x, y) => (x + y) % 2, (x, y) => y % 2, x => x % 3, (x, y) => (x + y) % 3,
  (x, y) => (Math.floor(x / 3) + Math.floor(y / 2)) % 2, (x, y) => x * y % 2 + x * y % 3,
  (x, y) => (x * y % 2 + x * y % 3) % 2, (x, y) => ((x + y) % 2 + x * y % 3) % 2];

// How hard the code is to read: long runs, blocks of one color, what looks like a corner, and much more dark than light.
function qrPenalty(rows) {
  let sum = 0, dark = 0;
  for (const lines of [rows, rows.map((_, x) => rows.map(row => row[x]))]) for (const line of lines) {
    const text = line.join("");
    for (const run of text.match(/0{5,}|1{5,}/g) || []) sum += run.length - 2;
    sum += 40 * [...text.matchAll(/(?=10111010000|00001011101)/g)].length;
  }
  rows.forEach((row, y) => row.forEach((value, x) => {
    dark += value;
    if (y && x && value === row[x - 1] && value === rows[y - 1][x] && value === rows[y - 1][x - 1]) sum += 3;
  }));
  return sum + 10 * Math.floor(Math.abs(dark / rows.length ** 2 - .5) * 20);
}

// Rows of 1 for dark and 0 for light, without the light edge.
function qrCode(text) {
  const bytes = new TextEncoder().encode(text);
  const room = version => qrBytes(version) - QR_CHECKS[version - 1] * QR_BLOCKS[version - 1];
  let version = 1;
  while (version < 13 && room(version) < bytes.length + (version > 9 ? 3 : 2)) version++;
  if (version > 12) throw Error("Too long for a QR code.");

  // The mode, the length, the bytes, and then filling.
  let bits = "0100" + bytes.length.toString(2).padStart(version > 9 ? 16 : 8, "0");
  for (const byte of bytes) bits += byte.toString(2).padStart(8, "0");
  const data = bits.padEnd(bits.length + 7 & ~7, "0").match(/.{8}/g).map(byte => parseInt(byte, 2));
  for (let i = 0; data.length < room(version); i++) data.push(i % 2 ? 0x11 : 0xec);

  // Blocks with their check bytes, the shorter ones first. All first bytes go first, then all second ones.
  const count = QR_BLOCKS[version - 1], blocks = [];
  for (let i = 0, at = 0; i < count; i++) {
    const size = Math.floor((data.length + i) / count);
    blocks.push(data.slice(at, at += size));
  }
  const stream = [];
  for (const part of [blocks, blocks.map(block => qrChecks(block, QR_CHECKS[version - 1]))]) {
    for (let i = 0; i < part.at(-1).length; i++) for (const block of part) if (i < block.length) stream.push(block[i]);
  }

  const size = version * 4 + 17, rows = Array.from({length:size}, () => Array(size));
  const square = (left, top, width, dark) => {
    for (let y = 0; y < width; y++) for (let x = 0; x < width; x++) {
      if (rows[top + y] && left + x >= 0 && left + x < size) rows[top + y][left + x] = Number(dark(Math.max(Math.abs(x - (width >> 1)), Math.abs(y - (width >> 1)))));
    }
  };
  for (let i = 0; i < size; i++) rows[6][i] = rows[i][6] = Number(i % 2 === 0);
  for (const [x, y] of [[-1, -1], [size - 8, -1], [-1, size - 8]]) square(x, y, 9, far => far !== 2 && far !== 4);
  const marks = version < 2 ? [] : version < 7 ? [6, size - 7] : [6, version * 2 + 8, size - 7];
  for (const x of marks) for (const y of marks) {
    if ((x === 6 || y === 6) && (x === y || x === size - 7 || y === size - 7)) continue;
    square(x - 2, y - 2, 5, far => far !== 1);
  }
  const place = (x, y, value) => rows[y][x] = value & 1;
  if (version > 6) for (let i = 0, value = qrMarked(version, 12, 0x1f25); i < 18; i++) {
    place(size - 11 + i % 3, Math.floor(i / 3), value >> i);
    place(Math.floor(i / 3), size - 11 + i % 3, value >> i);
  }
  const format = mask => {
    const value = qrMarked(mask, 10, 0x537) ^ 0x5412;
    for (let i = 0; i < 15; i++) {
      if (i < 8) place(size - 1 - i, 8, value >> i);
      else place(8, size - 15 + i, value >> i);
      const at = i < 6 ? i : i < 8 ? i + 1 : 0;
      if (i < 8) place(8, at, value >> i);
      else place(i === 8 ? 7 : 14 - i, 8, value >> i);
    }
    place(8, size - 8, 1);
  };
  format(0);

  // Up and down in columns of two, from the right.
  const free = [];
  for (let right = size - 1, up = true; right > 0; right -= 2, up = !up) {
    if (right === 6) right--;
    for (let i = 0; i < size; i++) for (const x of [right, right - 1]) {
      const y = up ? size - 1 - i : i;
      if (rows[y][x] === undefined) free.push([x, y]);
    }
  }
  let best, least = Infinity;
  QR_MASKS.forEach((light, mask) => {
    free.forEach(([x, y], i) => rows[y][x] = (stream[i >> 3] >> 7 - i % 8 & 1) ^ (light(x, y) ? 0 : 1));
    format(mask);
    const penalty = qrPenalty(rows);
    if (penalty < least) [best, least] = [rows.map(row => [...row]), penalty];
  });
  return best;
}

// Black on white in both modes, with the light edge of 4 that a camera needs.
function qrPicture(text, title) {
  const rows = qrCode(text), size = rows.length + 8;
  const make = (tag, values) => {
    const el = document.createElementNS("http://www.w3.org/2000/svg", tag);
    for (const name in values) el.setAttribute(name, values[name]);
    return el;
  };
  const svg = make("svg", {viewBox:"0 0 " + size + " " + size, role:"img", "aria-label":title, "shape-rendering":"crispEdges", class:"qr"});
  const dark = rows.flatMap((row, y) => [...row.join("").matchAll(/1+/g)].map(({0:run, index}) =>
    "M" + (index + 4) + " " + (y + 4) + "h" + run.length + "v1h-" + run.length + "z"));
  svg.append(make("rect", {width:size, height:size, fill:"#fff"}), make("path", {d:dark.join(""), fill:"#000"}));
  return svg;
}

if (typeof module !== "undefined") module.exports = {qrCode};
