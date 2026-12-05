# Firmware update over LoRa (FUOTA) — design

Status: **design, not implemented.** Branch `enhancement/dmc-dev-lora-fuota`.

DMC repeaters on Wi-Fi builds already update over HTTP (manifest OTA,
`ota branch dev/stable`). Most repeaters have no Wi-Fi: they sit on a roof or a
mast and are updated by climbing up with a laptop. This document designs a second,
independent update path over LoRa itself, built for **one sender delivering one
image to a whole group of repeaters at the same time** (FUOTA, firmware update
over the air, multicast), not for one-by-one unicast transfers.

Off by default. A node with FUOTA off behaves exactly like today: it never
transmits FUOTA packets, never writes flash for them, and ignores them on receive.

---

## 1. Decisions at a glance

| Topic | Decision |
| --- | --- |
| What is sent | A **binary delta** against the image the repeaters are running, deflate-compressed. A full (compressed) image is the fallback, not the normal case. |
| Integrity | A **manifest signed (Ed25519) by a DMC release key** compiled into the firmware. Session commands are additionally signed by an admin of each repeater. |
| Transport | `PAYLOAD_TYPE_RAW_CUSTOM`, route DIRECT, empty path: zero-hop by construction, never forwarded by stock or DMC nodes. |
| Loss recovery | Fragments grouped in generations of 128; **systematic + random XOR parity** (a rateless erasure code). Repairs are driven by per-generation *deficit counts* aggregated from the group, not per-fragment NACKs. |
| Topology | Phase 1: **zero-hop** — one sender per neighbourhood. Later: **cascade** — a repeater that finished becomes the sender for its own neighbourhood. Never real-time relaying, never flooding. |
| Airtime | Sender capped at a configurable share of its duty-cycle reserve (default 25 %), lowest TX priority, pauses whenever the mesh is busy. Receivers transmit only short status replies when polled. |
| Staging | Inactive ESP32 A/B app slot. The received patch is kept in the tail of that same slot, so no filesystem space is used. |
| Apply | Only on a signed APPLY command (now, after a delay, or staggered). |
| Rollback | ESP-IDF bootloader rollback (enabled in our Arduino core) plus a first-boot radio check: the new image is marked valid only after the radio is up and a valid packet was received; otherwise it rolls back. |
| Unsupported | Single-app-slot ESP32 layouts, 4 MB boards whose slot cannot hold image + patch, nRF52, RP2040, STM32. They answer the offer with a reason code. |

---

## 2. Airtime budget

### 2.1 The channel

DMC default preset: **869.618 MHz, BW 62.5 kHz, SF8, CR 4/5**, preamble 32
symbols (MeshCore uses 32 for SF ≤ 8), explicit header, CRC on. The frequency is
in the ETSI 869.4–869.65 MHz sub-band: **10 % duty cycle = 360 s of TX per hour
per transmitter** (`set dutycycle auto`).

LoRa time on air (Semtech AN1200.13):

```
Tsym      = 2^SF / BW = 256 / 62 500          = 4.096 ms   (LDRO off: Tsym < 16 ms)
preamble  = (32 + 4.25) · Tsym                = 148.5 ms
symbols   = 8 + ceil((8·PL − 4·SF + 28 + 16) / (4·SF)) · (CR + 4)
```

A FUOTA data packet is a full MeshCore frame: 1 header byte + 1 path-length
byte + 184 payload bytes (8 FUOTA header + 176 fragment bytes), so the LoRa PHY
payload is PL = 186:

```
symbols   = 8 + ceil((8·186 − 32 + 44) / 32) · 5 = 8 + 47 · 5 = 243
payload   = 243 · 4.096 ms                     = 995.3 ms
ToA       ≈ 1 144 ms per 176-byte fragment    → 154 B/s goodput at 100 % TX
```

So the best case, the sender transmitting non-stop, moves 154 bytes per second.
The legal limit is far lower than that.

### 2.2 Image sizes

Measured on the current builds:

| Image | Bytes |
| --- | --- |
| `Heltec_v3_repeater` app image (v1.17.1) | 1 189 056 |
| same, zlib level 9 | 791 061 (66.5 %) |
| same, LZMA | 720 124 (60.6 %) |
| `RAK_4631_repeater` app image (nRF52) | 466 552 |

### 2.3 What that costs

Fragments k = size / 176, plus parity (assume 25 % in total over all repair
rounds for a lossy neighbourhood). Airtime = (k + parity) · 1.144 s. Hours of
the sender's legal budget at a FUOTA share of 100 %, 50 % and 25 % of its
360 s/h:

| Payload | fragments k | with 25 % parity | airtime | 100 % share | 50 % | **25 % (default)** |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| full image, raw (1.19 MB) | 6 756 | 8 445 | 161 min | 26.8 h | 53.7 h | 107 h |
| full image, deflate (≈ 790 KB) | 4 189 | 5 237 | 100 min | 16.6 h | 33.3 h | 66.6 h |
| delta 300 KB | 1 705 | 2 132 | 41 min | 6.8 h | 13.5 h | 27.1 h |
| delta 150 KB | 853 | 1 067 | 20 min | 3.4 h | 6.8 h | 13.6 h |
| **measured delta, v1.17.1 → v1.19.0.01 (114 KB)** | 646 | 808 | 15 min | 2.6 h | 5.1 h | **10.3 h** |
| delta 60 KB | 341 | 427 | 8 min | 1.4 h | 2.7 h | **5.4 h** |

Conclusions:

1. **Full images over LoRa are not practical** on this preset: three days of
   budget at a polite share, a day even if the sender gives up its entire legal
   allowance (and then cannot repeat anything else).
2. **A compressed delta against the running image is required.** Between two DMC
   builds of the same board most code is unchanged but shifted; a copy-with-
   difference delta (section 4.2) turns shifted code into long runs of
   near-zero bytes that compress very well. Measured (2.4): a jump across two
   upstream releases is 114 KB, 14 % of the compressed full image. Small DMC
   point releases should be well under that.
3. Even then an update is an **overnight job** at the default 25 % share
   (~90 s of TX per hour, under 3 % of channel time). That is the intended
   operating mode: start it in the evening, apply in the morning.
4. Receivers do not spend their own budget on data; they transmit only status
   replies (section 5.5), a few dozen short packets per session.
5. Duty cycle is per transmitter. Two senders in two different neighbourhoods
   run in parallel without sharing budget, but they do share channel time where
   they overlap, which is why phase 1 is one sender per neighbourhood.

### 2.4 Measured delta

Heltec V3 repeater, v1.17.1-dev (`18341f13`, the prebuilt) → v1.19.0.01
(`dmc-dev` `93de9894`, built for this measurement). That jump spans the upstream
v1.18.0 and v1.19.0 merges plus a month of DMC work, so it is close to a worst
case for a routine update. Estimated with a quick greedy copy-with-difference
matcher (12-byte seeds, approximate extension) followed by compression:

| | Bytes | vs. compressed full image |
| --- | ---: | ---: |
| old image | 1 189 056 | |
| new image | 1 205 216 | |
| covered by COPY_DIFF | 1 147 781 (95.2 %) | |
| LITERAL bytes | 57 435 | |
| control records | 7 908 | |
| new image, full, deflate-9 | 801 358 | 100 % |
| **patch, deflate-9** | **113 598** | **14.2 %** |
| patch, LZMA (reference only) | 100 292 | 12.5 % |

The production encoder (stage 2) will search harder than this estimate, so 114 KB
is an upper bound for this pair. Deflate is chosen over LZMA because the ESP32
ROM already decodes it; LZMA would win 12 % at the cost of a decoder in flash and
more RAM.

### 2.5 Faster data channel (later option)

The mesh channel uses only 869.587–869.649 MHz of the 869.4–869.65 MHz sub-band.
A session could move its data phase to **SF7 / BW125 at 869.4625 MHz**
(869.4–869.525 MHz, no overlap with the mesh channel): ≈ 322 ms per 184-byte
packet, **3.5× more data per second of budget**, and no FUOTA traffic on the
mesh channel at all. The cost: participating repeaters do not repeat on the mesh
channel while tuned away. That only fits a planned night window with a hard
fallback timer that retunes to the mesh preset. Out of scope for phase 1; the
protocol reserves an OFFER flag and fields for it.

---

## 3. Board support and storage

The new image is written into the **inactive app slot** (`esp_ota_get_next_update_partition`).
The received patch is staged in the **tail of the same slot**, past the end of
the new image:

```
inactive slot:  [ new image, written front to back ........ | free | patch + parity scratch ]
                0                                    new_size        slot_size − stage_size
```

Applying the patch reads the old image from the running slot and writes the
new image from offset 0, so it never touches the staged patch as long as
`new_size + stage_size ≤ slot_size`. Nothing is written to LittleFS/SPIFFS, so
prefs, ACL and region files are never at risk and no filesystem space is needed.
Flash is erased sector by sector in the background (never a multi-second
blocking erase in the radio loop).

Support is decided at run time from the partition table and reported in JOIN:

| Layout | Slot | Status |
| --- | --- | --- |
| `default_16MB.csv` (Heltec V4, T190, E213, E290, RC32…) | 6.4 MB | supported |
| `default_8MB.csv` (Heltec V3, Tracker V2, most S3 boards) | 3.2 MB | supported |
| `min_spiffs.csv` (4 MB boards) | 1.875 MB | supported while image + patch ≤ 1.875 MB (today: 1.19 MB + up to ~600 KB) |
| `default.csv` (4 MB) | 1.25 MB | effectively unsupported (`no-space`): a 1.19 MB image leaves no room for a patch |
| `max_app_4MB.csv`, `no_ota` (single slot) | — | unsupported (`no-slot`) |
| nRF52 | — | unsupported (`platform`) |
| RP2040, STM32 | — | unsupported (`platform`) |

**What nRF52 would need.** The RAK4631 repeater image is 467 KB; the nRF52840
application area is ~796 KB, so the Adafruit bootloader's dual-bank update
cannot hold two images in internal flash (2 × 467 > 796). Options, all later
work: (a) boards with external QSPI flash (stage the image there, then hand it to
a bootloader that can copy from QSPI — needs a bootloader change), (b) a much
smaller "update mode" image, or (c) staging the delta and applying it in a
bootloader. None is in scope; nRF52 answers `platform` and is skipped.

The new image itself must also be a FUOTA build: it carries the receive side,
the first-boot radio check (section 7.4) and the rollback confirmation.

---

## 4. The update artifact

The host tool (section 9) produces one **FUOTA bundle** per (board, base image,
target image).

### 4.1 Manifest (signed by the DMC release key)

```
magic          "DFU1"                    4
board_id       FNV-1a of the PlatformIO env name, e.g. "Heltec_v3_repeater"   4
target_ver     version string, NUL-padded                              16
target_build   build timestamp (unix seconds)                           4
target_size    new image length                                         4
target_sha256  SHA-256 of the full new image                           32
base_sha256    SHA-256 of the image the delta applies to (zero = full)  32
payload_kind   0 = full+deflate, 1 = delta v1 + deflate                 1
payload_size   bytes of the transported payload                         4
payload_sha256 SHA-256 of the transported payload                      32
key_id         which compiled-in DMC key signed this                    1
signature      Ed25519 over everything above                           64
```

198 bytes; carried in two MANIFEST packets. The release key's private half never
leaves the release workflow (GitHub Actions secret). The firmware compiles in
the public key(s), with room for two so the key can be rotated. Operators who
build their own firmware can add their own public key locally (`fuota key add`,
serial console only, never over the mesh).

`base_sha256` is compared with the running image's own hash
(`esp_partition_get_sha256` on the running slot). A repeater only accepts a delta
made against exactly what it is running.

Downgrades are refused (`target_build` older than the running build) unless the
admin's OFFER carries the `allow_downgrade` flag.

### 4.2 Delta format v1

The new image is described against the old one as a sequence of records:

```
COPY_DIFF  len, old_offset_delta   new[i] = old[o + i] + diff[i]   (diff mostly zero)
LITERAL    len                     new[i] = literal bytes
```

`old_offset_delta` is relative to the end of the previous copy, so code that
moved by a fixed amount costs a few bytes of control. Compiled code that only
shifted produces `diff` runs that are almost all zero (only relocated
addresses change), which is what makes the result compress well. The record
stream is then raw-deflate compressed.

On the device, deflate is decoded with the decompressor that is already in the
ESP32 ROM (`tinfl`, no flash cost; ~43 KB RAM only while applying), and the
records are applied in one forward pass: read old bytes from the running slot,
add `diff`, write new bytes to the inactive slot. No random access to the new
image, no second copy in RAM.

The encoder is host-side only (Python, `tools/fuota/`), so its search can be as
expensive as needed.

---

## 5. Session protocol

### 5.1 Framing

All FUOTA packets are `PAYLOAD_TYPE_RAW_CUSTOM`, route type DIRECT,
`path_len = 0`. Payload:

```
0..1  magic      0xD7 0xF0
2     ver_op     high nibble protocol version (1), low nibble opcode
3..4  session    random 16-bit id chosen by the sender
5..   body
```

| Op | Name | Direction | Signed | Body |
| --- | --- | --- | --- | --- |
| 0 | OFFER | sender → all | admin | sender key prefix (6), board_id, base hash prefix (8), target hash prefix (8), payload size, generations, flags, join window, share hint, Ed25519 sig (64) |
| 1 | MANIFEST | sender → all | DMC key (in manifest) | part number, manifest bytes |
| 2 | JOIN | node → sender | — | node key prefix (6), status code, running build, free stage space |
| 3 | DATA | sender → all | — (covered by payload hash) | generation (1), index (2), 176 fragment bytes |
| 4 | POLL | sender → all | — | round, reply window, generation range |
| 5 | STATUS | node → sender | — | node key prefix, per-generation deficits (see 5.5), state |
| 6 | APPLY | sender → all | admin | mode (now / delay / stagger), seconds, sig |
| 7 | ABORT | sender → all | admin | reason, sig |
| 8 | REPORT | node → sender | — | node key prefix, running version, result (staged / applied / rolled back / failed + code) |

DATA headers are 8 bytes, leaving exactly 176 bytes of fragment in the 184-byte
payload limit.

### 5.2 Who may start a session

A repeater takes part only if **all** of these hold:

1. `fuota` is `on` on that repeater (default `off`).
2. The OFFER is signed by a key that has the **admin** permission in that
   repeater's ACL (the same people who can log in as admin and run CLI
   commands today). Optional `set fuota.open on` also accepts any sender, for
   operators who rely on the DMC signature alone; off by default.
3. The manifest verifies against a compiled-in (or locally added) key.
4. `board_id` matches this build, and `base_sha256` matches the running image
   (or the payload is a full image).
5. There is room in the inactive slot (section 3).
6. It is not already in another session.

Replay: the session id is random per session and APPLY/ABORT include it and are
signed, so a recorded APPLY is useless outside its session. A replayed OFFER can
at most re-offer an old signed image, which the downgrade check refuses.

### 5.3 Phases

```
sender:   OFFER ×3 ─ MANIFEST ─ (join window) ─ DATA gen0 … genN ─ POLL ─ repair DATA ─ POLL … ─ APPLY ─ POLL(report)
node:          verify ─ verify ─ JOIN(jitter) ─ receive / decode ──── STATUS ─────── STATUS ─ verify+stage ─ reboot ─ REPORT
```

1. **Offer.** The sender broadcasts OFFER and MANIFEST three times over a join
   window (default 2 min). Eligible repeaters answer JOIN after a random delay
   inside the window; ineligible ones answer JOIN with a reason (`no-slot`,
   `wrong-base`, `no-space`, `platform`, `disabled` is silent) so the operator
   sees the whole neighbourhood at once.
2. **Data.** Generation by generation: the 128 systematic fragments, then the
   initial parity (default 12 %). A repeater that joined late is still served
   by the repair rounds.
3. **Repair rounds** (section 5.5) until every joined node reports complete, or
   the per-session repair cap is used up.
4. **Stage.** As soon as a node holds the whole payload it checks
   `payload_sha256`, applies the delta into the inactive slot, checks
   `target_sha256` over the result and runs the ESP-IDF image check. It then
   reports `staged` and waits. Staging changes nothing about the running node.
5. **Apply.** On a signed APPLY: `now`, `delay <s>` (everyone reboots together,
   for a coordinated cutover), or `stagger <s>` (each picks a random moment in
   the window, so the neighbourhood is never dark all at once). Nodes that are
   staged but never get APPLY drop the session after a timeout (default 7 days)
   and keep running the old image.
6. **Report.** After reboot the node reports its running version, and the
   sender's POLL afterwards collects who came back on the new version and who
   rolled back.

Session state (id, received bitmap, deficits) is saved, so a repeater that loses
power mid-session resumes instead of starting over.

### 5.4 Forward error correction

The payload is split into 176-byte fragments, grouped into **generations of
128** (22.5 KB each; a 300 KB delta is 14 generations, a full compressed image
36). Per generation:

* indices 0–127 are the **systematic** fragments (the data itself), so a node
  with no losses decodes nothing;
* indices ≥ 128 are **parity** fragments: parity *j* is the XOR of the data
  fragments selected by a pseudo-random generator seeded with
  `(session, generation, j)`, each fragment included with probability ½.
  Sender and receivers compute the same selection; it is never transmitted.

Because every parity fragment is a fresh random combination, **any** parity
fragment repairs **any** missing data fragment. A node missing *m* fragments of
a generation needs about *m* + 2 parity fragments of that generation, whichever
ones it happens to receive. That is what removes per-fragment NACKs: the sender
only needs to know *how many* more parity fragments each generation needs.

Decoding is Gaussian elimination over GF(2) on 128-bit coefficient rows: 2 KB of
RAM per generation being decoded. Parity payloads stay in the flash scratch area;
a recovered fragment is computed by XOR-ing the right stored payloads through a
176-byte buffer. RAM use is therefore small and independent of the image size.

### 5.5 Repair rounds and status aggregation

The sender sends POLL with a reply window. Only nodes that are still missing
something reply, after a random delay in the window. STATUS carries, per
incomplete generation, the **deficit** (parity fragments still needed); when
more than a dozen generations are incomplete it carries an incomplete-generation
bitmap plus the largest deficit.

Replies are zero-hop broadcasts that other members overhear. A node that hears
another node report a deficit at least as large as its own for every
generation it lacks **suppresses its own reply** — the sender only needs the
maximum per generation, and it got it. In a neighbourhood with similar link
quality, most rounds therefore carry one or two STATUS replies, not one per
repeater.

The sender then sends `max deficit + 2` fresh parity fragments for each listed
generation and polls again. Nodes that are hopeless (missing far more than the
others, e.g. a marginal link) are capped by `fuota.repair.max` so one bad link
cannot drag the session on for days; they report `incomplete` and can be served
in a later session or by the cascade (section 6.2).

### 5.6 Throttling

The sender is the only node that transmits much, and it is held to:

* **share of budget**: FUOTA TX ≤ `fuota.share` % (default 25) of the duty-cycle
  reserve per hour, and it never draws the reserve below 50 %, so normal
  repeating always has budget left;
* **lowest priority**: a DATA packet is queued only when the outbound queue is
  empty, and never ahead of anything else;
* **yield**: after hearing any non-FUOTA packet the sender waits a few seconds
  (the mesh is busy, floods are in flight); after its own forwarded packets it
  waits as well;
* **gate**: when its duty-cycle region gate (`dc.gate`) is at level > 0 the
  session pauses entirely;
* **channel access**: normal listen-before-talk / CAD, like every other TX.

Receivers transmit only JOIN, STATUS (suppressed, see 5.5), and REPORT.

---

## 6. Topology

### 6.1 Phase 1: zero-hop

One sender, its direct neighbours. The sender can be:

* a **repeater** the operator is logged in to (CLI over the mesh or serial),
  holding the bundle in its own inactive slot / filesystem, or
* a **companion** connected to a phone or laptop app, which streams the bundle
  to the companion over BLE/USB as it is needed.

Zero-hop is guaranteed by the packet type: RAW_CUSTOM with an empty DIRECT path
is delivered to the receiving node's handler and never re-transmitted, by DMC
or by stock firmware. There is no hop count to get wrong.

### 6.2 Later: cascade (multi-hop)

Real-time relaying of fragments is the wrong shape for LoRa: every relay hop
spends the same airtime again, and a flood would multiply it by the number of
repeaters. Instead, multi-hop becomes **store-and-forward by neighbourhood**:

1. Repeater R finishes and stages the update in session S1.
2. The operator (or a policy) appoints R as the sender for its own
   neighbourhood. R already holds the patch in its slot tail; it starts session
   S2 with the same signed manifest. Nodes already done ignore it (same target
   hash), new nodes join.
3. Repeat outward.

What this needs beyond phase 1:

* a **relay grant**: an admin-signed instruction for R to become a sender, with
  its own share and time window;
* **sender coordination**: two senders whose neighbourhoods overlap must not run
  at the same time. Senders listen for other OFFERs on the same target hash and
  back off;
* **keeping the patch** after R applied the update (it lives in the tail of the
  slot that becomes the rollback slot after apply; R must stop sending if it
  rolls back);
* reaching nodes that are more than one hop from the operator to send the relay
  grant — over the existing admin login path (direct-routed CLI), not over FUOTA.

None of this changes the packet format; it is new sender-side behaviour.

---

## 7. Safety

### 7.1 Two independent authorizations

* **What** may be installed: only images whose manifest is signed by a DMC
  release key (or an operator's own key added locally).
* **Who** may make a repeater spend time and flash on it: only an admin in that
  repeater's ACL (unless `fuota.open`).

A compromised or curious sender can, at worst, waste airtime; it cannot install
anything that was not signed by the release key.

### 7.2 Verification chain

1. MANIFEST: Ed25519 signature against the compiled-in key.
2. Payload: SHA-256 equals `payload_sha256` before anything is applied.
3. Base: running image hash equals `base_sha256`.
4. Result: SHA-256 of the written slot equals `target_sha256`, and the ESP-IDF
   image check (`esp_image_verify`) passes.
5. Only then is the slot eligible to become the boot partition, and only on
   APPLY.

### 7.3 Apply

`esp_ota_set_boot_partition(inactive)` and restart, at the time APPLY asks for.
Before restart the node saves the session id and the previous slot so the first
boot can report.

### 7.4 Rollback

Our Arduino core is built with `CONFIG_BOOTLOADER_APP_ROLLBACK_ENABLE=y`. A FUOTA
build overrides `verifyRollbackLater()` to return true, so a freshly applied image
boots in `PENDING_VERIFY` and is **not** marked valid automatically. Then:

* if it crashes, hangs (watchdog) or is reset for any reason before it marks
  itself valid, the **bootloader** marks it aborted and boots the previous slot —
  no code of ours needs to run;
* our first-boot check marks it valid (`esp_ota_mark_app_valid_cancel_rollback`)
  only when the radio came up, a TX completed, and **a valid MeshCore packet was
  received** within 30 minutes (the sender polls right after the cutover, so a
  working node always hears something);
* if that check fails it calls `esp_ota_mark_app_invalid_rollback_and_reboot()`.

After rollback the node reports `rolled back` with a reason. Images installed by
USB have no pending state and are unaffected; the Wi-Fi OTA path keeps working
as today.

---

## 8. Compatibility

### 8.1 Stock nodes

| Node | What happens with a FUOTA packet |
| --- | --- |
| stock repeater, room server, sensor | `onRawDataRecv` is a no-op; dropped. Never forwarded (empty DIRECT path). |
| stock companion | passed to the app as `PUSH_CODE_RAW_DATA`; apps ignore raw data they do not know. Cost: roughly one BLE frame per DATA packet while the app is connected. |
| DMC node with FUOTA off | dropped before any parsing beyond the magic. |

Side effect on everyone in range: each received FUOTA packet takes one entry in
the 160-entry seen-packet table. At the default share that is one entry every
4–5 s, small next to normal traffic. DMC nodes recognise the FUOTA magic before
the seen-table and skip it there.

### 8.2 Packet filter, region gating, duty cycle

* The **packet filter** and **region gating** act on forwarding. FUOTA packets
  are never forwarded, so neither sees them and neither needs a rule.
* The **duty-cycle limit** applies to FUOTA TX like any other TX; FUOTA reads
  the same reserve and stops well before it would limit normal repeating
  (section 5.6).
* **`dc.gate`**: a sender whose gate is closing any region pauses its session.
* Statistics: FUOTA packets are counted in their own `fuota stats`, not in the
  filter's.

---

## 9. Tooling

### 9.1 Host tool `tools/fuota/` (Python)

* `fuota make --base old.bin --target new.bin --env Heltec_v3_repeater`
  → delta + deflate + manifest → `.dfu` bundle (signed when the key is present,
  else unsigned for testing against an operator key).
* `fuota sign`, `fuota verify`, `fuota info`.
* `fuota send --port COM7 bundle.dfu` drives a companion or repeater over USB.

### 9.2 Release workflow

The release button already builds every board. It would additionally:

* sign a full-image bundle per board, and
* build **delta bundles** from the previous one or two published versions of the
  same board (the `.bin` files are on the GitHub releases), so operators never
  run the encoder themselves.

### 9.3 On the sender (repeater CLI / companion command)

```
fuota load                      (repeater: receive the bundle over USB serial into its slot)
fuota offer [all|<prefixes>]    start a session, show joins as they arrive
fuota status                    joined, complete, deficits, airtime used / left
fuota apply now|delay <s>|stagger <s>
fuota abort
```

On a receiving repeater: `set fuota on|off`, `set fuota.open on|off`,
`set fuota.share <1-60>`, `get fuota.status`, `fuota stats`, `fuota key list|add|del`
(keys: serial only). All prefs in ConfigSerializer (`/fuota.json`), defaults =
off.

### 9.4 DMC Toolbox

The Toolbox already talks to repeaters over USB (`#/usb-config`) and to
companions. A **FUOTA page** would: pick a board + target version from the
firmware list it already knows, download the matching delta bundle from the
release, stream it into the connected node, and show the session live (joins,
per-node progress, deficits, airtime, apply buttons). Later step, after the
firmware side works from the CLI.

---

## 10. Configuration defaults

| Key | Default | Meaning |
| --- | --- | --- |
| `fuota` | off | take part in sessions at all |
| `fuota.open` | off | accept OFFERs from non-admins (DMC signature still required) |
| `fuota.share` | 25 | % of the hourly duty-cycle reserve a sender may use |
| `fuota.repair.max` | 100 | % extra parity the sender is willing to spend on repairs |
| `fuota.stage.timeout` | 7 d | drop a staged image that never got APPLY |

---

## 11. Implementation stages

Each stage is its own reviewable commit set, with native tests first.

1. **Engine (pure C++, no radio):** fragment/generation layout, PRNG parity
   selection, parity encoder, GF(2) incremental decoder, deficit computation,
   STATUS encode/decode and suppression rule, session state machine,
   rollback-decision logic. `pio test -e native`.
2. **Artifact:** delta v1 encoder (host, Python) and streaming apply (device side
   code, native-testable against a byte array "flash"); manifest format and
   Ed25519 verification; host tool `make/info/verify`.
3. **ESP32 receiver:** slot staging, background erase, apply, verify,
   `verifyRollbackLater` + first-boot radio check, CLI and prefs.
4. **Sender:** on a repeater (bundle loaded over USB serial), throttling and
   repair rounds; then the companion command set.
5. **Release integration:** key handling, signed bundles and deltas in the
   release workflow.
6. **Toolbox page.**
7. Later: cascade, data channel.

---

## 12. Open questions

1. **Key custody**: one DMC release key in the Actions secrets, with a second
   compiled-in slot for rotation — acceptable?
2. **Default share**: 25 % of the sender's reserve (~90 s of TX per hour). The
   measured 114 KB delta then takes ~10 h; 50 % halves that. Lower, higher, or
   time-of-day dependent (e.g. only 00:00–06:00)?
3. **`fuota.open`**: should it exist at all, or always require an admin?
4. **Sender for phase 1**: repeater-as-sender first (simplest, testable with two
   Heltecs), companion-as-sender second — agreed?

