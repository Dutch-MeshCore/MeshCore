// Ported from agessaman/MeshCore (https://github.com/agessaman/MeshCore), observer-firmware-dev 28a57bb2, MIT License.
"use strict";

const Companion = (() => {
  const encoder = new TextEncoder();
  const decoder = new TextDecoder();
  const bytes = (...parts) => Uint8Array.from(parts.flatMap(p => typeof p === "number" ? [p] : [...p]));
  const word = n => bytes(n, n >>> 8, n >>> 16, n >>> 24);
  const hex = data => Array.from(data, b => b.toString(16).padStart(2, "0")).join("");

  function unhex(value, size) {
    if (value.length !== size * 2 || !/^[0-9a-f]+$/i.test(value)) {
      throw Error(T`Enter ${size * 2} hexadecimal characters.`);
    }
    return Uint8Array.from(value.match(/../g), pair => parseInt(pair, 16));
  }

  function text(value, limit) {
    const data = encoder.encode(value);
    if (!value.trim() || value.includes("\0")) throw Error(T`Enter nonempty text.`);
    if (data.length > limit) throw Error(T`Text exceeds ${limit} UTF-8 bytes.`);
    return data;
  }

  // examples/companion_radio/MyMesh.cpp, PUBLIC_GROUP_PSK (decoded).
  const publicChannelKey = "8b3387e9c5cdea6ac9e5edbaa115cd72";
  const byteLength = value => encoder.encode(value).length;
  function hashtag(name) {
    if (!/^#\S/.test(name)) throw Error(T`Enter a name after #.`);
    return hash(text(name, 31));
  }

  // The key of a region follows from its name, on repeaters too. The # in front may be left out.
  function regionKey(name) {
    if (name.startsWith("$")) throw Error(T`Regions that start with $ do not work yet. No repeater can store their key.`);
    return hashtag(name.startsWith("#") ? name : "#" + name);
  }

  function channelAccess({name, secret}) {
    if (secret === publicChannelKey) return "Public";
    // Compare even legacy names that the current editor wouldn't accept.
    if (name.startsWith("#") && hash(encoder.encode(name)) === secret) return "Hashtag";
    return "Shared key";
  }

  function telemetryAccess(policy, flags) {
    const allowed = [0,1,2].map(i => {
      const mode = (policy >> (2*i)) & 3;
      return mode === 2 || (mode === 1 && !!(flags & (2 << i)));
    });
    return allowed.map(value => allowed[0] && value);
  }

  // Plain HTTP on the LAN lacks SubtleCrypto. Channel IDs use the first 16
  // bytes of SHA-256, but HMAC needs the full digest and multiple blocks.
  const hash = input => hex(sha256(input).subarray(0,16));
  function sha256(input) {
    const block = new DataView(new ArrayBuffer(Math.ceil((input.length + 9) / 64) * 64));
    new Uint8Array(block.buffer).set(input);
    block.setUint8(input.length, 128);
    block.setUint32(block.byteLength - 4, input.length * 8);
    const k = [
      0x428a2f98,0x71374491,0xb5c0fbcf,0xe9b5dba5,0x3956c25b,0x59f111f1,0x923f82a4,0xab1c5ed5,
      0xd807aa98,0x12835b01,0x243185be,0x550c7dc3,0x72be5d74,0x80deb1fe,0x9bdc06a7,0xc19bf174,
      0xe49b69c1,0xefbe4786,0x0fc19dc6,0x240ca1cc,0x2de92c6f,0x4a7484aa,0x5cb0a9dc,0x76f988da,
      0x983e5152,0xa831c66d,0xb00327c8,0xbf597fc7,0xc6e00bf3,0xd5a79147,0x06ca6351,0x14292967,
      0x27b70a85,0x2e1b2138,0x4d2c6dfc,0x53380d13,0x650a7354,0x766a0abb,0x81c2c92e,0x92722c85,
      0xa2bfe8a1,0xa81a664b,0xc24b8b70,0xc76c51a3,0xd192e819,0xd6990624,0xf40e3585,0x106aa070,
      0x19a4c116,0x1e376c08,0x2748774c,0x34b0bcb5,0x391c0cb3,0x4ed8aa4a,0x5b9cca4f,0x682e6ff3,
      0x748f82ee,0x78a5636f,0x84c87814,0x8cc70208,0x90befffa,0xa4506ceb,0xbef9a3f7,0xc67178f2
    ];
    const state = [0x6a09e667,0xbb67ae85,0x3c6ef372,0xa54ff53a,0x510e527f,0x9b05688c,0x1f83d9ab,0x5be0cd19];
    const rotate = (x, n) => (x >>> n) | (x << (32 - n));
    const w = new Uint32Array(64);
    for (let offset = 0; offset < block.byteLength; offset += 64) {
      let [a,b,c,d,e,f,g,h] = state;
      for (let i = 0; i < 64; i++) {
        if (i < 16) w[i] = block.getUint32(offset + i * 4);
        else {
          const x = w[i-15], y = w[i-2];
          w[i] = w[i-16] + (rotate(x,7) ^ rotate(x,18) ^ (x >>> 3))
            + w[i-7] + (rotate(y,17) ^ rotate(y,19) ^ (y >>> 10));
        }
        const first = h + (rotate(e,6) ^ rotate(e,11) ^ rotate(e,25)) + ((e & f) ^ (~e & g)) + k[i] + w[i];
        const second = (rotate(a,2) ^ rotate(a,13) ^ rotate(a,22)) + ((a & b) ^ (a & c) ^ (b & c));
        [a,b,c,d,e,f,g,h] = [(first + second) | 0,a,b,c,(d + first) | 0,e,f,g];
      }
      [a,b,c,d,e,f,g,h].forEach((v, i) => state[i] = (v + state[i]) | 0);
    }
    state.forEach((v, i) => block.setUint32(i * 4, v));
    return new Uint8Array(block.buffer, 0, 32);
  }

  function hmac(key, data) {
    // Utils::encryptThenMAC uses a 32-byte secret. Companion channel
    // keys have 16 trailing zeros, already covered by HMAC's key padding.
    const pad = new Uint8Array(64);
    pad.set(key);
    const inner = sha256(bytes(pad.map(b => b ^ 0x36), data));
    return sha256(bytes(pad.map(b => b ^ 0x5c), inner));
  }

  // TransportKey::calcTransportCode: how a packet shows its region. 0000 and FFFF are reserved.
  function transportCode(key, type, payload) {
    const code = hmac(unhex(key,16),bytes(type,payload));
    return Math.max(1,Math.min(0xfffe,code[0] | code[1] << 8));
  }

  // FIPS 197 AES-128. The firmware encrypts each block independently.
  const sbox = unhex(
    "637c777bf26b6fc53001672bfed7ab76ca82c97dfa5947f0add4a2af9ca472c0" +
    "b7fd9326363ff7cc34a5e5f171d8311504c723c31896059a071280e2eb27b275" +
    "09832c1a1b6e5aa0523bd6b329e32f8453d100ed20fcb15b6acbbe394a4c58cf" +
    "d0efaafb434d338545f9027f503c9fa851a3408f929d38f5bcb6da2110fff3d2" +
    "cd0c13ec5f974417c4a77e3d645d197360814fdc222a908846eeb814de5e0bdb" +
    "e0323a0a4906245cc2d3ac629195e479e7c8376d8dd54ea96c56f4ea657aae08" +
    "ba78252e1ca6b4c6e8dd741f4bbd8b8a703eb5664803f60e613557b986c11d9e" +
    "e1f8981169d98e949b1e87e9ce5528df8ca1890dbfe6426841992d0fb054bb16", 256);
  const inverse = new Uint8Array(256);
  sbox.forEach((v, i) => inverse[v] = i);
  const xtime = x => (x << 1) ^ (x & 128 ? 0x11b : 0);

  function inverseMix(state) {
    for (let i = 0; i < 16; i += 4) {
      // Pre-mix opposite rows, then apply the forward MixColumns matrix.
      const even = xtime(xtime(state[i] ^ state[i+2]));
      const odd = xtime(xtime(state[i+1] ^ state[i+3]));
      const a = state[i] ^ even, b = state[i+1] ^ odd;
      const c = state[i+2] ^ even, d = state[i+3] ^ odd;
      const sum = a ^ b ^ c ^ d;
      state[i] = a ^ sum ^ xtime(a ^ b);
      state[i+1] = b ^ sum ^ xtime(b ^ c);
      state[i+2] = c ^ sum ^ xtime(c ^ d);
      state[i+3] = d ^ sum ^ xtime(d ^ a);
    }
  }

  function aesDecrypt(key, ciphertext) {
    const keys = new Uint8Array(176);
    keys.set(key);
    for (let i = 16, rc = 1; i < keys.length; i += 16) {
      for (let j = 0; j < 4; j++) keys[i+j] = keys[i+j-16] ^ sbox[keys[i-4 + (j+1)%4]];
      keys[i] ^= rc;
      rc = xtime(rc);
      for (let j = 4; j < 16; j++) keys[i+j] = keys[i+j-16] ^ keys[i+j-4];
    }
    const plain = new Uint8Array(ciphertext);
    for (let i = 0; i < plain.length; i += 16) {
      const state = plain.subarray(i,i+16);
      for (let j = 0; j < 16; j++) state[j] ^= keys[160+j];
      for (let round = 9; round >= 0; round--) {
        const prev = state.slice();
        for (let j = 0; j < 16; j++) {
          // Inverse ShiftRows and SubBytes, then AddRoundKey.
          state[j] = inverse[prev[(j - 4*(j%4) + 16) % 16]] ^ keys[16*round+j];
        }
        if (round) inverseMix(state);
      }
    }
    return plain;
  }

  function pathHashes(path, data) {
    const width = 1 + (path >> 6), size = (path & 63) * width;
    if (width > 3 || size > data.length || size > 64) throw Error("Invalid companion frame length.");
    const hashes = [];
    for (let i = 0; i < size; i += width) hashes.push(hex(data.slice(i,i+width)));
    return hashes;
  }

  function scopeKey(key) {
    const value = unhex(key, 16);
    if (!value.some(Boolean)) throw Error(T`A scope key cannot be all zeros.`);
    return value;
  }

  // Cayenne LPP records use big-endian measurements and have no length field.
  function telemetry(data) {
    const formats = {
      0:[1,T`Input`], 1:[1,T`Output`], 2:[-2,T`Analog in`,100], 3:[-2,T`Analog out`,100],
      100:[4,T`Sensor`], 101:[2,T`Light`,1,"lx"], 102:[1,T`Presence`], 103:[-2,T`Temperature`,10,"°C"],
      104:[1,T`Humidity`,2,"%"], 113:[-2,T`Acceleration`,1000,"g",3], 115:[2,T`Pressure`,10,"hPa"],
      116:[2,T`Voltage`,100,"V"], 117:[2,T`Current`,1000,"A"], 118:[4,T`Frequency`,1,"Hz"],
      120:[1,T`Level`,1,"%"], 121:[-2,T`Altitude`,1,"m"], 125:[2,T`Concentration`,1,"ppm"],
      128:[2,T`Power`,1,"W"], 130:[4,T`Distance`,1000,"m"], 131:[4,T`Energy`,1000,"kWh"],
      132:[2,T`Direction`,1,"°"], 133:[4,T`Unix time`], 134:[-2,T`Rotation`,100,"°/s",3],
      135:[1,"RGB",1,"",3], 136:[-3,"GPS",10000,"",3], 142:[1,"Switch"]
    };
    const readings = [];
    // A block of the cipher is filled up with zeros.
    for (let i = 0; i < data.length && data.subarray(i).some(Boolean);) {
      const channel = data[i], type = data[i+1];
      const [width, name, scale = 1, unit = "", count = 1] = formats[type] || [];
      const size = Math.abs(width);
      if (!width || i + 2 + size * count > data.length) {
        readings.push(["Raw LPP", hex(data.slice(i))]);
        break;
      }
      i += 2;
      const values = [];
      for (let n = 0; n < count; n++) {
        let value = width < 0 && data[i] >= 128 ? -1 : 0;
        for (let j = 0; j < size; j++) value = value * 256 + data[i++];
        values.push(type === 136 && n === 2 ? value / 100 + " m" : value / scale);
      }
      readings.push([name + " · " + channel, (values.join(", ") + " " + unit).trim()]);
    }
    return readings;
  }

  const optionalByte = value => value === undefined ? [] : [Number(value)];
  const nonce = () => crypto.getRandomValues(new Uint8Array(4));

  const cmd = {
    query: () => bytes(22, 3),
    // The name must not contain "mccli" or "meshcomod": for those apps the radio counts every
    // live message as read (appPrefersLiveAdvance in MyMesh.cpp).
    start: id => bytes(1, id.length, encoder.encode(id), encoder.encode("MeshCore Web")),
    contacts: () => bytes(4),
    next: () => bytes(10),
    channel: index => bytes(31, index),
    setChannel(index, name, secret) {
      const field = new Uint8Array(32);
      field.set(text(name, 31));
      const key = unhex(secret, 16);
      if (!key.some(Boolean)) throw Error(T`A channel secret cannot be all zeros.`);
      return bytes(32, index, field, key);
    },
    clearChannel: index => bytes(32, index, new Uint8Array(48)),
    direct: (prefix, time, body, attempt = 0) => bytes(2, 0, attempt, word(time), unhex(prefix, 6), text(body, 160)),
    group: (index, time, body, sender) => bytes(3, 0, index, word(time), text(body, 158 - byteLength(sender))),
    advert: flood => bytes(7, Number(flood)),
    discover: (filter, tag, prefixOnly = false, since) =>
      bytes(55, prefixOnly ? 0x81 : 0x80, filter, word(tag), since === undefined ? [] : word(since)),
    name: value => bytes(8, text(value, 31)),
    position: (lat, lon) => bytes(14, word(Math.round(lat * 1e6)), word(Math.round(lon * 1e6))),
    radio: (freq, bw, sf, cr, repeat) => bytes(11, word(Math.round(freq * 1000)), word(Math.round(bw * 1000)), sf, cr, optionalByte(repeat)),
    power: dbm => bytes(12, dbm),
    other: (manual, telemetry, policy, multi) => bytes(38, manual, optionalByte(telemetry), optionalByte(policy), optionalByte(multi)),
    tuning: () => bytes(43),
    setTuning: (rx, airtime) => bytes(21, word(Math.round(rx * 1000)), word(Math.round(airtime * 1000))),
    autoAdd: () => bytes(59),
    setAutoAdd: (flags, limit) => bytes(58, flags, optionalByte(limit)),
    repeatRanges: () => bytes(60),
    pathMode: mode => bytes(61, 0, mode),
    // Only for this connection, and not stored. 255 follows the radio again.
    chatPathMode: (mode = 255) => bytes(61, 1, mode),
    clock: () => bytes(5),
    stats: type => bytes(56, type),
    samples: first => bytes(56, 208, word(first)),
    // For this connection, until the next start().
    longPackets: () => bytes(56, 209, 7),
    telemetry: () => bytes(39, 0, 0, 0),
    login: (key, password) => bytes(26, unhex(key,32), password === "" ? [] : text(password,15)),
    logout: key => bytes(29, unhex(key,32)),
    status: key => bytes(27, unhex(key,32)),
    remoteTelemetry: key => bytes(39, 0, 0, 0, unhex(key,32)),
    // With the mask that a guest gets (handleRequest of the repeater), and random bytes so that no two are the same.
    guestTelemetry: (key, random = nonce()) => bytes(50, unhex(key,32), 3, 255, 0, 0, 0, random),
    owner: key => bytes(50, unhex(key,32), 7),
    anonOwner({key, path = 0, raw}) {
      // The repeater only accepts direct packets. Reverse hops, keeping each
      // multi-byte hash intact. Unknown keys use the radio's zero-hop slot.
      if (path === 255) throw Error(T`Log in to the repeater or learn a direct path first.`);
      const hashes = pathHashes(path, raw ? raw.subarray(36,100) : []);
      const reply = hashes.reverse().map(hash => unhex(hash,1 + (path >> 6)));
      return bytes(57, unhex(key,32), 2, hashes.length ? path : 0, ...reply);
    },
    neighbors: (key, offset = 0, random = nonce()) =>
      bytes(50, unhex(key,32), 6, 0, 10, offset, offset >> 8, 0, 6, random),
    acl: (key, random = nonce()) => bytes(50, unhex(key,32), 5, 0, 0, random),
    localCli(command) {
      const data = text(command,175);
      if (data.length < 2 || /[\r\n]/.test(command)) throw Error(T`Enter one command of at least two bytes.`);
      return bytes(66, data);
    },
    cli: (prefix, time, command) => bytes(2, 1, 0, word(time), unhex(prefix,6), text(command,160)),
    pin: value => bytes(37, word(value)),
    variables: () => bytes(40),
    setVariable(name, value) {
      if (/[:,]/.test(name) || value.includes(",")) throw Error("Invalid variable format.");
      return bytes(41, text(name + ":" + value, 175));
    },
    advertPath: key => bytes(42, 0, unhex(key, 32)),
    findPath: key => bytes(52, 0, unhex(key, 32)),
    // The hash size of a trace is a power of two (Mesh::onRecvPacket), so 3 bytes do not exist.
    trace(tag, hashes, size) {
      if (size !== 1 && size !== 2) throw Error("Invalid trace hash size.");
      return bytes(36, word(tag), word(0), size - 1, ...hashes.map(hash => unhex(hash, size)));
    },
    scope: () => bytes(64),
    setScope(name, key) {
      if (!name && !key) return bytes(63);
      const field = new Uint8Array(31);
      field.set(text(name, 30));
      return bytes(63, field, scopeKey(key));
    },
    sessionScope: key => key === null ? bytes(54, 1) : bytes(54, 0, key ? scopeKey(key) : []),
    // Of this radio. The answer holds it, so it goes nowhere but into a file that the user asked for.
    privateKey: () => bytes(23),
    setPrivateKey: secret => bytes(24, unhex(secret,64)),
    reboot: () => bytes(19, encoder.encode("reboot")),
    factoryReset: () => bytes(51, encoder.encode("reset")),
    battery: () => bytes(20),
    time: seconds => bytes(6, word(seconds)),
    lookup: key => bytes(30, unhex(key, 32)),
    reset: key => bytes(13, unhex(key, 32)),
    remove: key => bytes(15, unhex(key, 32)),
    share: key => bytes(16, unhex(key, 32)),
    add: contact => bytes(9, contact.raw.slice(1)),
    contact({key, raw, path = 255}, {name, type, favorite, reset, route}) {
      // CMD_ADD_UPDATE_CONTACT replaces the record. Omit lastmod so the
      // radio timestamps the edit for other clients' incremental sync.
      const data = raw ? raw.slice(0,144) : new Uint8Array(144);
      data[0] = 9;
      if (!raw) {
        const publicKey = unhex(key,32);
        if (!publicKey.some(Boolean)) throw Error(T`A public key cannot be all zeros.`);
        data.set(publicKey,1);
        data[35] = path;
      }
      if (!raw || type !== undefined) {
        if (![1,2,3,4].includes(type)) throw Error(T`Choose a contact type.`);
        data[33] = type;
      }
      if (favorite !== undefined) data[34] = (data[34] & ~1) | (favorite ? 1 : 0);
      if (reset) data[35] = 255;
      if (route) {
        data[35] = (route.size - 1) << 6 | route.hashes.length;
        data.fill(0,36,100);
        data.set(bytes(...route.hashes.map(hash => unhex(hash,route.size))),36);
      }
      if (!raw || name !== undefined) {
        data.fill(0,100,132);
        data.set(text(name,31),100);
      }
      return data;
    },
    // A new contact with all that a saved file has of it. path: its hashes, or nothing if unknown.
    whole({key, name, type, flags, path, lat, lon, advert}) {
      const hashes = path ? path.split(",") : [], width = (hashes[0]?.length || 2) / 2;
      const data = cmd.contact({key, path:path === undefined ? 255 : (width - 1) << 6 | hashes.length},{type,name});
      data[34] = flags;
      data.set(hashes.flatMap(hash => [...unhex(hash,width)]),36);
      data.set(bytes(word(advert),word(Math.round(lat * 1e6)),word(Math.round(lon * 1e6))),132);
      return data;
    },
    addNearby: ({key,type}, name) => cmd.contact({key,path:0},{type,name}),
    flags(contact, mask, value) {
      const data = cmd.contact(contact,{});
      data[34] = (contact.flags & ~mask) | (value & mask);
      return data;
    }
  };

  // The radio sends each packet with the time that it heard it and its frequency error, and a long one in parts. Other
  // firmware and other radio chips do less, see
  // docs/companion_rx_log_reference.md.
  class LongPackets {
    // The bytes of a frame that came in at `at`, in ms. A packet looks like any other (code 0x88), and there is none until
    // its last part. After that `late` is how many ms ago the radio heard it, and `offset` the frequency error in Hz.
    join(data, at) {
      const b = new Uint8Array(data), measured = b[0] === 0xd3, timed = measured || b[0] === 0xd2, head = measured ? 14 : timed ? 10 : 6;
      const time = i => new DataView(b.buffer, b.byteOffset).getUint32(i, true);
      this.late = 0;
      this.offset = undefined;
      if (b[0] === 24 && b[1] === 209 && b.length >= 8) {
        this.least = undefined;
        this.clock(time(4), at);
      }
      if (b[0] !== 0xd1 && !timed) return b;
      const number = b[3], size = b[4], from = b[5];
      if (from === 0) this.part = {number, frame:new Uint8Array(3 + size), next:0};
      const part = this.part;
      if (b.length <= head || !part || part.number !== number || part.next !== from || from + b.length - head > size) {
        this.part = undefined;
        return;
      }
      if (timed) this.clock(time(6), at);
      if (from === 0) part.frame.set([0x88, b[1], b[2]]);
      part.frame.set(b.subarray(head), 3 + from);
      part.next += b.length - head;
      if (part.next < size) return;
      this.part = undefined;
      if (measured && time(10) !== 0x80000000) this.offset = time(10) | 0;
      return part.frame;
    }

    // The quickest frame tells how the two clocks lie. They can run apart by 100 ppm.
    clock(ms, at) {
      const first = this.least === undefined, now = first ? ms : this.ms + (ms - this.ms | 0), lag = at - now;
      this.least = first ? lag : Math.min(lag, this.least + (at - this.at) * 1e-4);
      this.ms = now;
      this.at = at;
      this.late = lag - this.least;
    }
  }

  function parse(data) {
    const b = new Uint8Array(data);
    const view = new DataView(b.buffer);
    const u32 = i => view.getUint32(i, true);
    const string = (i, end) => decoder.decode(b.subarray(i, end)).split("\0")[0];
    const code = b[0];
    function need(size) {
      if (b.length < size || b.length > (code === 0x88 ? 258 : 176)) throw Error("Invalid companion frame length.");
    }
    need(1);
    switch (code) {
      case 1: return {code, error: b[1]};
      case 13: {
        need(2);
        const version = b[1], info = {code, version};
        if (version >= 3 && b.length >= 80) Object.assign(info, {
          maxContacts:b[2]*2, maxChannels:b[3], pin:u32(4), build:string(8,20), model:string(20,60), firmware:string(60,80)
        });
        if (version >= 9 && b.length >= 81) info.repeat = !!b[80];
        if (version >= 10 && b[81] < 3) info.pathMode = b[81];
        return info;
      }
      case 5:
        need(58);
        return {code, type:b[1], power:view.getInt8(2), maxPower:b[3], key:hex(b.slice(4,36)),
          lat:view.getInt32(36,true)/1e6, lon:view.getInt32(40,true)/1e6, multi:b[44], policy:b[45],
          telemetry:b[46], manual:b[47], freq:u32(48)/1000, bw:u32(52)/1000, sf:b[56], cr:b[57], name:string(58)};
      case 14: need(65); return {code, secret:b.slice(1,65)};
      case 0x80: case 0x81: case 0x8f:
        need(33);
        return {code, key:hex(b.slice(1,33))};
      case 3: case 0x8a:
        need(148);
        return {code, key:hex(b.slice(1,33)), type:b[33], flags:b[34], path:b[35], name:string(100,132),
          advert:u32(132), lat:view.getInt32(136,true)/1e6, lon:view.getInt32(140,true)/1e6, modified:u32(144), raw:b};
      case 18:
        need(50);
        return {code, index:b[1], name:string(2,34), secret:hex(b.slice(34,50)), tag:hash(b.slice(34,50))};
      case 7: case 8: case 16: case 17: {
        const direct = code === 7 || code === 16;
        const start = code >= 16 ? 4 : 1;
        const offset = start + (direct ? 6 : 1);
        need(offset + 6);
        const type = b[offset+1];
        const signed = direct && type === 2;
        if (signed) need(offset + 10);
        return {code, snr:start === 4 ? view.getInt8(1)/4 : null,
          id:direct ? hex(b.slice(start,offset)) : b[start], path:b[offset], type, time:u32(offset+2),
          sender:signed ? hex(b.slice(offset+6,offset+10)) : null, body:string(offset + (signed ? 10 : 6))};
      }
      case 6: need(10); return {code, flood:!!b[1], ack:u32(2), timeout:u32(6)};
      case 0x82: return {code, ack:u32(1), trip:u32(5)};
      case 9: need(5); return {code, time:u32(1)};
      case 12:
        need(3);
        return {code, mv:view.getUint16(1,true), ...(b.length >= 11 ? {used:u32(3), total:u32(7)} : {})};
      case 21: {
        const variables = new Map();
        for (const pair of string(1).split(",")) {
          const i = pair.indexOf(":");
          if (i > 0) variables.set(pair.slice(0,i), pair.slice(i+1));
        }
        return {code, variables};
      }
      case 22: {
        need(6);
        return {code, time:u32(1), path:b[5], hashes:pathHashes(b[5], b.subarray(6))};
      }
      case 23: need(9); return {code, rx:u32(1)/1000, airtime:u32(5)/1000};
      case 24:
        need(2);
        if (b[1] === 0) {
          need(11);
          return {code, type:0, mv:view.getUint16(2,true), uptime:u32(4), errors:view.getUint16(8,true), queue:b[10]};
        }
        if (b[1] === 1) {
          need(14);
          return {code, type:1, noise:view.getInt16(2,true), rssi:view.getInt8(4), snr:view.getInt8(5)/4,
            txAir:u32(6), rxAir:u32(10)};
        }
        if (b[1] === 2) {
          need(30);
          return {code, type:2, received:u32(2), sent:u32(6), txFlood:u32(10), txDirect:u32(14),
            rxFlood:u32(18), rxDirect:u32(22), errors:u32(26)};
        }
        // The samples of 5 minutes that the radio keeps. 0 is unknown. A later layout has another version.
        if (b[1] === 208 && b[2] === 1) {
          need(18 + 30 * b[17]);
          const step = view.getUint16(3,true), samples = Array.from({length:b[17]}, (_, i) => {
            const at = 18 + 30 * i, u16 = n => view.getUint16(at + n,true), rssi = view.getInt8(at + 3) || undefined;
            const percent = tenths => tenths / step * 10;
            return {mv:u16(0) || undefined, noise:view.getInt8(at + 2) || undefined, rssi, snr:rssi && view.getInt8(at + 4)/4,
              own:percent(u16(6)), used:percent(u16(6) + u16(8)), received:u16(10), sent:u16(12), errors:u16(14), free:u16(16) || undefined,
              channels:u16(18), directs:u16(20), adverts:u16(22), acks:u16(24), requests:u16(26), others:u16(28)};
          });
          return {code, type:208, step, count:u32(5), since:u32(9), first:u32(13), samples};
        }
        return {code, type:b[1]};
      case 25: need(2); return {code, flags:b[1], limit:b[2]};
      case 26: {
        const ranges = [];
        for (let i = 1; i < b.length; i += 8) {
          need(i + 8);
          ranges.push([u32(i)/1000, u32(i+4)/1000]);
        }
        return {code, ranges};
      }
      case 28:
        if (b.length === 1) return {code, name:"", key:""};
        need(48);
        return {code, name:string(1,32), key:hex(b.slice(32,48))};
      case 29: return {code, body:string(1)};
      case 0x85:
        need(8);
        return {code, prefix:hex(b.slice(2,8)), admin:!!(b[1] & 1),
          ...(b.length >= 12 ? {time:u32(8), permissions:b[12], level:b[13]} : {})};
      case 0x86: case 0x87:
        need(8);
        return {code, prefix:hex(b.slice(2,8)), data:b.slice(8)};
      case 0x88:
        return {code, rx:rxPath(b), raw:b};
      case 0x89: {
        need(12);
        const width = 1 << (b[3] & 3), end = 12 + b[2], count = b[2] / width;
        need(end + count + 1);
        const hashes = [];
        for (let i = 12; i < end; i += width) hashes.push(hex(b.slice(i,i+width)));
        // How well each repeater heard the one before it, and how well this radio heard the last one.
        const snrs = Array.from({length:count},(_,i) => view.getInt8(end+i)/4);
        return {code, tag:u32(4), hashes, snrs, snr:view.getInt8(end+count)/4};
      }
      case 0x8d: {
        need(10);
        const out = {path:b[8], hashes:pathHashes(b[8],b.subarray(9))};
        const at = 9 + out.hashes.length * (1 + (b[8] >> 6));
        need(at + 1);
        return {code, prefix:hex(b.slice(2,8)), out, back:{path:b[at], hashes:pathHashes(b[at],b.subarray(at+1))}};
      }
      case 0x8c:
        need(6);
        // Tag 0 is a line about a firmware update (MyMesh::pushCompanionOtaProgressLine). Never something from the
        // mesh, see mayForwardResponse() in CompanionOtaLine.h.
        return {code, tag:u32(2), data:b.slice(6), ...(b[1] || u32(2) ? {} : {line:string(6)})};
      case 0x8e: {
        // Control pushes include unrelated traffic. Ignore malformed discovery payloads.
        if ((b[4] & 0xf0) !== 0x90 || (b.length !== 18 && b.length !== 42)) return {code};
        return {code, snrIn:view.getInt8(1)/4, rssi:view.getInt8(2), path:b[3],
          type:b[4] & 15, snrOut:view.getInt8(5)/4, tag:u32(6), key:hex(b.slice(10))};
      }
      case 0x8b:
        need(8);
        return {code, prefix:hex(b.slice(2,8)), readings:telemetry(b.slice(8)), data:b.slice(8)};
      default: return {code};
    }
  }

  function contactPath(contact) {
    if (!(contact.path & 63) || contact.path >= 192 || (contact.path & 63) * (1 + (contact.path >> 6)) > 64) return [];
    return pathHashes(contact.path, contact.raw.subarray(36,100));
  }

  function ownerInfo(data, anonymous = false) {
    // The tag is already in the push header. Anonymous replies start with
    // the remote clock. AES padding follows the last line of owner info.
    const body = new TextDecoder("utf-8",{fatal:true}).decode(data.subarray(anonymous ? 4 : 0)).replace(/\0+$/, "");
    const lines = body.split("\n");
    const firmware = anonymous ? undefined : lines.shift();
    const name = lines.shift();
    if (!lines.length || !name?.trim() || body.includes("\0") || (!anonymous && !firmware.trim())) {
      throw Error("Invalid owner response.");
    }
    return {firmware, name, owner:lines.join("\n")};
  }

  // Packet::calculatePacketHash hashes the type byte and the entire payload,
  // including address and MAC. TRACE also hashes path_len (uint16_t on the MCU).
  function packetHash(type, payload, path = 0) {
    const data = type === 9 ? bytes(type,path,path >>> 8,payload) : bytes(type,payload);
    return hex(sha256(data).subarray(0,8)).toUpperCase();
  }

  // logRxRaw runs even before packet validation. Accept v1 text packets only.
  function rxPath(b) {
    const header = b[3], type = header >> 2, group = type === 5;
    if (!group && type !== 2) return;
    const route = header & 3, direct = route >= 2;
    const i = route === 0 || route === 3 ? 8 : 4;
    const path = b[i], size = (path & 63) * (1 + (path >> 6));
    const start = i + 1 + size, length = b.length - start - (group ? 3 : 4);
    if (path >= 192 || size > 64 || length < 16 || length % 16) return;
    const signed = n => n < 128 ? n : n - 256;
    return {packetHash:packetHash(type,b.subarray(start)), type, code:i === 8 ? b[4] | b[5] << 8 : 0, body:b.subarray(start), path, hashes:pathHashes(path,b.subarray(i+1)),
      group, direct, length, payload:b.subarray(start + (group ? 1 : 2)),
      address:hex(b.slice(start,start+(group ? 1 : 2))), snr:signed(b[1])/4, rssi:signed(b[2])};
  }

  const repeatWindow = 30000;
  function channelText(message) {
    // Received channel frames already include the sender and separator.
    return message.fromName === undefined ? message.body : message.fromName + ": " + message.body;
  }

  function cipherLength(message) {
    const size = byteLength(channelText(message)) + (message.sender ? 9 : 5);
    return Math.ceil(size / 16) * 16;
  }

  function matchesGroup(message, rx, slot) {
    if (!slot || slot.tag !== message.channel || slot.tag.slice(0,2) !== rx.address) return false;
    if (rx.length !== cipherLength(message)) return false;
    const key = unhex(slot.secret,16), encrypted = rx.payload.subarray(2);
    const mac = hmac(key,encrypted);
    if ((mac[0] ^ rx.payload[0]) | (mac[1] ^ rx.payload[1])) return false;
    const plain = aesDecrypt(key,encrypted);
    // BaseChatMesh accepts the low two attempt bits. Our own sends use zero.
    if (plain[4] > (message.fromName === undefined ? 3 : 0)) return false;
    const expected = bytes(word(message.time),plain[4],encoder.encode(channelText(message)));
    return plain.every((b,i) => b === (expected[i] ?? 0));
  }

  function matchesDirect(message, rx, self, notice) {
    if (!notice || rx.serial <= notice.start || rx.serial > notice.end ||
        notice.at - rx.at >= 5000 || notice.at < rx.at) return false;
    if (rx.address !== self.key.slice(0,2) + message.id.slice(0,2) ||
        rx.length !== cipherLength(message) || (message.snr != null && rx.snr !== message.snr)) return false;
    // Mesh::onRecvPacket only dispatches a direct route on its final leg.
    return rx.direct ? message.path === 255 && !rx.hashes.length : rx.path === message.path;
  }

  // Persist only display data. Repeated logs of one route count once, even
  // if signal levels change. A direct suffix and a flood are distinct routes.
  function addReception(message, rx, at, hop) {
    const path = rx.hashes.join(".");
    const rows = message.receptions ??= [];
    message.region ??= rx.region;
    if (rows.length >= 8 || rows.some(r => r.direct === rx.direct && r.path === path)) return;
    message.packetHash = rx.packetHash;
    rows.push({path,direct:rx.direct,snr:rx.snr,rssi:rx.rssi,at,hop});
    return message;
  }

  // One tracker per connection. Preserve RX order across bursts of waiting
  // pushes, even when several logs have the same wall-clock timestamp.
  class ReceptionTracker {
    constructor() {
      this.logs = [];
      this.incoming = [];
      this.notices = [];
      this.serial = this.lastNotice = 0;
    }

    synced() {
      this.live = true;
      this.notices.length = 0;
    }

    waiting(at) {
      // On overflow, suspend inference until the queue is empty again.
      if (this.notices.length === 64) {
        this.live = false;
        return;
      }
      this.notices.push({at,start:this.lastNotice,end:this.serial});
      this.lastNotice = this.serial;
    }

    prune(at) {
      this.logs = this.logs.filter(rx => at - rx.at < repeatWindow);
      this.incoming = this.incoming.filter(entry => at - entry.at < repeatWindow);
    }

    track(message, at) {
      if (this.incoming.length === 128) this.incoming.shift();
      this.incoming.push({message,at});
    }

    log(rx, slots, at) {
      this.prune(at);
      const known = this.incoming.find(e => e.message.packetHash === rx.packetHash);
      if (known) return addReception(known.message,rx,at);
      // A shorter copy can fit the log frame even if the first one didn't.
      if (rx.group) {
        const pending = this.incoming.find(({message:m}) =>
          !m.packetHash && matchesGroup(m,rx,slots[m.id]));
        if (pending) return addReception(pending.message,rx,at);
      }
      if (this.logs.length === 128) this.logs.shift();
      this.logs.push({...rx,at,serial:++this.serial});
    }

    // True if the log has the packet of this channel message, encrypted with the key that we know for its slot.
    proves(message, slots) {
      const slot = slots[message.id], known = {...message,channel:slot?.tag};
      return this.logs.some(rx => rx.group && matchesGroup(known,rx,slot));
    }

    match(message, self, slots, at) {
      // One FIFO notification per queued item, including CLI and group data.
      // Before the first empty reply, the queue may include offline messages.
      const notice = this.live && this.notices.shift();
      if (message.body === undefined || message.type === 1) return;
      this.prune(at);
      const group = typeof message.id === "number";
      if (group) message.channel = slots[message.id]?.tag;
      const matches = new Set();
      for (const rx of this.logs) {
        if (rx.group !== group || matches.has(rx.packetHash)) continue;
        if (group ? matchesGroup(message,rx,slots[message.id]) : matchesDirect(message,rx,self,notice)) {
          matches.add(rx.packetHash);
        }
      }
      if (matches.size === 1) {
        const [hash] = matches;
        for (const rx of this.logs) {
          if (rx.packetHash === hash) addReception(message,rx,rx.at);
        }
        this.logs = this.logs.filter(rx => rx.packetHash !== hash);
        this.track(message,message.receptions[0].at);
      } else if (!this.live && !this.notices.length) {
        message.offline = true;
      } else if (group && !matches.size) {
        this.track(message,at);
      }
    }
  }

  function repeatHop(message, rx) {
    if (!rx.direct) return rx.hashes.at(-1);
    // Mesh::removeSelfFromPath removes a prefix. The last removed hash
    // identifies the forwarding hop, even on the final (empty) leg.
    const path = message.outPath;
    if (!path) return null;
    const removed = path.length - rx.hashes.length;
    if (removed > 0 && rx.hashes.every((h,i) => path[removed+i] === h)) return path[removed-1];
  }

  function recordRepeat(watching, rx, self, slots, at) {
    let match, hop, candidates = 0;
    for (const m of watching) {
      if (!m.receptions || at < m.sentAt || at - m.sentAt >= repeatWindow || rx.group !== (typeof m.id === "number")) continue;
      if (m.packetHash && m.packetHash !== rx.packetHash) continue;
      if (rx.group) {
        if (rx.direct || (!m.packetHash && !matchesGroup(m,rx,slots[m.id]))) continue;
      } else {
        if (rx.length !== cipherLength(m) || rx.direct === m.flood ||
            rx.address !== m.id.slice(0,2) + self.key.slice(0,2)) continue;
        // Older history used a partial payload digest for sent DMs.
        if (!m.packetHash && m.packet && m.packet !== hash(rx.payload)) continue;
      }
      const last = repeatHop(m,rx);
      if (last === undefined) continue;
      if (m.packetHash) return addReception(m,rx,at,last);
      match = m;
      hop = last;
      candidates++;
    }
    if (candidates === 1) return addReception(match,rx,at,hop);
  }

  function remoteStatus(data, room) {
    const view = new DataView(data.buffer,data.byteOffset,data.length);
    const u16 = i => view.getUint16(i,true), i16 = i => view.getInt16(i,true), u32 = i => view.getUint32(i,true);
    if (data.length < 44) throw Error("Incomplete status response.");
    const stats = {mv:u16(0), queue:u16(2), noise:i16(4), rssi:i16(6), received:u32(8), sent:u32(12),
      txAir:u32(16), uptime:u32(20), txFlood:u32(24), txDirect:u32(28), rxFlood:u32(32), rxDirect:u32(36),
      errors:u16(40), snr:i16(42)/4};
    if (data.length >= 48) Object.assign(stats,{directDups:u16(44), floodDups:u16(46)});
    if (data.length >= 52) {
      if (room) Object.assign(stats,{posted:u16(48), pushes:u16(50)});
      else stats.rxAir = u32(48);
    }
    if (!room && data.length >= 56) stats.rxErrors = u32(52);
    return stats;
  }

  function neighbors(data) {
    const view = new DataView(data.buffer,data.byteOffset,data.length);
    if (data.length < 4) throw Error("Incomplete neighbors response.");
    const total = view.getUint16(0,true), count = view.getUint16(2,true), rows = [];
    // replies arrive AES-block padded, so ignore bytes past the counted entries
    if (count > total || data.length < 4 + count*11) throw Error("Invalid neighbor count.");
    for (let i = 4; i < 4 + count*11; i += 11) {
      rows.push({prefix:hex(data.slice(i,i+6)), age:view.getUint32(i+6,true), snr:view.getInt8(i+10)/4});
    }
    return {total, rows};
  }

  function acl(data) {
    const rows = [];
    // drop AES block padding: partial or all-zero trailing entries
    for (let i = 0; i + 7 <= data.length; i += 7) {
      if (data.subarray(i,i+7).some(b => b)) rows.push({prefix:hex(data.slice(i,i+6)), permissions:data[i+6]});
    }
    return rows;
  }
  return {cmd, parse, hex, telemetry, pathHashes, hashtag, regionKey, publicChannelKey, byteLength, channelAccess, telemetryAccess, contactPath, packetHash, ReceptionTracker, LongPackets, remoteStatus, neighbors, acl, ownerInfo,
    aesDecrypt, hmac, transportCode, cipherLength, repeatWindow, recordRepeat};
})();
if (typeof module !== "undefined") module.exports = Companion;
