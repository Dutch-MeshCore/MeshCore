#!/usr/bin/env python3
"""DMC fleet jobs: admin key management, job signing, sending and ack checking.

Wire format and security model: docs/dmc_fleet_design.md
Usage guide: docs/fleet_reference.md

Requires: cryptography (pip install cryptography); pyserial only for `send`.

  dmc_fleet.py keygen ops.key                      # new admin key (keep it secret)
  dmc_fleet.py pub ops.key                         # public key for `fleet key set`
  dmc_fleet.py sign --key ops.key --channel '#my-fleet' --target 'nl-ut' \
      --ack errors 'set flood.max 48;set dc.gate on'
  dmc_fleet.py send --port COM5 --channel-idx 2 --key ops.key --channel '#my-fleet' \
      --target '*' 'get flood.max'
  dmc_fleet.py verify-ack --key ops.key --node <node pubkey hex> 'Node A: #7 ok a1b2c3 9f8e7d6c OK'
"""

import argparse
import base64
import hashlib
import hmac
import json
import os
import struct
import sys
import time

from cryptography.hazmat.primitives.asymmetric.ed25519 import Ed25519PrivateKey
from cryptography.hazmat.primitives.asymmetric.x25519 import X25519PrivateKey, X25519PublicKey
from cryptography.hazmat.primitives import serialization

DATA_TYPE = 0xFFD0
VERSION = 1
DOMAIN = b"DMCFLEET1"
ACK_DOMAIN = b"DMCFACK1"
HDR_LEN = 19
SIG_LEN = 64
MAX_BLOB = 165
TEXT_MAX = MAX_BLOB - HDR_LEN - SIG_LEN
ACK_MODES = {"none": 0, "errors": 1, "all": 2}
F_ACK_DONE = 0x04
F_STRICT = 0x08
CMD_SEND_CHANNEL_DATA = 0x3E

P = 2**255 - 19


# --- keys -------------------------------------------------------------------

def load_seed(path):
    with open(path, "r", encoding="ascii") as f:
        seed = bytes.fromhex(f.read().strip())
    if len(seed) != 32:
        raise SystemExit(f"{path}: expected a 32-byte hex seed")
    return seed


def pub_from_seed(seed):
    return Ed25519PrivateKey.from_private_bytes(seed).public_key().public_bytes(
        serialization.Encoding.Raw, serialization.PublicFormat.Raw)


def b64(data):
    return base64.b64encode(data).decode().rstrip("=")


# --- channel ----------------------------------------------------------------

def channel_secret(spec):
    """'#name' (hashtag channel) or 32/64 hex chars, as `fleet channel` takes it."""
    if spec.startswith("#"):
        return hashlib.sha256(spec.encode()).digest()[:16]
    secret = bytes.fromhex(spec)
    if len(secret) not in (16, 32):
        raise SystemExit("channel: need 32/64 hex chars or #name")
    return secret


def channel_id(secret):
    if len(secret) == 32 and secret[16:] == bytes(16):
        secret = secret[:16]
    return hashlib.sha256(secret).digest()[:8]


# --- jobs -------------------------------------------------------------------

def build_job(seed, secret, counter, target, script, ack="none", done=False, strict=False,
              expires=0, run_at=0):
    target_b = target.encode("ascii")
    script_b = script.encode("ascii")
    if not 0 < len(target_b) or len(target_b) + len(script_b) > TEXT_MAX or not script_b:
        raise SystemExit(f"target + script must be 1..{TEXT_MAX} bytes (got {len(target_b) + len(script_b)})")
    if counter <= 0 or counter >= 2**32:
        raise SystemExit("counter must be 1 .. 2^32-1")
    flags = ACK_MODES[ack] | (F_ACK_DONE if done else 0) | (F_STRICT if strict else 0)
    pub = pub_from_seed(seed)
    body = bytes([VERSION, flags]) + pub[:4] + struct.pack("<III", counter, expires, run_at) \
        + bytes([len(target_b)]) + target_b + script_b
    sig = Ed25519PrivateKey.from_private_bytes(seed).sign(DOMAIN + channel_id(secret) + body)
    return body + sig


def counter_file(key_path):
    return key_path + ".counter"


def next_counter(key_path):
    """Sequential per key (stored next to the key file). Nodes keep a 64-job window, so
    counters must not jump: a re-send of job N still reaches a node that ran N+1..N+63."""
    path = counter_file(key_path)
    last = 0
    if os.path.exists(path):
        with open(path, "r", encoding="ascii") as f:
            last = int(f.read().strip() or 0)
    return last + 1


def store_counter(key_path, counter):
    with open(counter_file(key_path), "w", encoding="ascii") as f:
        f.write(str(counter))


def parse_time(s):
    if not s:
        return 0
    if s.isdigit():
        return int(s)
    from datetime import datetime
    return int(datetime.fromisoformat(s).timestamp())


# --- acks -------------------------------------------------------------------

def ed_to_montgomery(pub):
    y = int.from_bytes(pub, "little") & ((1 << 255) - 1)
    u = (1 + y) * pow(1 - y, P - 2, P) % P
    return u.to_bytes(32, "little")


def ack_secret(seed, node_pub):
    scalar = bytearray(hashlib.sha512(seed).digest()[:32])
    scalar[0] &= 248
    scalar[31] &= 127
    scalar[31] |= 64
    priv = X25519PrivateKey.from_private_bytes(bytes(scalar))
    return priv.exchange(X25519PublicKey.from_public_bytes(ed_to_montgomery(node_pub)))


def verify_ack(seed, node_pub, line):
    """line: the channel text, with or without the 'name: ' prefix."""
    if ": #" in line:
        line = line.split(": ", 1)[1]
    parts = line.split(" ", 4)
    if len(parts) < 4 or not parts[0].startswith("#"):
        raise SystemExit("not a fleet ack line")
    counter, status, pk6, tag = parts[:4]
    reply = parts[4] if len(parts) > 4 else ""
    if node_pub[:3].hex() != pk6:
        return False, "node key does not match the ack's key prefix"
    signed = f"{counter} {status} {pk6}" + (f" {reply}" if reply else "")
    mac = hmac.new(ack_secret(seed, node_pub), ACK_DOMAIN + signed.encode(), hashlib.sha256).digest()[:4]
    return hmac.compare_digest(mac.hex(), tag), f"{counter} {status} {reply}".strip()


# --- companion --------------------------------------------------------------

def send_via_companion(port, channel_idx, blob, baud=115200):
    import serial
    frame = bytes([CMD_SEND_CHANNEL_DATA, channel_idx, 0xFF]) + struct.pack("<H", DATA_TYPE) + blob
    with serial.Serial(port, baud, timeout=3) as ser:
        ser.write(b"<" + struct.pack("<H", len(frame)) + frame)
        deadline = time.time() + 5
        buf = b""
        while time.time() < deadline:
            buf += ser.read(64)
            while len(buf) >= 3:
                start = buf.find(b">")
                if start < 0:
                    buf = b""
                    break
                buf = buf[start:]
                if len(buf) < 3:
                    break
                n = buf[1] | (buf[2] << 8)
                if len(buf) < 3 + n:
                    break
                resp, buf = buf[3:3 + n], buf[3 + n:]
                if resp[:1] == b"\x00":
                    return True, "sent"
                if resp[:1] == b"\x01":
                    return False, f"companion error code {resp[1] if len(resp) > 1 else '?'}"
        return False, "no answer from companion"


# --- cli --------------------------------------------------------------------

def add_job_args(p):
    p.add_argument("--key", required=True, help="admin key file (hex seed)")
    p.add_argument("--channel", required=True, help="fleet channel: #name or hex secret")
    p.add_argument("--target", required=True, help="selector: '*', 'tag', '+tag', '!tag', '@pubprefix'")
    p.add_argument("--counter", type=int, help="job id (default: next for this key)")
    p.add_argument("--ack", choices=ACK_MODES, default="none")
    p.add_argument("--done", action="store_true", help="nodes that already ran it answer 'done'")
    p.add_argument("--strict", action="store_true", help="reject on nodes that ran a newer job")
    p.add_argument("--expires-hours", type=float, default=72, help="0 = never (default 72)")
    p.add_argument("--run-at", help="epoch seconds or ISO time; needs a set clock on the node")
    p.add_argument("script", help="CLI commands separated by ';'")


def make_job(a):
    seed = load_seed(a.key)
    counter = a.counter or next_counter(a.key)
    run_at = parse_time(a.run_at)
    base = run_at or int(time.time())
    expires = int(base + a.expires_hours * 3600) if a.expires_hours else 0
    blob = build_job(seed, channel_secret(a.channel), counter, a.target, a.script, a.ack, a.done,
                     a.strict, expires, run_at)
    return counter, blob


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = ap.add_subparsers(dest="cmd", required=True)

    p = sub.add_parser("keygen", help="create an admin key file")
    p.add_argument("file")
    p = sub.add_parser("pub", help="print the public key for `fleet key set`")
    p.add_argument("file")
    p = sub.add_parser("sign", help="build + sign a job, print it as hex")
    add_job_args(p)
    p.add_argument("--json", action="store_true")
    p = sub.add_parser("send", help="build + sign a job and send it through a USB companion")
    add_job_args(p)
    p.add_argument("--port", required=True)
    p.add_argument("--channel-idx", type=int, required=True, help="companion channel slot of the fleet channel")
    p = sub.add_parser("verify-ack", help="check the tag of an ack line")
    p.add_argument("--key", required=True)
    p.add_argument("--node", required=True, help="node public key (hex)")
    p.add_argument("line")

    a = ap.parse_args(argv)

    if a.cmd == "keygen":
        if os.path.exists(a.file):
            raise SystemExit(f"{a.file} exists, not overwriting")
        seed = os.urandom(32)
        fd = os.open(a.file, os.O_WRONLY | os.O_CREAT | os.O_EXCL, 0o600)
        with os.fdopen(fd, "w", encoding="ascii") as f:
            f.write(seed.hex() + "\n")
        pub = pub_from_seed(seed)
        print(f"public key (hex):    {pub.hex()}")
        print(f"public key (base64): {b64(pub)}")
    elif a.cmd == "pub":
        pub = pub_from_seed(load_seed(a.file))
        print(f"hex:    {pub.hex()}")
        print(f"base64: {b64(pub)}")
        print(f"key id: {pub[:4].hex()}")
    elif a.cmd == "sign":
        counter, blob = make_job(a)
        store_counter(a.key, counter)
        if a.json:
            print(json.dumps({"counter": counter, "data_type": DATA_TYPE, "blob": blob.hex()}))
        else:
            print(f"counter {counter}, {len(blob)} bytes, data_type 0x{DATA_TYPE:04X}")
            print(blob.hex())
    elif a.cmd == "send":
        counter, blob = make_job(a)
        store_counter(a.key, counter)
        ok, msg = send_via_companion(a.port, a.channel_idx, blob)
        print(f"job {counter}: {msg}")
        return 0 if ok else 1
    elif a.cmd == "verify-ack":
        ok, what = verify_ack(load_seed(a.key), bytes.fromhex(a.node), a.line)
        print(("VALID   " if ok else "INVALID ") + what)
        return 0 if ok else 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
