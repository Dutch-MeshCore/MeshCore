# DMC Fleet Jobs — design (draft for approval)

Status: **approved 2026-12-04**. Branch `enhancement/dmc-dev-fleet`.

## 1. What and why

Operators of many DMC repeaters today change settings one node at a time:
log in remotely (admin password), type CLI commands, log out, next node.
For a fleet of 20-100 repeaters a single preset change (a new `flood.max`,
a filter rule, a region) takes hours and nodes that were offline are missed.

Fleet jobs let an operator send **one signed message** over the mesh that runs
a short CLI script on every repeater whose tags match, and optionally have
each node report back.

* Enrol once per node: fleet channel, admin public key(s), tags, `fleet on`.
* A **job** = target selector + short CLI script + job counter + signature.
* Each node runs a given job **at most once** (persisted, survives reboot).
* Execution is **deferred** to `loop()`, one command per pass — never inside
  the radio receive path.
* Optional **ack**: node reports the outcome back to the sender.
* **Re-sending** the same job reaches nodes that were offline; nodes that
  already ran it ignore it (or just say "done" if asked).

**Off by default.** With `fleet off` (the default) the node does not look at
fleet traffic at all and behaves exactly as today. All settings live in a
ConfigSerializer-managed file, never in a `memset` NodePrefs blob.

### Non-goals (v1)

* Not a replacement for remote admin login. Interactive work, reading long
  outputs and secrets handling stay on the existing login path.
* No scripts longer than one packet (≈80 bytes of target + script). Multi-part
  jobs are a possible v2.
* No companion / room-server support; repeaters only (incl. packet-log and
  observer variants, which share `simple_repeater`).
* No firmware-update distribution (only `start ota` as an admin-level command).

### Anti-goals (would make this a failure even if it "works")

* Anyone who learns the channel PSK can reconfigure the fleet.
* A single replayed/recorded packet can re-run a job later.
* Acks from a large fleet flood the mesh and drown normal traffic.
* A job can lock the operator out (change passwords, private key, erase).

## 2. Approaches considered

| | Approach | Trade-off |
|-|----------|-----------|
| A | **Channel PSK = authority.** Anything that decrypts on the fleet channel is executed. | Simplest. But the PSK sits on every operator phone/companion and in every enrolled repeater's flash: one stolen or extracted node = admin on every repeater. No replay protection beyond the dedupe table. **Rejected.** |
| B | **Signed jobs, channel only as transport** (recommended). Jobs carry an Ed25519 signature from an admin key the node pinned at enrolment; replay counter; capability levels. | Costs 64 bytes of signature per packet (script space ≈80 bytes) and an Ed25519 verify per targeted job. Extracting a repeater's flash or learning the PSK no longer grants control. |
| C | **Host-side automation of existing remote admin** (a script logs in to every node in turn and types commands). | No firmware change and full CLI reach, but needs every node's admin password on the host, O(N) round trips with retries, slow on a busy mesh, and offline nodes still need bookkeeping. Remains useful for small fleets; not what was asked. |

**Recommendation: B.** The rest of this document describes B.

## 3. Trust model

* **Admin key**: an Ed25519 key pair dedicated to fleet signing. The private
  key lives only with the operator's signing tool (see §10), never on a
  repeater and never on a companion radio.
* **Pinning**: each repeater stores up to **2 key slots** (public key +
  capability level), set locally (serial console or an existing remote admin
  login). There is no trust-on-first-use over the air.
* **Channel**: the fleet channel (PSK or `#hashtag`-derived secret) is only
  transport and a cheap pre-filter. It gives confidentiality of job contents
  against outsiders but **no authority**.
* **Recommended setup**: slot 0 = *operational* key (level `admin` or
  lower, used daily); slot 1 = *recovery* key (level `keys`, kept offline,
  used only to rotate/revoke slot 0).

What an attacker can do with…

| Has | Can | Cannot |
|-----|-----|--------|
| Fleet PSK only | read job contents, send junk (costs verifies, rate-limited), forge acks to the operator* | run anything |
| Flash dump of one repeater | everything above; reconfigure *that* repeater | sign jobs for the rest of the fleet |
| Recorded old job packet | re-send it: nodes that ran it ignore it; nodes that never ran it would run it **until it expires** (§5) | run it twice on a node, run it after expiry (clock permitting) |
| Operational private key | run up to the key's level on all nodes | change keys/passwords/private keys (if recovery key exists, it revokes the stolen key) |

\* acks carry a per-node authentication tag (§8) so the signing tool can
detect forged acks.

## 4. Job wire format

Transport: `PAYLOAD_TYPE_GRP_DATA` on the fleet channel, `data_type` in the
dev range **`0xFFD0`** while in development (a registered value can be
requested later). Blob ≤ 165 bytes (`MAX_GROUP_DATA_LENGTH`), little-endian:

| Off | Size | Field |
|-----|------|-------|
| 0 | 1 | `ver` = 1 |
| 1 | 1 | `flags` — bits 0-1 ack mode (0 none, 1 errors, 2 all); bit 2 `ACK_DONE` (nodes that already ran the job answer "done" without re-running); bit 3 `STRICT` (reject unless counter > highest seen, for order-sensitive jobs) |
| 2 | 4 | `key_id` — first 4 bytes of the signer's public key (selects the slot) |
| 6 | 4 | `counter` — job id, unique and increasing per key |
| 10 | 4 | `expires` — epoch seconds; 0 = no expiry (signing tool sets 72 h by default) |
| 14 | 4 | `run_at` — epoch seconds; 0 = run now |
| 18 | 1 | `tlen` — length of target selector |
| 19 | tlen | target selector (ASCII, §6) |
| … | n | script (ASCII, commands separated by `;` or `\n`) |
| end-64 | 64 | Ed25519 signature |

Signed message = `"DMCFLEET1"` ‖ `channel_id` (first 8 bytes of
SHA-256 of the channel secret) ‖ bytes `0 … end-65` of the blob. The domain
prefix means a fleet key signature can never be confused with an advert or
any other MeshCore signature; the channel id binds the job to one fleet
channel.

Space: 165 − 19 − 64 = **82 bytes for target + script**, e.g.
`tlen=6 "nl-ut " + "set flood.max 48;set dc.gate on;filter rate 5"` fits.

## 5. Replay protection and "once per job"

Per key slot the node keeps `high` (highest counter executed) and a 64-bit
bitmap of which of `high-63 … high` were executed. A job is a **duplicate**
if its counter is in the bitmap, **stale** if `counter ≤ high − 64`, and
**out of order** (rejected only when `STRICT`) if `counter < high`.

* Counter state is marked **after** the job ran, not when it was queued, so a
  job lost to a reboot or a full queue is caught by the next re-send.
* State is persisted in its own small file (`/fleet_rp`), written once per
  executed job (rare; not per packet).
* Replacing a slot's public key resets that slot's replay state (old
  signatures cannot verify against the new key anyway).
* **Expiry** is defence in depth: enforced only when the node's clock is
  plausibly set (later than the firmware build date). Clocks on repeaters can
  be wrong or set by any admin, so the counter window is the primary
  protection; expiry limits how long a recorded job can be "replayed" to
  nodes that never saw it. (The mesh-clock work happening in parallel makes
  clocks more trustworthy but also means a time-sync attacker could skew
  expiry; that is why expiry never stands alone.)

## 6. Targeting

Node state: up to 8 tags, `[a-z0-9._-]`, ≤ 48 chars total (`fleet tags`).
Selector = space-separated terms:

| Term | Meaning |
|------|---------|
| `*` | every node |
| `tag` | match if node has `tag` (any plain term may match = OR) |
| `+tag` | node **must** have `tag` (AND) |
| `!tag` | node must **not** have `tag` (exclude) |
| `@a1b2c3` | node public-key prefix (hex, ≥ 2 bytes) |

A node matches if no `!` term matches, all `+` terms match, and (if any
plain/`@` terms exist) at least one matches. Examples: `*`,
`nl-ut nl-gld`, `+solar !test`, `@a1b2c3 @d4e5f6`.

**Order of checks on receipt** (cheapest first, before any crypto):
fleet on → data_type/ver/length sane → `key_id` matches a slot → target
matches → not duplicate/stale → verify budget available → **Ed25519 verify**
→ level check → expiry → rate limit → queue. Untargeted nodes never spend a
verify.

## 7. Capability levels

Each key slot has a level; each node also has a local ceiling
`fleet maxlevel` (local-only, default `config`) — the effective level is the
lower of the two. Every command in a script is classified **before anything
runs**; if any command is above the effective level the whole job is denied
(no partial execution).

| Level | Examples |
|-------|----------|
| `read` (0) | `get …`, `ver`, `board`, `clock`, `neighbors`, `stats-*`, `filter stats/list`, `get acl`, `pwrmgt.*`, `sensor get/list`, `fleet status` |
| `config` (1) | `set …` (except below), `filter …` edits, `advert`, `region` edits, `dc.gate …`, `clear stats`, `log start/stop`, `neighbor.remove`, `discover.neighbors`, `sensor set`, `powersaving …`, `fleet tags` |
| `admin` (2) | `reboot`, `start ota`, radio settings (`set freq/radio/tx/…`, `tempradio`), `time`/`clock sync`, `clkreboot`, `shutdown`/`poweroff`, `setperm` |
| `keys` (3) | `fleet key set/del` (rotate/revoke slots), `fleet off` (decommission) |
| **never** | `password`, `set guest.password` / `ro.password`, `prv.key` / `set prv.key`, `set bridge.secret`, `erase`, `log erase`, `fleet channel`, `fleet maxlevel` |

* Unknown/unclassified commands are treated as `admin` (fail closed), so new
  CLI commands are not silently fleet-reachable at `config`.
* "never" commands stay reachable via serial and normal admin login only.
* `reboot` / `start ota` / `shutdown` are run **last** and only after the ack
  (if any) has been transmitted.

## 8. Acks (results back to the operator)

Ack modes per job: none (default in the signing tool), errors only, all.
Plus `ACK_DONE` so a re-send can ask already-done nodes to confirm.

**Routing — direct, not flood.** A flooded ack is re-broadcast by every
repeater: N nodes × N repeaters transmissions. Instead the node sends the ack
as a **direct-routed** `GRP_TXT` on the fleet channel along the **reverse of
the path the job arrived on**, so only the repeaters on that one path
transmit it, and the operator's companion shows it as a normal channel
message. (Direct forwarding in the core already handles any payload type and
any path-hash size.)

**Format** (one `GRP_TXT`, ≤ 160 chars incl. `name: `):
`#<counter> <status> <tag8> <first reply, truncated>`
with status `ok`, `err`, `deny`, `stale`, `expired`, `noclock`, `busy`,
`done`. `<tag8>` = 4-byte HMAC over the ack text with the ECDH secret between
the node's identity key and the signer's public key — the signing tool (which
knows node public keys from adverts) can detect forged acks. Only the
**first** command's reply is included (truncated to fit); full output is a
job for remote login.

**Jitter**: each node waits a random 0…`fleet ack.spread` seconds
(default 30 s) plus 2 s per hop before sending, so acks from many nodes don't
collide near the operator.

**Airtime cost** (EU/UK narrow, SF8 / BW 62.5 kHz / CR 4/8, ≈ 1.1 s per
120-byte packet):

| | 50 nodes |
|-|----------|
| one job, flooded once | ≈ 50 transmissions ≈ 80 s mesh airtime total |
| acks flooded (rejected design) | ≈ 2 500 transmissions ≈ 45 min |
| acks direct, ~4 hops avg | ≈ 200 transmissions ≈ 4 min |
| acks "errors only", 2 failures | ≈ 8 transmissions ≈ 10 s |

Guidance in the user docs: use `errors` by default, `all` only for small
targets, and re-send with `ACK_DONE` to take attendance.

**Ack suppression** (counted in stats as `ack_suppressed`): no ack is sent
while the duty-cycle gate is active (`dc_gate_level > 0`), while a low-battery
forwarding gate is active, or if the job did not arrive via a usable path.
The job itself still runs.

## 9. Rate limits, queue, audit

* **Verify budget**: at most 6 signature verifications per minute; excess
  targeted jobs are dropped (`rl_verify`). Caps CPU spent on junk from a PSK
  holder.
* **Execution**: at most 12 jobs per hour per node (`rl_exec`).
* **Queue**: one running job + one scheduled job. A new job while full →
  `busy` (not marked done, so a re-send catches it).
* **Scripts**: ≤ 8 commands; one command per `loop()` pass.
* **Scheduled jobs** (`run_at`): accepted up to 7 days ahead, only when the
  node clock is plausible (else `noclock`). Held in RAM; lost on reboot (and
  recovered by a re-send, since not yet marked done). Allows coordinated
  cutovers, e.g. a radio change on all nodes at 03:00.
* **Audit counters** (`fleet stats`, also cleared by `clear stats`):
  `rx`, `untargeted`, `dup`, `stale`, `bad_sig`, `denied`, `expired`,
  `rl_verify`, `rl_exec`, `busy`, `run`, `failed`, `acks`, `ack_suppressed`,
  plus `last <key_id>:<counter> <status> <age>`.

## 10. Keys: enrol, rotate, revoke

Local / remote-admin CLI (all need serial or admin login):

```
fleet on | off
fleet channel <hex secret> | #hashtag      (local only)
fleet key set <0|1> <pubkey hex> <read|config|admin|keys>
fleet key del <0|1>
fleet tags <tag,tag,...>
fleet maxlevel <read|config|admin|keys>    (local only, default config)
fleet ack.spread <seconds>
fleet status | fleet stats
```

* **Rotate** operational key: recovery key signs
  `fleet key set 0 <newpub> admin`; re-send until all nodes ack.
* **Revoke** a leaked operational key: recovery key signs `fleet key del 0`.
  The leaked key's jobs stop verifying immediately on each node that ran it.
* **Recovery key leaked / lost**: only local or admin-login enrolment can fix
  it — intentionally there is no over-the-air path above `keys`.
* **Rotate the PSK**: run `fleet channel` via admin login (it is `never` over
  fleet on purpose: a wrong PSK would cut the node off).

**Signing tool**: needed to generate keys, build and sign jobs, verify ack
tags. See open question below. Native unit tests sign with the in-repo
Ed25519 code so they don't depend on it.

## 11. Interaction with existing features

* **Packet filter** (`Filter::allowPacketForward`): runs only on the
  *forward* decision. Local decoding happens before routing, so filter rules
  never stop a node from executing a job addressed to it; they can stop it
  from relaying the job further (e.g. rate/airtime limiters, `flood.max`).
  Fleet jobs count toward filter stats like any channel packet.
* **Region / duty-cycle gate**: gates flood *forwarding*, not local receipt —
  a gated node still runs jobs. Jobs sent with a region scope only spread
  inside that region (useful as a coarse targeting aid). Acks are direct
  routes, unaffected by flood gating, but are **suppressed** while the node
  itself is gated (§8).
* **Low-battery forwarding gate** (built in a separate session): fleet
  traffic is **not** exempt from it — a gated node stops relaying jobs and
  acks like any other traffic, still executes jobs addressed to it (receive
  is cheap), and suppresses its own acks. Its thresholds are `config`-level
  settings so a fleet job can tune them. Hook needed from that feature: a
  `isBatteryGated()` query (or equivalent) that the fleet code calls before
  sending an ack.
* **Remote admin login**: all `fleet` commands work there as on serial.
* **Observer / packet-log variants**: inherit from `simple_repeater`, so they
  get the feature automatically; nothing MQTT-specific in v1.

## 12. Code layout (for the builder)

* `examples/simple_repeater/Fleet.h/.cpp` — job parsing, targeting, replay
  window, capability classification, rate limits, queue, ack formatting;
  pure logic behind small interfaces (clock, storage, signature verify) so it
  is native-testable.
* `MyMesh`: override `searchChannelsByHash` (only when fleet on) and
  `onGroupDataRecv`; call `fleet.loop()` from `loop()`; route `fleet …` in
  `handleCommand`; send acks via `createGroupDatagram` + `sendDirect`.
* Prefs: `/fleet.json` via ConfigSerializer (on/off, channel, keys, levels,
  tags, maxlevel, ack.spread); replay state in `/fleet_rp`.
* `test/test_fleet/` native gtests: parsing/bounds, selector matching,
  replay window (dup/stale/strict/reboot), capability classification incl.
  fail-closed, signature verify (good/bad/wrong channel/wrong domain),
  expiry/noclock, rate limits, ack formatting/truncation.
* Docs: `docs/fleet_reference.md` (user-facing) + `cli_commands.md` entries.

## 13. Signing tool (decided)

* **v1, this branch:** Python script `tools/dmc_fleet.py` — keygen, build and
  sign jobs (hex blob), send via a USB companion (`CMD_SEND_CHANNEL_DATA`),
  verify ack tags.
* **Later, separate work in the DMC Toolbox repo:** a Toolbox page using
  browser WebCrypto Ed25519 + Web Serial/BLE to a companion, producing the
  same wire format.

## 14. Implementation notes (as built)

Differences from or additions to the sections above, decided while building:

* **Ack format** carries the node's public-key prefix so the signing tool
  knows which key to check the tag against:
  `#<counter> <status> <pk6> <tag8> <reply>`. The tag is
  HMAC-SHA256(ECDH(node, signer), `"DMCFACK1"` ‖ the line without the tag
  token), first 4 bytes.
* **Base64 public keys** are accepted by `fleet key set`: with hex the
  rotation command (16 + 64 + 6 chars) does not fit the 82-byte budget; with
  base64 (43 chars) it does.
* **Clock plausible** = later than 2025-01-01 (a fixed constant rather than the
  build date, so test builds and old builds behave the same).
* **Counters are sequential** per key; `tools/dmc_fleet.py` keeps the last one
  in `<key>.counter`. Time-based counters would push older jobs out of the
  64-job window and break re-sends.
* Jobs run with **remote-admin rights** (non-zero sender timestamp), so
  serial-only commands (`erase`, `prv.key`, log dump, `freq` via serial path)
  stay out of reach even if a classification slipped.
* Commands containing `|` are refused (the companion CLI prefix `xx|` would
  otherwise hide the real command from the classifier).
* `noclock` has no own counter; `region load` is `never` (it switches the CLI
  into multi-line mode).
* Low-battery gate: `MyMesh::fleetAckAllowed()` is the hook; today it only
  checks the duty-cycle gate.
