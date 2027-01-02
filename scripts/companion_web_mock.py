#!/usr/bin/env python3
# Ported from agessaman/MeshCore (https://github.com/agessaman/MeshCore), observer-firmware-dev 28a57bb2, MIT License.
"""Loopback radio at http://127.0.0.1:8080. Web password meshcore, remote admin or guest.
Requires the Python cryptography package for encrypted radio packets.

It has two browser places, and a message history that each client id reads at its own pace.
A test drives it with POST /mock and a JSON object, see Mock.control. The rest answers as CompanionWebServer.cpp does.
"""

import argparse
import asyncio
import base64
from collections import deque
from contextlib import suppress
import hashlib
import hmac
from http import HTTPStatus
from http.cookies import SimpleCookie
import json
import math
import re
import secrets
import struct
import time
from urllib.parse import parse_qs, urlsplit

from cryptography.hazmat.primitives.ciphers import Cipher, algorithms, modes

from generate_companion_web import shipped_page, compress, etag, policy

PROTOCOL = "meshcore-companion-v1"
BROWSER_PLACES = 2
WAITING = bytes([0x83])
OK = bytes([0])
UNSUPPORTED = bytes([1, 1])
MISSING = bytes([1, 2])
STORAGE = bytes([1, 5])
DISABLED = bytes([15])
INVALID = bytes([1, 6])
# Command codes this mock knows. Any other code gets "unsupported command", as on the radio.
COMMANDS = {1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 19, 20, 21, 22, 23, 24, 26, 27, 29, 30, 31, 32,
            36, 37, 38, 39, 40, 41, 42, 43, 50, 51, 52, 54, 55, 56, 57, 58, 59, 60, 61, 63, 64, 66}
ONLY_LOCAL = "ERR: only over USB or Bluetooth"
# CompanionWebServer.cpp and CompanionWebRequestLimit.h.
MAX_BODY, MAX_REQUEST, MAX_FIRST_LINE, MAX_HEADERS, MAX_FIELDS = 512, 3072, 128, 40, 4
FORM = "application/x-www-form-urlencoded"
SAFETY = {"X-Content-Type-Options": "nosniff", "X-Frame-Options": "DENY", "Referrer-Policy": "no-referrer"}
# MyMesh::handleCommand: settings the companion has no field for.
UNSUPPORTED_KEYS = ("agc.reset.interval", "txdelay", "direct.txdelay")
# CompanionFilter.cpp help texts.
FILTER_HELP = "> filter [ help | on | off | reset | stats | malformed | age | path | sender | text ]"
FILTER_STATS_HELP = "> filter stats [ malformed | age | path | sender | text ]"
FILTER_PATH_HELP = "> filter path [ list | add | remove ] <hex prefix, 2-8 digits>"
FILTER_RULE_HELP = "> filter sender|text [ list | add <pattern> [secs] [prob] | remove <pattern> ]"
FILTER_SIG_HELP = "> filter sig [ list | get <n> | remove <n> | add ] sender=<p> text=<p> path=<hex> hops=<n or n-m>"
FILTER_ALLOW_HELP = "> filter allow [ list | add <sender> | remove <sender> ]"
FILTER_GROUPS = {"limits": "> filter [age|echo]\n> filter stats [age|echo]",
                 "route": "> filter [path|key|forged]\n> filter stats [path|key|forged]",
                 "content": "> filter [sender|text|sig|allow|malformed]\n> filter stats [sender|text|sig|allow|malformed]"}
# ForgedHops.h and KeyRules.h, shared with the repeater.
FILTER_PLACES, FILTER_LONGEST = 64, {"sender": 48, "text": 64}   # an ESP32, SenderRules.h
FILTER_FORGED_HELP = "> filter forged [ list [from] | clear | add <hash,hash,...> | remove <hash,...> | run <2-8> ]"
FILTER_KEY_HELP = "> filter key [ list [from] | clear | add <hex 8-16 digits> [secs] | remove <hex> ]"
FILTER_REPLY = 158


def now():
    return int(time.time())


def contact(seed, name, kind, hops, flags=0, prefix=b"", place=(47.5, -122.25)):
    key = prefix + bytes([seed]) * (32 - len(prefix))
    return struct.pack("<32sBBB64s32sIiiI", key, kind, flags, hops, b"\x12\x34", name.encode(),
                       now() - 300, round(place[0] * 1e6), round(place[1] * 1e6), now())


def channel(name, key):
    return struct.pack("<32s16s", name.encode(), key)


def message(source, body, legacy=False, path=2, kind=0, timestamp=None):
    direct = isinstance(source, bytes)
    code = (7 if legacy else 16) + (0 if direct else 1)
    meta = b"" if legacy else bytes([245, 0, 0])
    target = source[:6] if direct else bytes([source])
    return bytes([code]) + meta + target + struct.pack("<BBI", path, kind, timestamp if timestamp is not None else now()) + body.encode()


def encrypted(secret, plain):
    # Utils::encryptThenMAC, with zero padding only on a partial last block.
    aes = Cipher(algorithms.AES(secret[:16]), modes.ECB()).encryptor()
    ciphertext = aes.update(plain + bytes(-len(plain) % 16)) + aes.finalize()
    return hmac.digest(secret.ljust(32, b"\0"), ciphertext, "sha256")[:2] + ciphertext


def group_payload(secret, timestamp, text):
    return hashlib.sha256(secret).digest()[:1] + encrypted(secret, timestamp + b"\0" + text)


class Remote:
    def __init__(self, room):
        self.room = room
        self.password = b"admin"
        self.role = None
        self.values = {"name": "Camp" if room else "Summit", "radio": "915.125,62.5,8,5", "tx": "17",
                       "advert.interval": "120", "flood.max": "10", "repeat": "on"}
        self.refusal = None  # what "neighbor.remove" answers instead, as from a node that cannot do it
        self.neighbors = [struct.pack("<6sIb", bytes([i])*6, 30*i, 8-i*3) for i in range(1, 13)]

    def cli(self, command):
        if command == "ver":
            return "> Mock 1.0"
        if command == "advert":
            return "OK - Advert sent"
        if command in ("reboot", "timeout"):
            return None
        if command.startswith("neighbor.remove "):
            if self.refusal:
                return self.refusal
            # CommonCLI::handleCommand and Utils::fromHex: only an odd number of digits is an error.
            digits = command[16:]
            if len(digits) % 2:
                return "ERR: bad pubkey"
            prefix = bytes.fromhex(digits)
            self.neighbors = [row for row in self.neighbors if not row.startswith(prefix)]
            return "OK"
        if command.startswith("password "):
            self.password = command[9:].encode()
            return "password now: " + command[9:]
        if command.startswith("get ") and command[4:] in self.values:
            return "> " + self.values[command[4:]]
        if command.startswith("set "):
            key, _, value = command[4:].partition(" ")
            if key in self.values and value:
                self.values[key] = value
                return "OK - reboot to apply" if key == "radio" else "OK"
        return "Unknown command"

    def response(self, code, key, arg, tag):
        prefix = key[:6]
        header = struct.pack("<BBI", 0x8c, 0, tag)
        owner = (self.values["name"] + "\nTrail crew\n<radio>").encode()
        if code == 57:
            return header + pad(struct.pack("<I", now()) + owner) if not self.room else None
        if code == 26:
            if arg not in (self.password, b"guest", b""):
                return bytes([0x86, 0]) + prefix
            self.role = 3 if arg == self.password else 0
            return bytes([0x85, int(self.role == 3)]) + prefix + struct.pack("<IBB", now(), self.role, 2)
        if self.role is None:
            return None
        if code == 27:
            common = struct.pack("<HHhh8IHhHH", 4085, 1, -113, -96, 12049, 875, 502, 135780,
                                 512, 363, 8231, 3818, 0, -13, 5, 34)
            extra = struct.pack("<HH", 123, 420) if self.room else struct.pack("<II", 4506, 12)
            return bytes([0x87, 0]) + prefix + common + extra
        if code == 39:
            return bytes([0x8b, 0]) + prefix + pad(bytes.fromhex("00 74 0198 01 67 00d7 01 68 5a"))
        if arg[:1] == b"\x03" and len(arg) == 9:
            # Guests get the battery and the temperature of the chip only: the second byte is what may not be asked.
            sensors = "" if self.role == 0 or arg[1] == 0xff else "01 68 5a"
            return header + pad(bytes.fromhex("00 74 0198 01 67 00d7" + sensors))
        if not self.room and arg == b"\x07":
            return header + pad(b"Mock 1.0\n" + owner)
        if arg[:3] == bytes([5, 0, 0]) and self.role == 3:
            return header + pad(bytes([99])*6 + bytes([3]) + (b"" if self.room else bytes([1])*7))
        if not self.room and arg[:2] == bytes([6, 0]) and len(arg) == 11 and arg[5:7] == bytes([0, 6]):
            offset = int.from_bytes(arg[3:5], "little")
            entries = self.neighbors
            rows = entries[offset:offset+arg[2]]
            return header + pad(struct.pack("<HH", len(entries), len(rows)) + b"".join(rows))
        return None


def pad(body):
    # firmware decrypts AES-ECB replies without unpadding: 4 skipped tag bytes + body fill whole blocks
    return body + bytes(-(len(body) + 4) % 16)


class Radio:
    def __init__(self, password="meshcore", clients=None):
        self.password = password
        # Writer of each connected browser to its client id.
        self.clients = {} if clients is None else clients
        self.settings = {"buzzer": "on", "ui.auto_off_delay": "15", "ui.auto_off_keep_msgs": "0",
                         "ui.auto_off_blank": "0", "ui.show_clock": "0", "ui.backlight_delay": "15", "ui.backlight_on_keys": "0",
                         "ui.backlight_on_msgs": "0", "ui.gps_action": "toggle", "ui.nd_name": "1", "ui.max_partial": "0",
                         "af": "1", "dutycycle": "50.0% (manual)", "int.thresh": "0", "rxdelay": "0", "multi.acks": "0", "cad": "on",
                         "radio.rxgain": "on", "radio.fem.rxgain": "on", "wifi.ssid": "Trail Wi-Fi",
                         "wifi.enabled": "1", "tz.offset": "1.0", "snmp": "off",
                         "ble.enabled": "0", "ntp": "off", "ntp.server": "pool.ntp.org"}
        self.mesh_clock = "off"
        self.gps = {"on": True, "period": 60, "firstfix": 0}  # None: a board without
        self.multiplier, self.battery = 1.5, 3910  # 0: a board without. The voltage goes with it.
        self.web = True  # web.enabled, see Mock.set_web
        self.login = True  # web.login, see Mock.set_login
        self.on_web = self.on_login = None
        self.ota = ""
        self.air = [18, 92]  # seconds sent and received
        # What happens to the next direct messages: False for one that nobody confirms.
        self.confirms = []
        self.estimate = 3000
        # Command 52: what each contact answers, as (path there, path back) with their length bytes. None: nothing.
        self.found = {}
        # Command 36: False for traces that nobody answers. trace_estimate: the time limit in ms, or None for the usual one.
        self.traced, self.trace_estimate = True, None
        self.reset_filter()
        self.name = b"Trailhead"
        self.power = 17
        self.location = struct.pack("<ii", 47500000, -122250000)
        self.params = struct.pack("<IIBB", 915125, 62500, 8, 5)
        self.manual = 1
        self.repeat = 0
        self.clock_offset = -30
        # Longer on than it keeps samples, see kept_samples.
        self.rx_log = 7  # what CompanionRxLog.h has: 1 = long packets, 2 = the time, 4 = the frequency error, 0 = older firmware
        self.rx_asked, self.long_number, self.timed_number = {}, 0, 0  # by client
        self.keeps_samples = True
        self.sample_gap = range(0)  # numbers without a sample
        self.start = time.monotonic() - 300 * 300 - 100
        self.path_mode = 0
        self.pin = 0
        self.multi, self.policy, self.telemetry = 0, 0, 1
        self.tuning = struct.pack("<II", 0, 1000)
        self.auto = bytes([4, 0])
        self.variables = {b"gps": b"1", b"gps_interval": b"60"}
        self.scope = b""
        # For the messages of one browser, gone with its connection: CMD 54 and CMD 61, 1.
        self.overrides, self.path_sizes = {}, {}
        self.sent = []  # what went out: text, key of the region ("" for none) and bytes per hop
        self.temp = None  # frequency, bandwidth, SF and CR of tempradio, and when it ends
        self.restarting = False
        self.slots = [channel("Public", bytes.fromhex("8b3387e9c5cdea6ac9e5edbaa115cd72")),
                      bytes(48), channel("#ridge", hashlib.sha256(b"#ridge").digest()), bytes(48)]
        people = [contact(1, "River", 1, 2, 2), contact(2, "Summit", 2, 255, place=(47.56, -122.13)),
                  contact(3, "Camp", 3, 1, 1, place=(47.47, -122.32)),
                  contact(5, "Weather Station", 4, 0, prefix=b"\x03\x03", place=(0, 0))]
        self.people = {row[:32]: row for row in people}
        # The radio stores its contacts some seconds after the last change, and loads them again with another key.
        self.stored_people, self.unstored = self.people.copy(), None
        self.store_delay = 5
        # A made-up key. The public one does not really follow from it. keys: what the firmware does with 23 and 24.
        self.private, self.key, self.keys = bytes([0x5e]) * 64, bytes([99]) * 32, "on"
        # Last advert routes remain available independently of outbound resets.
        self.adverts = self.people.copy()
        self.anon_slots = set()
        self.remotes = {row[:32]: Remote(row[32] == 3) for row in people if row[32] in (2, 3)}
        ridge = bytes.fromhex("a5719eec38106b43") * 4
        self.remotes[ridge] = Remote(False)
        self.remotes[ridge].values["name"] = "Ridge"
        self.nearby = [(people[1][:32], 2, -11, 7), (people[3][:32], 4, 22, 15),
                       (ridge, 2, -32, -25), (bytes.fromhex("6ba141d37c84ac02") * 4, 4, 5, -3)]
        self.new = contact(4, "Lookout", 1, 0, place=(47.53, -122.28))
        self.adverts[self.new[:32]] = self.new
        # Numbered from 1. A cursor is the last number that a client id has read.
        self.history = deque(maxlen=128)
        self.stored = 0
        self.updating = False
        self.cursors = {}
        for row in (message(people[0], "Are you at the trailhead?", True),
                    message(0, "River: Radio check, @[Trailhead] and @[Camp].", True),
                    message(people[2], "Camp is open."), message(2, "River: Clear above the pass.")):
            self.store(row)
        self.sequence = 0
        self.echo_count = 0
        self.live_dm = people[0][:32]

    def store(self, row):
        self.stored += 1
        self.history.append((self.stored, row))

    def changed_people(self):
        """Call before a change: what was due is stored by now."""
        if self.unstored and time.monotonic() >= self.unstored:
            self.stored_people, self.unstored = self.people.copy(), None

    def import_key(self, key):
        """CMD_IMPORT_PRIVATE_KEY."""
        public = hashlib.sha256(key).digest()
        if not any(key) or public[0] in (0, 255) or self.keys == "invalid":
            return INVALID
        if self.keys == "full":
            return STORAGE
        self.private, self.key = key, public
        self.changed_people()
        self.people, self.unstored = self.stored_people.copy(), None
        return OK

    def next_message(self, client):
        # MyMesh::getNextFromHistoryForClient. A new id starts at the oldest message.
        last = self.cursors.setdefault(client, 0)
        for number, row in self.history:
            if number > last:
                self.cursors[client] = number
                return row
        return bytes([10])

    def broadcast(self, frame, but=None):
        # Nothing of the main loop gets out during an update.
        for writer in () if self.updating else self.clients:
            if writer is not but:
                send_frame(writer, frame)

    def millis(self):
        return int((time.monotonic() - self.start) * 1000) & 0xffffffff

    def hear(self, raw, late=0, offset=-112):
        """MyMesh::logRxRaw: a packet that the radio heard `late` seconds ago, `offset` Hz beside its frequency."""
        heard = struct.pack("<I", self.millis() - int(late * 1000) & 0xffffffff)
        signal = bytes([0xf5, 0xa1])
        for writer in () if self.updating else self.clients:
            asked = self.rx_asked.get(writer, 0)
            if asked & 4:
                for at in range(0, len(raw), 159):
                    send_frame(writer, bytes([0xd3]) + signal + bytes([self.timed_number, len(raw), at]) + heard +
                               struct.pack("<i", offset) + raw[at:at+159])
            elif asked & 2:
                for at in range(0, len(raw), 163):
                    send_frame(writer, bytes([0xd2]) + signal + bytes([self.timed_number, len(raw), at]) + heard + raw[at:at+163])
            elif len(raw) > 170 and asked:
                for at in range(0, len(raw), 167):
                    send_frame(writer, bytes([0xd1]) + signal + bytes([self.long_number, len(raw), at]) + raw[at:at+167])
            elif len(raw) <= 173:
                send_frame(writer, bytes([0x88]) + signal + raw)
        if len(raw) > 170:
            self.long_number = self.long_number + 1 & 255
        self.timed_number = self.timed_number + 1 & 255

    def unhandled_response(self, data):
        """A contact sends a response that nobody asked for. MyMesh::onContactResponse passes it on."""
        if any(data[:4]) and len(data) >= 4:  # mayForwardResponse
            self.broadcast(bytes([0x8c, 0]) + data)

    def start_app(self, arg, writer):
        # CMD_APP_START: the length of a client id, the id, the app name. A blank id counts as none.
        client = arg[1:1+arg[0]].strip()
        if client and len(arg) > arg[0]:
            self.clients[writer] = client[:31].decode(errors="replace")

    def region_of(self, writer):
        """The region key of a flood from this browser, see MyMesh::sendFloodScoped."""
        override = self.overrides.get(writer, b"\0")
        return b"" if override == b"\1" else override[1:] or self.scope[31:]

    def path_width(self, writer):
        size = self.path_sizes.get(writer, 255)
        return 1 + (self.path_mode if size == 255 else size)

    def find_path(self, key, writer):
        """CMD_SEND_PATH_DISCOVERY_REQ, answered by MyMesh::onContactPathRecv."""
        if key not in self.people:
            return [MISSING]
        self.sequence += 1
        width = self.path_width(writer)
        hops = [bytes([2]) * 3, bytes.fromhex("a5719e")]
        length = bytes([width - 1 << 6 | len(hops)])
        paths = self.found.get(key, (length + b"".join(hop[:width] for hop in hops),
                                     length + b"".join(hop[:width] for hop in reversed(hops))))
        remote = self.remotes.get(key)
        # A repeater only decrypts requests of who is on its access list.
        if paths and (not remote or remote.role is not None):
            asyncio.get_running_loop().call_later(0.4, send_frame, writer, bytes([0x8d, 0]) + key[:6] + paths[0] + paths[1])
        return [struct.pack("<BBII", 6, 1, self.sequence, self.estimate)]

    def trace(self, data, writer):
        """CMD_SEND_TRACE_PATH. Each hop must be a repeater, and this radio must hear the last one."""
        path, flags = data[10:], data[9]
        shift = flags & 3
        width = 1 << shift
        count = len(path) >> shift
        if count > 64 or len(path) % width:
            return [INVALID]
        hops = [path[i:i+width] for i in range(0, len(path), width)]
        repeaters = [key for key, remote in self.remotes.items() if not remote.room]
        near = [key for key, kind, *_ in self.nearby if kind == 2]
        heard = self.traced and all(any(key.startswith(hop) for key in repeaters) for hop in hops) \
            and any(key.startswith(hops[-1]) for key in near)
        snrs = bytes((37 - 23 * i) & 255 if i % 2 else 18 + i for i in range(count))
        # Mesh::onRecvPacket gives up at MAX_PATH_SIZE, and onTraceRecv when the answer does not fit a frame.
        if heard and count < 64 and 12 + len(path) + count + 1 <= 176:
            def deliver():
                # logRxRaw comes first: header TRACE + direct, the signals as path, then tag, auth, flags and hops.
                raw = bytes([0x88, 0x0c, 0xa9, 0x26, count]) + snrs + data[1:]
                if len(raw) <= 176:
                    self.broadcast(raw)
                send_frame(writer, bytes([0x89, 0, len(path), flags]) + data[1:9] + path + snrs + bytes([0x0c]))
            asyncio.get_running_loop().call_later(0.3, deliver)
        estimate = self.trace_estimate or 500 + 1450 * (count + 1)
        return [struct.pack("<BB4sI", 6, 0, data[1:5], estimate)]

    def temp_radio(self, args):
        """`tempradio`, as on a repeater, with `off` and `get tempradio`."""
        if args == "off":
            self.temp = None
            return "OK"
        try:
            freq, bw, sf, cr, mins = args.split(",")
            freq, bw, sf, cr, mins = float(freq), float(bw), int(sf), int(cr), int(mins)
        except ValueError:
            return "Error, invalid params"
        if not (150 <= freq <= 2500 and 7 <= bw <= 500 and 5 <= sf <= 12 and 5 <= cr <= 8 and 1 <= mins <= 10080):
            return "Error, invalid params"
        self.temp = f"{freq:g},{bw:g},{sf},{cr}", time.monotonic() + mins * 60
        return f"OK - temp params for {mins} mins"

    def temp_state(self):
        left = self.temp and math.ceil((self.temp[1] - time.monotonic()) / 60)
        return f"> {self.temp[0]} {left}" if left and left > 0 else "> off"

    def echoes(self, data, writer, peer=None):
        # Cycle through 1, 2, 3, 0 repeats so quiet sends are reproducible.
        self.echo_count = (self.echo_count + 1) % 4
        timestamp = data[3:7]
        if peer:
            # A mock-only shared secret. The web client never gets this key.
            secret = hashlib.sha256(peer[:32] + bytes([99])*32).digest()
            payload = peer[:1] + bytes([99]) + encrypted(secret, timestamp + data[2:3] + data[13:])
        else:
            secret = self.slots[data[2]][32:]
            payload = group_payload(secret, timestamp, self.name + b": " + data[7:])
        flood = not peer or peer[34] == 255
        region, width = self.region_of(writer), self.path_width(writer)
        self.sent.append({"text": data[13 if peer else 7:].decode(errors="replace"), "flood": flood,
                          "region": region.hex(), "bytes": width})
        code = b""
        if region:
            # TransportKey::calcTransportCode, 0000 and FFFF are reserved.
            code = hmac.digest(region, bytes([2 if peer else 5]) + payload, "sha256")[:2]
            code = {b"\0\0": b"\1\0", b"\xff\xff": b"\xfe\xff"}.get(code, code) + bytes(2)
        for i in range(self.echo_count):
            if not flood:
                # Direct forwarding removes one address from the path at each hop.
                count, width = peer[34] & 63, 1 + (peer[34] >> 6)
                if i >= count:
                    break
                path = bytes([peer[34]-i-1]) + peer[35+(i+1)*width:35+count*width]
                header = bytes([0x0a])
            else:
                hops = [bytes([2])*3, bytes.fromhex("a5719e"), bytes.fromhex("6ba141")]
                path = bytes([(width - 1 << 6) | (i+1)]) + b"".join(hop[:width] for hop in hops[:i+1])
                header = bytes([(0x08 if peer else 0x14) + (not region)]) + code
            frame = struct.pack("<Bbb", 0x88, 15-i*13, -87-i*8) + header + path + payload
            if len(frame) <= 176:
                asyncio.get_running_loop().call_later(0.35 + i*0.55, self.broadcast, frame)

    def kept_samples(self, first):
        """The answer to 56, 208: up to 5 of the last 288 samples, one per 5 minutes since the radio started.

        As CompanionSamples.h: an answer starts after a gap and stops before one.
        """
        up = int(time.monotonic() - self.start)
        count = up // 300
        first = max(first, count - 288)
        while first < count and first in self.sample_gap:
            first += 1
        rows = []
        while len(rows) < 5 and first + len(rows) < count and first + len(rows) not in self.sample_gap:
            rows.append(self.sample(first + len(rows)))
        return struct.pack("<BBBHIIIB", 24, 208, 1, 300, count, up % 300, first, len(rows)) + b"".join(rows)

    def sample(self, number):
        """A day with a quiet and a busy part. The same number always gives the same sample."""
        busy = 1 + math.sin(number * math.tau / 288)
        wobble = (number * 7919 % 101) / 101
        # The first one after a gap has what was counted in it too.
        steps = len(self.sample_gap) + 1 if number - 1 in self.sample_gap else 1
        received = int(8 + 14 * busy + 9 * wobble) * steps
        return struct.pack("<HbbbB12H", int(4000 + 90 * math.cos(number * math.tau / 288)), int(-117 + 3 * busy + 3 * wobble),
                           int(-96 + 22 * wobble), int(-12 + 50 * wobble), 0, int(4 + 40 * wobble) * steps, received * 9, received,
                           int(1 + 4 * wobble) * steps, int(3 * wobble) * steps, int(118 - 6 * wobble),
                           *(int(received * part) for part in (.3, .08, .25, .15, .17, .05)))

    def local_cli(self, data):
        data = data.lstrip(b" ")
        tag = b""
        if len(data) > 4 and data[2:3] == b"|":
            tag, data = data[:3], data[3:]
        line = data.decode(errors="replace")
        if line in ("reboot", "shutdown", "poweroff"):
            self.restarting = True
            return []
        return [bytes([29]) + tag + self.cli(line, data).encode()]

    def reset_filter(self):
        # Sender and text rules map a pattern to (secs, probability).
        self.filters = {"on": False, "malformed": False, "age": 0, "echo": 0, "path": [], "sender": {}, "text": {}, "sig": [None] * 8,
                        "first": 0, "allow": [], "key": {}, "forged": [], "run": 3, "dry": False}

    @staticmethod
    def pages(items, start, between):
        """What fits one reply. The rest is announced as "more: <n>"."""
        start = int(start[0]) if start and start[0].isdecimal() else 1
        out = ""
        for rank, item in enumerate(items, 1):
            if rank < start:
                continue
            item = (between if out else "") + item
            if len(out) + len(item) + 12 > FILTER_REPLY:
                return f"{out}{between}more: {rank}"
            out += item
        return out or "None"

    def filter_forged(self, args, line):
        """FilterForged::command."""
        listed, what = self.filters["forged"], args[0]
        if len(line) >= FILTER_REPLY:
            return "> Filter: error command too long"
        if what == "list":
            return self.pages(listed, args[1:], ",")
        if what == "clear":
            listed.clear()
            return "> Filter: forged list cleared"
        if what == "run":
            if len(args) > 1:
                if args[1] not in "2345678":
                    return "> Filter: error forged run is 2-8"
                self.filters["run"] = int(args[1])
            return f"> Filter: forged run {self.filters['run']}"
        if what not in ("add", "remove") or len(args) != 2:
            return FILTER_FORGED_HELP
        hashes = args[1].upper().split(",")
        if not all(re.fullmatch("[0-9A-F]{4}|[0-9A-F]{6}", item) for item in hashes):
            return "> Filter: error forged hash is 4 or 6 hex digits, comma separated"
        changed = [item for item in dict.fromkeys(hashes) if (item in listed) != (what == "add")]
        if what == "add":
            if len(listed) + len(changed) > 128:
                return f"> Filter: error forged list is full ({len(listed)}/128), nothing added"
            listed += changed
        else:
            listed[:] = [item for item in listed if item not in changed]
        done, other = ("added", "already") if what == "add" else ("removed", "not")
        return f"> Filter: forged {done} {len(changed)}, {other} listed {len(hashes) - len(changed)}, total {len(listed)}/128"

    def filter_key(self, args):
        """FilterKeys::command."""
        rules, what = self.filters["key"], args[0]
        if what == "list":
            return self.pages([f"{key} " + (f"{secs}s" if secs else "block") for key, secs in rules.items()], args[1:], ", ")
        if what == "clear":
            rules.clear()
            return "> Filter: key rules cleared"
        if what not in ("add", "remove") or len(args) < 2:
            return FILTER_KEY_HELP
        key, secs = args[1].upper(), args[2] if len(args) > 2 else "0"
        if not re.fullmatch("([0-9A-F]{2}){4,8}", key):
            return "> Filter: error key prefix is 8-16 hex digits"
        if what == "remove":
            return "Failed" if rules.pop(key, None) is None else f"> Filter: key {key} removed"
        if not (secs.isdecimal() and int(secs) <= 65535):
            return "> Filter: error <secs> range is 0-65535 (0 = block)"
        if key not in rules and len(rules) >= 8:
            return "> Filter: error key list is full"
        rules[key] = int(secs)
        return f"> Filter: key {key} added"

    def filter_allow(self, args):
        """CompanionFilter.cpp allowCommand."""
        rules, what = self.filters["allow"], args[0]
        if what == "list":
            return ",".join(name + "@any" for name in rules) or "None"
        if what not in ("add", "remove", "get") or len(args) < 2:
            return FILTER_ALLOW_HELP
        name = args[1]
        if what == "get":
            if name not in "12345678":
                return "> Filter: error <rule> range is 1-8"
            return f"> 0 {rules[int(name)-1]}" if int(name) <= len(rules) else "> empty"
        if len(name) > 15:
            return "> Filter: error <sender> max 15 chars"
        if (what == "add") == (name in rules) or what == "add" and len(rules) >= 8:
            return "Failed"
        rules.append(name) if what == "add" else rules.remove(name)
        return f"> Filter: allow {name} on any " + ("added" if what == "add" else "removed")

    def filter_sig(self, args):
        """Signatures::command, for what the page sends. The list comes in one piece."""
        rules, what = self.filters["sig"], args[0]
        if what == "list":
            return ", ".join(f"{i} {one}" for i, one in enumerate(rules, 1) if one) or "None"
        if what in ("get", "remove") and len(args) > 1:
            if args[1] not in "12345678":
                return "> Filter: error <n> range is 1-8"
            slot = int(args[1]) - 1
            if not rules[slot]:
                return "> empty" if what == "get" else "Failed"
            if what == "get":
                return f"> 0 {rules[slot]}"
            rules[slot] = None
            return f"> Filter: signature {slot + 1} removed"
        given = dict(word.split("=", 1) for word in args[1:] if "=" in word)
        if what != "add" or not given or len(given) != len(args) - 1 or not set(given) <= {"sender", "text", "path", "hops"} or not all(given.values()):
            return FILTER_SIG_HELP
        for name, limit in (("sender", 15), ("text", 23)):
            if len(given.get(name, "").encode()) > limit:
                return f"> Filter: error {name} max {limit} chars"
        if not re.fullmatch("([0-9A-Fa-f]{2}){1,4}", given.get("path", "AA")):
            return "> Filter: error path prefix is 2-8 hex digits"
        given = {name: given[name].upper() if name == "path" else given[name] for name in ("sender", "text", "path", "hops") if name in given}
        if "hops" in given:
            hops = re.fullmatch(r"(\d{1,2})(?:-(\d{1,2}))?", given["hops"])
            first, last = (int(hops[1]), int(hops[2] or hops[1])) if hops else (1, 0)
            if not first <= last <= 63:
                return "> Filter: error hops is 0-63, or a range such as 0-3"
            given["hops"] = str(first) if first == last else f"{first}-{last}"
        rule = " ".join("=".join(pair) for pair in given.items())
        if rule in rules or None not in rules:
            return "Failed"
        slot = rules.index(None)
        rules[slot] = rule
        return f"> Filter: signature {slot + 1} added"

    def filter_age(self):
        age = self.filters["age"]
        return f"> Message age: max {age}m, dropped 0" if age else "> Filter: message age limit off"

    def filter_echo(self):
        echo = self.filters["echo"]
        return f"> Echo: max {echo}m, hidden 0" if echo else "> Filter: echo off"

    def filter(self, words):
        """CompanionFilter::handleCommand. Nothing is ever hidden here, so every count is zero."""
        rules = self.filters
        if not words:
            state = "on" if rules["on"] else "off"
            return f"> Filter {state}: Hidden [ Malformed: 0 | Age: 0 | Path: 0 | Sender: 0 | Text: 0 ]" + (" (dry-run)" if rules["dry"] else "")
        sub, args = words[0], words[1:]
        if not args:
            if sub in ("on", "off"):
                rules["on"] = sub == "on"
                return f"> Filter: {sub}"
            if sub == "reset":
                self.reset_filter()
                return "> Filter: preferences reset"
            if sub == "dryrun":
                return "> Filter: dry-run " + ("on" if rules["dry"] else "off")
            if sub == "malformed":
                return "> Filter: malformed text scan " + ("on" if rules["malformed"] else "off")
            if sub == "age":
                return self.filter_age()
            if sub == "echo":
                return self.filter_echo()
            if sub == "rules":
                return "> Rules: " + "".join(f"{kind} {len(rules[kind])}/{FILTER_PLACES} max {longest}, "
                                             for kind, longest in FILTER_LONGEST.items()) + "cut short 0"
            return {"help": FILTER_HELP, "stats": FILTER_STATS_HELP, "path": FILTER_PATH_HELP,
                    "sender": FILTER_RULE_HELP, "text": FILTER_RULE_HELP, "allow": FILTER_ALLOW_HELP, "sig": FILTER_SIG_HELP,
                    "forged": FILTER_FORGED_HELP, "key": FILTER_KEY_HELP}.get(sub, "> Filter: command error")
        arg = args[0]
        if sub == "stats":
            if arg == "malformed":
                return "> Filter: no malformed drops recorded"
            if arg == "age":
                return self.filter_age()
            if arg == "echo":
                return self.filter_echo()
            if arg == "path":
                return ",".join(f"{prefix}: 0" for prefix in rules["path"]) or "None"
            if arg in ("sender", "text"):
                return ",".join(f"{pattern}: 0" for pattern in rules[arg]) or "None"
            if arg == "sig":
                return ", ".join(f"{i}: 0" for i, one in enumerate(rules["sig"], 1) if one) or "None"
            if arg == "allow":
                return ", ".join(f"{name}@any: 0" for name in rules["allow"]) or "None"
            if arg == "key":
                return self.pages([f"{key} " + (f"{secs}s" if secs else "block") + ": 0"
                                   for key, secs in rules["key"].items()], args[1:], ", ")
            if arg == "forged":
                return (f"> Forged: {len(rules['forged'])} hashes, run {rules['run']}, dropped 0" if rules["forged"]
                        else "> Filter: forged list empty, inactive")
            return FILTER_STATS_HELP
        if sub == "help":
            return FILTER_GROUPS.get(arg, "> Filter: command error")
        if sub == "forged":
            return self.filter_forged(args, " ".join(["filter", *words]))
        if sub == "key":
            return self.filter_key(args)
        if sub == "allow":
            return self.filter_allow(args)
        if sub == "sig":
            return self.filter_sig(args)
        if sub == "dryrun":
            if arg not in ("on", "off"):
                return "> Filter: syntax error 'filter dryrun <on | off>'"
            rules["dry"] = arg == "on"
            return f"> Filter: dry-run {arg}"
        if sub == "malformed":
            if arg not in ("on", "off"):
                return "> Filter: syntax error 'filter malformed <on | off>'"
            rules["malformed"] = arg == "on"
            return f"> Filter: malformed scan {arg}"
        if sub == "age":
            if arg != "off" and not (arg.isdecimal() and int(arg) <= 10080):
                return "> Filter: error <minutes> range is 1-10080, or off"
            rules["age"] = 0 if arg == "off" else int(arg)
            return "> Filter: OK"
        if sub == "echo":
            if arg != "off" and not (arg.isdecimal() and int(arg) <= 1440):
                return "> Filter: error <minutes> range is 1-1440, or off"
            rules["echo"] = 0 if arg == "off" else int(arg)
            return "> Filter: OK"
        if sub == "path":
            if arg == "list":
                return ",".join(rules["path"]) or "None"
            if arg == "first":
                if len(args) > 1:
                    if args[1] not in ("1", "2", "3", "off"):
                        return "> Filter: error path first is 1-3 or off"
                    rules["first"] = 0 if args[1] == "off" else int(args[1])
                first = rules["first"]
                return "> Filter: path match " + (f"first {first} hop{'s' if first > 1 else ''}" if first else "any hop")
            if len(args) < 2 or arg not in ("add", "remove"):
                return FILTER_PATH_HELP
            prefix = args[1].upper()  # PathBlock.h prints %02X
            if len(prefix) not in (2, 4, 6, 8) or any(c not in "0123456789ABCDEF" for c in prefix):
                return "> Filter: error path prefix is 2-8 hex digits"
            if (arg == "add") == (prefix in rules["path"]):
                return "Failed"
            rules["path"].append(prefix) if arg == "add" else rules["path"].remove(prefix)
            return f"> Filter: path {prefix} " + ("added" if arg == "add" else "removed")
        if sub not in ("sender", "text"):
            return "> Filter: command error"
        if arg == "get":
            if len(args) < 2 or not args[1].isdecimal() or not 1 <= int(args[1]) <= FILTER_PLACES:
                return f"> Filter: error <rule> range is 1-{FILTER_PLACES}"
            row = [*rules[sub].items()][int(args[1])-1:][:1]
            return f"> {row[0][1][0]} {row[0][1][1]} 0 0 {row[0][0]}" if row else "> empty"
        if arg == "list":
            return ",".join(
                pattern + (f" throttle {secs}s" if secs else " block") + (f" {prob}%" if prob < 100 else "")
                for pattern, (secs, prob) in rules[sub].items()) or "None"
        if len(args) < 2 or arg not in ("add", "remove"):
            return FILTER_RULE_HELP
        pattern = args[1]
        if arg == "remove":
            if rules[sub].pop(pattern, None) is None:
                return "Failed"
            return f"> Filter: {sub} {pattern} removed"
        if len(pattern.encode()) > FILTER_LONGEST[sub]:
            return f"> Filter: error <pattern> max {FILTER_LONGEST[sub]} chars"
        if pattern not in rules[sub] and len(rules[sub]) >= FILTER_PLACES:
            return "Failed"
        secs, prob = (args[2:4] + ["0", "100"][len(args[2:4]):])
        if not (secs.isdecimal() and int(secs) <= 65535 and prob.isdecimal() and 0 < int(prob) <= 100):
            return "> Filter: error <secs> range is 0-65535, <prob> range is 1-100"
        rules[sub][pattern] = int(secs), int(prob)
        return f"> Filter: {sub} {pattern} added"

    def web_command(self, line):
        """MyMesh::handleWebCommand for a browser. None: another command."""
        words = re.split(r"[ \t]+", line.strip(" \t"))
        verb, key = (words[0].lower(), words[1].lower() if len(words) > 1 else "")
        if verb == "set" and key == "web.password":
            password = re.split("web.password ?", line, maxsplit=1, flags=re.I)[1]
            if not password:
                return "ERR: use set web.password <new password>"
            if not 8 <= len(password.encode()) <= 64:
                return "ERR: password must be 8 to 64 bytes"
            self.password = password
            self.on_login(True, True)
            return "> web.password updated"
        if verb == "web.password" and key != "reset":
            return "ERR: use web.password reset"
        if verb == "web.password" or verb == "get" and key == "web.password":
            return ONLY_LOCAL
        if (verb, key) == ("get", "web.login"):
            return f"> {int(self.login)}"
        if (verb, key) == ("set", "web.login"):
            if words[2:] not in (["0"], ["1"], ["on"], ["off"]):
                return "ERR: use 0, 1, on or off"
            self.on_login(words[2] in ("1", "on"))
            return f"> web.login is now {int(self.login)}"
        if (verb, key) == ("get", "web.enabled"):
            return f"> {int(self.web)}"
        if (verb, key) == ("set", "web.enabled"):
            if words[2:] not in (["0"], ["1"], ["on"], ["off"]):
                return "ERR: use 0, 1, on or off"
            self.on_web(words[2] in ("1", "on"))
            return f"> web.enabled is now {int(self.web)}"
        if (verb, key) == ("get", "web.status"):
            where = "on http://127.0.0.1" if self.web else "off"
            return f"> web={where} browsers={len(self.clients)} free=91816 block=40960 lowest=30000"
        return None

    def gps_command(self, words):
        """CommonGpsPrefs::handleCommand, with a position that was found a while ago."""
        gps = self.gps
        if not gps:
            return "Error, gps provider not found"
        mode = f"periodic ({gps['period']}s)" if gps["period"] else "continuous"
        if not words:
            return f"> on, waiting, 7 sats 3m ago, {mode}" if gps["on"] else f"> off, {mode}"
        key, value = (words + [""])[:2]
        if key in ("on", "off"):
            gps["on"] = key == "on"
        elif key == "fix":
            return "> Fix 3m ago (7 sat): 47.500000, -122.250000"
        elif key == "once":
            return "OK - waking gps"
        elif key in ("period", "firstfix"):
            if not value:
                return f"> {gps[key]}" if gps[key] else "> 0 (" + ("continuous" if key == "period" else "no limit") + ")"
            gps[key] = int(value)
            gps["on"] = gps["on"] or key == "period"
        else:
            return "Unknown command"
        return "OK"

    def adc_command(self, value):
        if not self.multiplier:
            return "Error: unsupported"
        if not value:
            return f"> {self.multiplier:.3f}"
        if not 0 <= float(value) <= 10:
            return "Error, must be from 0 to 10"
        before, self.multiplier = self.multiplier, float(value) or 1.5
        self.battery = round(self.battery * self.multiplier / before)
        return f"OK - multiplier set to {self.multiplier:.3f}" if float(value) else "OK - using default board multiplier"

    def cli(self, line, data):
        """The replies of MyMesh::handleCommand and the V4 board for what the page sends."""
        verb, key, value = (line.split(" ", 2) + ["", ""])[:3]
        web = self.web_command(line)
        if web:
            return web
        if line.startswith("tempradio "):
            return self.temp_radio(line[10:])
        if line == "get tempradio":
            return self.temp_state()
        if verb == "gps":
            return self.gps_command(line.split()[1:])
        if key == "adc.multiplier" and verb in ("get", "set"):
            return self.adc_command(value)
        if verb in ("get", "set") and key in UNSUPPORTED_KEYS:
            return "Error: unsupported"
        if line.split(" ")[0] == "filter":
            return self.filter(line.split()[1:])
        if line.startswith("set radio "):
            try:
                freq, bw, sf, cr = line[10:].split(",")
                freq, bw, sf, cr = float(freq), float(bw), int(sf), int(cr)
                if not (150 <= freq <= 2500 and 7 <= bw <= 500 and 5 <= sf <= 12 and 5 <= cr <= 8):
                    raise ValueError
            except ValueError:
                return "Error, invalid radio params"
            self.params = struct.pack("<IIBB", round(freq * 1000), round(bw * 1000), sf, cr)
            self.temp = None
            return "OK - reboot to apply"
        if line.startswith("set path.hash.mode "):
            if value not in ("0", "1", "2"):
                return "Error, must be 0,1, or 2"
            self.path_mode = int(value)
            return "OK"
        freq, bw, sf, cr = struct.unpack("<IIBB", self.params)
        replies = {
            "ver": "1.0 mock-dmc-filter (Build: 3 Dec 2026)", "board": "ESP32 Mock",
            "get name": "> " + self.name.decode(errors="replace"), "get tx": f"> {self.power}",
            "get freq": f"> {freq / 1000:g}", "get radio": f"> {freq / 1000:g},{bw / 1000:g},{sf},{cr}",
            "get mac": "> wifi AA:BB:CC:DD:EE:01, ble AA:BB:CC:DD:EE:02",
            "get wifi.status": "> connected", "get wifi.ip": "> 127.0.0.1", "get wifi.pwd": "> mock-wifi-secret",
            "get path.hash.mode": f"> {self.path_mode}",
            "get snmp.status": "> off", "get snmp.community": "> mock-community",
            "set wifi.clear": "> wifi config cleared (reboot to apply)",
            "ota": "> ota [ check | update | status | branch [stable|dev|default] ]", "ota status": "> idle",
            "ota check": "> update available: v1.19.0.2 (abc1234)",
            "ota update": "> update available: v1.19.0.2 (abc1234); installing, reboots when done",
        }
        if line in replies:
            return replies[line]
        if line in ("get ui.auto_off_delay", "get ui.backlight_delay") and key in self.settings:
            seconds = int(self.settings[key])
            return f"> {seconds} seconds" if seconds >= 0 else "> always on (-1)" if seconds == -1 else "> disabled (<-1)"
        if verb == "get" and key in self.settings and not value:
            return "> " + self.settings[key]
        if line.startswith("set name ") and 0 < len(data[9:]) <= 31:
            self.name = data[9:]
            return "OK"
        if line.startswith("set tx "):
            try:
                dbm = int(value)
            except ValueError:
                dbm = 0  # atoi
            if not -9 <= dbm <= 22:
                return "Error, must be -9 to 22"
            self.power = dbm
            return "OK"
        if line == "ota branch":
            return f"> {self.ota or 'stable'}" + ("" if self.ota else " (build default)")
        if line.startswith("ota branch "):
            if line[11:] not in ("stable", "dev", "default"):
                return "Error: use ota branch stable|dev|default"
            self.ota = "" if line[11:] == "default" else line[11:]
            return f"> OTA channel is now {self.ota or 'stable'}"
        if line.startswith("set ble.enabled"):
            if value not in ("0", "1", "on", "off"):
                return "Error: use set ble.enabled 0|1"
            if value in ("1", "on") and self.name == b"No memory":
                return "Error: not enough free memory, reboot and try again"
            self.settings["ble.enabled"] = "1" if value in ("1", "on") else "0"
            return "> ble.enabled is now " + self.settings["ble.enabled"]
        if line == "get ntp.status":
            return "> synced 65s ago, step +3s" if self.settings["ntp"] == "on" else "> off"
        if line == "clock mesh":
            states = {"off": "off", "on": "on, waiting, src 2/5 w300s t360m, last never"}
            return f"> {states[self.mesh_clock]}, now 14:02 4/12/2026 UTC"
        if line in ("clock mesh on", "clock mesh off"):
            self.mesh_clock = line[11:]
            return "OK"
        if line.startswith("set ntp.server "):
            if not re.fullmatch(r"[A-Za-z0-9]+([.-][A-Za-z0-9]+)*", value):
                return "Error: use set ntp.server <name or IPv4 address>|none"
            self.settings["ntp.server"] = "pool.ntp.org" if value == "none" else value
            return f"> ntp.server is now {self.settings['ntp.server']}"
        if line.startswith("set ntp "):
            if value not in ("on", "off"):
                return "Error: use set ntp on|off"
            self.settings["ntp"] = value
            return f"> ntp is now {value}"
        if line.startswith("set snmp "):
            if value not in ("on", "off"):
                return "Error: use set snmp on|off"
            self.settings["snmp"] = value
            return f"> snmp is now {value}"
        if line.startswith("set wifi.pwd "):
            return "> wifi.pwd updated (reboot to apply)"
        if line.startswith("set wifi.ssid "):
            self.settings["wifi.ssid"] = line[14:]
            return f"> wifi.ssid is now {line[14:]} (set wifi.pwd too, then reboot)"
        if line.startswith("set pin "):
            return f"> pin is now {int(value):06d}" if value.isdecimal() else "> pin is now 000000"
        if line.startswith("set snmp.community "):
            return "> snmp.community updated"
        if verb == "set" and key in ("af", "dutycycle") and value:
            auto = value == "auto"
            af = 9 if auto else float(value) if key == "af" else 100 / float(value.rstrip("%")) - 1
            self.settings["af"], self.settings["dutycycle"] = f"{af:g}", f"{100 / (af + 1):.1f}% ({'auto' if auto else 'manual'})"
            self.tuning = self.tuning[:4] + struct.pack("<I", round(af * 1000))
            return "OK"
        if verb == "set" and key in self.settings and value:
            self.settings[key] = value
            return f"OK - LoRa FEM RX gain {value}" if key == "radio.fem.rxgain" else "OK"
        return "Unknown command"

    def command(self, data, writer):
        code, arg = data[0], data[1:]
        if code == 66 and len(arg) >= 2:
            return self.local_cli(arg)
        if code == 22 and len(arg) == 1:
            return [struct.pack("<4BI12s40s20sBB", 13, 27, 32, len(self.slots), self.pin,
                                b"3 Dec 2026", b"ESP32 Mock", b"1.0 mock", self.repeat, self.path_mode)]
        if code == 1 and len(arg) >= 7:
            self.start_app(arg, writer)
            self.rx_asked.pop(writer, None)
            return [struct.pack("<BBbB32s", 5, 1, self.power, 22, self.key) + self.location +
                    bytes([self.multi, self.policy, self.telemetry, self.manual]) + self.params + self.name]
        if code == 4:
            rows = [row for key, row in self.people.items() if key not in self.anon_slots]
            return [struct.pack("<BI", 2, len(rows)), *(bytes([3]) + row for row in rows),
                    struct.pack("<BI", 4, now())]
        if code == 10:
            return [self.next_message(self.clients[writer])]
        if code == 55 and len(arg) in (6, 10) and arg[0] in (0x80, 0x81):
            flags, mask, tag = struct.unpack_from("<BBI", arg)
            since = int.from_bytes(arg[6:], "little")
            for i, (key, kind, inbound, outbound) in enumerate(self.nearby):
                if mask & (1 << kind) and now() - 300 >= since:
                    header = struct.pack("<BbbBBbI", 0x8e, inbound, -92-i, 0, 0x90 | kind, outbound, tag)
                    response = header + (key[:8] if flags & 1 else key)
                    asyncio.get_running_loop().call_later(0.25 + i * 0.35, send_frame, writer, response)
            return [OK]
        if code in (26, 27, 29, 50, 57) or (code == 39 and len(arg) == 35):
            key = arg[3:] if code == 39 else arg[:32]
            remote = self.remotes.get(key)
            if code == 57 and key not in self.people:
                # A temporary type-zero slot is visible to lookup but skipped
                # by GET_CONTACTS even after a subsequent in-place update.
                self.anon_slots.add(key)
                self.people[key] = key + bytes(111) + struct.pack("<I", now())
            if key not in self.people or (not remote and code != 57):
                return [MISSING]
            if code == 29:
                remote.role = None
                return [OK]
            self.sequence += 1
            tag = int.from_bytes(key[:4], "little") if code == 26 else self.sequence
            row = self.people[key]
            route = row[34]
            if code == 57:
                width, count = 1 + (route >> 6), route & 63
                hops = [row[35+i*width:35+(i+1)*width] for i in range(count)]
                if route == 255 or arg[32:] != bytes([2, route if count else 0]) + b"".join(reversed(hops)):
                    remote = None
            response = remote.response(code, key, arg[32:], tag) if remote else None
            if response:
                asyncio.get_running_loop().call_later(0.25, send_frame, writer, response)
            return [struct.pack("<BBII", 6, int(route == 255), tag, 3000)]
        if code == 36 and 10 < len(data) < 10 + 184 - 5:
            return self.trace(data, writer)
        if code == 52 and len(arg) >= 33 and not arg[0]:
            return self.find_path(arg[1:33], writer)
        if code == 2 and len(data) >= 14:
            key = next((key for key in self.people if key.startswith(data[7:13])), None)
            if not key:
                return [MISSING]
            if data[1] == 1:
                remote = self.remotes.get(key)
                if not remote or remote.role != 3:
                    return [INVALID]
                command = data[13:].decode(errors="replace")
                tag = command[:3] if command[2:3] == "|" else ""
                reply = remote.cli(command[len(tag):])
                if reply:
                    def deliver():
                        self.store(message(key, tag + reply, path=255, kind=1))
                        self.broadcast(WAITING)
                    asyncio.get_running_loop().call_later(0.25, deliver)
                return [struct.pack("<BBII", 6, 0, 0, 3000)]
            self.sequence += 1
            ack = self.sequence
            self.echoes(data, writer, self.people[key])
            if not self.confirms or self.confirms.pop(0):
                asyncio.get_running_loop().call_later(0.6, send_frame, writer, struct.pack("<BII", 130, ack, 600))
            return [struct.pack("<BBII", 6, int(self.people[key][34] == 255), ack, self.estimate)]
        if code == 3 and len(data) >= 7 and data[2] < len(self.slots):
            self.echoes(data, writer)
            return [OK]
        if code == 5:
            return [struct.pack("<BI", 9, now() + self.clock_offset)]
        if code == 39 and arg == bytes(3):
            return [bytes([139, 0]) + self.key[:6] + bytes.fromhex("00 74 0187 00 67 00d2 01 68 69")]
        if code == 56 and len(arg) == 1:
            if arg[0] == 0:
                return [struct.pack("<BBHIHB", 24, 0, self.battery, int(time.monotonic() - self.start), 0, 0)]
            if arg[0] == 1:
                return [struct.pack("<BBhbbII", 24, 1, -117, -92, -11, *self.air)]
            if arg[0] == 2:
                return [struct.pack("<BB7I", 24, 2, 64, 17, 9, 8, 52, 12, 1)]
            return [INVALID]
        if code == 56 and len(arg) >= 2 and arg[0] == 209 and self.rx_log:
            # CompanionRxLog.h, for this connection
            asked = self.rx_asked[writer] = arg[1] & self.rx_log
            return [bytes([24, 209, 1, asked]) + (struct.pack("<I", self.millis()) if asked & 2 else b"")]
        if code == 56 and len(arg) == 5 and arg[0] == 208 and self.keeps_samples:
            return [self.kept_samples(struct.unpack("<I", arg[1:])[0])]
        if code == 56:
            return [INVALID]
        if code == 43:
            return [bytes([23]) + self.tuning]
        if code == 40:
            return [bytes([21]) + b",".join(k + b":" + v for k, v in self.variables.items())]
        if code == 42 and len(arg) == 33:
            row = self.adverts.get(arg[1:])
            if not row or row[34] == 255:
                return [MISSING]
            size = (row[34] & 63) * (1 + (row[34] >> 6))
            return [struct.pack("<BIB", 22, now() - 300, row[34]) + row[35:35+size]]
        if code == 59:
            return [bytes([25]) + self.auto]
        if code == 60:
            return [struct.pack("<B6I", 26, 433000, 433000, 869495, 869495, 918000, 918000)]
        if code == 64:
            return [bytes([28]) + self.scope]
        if code == 20:
            return [struct.pack("<BHII", 12, self.battery, 112, 1024)]
        if code == 31 and len(arg) == 1:
            return [bytes([18]) + arg + self.slots[arg[0]] if arg[0] < len(self.slots) else MISSING]
        if code == 32 and len(arg) == 49 and arg[0] < len(self.slots):
            name, secret = arg[1:33], arg[33:]
            if any(arg[1:]) and (not any(secret) or name[-1] or not name[0]):
                return [INVALID]
            self.slots[arg[0]] = arg[1:]
        elif code in (23, 24) and self.keys == "off":
            return [DISABLED]
        elif code == 23:
            return [bytes([14]) + self.private]
        elif code == 24 and len(arg) == 64:
            return [self.import_key(arg)]
        elif code in (13, 15, 16, 30):
            if arg not in self.people:
                return [MISSING]
            row = self.people[arg]
            self.changed_people()
            if code == 30:
                return [bytes([3]) + row]
            if code == 13:
                self.people[arg] = row[:34] + bytes([255]) + row[35:]
            if code == 15:
                del self.people[arg]
                self.anon_slots.discard(arg)
            if code in (13, 15):
                self.unstored = time.monotonic() + self.store_delay
        elif code == 9 and len(arg) in (143, 147):
            self.changed_people()
            self.people[arg[:32]] = arg if len(arg) == 147 else arg + struct.pack("<I", now())
            self.unstored = time.monotonic() + self.store_delay
        elif code == 8 and 1 <= len(arg) <= 31:
            self.name = arg
        elif code == 14 and len(arg) == 8:
            self.location = arg
        elif code == 38 and 1 <= len(arg) <= 4:
            self.manual = arg[0]
            if len(arg) > 1:
                self.telemetry = arg[1] & 63
            if len(arg) > 2:
                self.policy = arg[2]
            if len(arg) > 3:
                self.multi = arg[3]
        elif code == 21 and len(arg) == 8:
            self.tuning = arg
        elif code == 37 and len(arg) == 4:
            pin = int.from_bytes(arg, "little")
            if pin != 0 and not 100000 <= pin <= 999999:
                return [INVALID]
            self.pin = pin
        elif code == 41 and b":" in arg:
            key, value = arg.split(b":", 1)
            if key not in self.variables or not value.isdigit():
                return [INVALID]
            if int(value) > (1 if key == b"gps" else 86400):
                return [INVALID]
            self.variables[key] = value
        elif code == 58 and len(arg) in (1, 2):
            self.auto = arg if len(arg) == 2 else arg + self.auto[1:]
        elif code == 61 and len(arg) == 2 and not arg[0] and arg[1] < 3:
            self.path_mode = arg[1]
        elif code == 61 and len(arg) == 2 and arg[0] == 1 and arg[1] in (0, 1, 2, 255):
            self.path_sizes[writer] = arg[1]
        elif code == 63 and len(arg) in (0, 47):
            if arg and (not arg[0] or arg[30]):
                return [INVALID]
            self.scope = arg
        elif code == 54 and (arg in (bytes([1]), bytes([0])) or len(arg) == 17 and not arg[0]):
            self.overrides[writer] = arg
        elif (code == 19 and arg == b"reboot") or (code == 51 and arg == b"reset"):
            if code == 51:
                on_web, on_login, login = self.on_web, self.on_login, self.login
                self.__init__(self.password, self.clients)
                self.on_web, self.on_login, self.login = on_web, on_login, login
            self.people = {key: row for key, row in self.people.items() if row[32]}
            self.anon_slots.clear()
            self.restarting = True
            return []
        elif code == 11 and len(arg) == 11:
            freq, bw, sf, cr, repeat = struct.unpack("<IIBBB", arg)
            if repeat and freq not in (433000, 869495, 918000):
                return [INVALID]
            if not (300000 <= freq <= 2500000 and 7000 <= bw <= 500000 and 5 <= sf <= 12 and 5 <= cr <= 8):
                return [INVALID]
            self.params, self.repeat = arg[:10], arg[10]
            self.temp = None
        elif code == 12 and len(arg) == 1:
            self.power = struct.unpack("b", arg)[0]
        elif code == 6 and len(arg) == 4:
            seconds = int.from_bytes(arg, "little")
            if seconds < now() + self.clock_offset:
                return [INVALID]
            self.clock_offset = seconds - now()
        elif code != 7 or arg not in (bytes([0]), bytes([1])):
            return [INVALID if code in COMMANDS else UNSUPPORTED]
        return [OK]

    def announce(self, writer):
        if writer not in self.clients or self.updating:
            return
        if self.new[:32] not in self.people:
            if not (self.manual & 1) or self.auto[0] & (1 << self.new[32]):
                self.people[self.new[:32]] = self.new
            send_frame(writer, bytes([138]) + self.new)

    async def pushes(self, interval, ready):
        """Radio traffic, once for all browsers, while at least one is connected."""
        await asyncio.sleep(1)
        count = 0
        while True:
            await asyncio.sleep(interval)
            await ready.wait()
            timestamp = now()
            stamp = struct.pack("<I", timestamp)
            loop = asyncio.get_running_loop()
            # The raw logs precede their waiting pushes. Deliver a second
            # path later, without another queue entry or notification.
            target = next((i for i, slot in enumerate(self.slots) if any(slot)), None)
            peer = self.live_dm if target is not None else next(iter(self.people), None)
            if peer in self.people:
                self.live_dm = None
                body = "I can hear you from the ridge."
                secret = hashlib.sha256(peer + bytes([99])*32).digest()
                payload = bytes([99]) + peer[:1] + encrypted(secret, stamp + b"\0" + body.encode())
                self.broadcast(bytes.fromhex("88 f5 a1 09 02 02 12") + payload)
                self.store(message(peer, body, timestamp=timestamp))
                self.broadcast(WAITING)
                loop.call_later(0.25, self.broadcast, bytes.fromhex("88 07 a6 09 01 02") + payload)
            if target is not None:
                count += 1
                body = f"River: Signal check {count}"
                payload = group_payload(self.slots[target][32:], stamp, body.encode())
                self.broadcast(bytes.fromhex("88 f5 a1 15 43 0202 a4be 0303") + payload)
                self.store(message(target, body, path=0x43, timestamp=timestamp))
                self.broadcast(WAITING)
                loop.call_later(0.15, self.broadcast, bytes.fromhex("88 09 a7 15 01 12") + payload)
                late = bytes.fromhex("88 e4 98 14 12340000 42 0202 3412") + payload
                loop.call_later(0.50, self.broadcast, late)
                loop.call_later(0.60, self.broadcast, late)  # same route, still one path


def send_frame(writer, payload, opcode=2):
    if writer.is_closing():
        return
    n = len(payload)
    length = bytes([n]) if n < 126 else struct.pack("!BH", 126, n)
    writer.write(bytes([128 | opcode]) + length + payload)


def respond(writer, status, body=b"", **headers):
    lines = [f"HTTP/1.1 {status} {HTTPStatus(status).phrase}", f"Content-Length: {len(body)}", "Connection: close"]
    lines.extend(f"{key}: {value}" for key, value in {**SAFETY, **headers}.items())
    writer.write(("\r\n".join(lines) + "\r\n\r\n").encode() + body)


def authority(host, port):
    return host if port == 80 else f"{host}:{port}"


def checked_host(headers, port):
    value = headers.get("host", "").lower()
    return next((host for host in ("127.0.0.1", "localhost") if value == authority(host, port)), None)


def accepts_gzip(value):
    """CompanionWebRequest::acceptsGzip."""
    any_coding = False
    for item in value.lower().split(","):
        name, *rest = [part.strip() for part in item.split(";")]
        allowed = not (rest and re.fullmatch(r"q=0(\.0*)?", rest[0]))
        if name == "gzip":
            return allowed
        if name == "*":
            any_coding = allowed
    return any_coding


def within_limits(head, body):
    """CompanionWebRequestLimit. The radio resets the connection of anything larger."""
    first, *lines = head.decode("latin1").strip().split("\r\n")
    return (len(first) < MAX_FIRST_LINE and len(lines) <= MAX_HEADERS
            and body.count(b"&") + body.count(b"\0") < MAX_FIELDS and len(head) + len(body) <= MAX_REQUEST)


class Mock:
    def __init__(self, args):
        self.args = args
        self.radio = Radio(args.password)
        self.radio.on_web, self.radio.on_login = self.set_web, self.set_login
        self.radio.login = not args.open
        self.update_page = False  # `ota start`: another server has the HTTP port
        self.owners = {}  # writer of each browser to its session
        self.pushes = None
        self.ready = asyncio.Event()  # not set while an update keeps the main loop waiting
        self.ready.set()
        self.down_until = 0
        self.ws_running = False
        self.listening = self.http_open = True  # an update can stop both
        self.starter = None  # the browser that started the update
        self.sessions = {}
        self.tickets = {}
        self.locked = self.failures = 0
        page = shipped_page()
        self.page = None if args.no_ui else compress(page)
        self.etag = etag(self.page or b"", page, args.ws_port)
        self.policy = policy(page) + "{}:" + str(args.ws_port)

    def revoke(self, sid):
        self.sessions.pop(sid, None)
        self.tickets = {key: value for key, value in self.tickets.items() if value[0] != sid}
        for writer in [writer for writer, owner in self.owners.items() if owner == sid]:
            self.close(writer, 1008, b"session ended")

    def close(self, writer, code, reason=b""):
        send_frame(writer, struct.pack("!H", code) + reason, 8)
        writer.close()
        self.leave(writer)

    def leave(self, writer):
        self.owners.pop(writer, None)
        for kept in (self.radio.clients, self.radio.overrides, self.radio.path_sizes):
            kept.pop(writer, None)
        self.radio.rx_asked.pop(writer, None)
        if not self.owners and self.pushes:
            self.pushes.cancel()
            self.pushes = None

    def restart(self, seconds=0, silent=False):
        """No close frame, no session left, and nothing listens for a while.

        silent: a browser only notices when it sends something, as after esp_restart().
        """
        self.radio.start = time.monotonic()
        self.radio.temp = None
        self.radio.restarting = self.radio.updating = False
        self.sessions.clear()
        self.tickets.clear()
        for writer in list(self.owners):
            if not silent:
                writer.transport.abort()
            self.leave(writer)
        self.down_until = time.monotonic() + seconds
        self.resume()

    def update(self, order):
        """An update, as MultiTransportCompanionInterface::prepareForHttpOta() leaves the browsers.

        by: "tcp" for an app on TCP, "other" for another WebSocket client. Otherwise a browser started it: the one
        with this client id, or the first one. Only that browser gets the lines.
        notice: false leaves out the line for the other browsers, as older firmware does.
        http: true leaves the HTTP port open, as firmware does that only stops its WebSocket server.
        """
        if not self.radio.updating:
            by = order.get("by")
            self.ready.clear()
            self.radio.updating = True
            self.listening = False
            self.http_open = order.get("http", False)
            self.starter = None if by in ("tcp", "other") else next(
                (writer for writer in self.owners if by in (None, self.radio.clients[writer])), None)
            for writer in list(self.owners):
                if writer is not self.starter and order.get("notice", True):
                    self.line(writer, "OTA: started by another client")
                if by == "tcp":
                    # A question that is under way would reset a closed connection, and the line with it.
                    writer.write_eof()
                    asyncio.get_running_loop().call_later(1, writer.close)
                    self.leave(writer)
        for line in order["update"]:
            self.line(self.starter, line)

    @staticmethod
    def line(writer, text):
        if writer:
            send_frame(writer, bytes([0x8c, 0]) + bytes(4) + text.encode()[:170])

    def resume(self):
        self.radio.updating = False
        self.listening = self.http_open = True
        self.starter = None
        self.ready.set()

    def set_web(self, on):
        """`set web.enabled`. Off ends all sessions, and the browsers are closed at their next check."""
        self.radio.web = on
        if not on:
            self.end_sessions()

    def set_login(self, on, again=False):
        """`set web.login`. On ends the sessions that were opened without it, a new password (`again`) all of them."""
        end = on and not self.radio.login or again
        self.radio.login = on
        if end:
            self.end_sessions()

    def end_sessions(self):
        self.sessions.clear()
        self.tickets.clear()
        for writer in list(self.owners):
            asyncio.get_running_loop().call_later(0.5, lambda writer=writer: writer in self.owners
                                                  and self.close(writer, 1008, b"session ended"))

    def control(self, order):
        """What a test can make happen from outside. Returns the client ids that are connected."""
        if "update" in order:
            self.update(order)
        if "resume" in order:
            self.resume()  # the update failed
        if "web" in order:
            self.set_web(order["web"])  # over USB
        if "login" in order:
            self.set_login(order["login"])  # over USB
        if "password" in order:
            self.radio.password = order["password"]
        if "confirms" in order:
            self.radio.confirms = order["confirms"]
            self.radio.estimate = order.get("estimate", 3000)
        if "found" in order:
            # Contact key: null for no answer, or [there, back] in hex.
            for key, paths in order["found"].items():
                self.radio.found[bytes.fromhex(key)] = paths and tuple(map(bytes.fromhex, paths))
            self.radio.estimate = order.get("estimate", 3000)
        for key, refusal in order.get("remote", {}).items():
            self.radio.remotes[bytes.fromhex(key)].refusal = refusal
        if "traced" in order:
            self.radio.traced, self.radio.trace_estimate = order["traced"], order.get("estimate")
        if "tempradio" in order:
            self.radio.temp_radio(order["tempradio"])  # from another app
        if "air" in order:
            self.radio.air = order["air"]
        if "samples" in order:
            # false: firmware that keeps none. A number: started so many samples ago.
            self.radio.keeps_samples = order["samples"] is not False
            self.radio.start = time.monotonic() - int(order["samples"]) * 300 - 100
            self.radio.sample_gap = range(*order.get("gap", (0, 0)))  # the first number without one, and the next with one
        if "contacts" in order:
            # That many more people, for the next time the page connects.
            for n in range(order["contacts"]):
                row = contact(9, f"Person {n:03}", 1, 255, prefix=b"\x40" + struct.pack(">H", n))
                self.radio.people[row[:32]] = row
        if "private" in order:
            self.radio.private = bytes.fromhex(order["private"])
        if "keys" in order:
            self.radio.keys = order["keys"]  # off, invalid or full
        if order.get("bare"):
            # A board without screen, buzzer, GPS and battery meter.
            radio = self.radio
            radio.settings = {key: value for key, value in radio.settings.items() if key != "buzzer" and not key.startswith("ui.")}
            radio.gps, radio.multiplier = None, 0
        if "store_delay" in order:
            self.radio.store_delay = order["store_delay"]  # adverts keep coming in
        if "store" in order:
            # Messages of the first contact, all at once.
            for body in order["store"]:
                self.radio.store(message(next(iter(self.radio.people)), body))
            self.radio.broadcast(WAITING)
        if "update_page" in order:
            self.update_page = order["update_page"]
        if order.get("ws") is False:
            # The WebSocket server stops for another reason than an update. `resume` starts it again.
            self.listening = False
            for writer in list(self.owners):
                writer.close()
                self.leave(writer)
        if "restart" in order:
            self.restart(order["restart"], order.get("silent", False))
        if "rewind" in order:
            # As if the last messages were never confirmed: they are sent again after a reconnect.
            for client, last in self.radio.cursors.items():
                self.radio.cursors[client] = max(0, last - order["rewind"])
        for row in order.get("messages", []):
            source = row["from"]
            self.radio.store(message(bytes.fromhex(source) if isinstance(source, str) else source,
                                     row["text"], timestamp=row["time"]))
            self.radio.broadcast(WAITING)
        if "response" in order:
            self.radio.unhandled_response(bytes.fromhex(order["response"]))
        if "push" in order:
            self.radio.broadcast(bytes.fromhex(order["push"]))  # as it is, also when it is no valid frame
        if "hears" in order:
            self.radio.hear(bytes.fromhex(order["hears"]), order.get("late", 0), order.get("offset", -112))  # a packet, without signal and strength
        if "rx_log" in order:
            self.radio.rx_log = order["rx_log"]
        if "close" in order:
            for writer in list(self.owners):
                self.close(writer, order["close"])
        return {"clients": sorted(self.radio.clients.values()), "sent": self.radio.sent}

    def expire(self):
        t = time.monotonic()
        for sid in self.owners.values():
            if sid in self.sessions:
                self.sessions[sid] = t + 86400  # an open socket counts as activity
        for sid in list(self.sessions):
            if self.sessions[sid] <= t:
                self.revoke(sid)
        self.tickets = {key: value for key, value in self.tickets.items() if value[1] > t}
        return t

    async def expire_idle(self):
        while True:
            await asyncio.sleep(1)
            self.expire()

    def http(self, writer, method, path, headers, body):
        extra = {"Content-Type": "application/json", "Cache-Control": "no-store"}

        def reply(status, **fields):
            respond(writer, status, json.dumps({"ok": status == 200, **fields}).encode(), **extra)

        if (method, path) == ("POST", "/mock"):
            return reply(200, **self.control(json.loads(body)))
        if not self.http_open or not self.radio.web:
            return
        if self.update_page:
            home = (method, path) == ("GET", "/")
            return respond(writer, 200 if home else 404, b"update page" if home else b"")
        host = checked_host(headers, self.args.port)
        if not host:
            return reply(421, error="invalid_request")
        if method == "POST" and headers.get("origin") != "http://" + authority(host, self.args.port):
            return reply(403, error="invalid_request")
        path = path.partition("?")[0]
        form = headers.get("content-type", "").split(";")[0] == FORM
        if len(body) > MAX_BODY or "transfer-encoding" in headers:
            return reply(413, error="too_large")
        if body and not ((method, path) == ("POST", "/api/login") and form):
            return reply(404, error="not_found")
        if method == "GET" and path == "/" and self.page:
            if not accepts_gzip(headers.get("accept-encoding", "")):
                return respond(writer, 406, b"This page needs a browser that accepts gzip.\n",
                               **{"Content-Type": "text/plain", "Cache-Control": "no-store"})
            tag = self.etag
            same = {"ETag": tag, "Cache-Control": "no-cache",
                    "Content-Security-Policy": self.policy.format(headers["host"].rsplit(":", 1)[0])}
            if tag in headers.get("if-none-match", ""):
                return respond(writer, 304, **same)
            return respond(writer, 200, self.page, **same,
                           **{"Content-Encoding": "gzip", "Content-Type": "text/html; charset=utf-8"})
        t = self.expire()
        cookie = SimpleCookie(headers.get("cookie", "")).get("mc_session")
        sid = cookie.value if cookie else ""
        route = method, path
        if route == ("POST", "/api/login"):
            if t < self.locked:
                return reply(429, error="locked", retry_s=math.ceil(self.locked - t))
            supplied = parse_qs(body.decode(errors="replace")).get("password", []) if form else []
            if self.radio.login and (not supplied or not secrets.compare_digest(supplied[0].encode(), self.radio.password.encode())):
                self.failures += 1
                if self.failures >= 5:
                    wait = min(300, 5 << min(self.failures - 5, 6))
                    self.locked = t + wait
                    return reply(429, error="locked", retry_s=wait)
                return reply(401, error="bad_password")
            self.failures = 0
            if len(self.sessions) >= 4:
                self.revoke(min(self.sessions, key=self.sessions.get))
            sid = secrets.token_hex(16)
            self.sessions[sid] = t + 86400
            extra["Set-Cookie"] = f"mc_session={sid}; Path=/; HttpOnly; SameSite=Strict"
            return reply(200)
        if route == ("POST", "/api/logout"):
            self.revoke(sid)
            extra["Set-Cookie"] = "mc_session=; Path=/; HttpOnly; SameSite=Strict; Max-Age=0"
            return reply(200)
        if route not in (("GET", "/api/session"), ("POST", "/api/ws-ticket")):
            return reply(404, error="not_found")
        if not (self.ws_running and self.listening):
            return reply(503, error="ws_unavailable")
        if sid not in self.sessions:
            return reply(401, error="unauthorized", **({"login": self.radio.login} if path == "/api/session" else {}))
        self.sessions[sid] = t + 86400
        if route == ("GET", "/api/session"):
            return reply(200, ws_port=self.args.ws_port, ws_path="/companion", fw="1.0 mock",
                         node=self.radio.name.decode(errors="replace"), login=self.radio.login)
        if len(self.tickets) >= 4:
            return reply(429, error="tickets_full")
        ticket = secrets.token_hex(16)
        self.tickets[ticket] = (sid, t + 30)
        return reply(200, ticket=ticket, ttl_s=30)

    async def ws(self, reader, writer, method, path, headers):
        url = urlsplit(path)
        host = checked_host(headers, self.args.ws_port)
        key = headers.get("sec-websocket-key")
        if (not host or method != "GET" or headers.get("origin") != "http://" + authority(host, self.args.port)
                or not key or url.path != "/companion" or headers.get("sec-websocket-protocol") != PROTOCOL
                or headers.get("upgrade", "").lower() != "websocket" or headers.get("sec-websocket-version") != "13"):
            return respond(writer, 401)
        t = self.expire()
        ticket = parse_qs(url.query).get("t", [""])[0]
        sid, _ = self.tickets.pop(ticket, ("", 0))
        if sid not in self.sessions:
            return respond(writer, 401)
        self.sessions[sid] = t + 86400
        digest = hashlib.sha1((key + "258EAFA5-E914-47DA-95CA-C5AB0DC85B11").encode()).digest()
        accept = base64.b64encode(digest).decode()
        writer.write(("HTTP/1.1 101 Switching Protocols\r\nUpgrade: websocket\r\nConnection: Upgrade\r\n"
                      f"Sec-WebSocket-Accept: {accept}\r\nSec-WebSocket-Protocol: {PROTOCOL}\r\n\r\n").encode())
        if len(self.owners) >= BROWSER_PLACES:
            send_frame(writer, struct.pack("!H", 4001) + b"busy", 8)
            return
        self.owners[writer] = sid
        # The default id belongs to the place, until the browser sends its own.
        self.radio.clients[writer] = next(f"ws-{i}" for i in range(BROWSER_PLACES)
                                          if f"ws-{i}" not in self.radio.clients.values())
        self.pushes = self.pushes or asyncio.create_task(self.radio.pushes(self.args.interval, self.ready))
        asyncio.get_running_loop().call_later(1, self.radio.announce, writer)
        try:
            while True:
                flags, length = await reader.readexactly(2)
                opcode = flags & 15
                size = length & 127
                if size == 126:
                    size = int.from_bytes(await reader.readexactly(2), "big")
                if not length & 128 or flags & 240 != 128:
                    send_frame(writer, struct.pack("!H", 1002), 8)
                    return
                if length & 127 == 127 or size > 176:
                    send_frame(writer, struct.pack("!H", 1009), 8)
                    return
                mask = await reader.readexactly(4)
                data = bytes(b ^ mask[i % 4] for i, b in enumerate(await reader.readexactly(size)))
                waiting = writer in self.owners
                await self.ready.wait()
                if writer not in self.owners:
                    # What arrived before a silent restart is lost. The next data gets a reset.
                    if waiting:
                        await reader.read(1)
                    return
                if opcode == 8:
                    send_frame(writer, data, 8)
                    return
                if opcode == 9:
                    send_frame(writer, data, 10)
                elif opcode == 10:
                    continue
                elif opcode != 2 or not size:
                    send_frame(writer, struct.pack("!H", 1003), 8)
                    return
                else:
                    for frame in self.radio.command(data, writer):
                        send_frame(writer, frame)
                    if self.radio.restarting:
                        self.restart(silent=True)
                        # A browser only notices when it sends something. That gets a reset.
                        await reader.read(1)
                        writer.transport.abort()
                        return
                await writer.drain()
        finally:
            self.leave(writer)

    async def handle(self, reader, writer):
        try:
            if time.monotonic() < self.down_until:
                return
            head = await asyncio.wait_for(reader.readuntil(b"\r\n\r\n"), 10)
            start, *lines = head.decode("latin1").strip().split("\r\n")
            method, path, _ = start.split()
            headers = {}
            for line in lines:
                name, value = line.split(":", 1)
                name = name.lower()
                headers[name] = value.strip() if name not in headers else headers[name] + ", " + value.strip()
            if writer.get_extra_info("sockname")[1] == self.args.ws_port:
                if not self.listening:
                    return
                await self.ws(reader, writer, method, path, headers)
            else:
                length = int(headers.get("content-length", 0))
                if not 0 <= length <= 4096:
                    return
                body = await asyncio.wait_for(reader.readexactly(length), 10)
                # The radio does not read a body that is too long, it only answers.
                if path != "/mock" and not within_limits(head, body if length <= MAX_BODY else b""):
                    return writer.transport.abort()
                self.http(writer, method, path, headers, body)
        except (ConnectionError, asyncio.IncompleteReadError, asyncio.TimeoutError, asyncio.LimitOverrunError, ValueError):
            pass
        finally:
            writer.close()
            with suppress(ConnectionError):
                await writer.wait_closed()


async def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--port", type=int, default=8080)
    parser.add_argument("--ws-port", type=int, default=8765)
    parser.add_argument("--password", default="meshcore")
    parser.add_argument("--open", action="store_true", help="ask for no web password, as a new radio")
    parser.add_argument("--interval", type=float, default=15)
    parser.add_argument("--no-ui", action="store_true")
    args = parser.parse_args()
    if args.ws_port == args.port:
        parser.error("Use distinct HTTP and WebSocket ports")
    if args.interval <= 0:
        parser.error("Use a positive push interval")
    mock = Mock(args)
    http = await asyncio.start_server(mock.handle, "127.0.0.1", args.port)
    try:
        ws = await asyncio.start_server(mock.handle, "127.0.0.1", args.ws_port)
    except OSError:
        print(f"Cannot listen on WebSocket port {args.ws_port}", flush=True)
        async with http:
            await http.serve_forever()
        return
    mock.ws_running = True
    print(f"Serving http://{authority('127.0.0.1', args.port)} with WebSocket port {args.ws_port}", flush=True)
    async with http, ws:
        await asyncio.gather(http.serve_forever(), ws.serve_forever(), mock.expire_idle())


if __name__ == "__main__":
    with suppress(KeyboardInterrupt):
        asyncio.run(main())
