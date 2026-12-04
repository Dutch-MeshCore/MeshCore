# radio2: one transceiver, two LoRa presets (design note)

Status: approved 2026-12-04, implemented. Branch `enhancement/dmc-dev-radio2`. Repeater only.

## Goal

A repeater with one LoRa chip keeps its normal preset as the protected
**home** preset and, in short scheduled windows, retunes to a second
**alt** preset (freq/BW/SF/CR) to listen and, by policy, to carry adverts
and group-channel floods between the two networks (for example the Dutch
preset and a neighbouring country's preset near a border). It can also run
listen-only. It is not a bridge: with one radio it hears the alt preset
only during its windows (see Risks). With `radio2 off` (default) no code path changes: the alt
preset is never tuned, no packet is tagged for it, and every hook falls
through to today's behaviour.

## What crosses

| Traffic arriving on   | Type                                   | Result |
|-----------------------|----------------------------------------|--------|
| home, flood           | ADVERT / GRP_TXT / GRP_DATA, policy on | repeated on home as today **and** a copy queued for alt |
| home, anything else   | DMs, ACK, PATH, TRACE, REQ/RESP, ...   | home only, as today |
| alt, flood            | ADVERT / GRP_TXT / GRP_DATA, policy on | repeated on **home** (not on alt) |
| alt, anything else    | incl. direct-routed via us             | not repeated anywhere |
| alt, addressed to us  | login, REQ, ANON_REQ, ...              | handled; reply goes out on **alt** |

Policy (`radio2 cross`): `none | adverts | channels | all` (adverts +
channels), and `radio2 dir`: `in` (alt to home), `out` (home to alt),
`both`. DMs, ACKs, path returns and traces never cross, whatever the policy.
The repeater does not act as a general repeater for the alt network (no
alt-to-alt repeating): it is a guest there.

Everything a forwarded packet goes through today still runs for alt
arrivals, because they go through the same `onRecvPacket` path: the packet
filter (`filter ...`), flood hop limits, loop detection, region scopes and
the duty-cycle region gate. Transport-scoped floods from the alt network
only cross if their scope is known in our region map (same rule as home).

## Mechanism

**Packet tag.** `Packet` gets one byte, `_preset` (0 = home, 1 = alt).
`Dispatcher` stamps it on receive with the preset the radio was tuned to,
and stamps packets made with `obtainNewPacket()` with the preset of the
packet currently being processed (home outside packet processing). That
is how replies go out on the preset the request arrived on, including ACKs
and path returns created inside `Mesh::onRecvPacket`. Own scheduled
adverts are created in `loop()`, so they stay home.

**Queues.** Home packets use the existing outbound queue unchanged. Alt
packets go into a separate bounded queue (8 entries; a home-to-alt copy is
only made while more than 8 of the 32 pool packets are free) with a deadline per entry (`radio2 ttl`, default
2 periods). Full queue or expired entry = packet freed and counted. In
listen-only mode nothing is ever queued for alt (also no replies).

**Dispatcher hooks** (small, inert when off). Alt arrivals that may not
cross are refused in `allowPacketForward`, so nothing is ever repeated on
alt, including direct-routed ACKs and traces.
- `enqueueOutbound(pkt, pri, when)` used by `sendPacket` and by retransmit;
  default = `_mgr->queueOutbound`.
- `routeRetransmit(pkt, pri, delay)` called for `ACTION_RETRANSMIT`;
  default = enqueue. The repeater overrides it to apply the table above
  (copy for alt, re-tag alt arrivals to home, or drop).
- `nextOutbound(now)` / `outboundCount(now)` used by `checkSend`; default
  = `_mgr`. While tuned to alt they read the alt queue, so home packets
  never go out on the alt preset and vice versa.
- Accessors `isSending()` and `activePreset()`; `setActivePreset()`.

**Airtime per preset.** The Dispatcher's TX budget bucket becomes two
buckets, one per preset. Each refills in wall-clock time from its own
airtime factor: home from `af`/`dc_auto` and the home freq (today's rule),
alt from `dc_auto` and the alt freq via `getMaxDutyCyclePercent()`, so an
alt preset in another ETSI sub-band gets that sub-band's limit, and the
same sub-band shares nothing it shouldn't. With radio2 off only bucket 0
is used, exactly as today. `getEstAirtimeFor()` always reflects the tuned
preset. The true-TX duty window (`dc.gate`) stays radio-wide on purpose:
it measures how busy this transmitter is, and alt TX counts toward it.

## Scheduling

Pure-logic `Radio2Scheduler` (native tested), driven from `MyMesh::loop`:

```
HOME ──(period elapsed)──> WAIT_SAFE ──(safe)──> ALT ──(window over & safe)──> HOME
                              │                         │
                              └─(max wait hit)─> skip   └─(hard cap hit)─> HOME
```

- **Period / window**: `radio2 period <s>` (default 60, min 10) and
  `radio2 window <ms>` (default 3000, min 500, max 25 % of the period).
- **Leaving home is only allowed when**: no TX in flight, the radio is not
  mid-receive (`isReceiving()`), and the home outbound queue has nothing
  due. If that does not happen within `radio2 wait <ms>` (default 2000) the
  window is **skipped** (home wins) and counted. A skipped window is not
  made up; the next one is one period later.
- **On alt**: retune (standby, set params, restart RX, reset noise-floor
  sampling), listen, send due alt packets subject to the alt budget and
  the usual listen-before-talk/CAD. A packet is only started if its
  estimated airtime fits in the rest of the window.
- **Returning**: at window end wait for an in-flight TX or receive to
  finish, up to a hard cap of one max-size alt packet airtime, then retune
  home. Never leave mid-TX; leaving mid-RX only after the cap (a stuck
  busy channel).
- `tempradio` in progress, or `radio2` params equal to home, suspends
  radio2.

## Cost to the home preset

The radio is deaf on home for `window + 2 retunes (~5-20 ms)` every
`period`: 3 s / 60 s = **5 %** with defaults, plus up to `wait` of held-back
home TX before a window (only when home is idle enough to leave at all).
Effects:

- Floods heard by us during a window are lost to us, but usually reach the
  area via other repeaters.
- **Direct packets routed through us are lost** if they arrive during a
  window (~5 %); senders retry. This is the main reason not to enable
  radio2 on a backbone hop.
- Home TX queued while away waits up to one window.
- Alt TX does not use home duty-cycle budget (own bucket), but does count
  toward `dc.gate`'s true-duty metric.

## Risks

1. **It is not a bridge, only a sampler.** We hear an alt packet only
   if it is on air during our window: ~window/period (5 %) for a single
   transmission, more for floods because several alt repeaters re-send
   them. Adverts (re-sent periodically) cross well; one-off channel
   messages often won't. Status shows per-preset counters so this can be
   measured.
2. **Path learning across the border.** Alt nodes learn paths through us
   from crossed adverts, then send DMs that we never carry. Cross-network
   DMs do not work by design; it costs them a failed direct attempt.
3. **Seen-table side effect.** Mesh marks every packet seen. An alt flood
   we refuse to carry must not block the same packet on home (e.g. if
   another bridge brings it over), so the repeater clears the seen entry
   for alt packets it drops by policy. Packets we do carry stay marked,
   which is what stops a bridged packet looping back.
4. **Window too short for the alt preset.** A max-size SF12/BW125 packet
   takes ~2.5 s. Status warns when `window` < 2 x the alt preset's max
   packet airtime.
5. **Regulatory.** The alt preset must be legal where the node is; the
   per-preset budget only enforces the 868 MHz ETSI sub-band limits (as
   `dc_auto` does today). TX power is shared.
6. **Retune quirks per chip** (SX126x image calibration across bands,
   LR11x0, SX127x): only proven on air. Retune goes through a new
   `RadioLibWrapper::retune()` that does standby + setParams + startRecv,
   instead of the bare `setParams()` `tempradio` uses.
7. **Power saving.** Sleep breaks the schedule; `hasPendingWork()`
   returns true while radio2 is on, so powersaving repeaters stay awake.
8. **Neighbours list / packet log**: alt adverts heard zero-hop would show
   up as neighbours. They are skipped; the log marks alt RX/TX with `alt`.

## CLI

```
radio2                      show config
radio2 on | off
radio2 params <freq>,<bw>,<sf>,<cr>     e.g. 869.618,62.5,8,8
radio2 period <seconds>     default 60
radio2 window <ms>          default 3000
radio2 wait <ms>            default 2000
radio2 ttl <seconds>        default 2 x period
radio2 tx on | off          off = listen only on alt
radio2 cross none|adverts|channels|all    default all
radio2 dir in|out|both      default both
radio2 status               state, next window, queue, windows, drops
radio2 stats                per-preset rx/tx/airtime, crossed in/out
radio2 stats reset
```

Per-preset counters: rx, tx, crossed in, crossed out, airtime (s), queue
drops (full / expired / listen-only), windows run / skipped / cut.

Prefs persist in `prefs.json` under `"radio2"` via ConfigSerializer
(nested serializer in NodePrefs; defaults in-struct, no memset).

## Tests and verification

Native (`test/test_radio2`): scheduler transitions (period, safe-gate,
max wait skip, hard cap return, tempradio suspend), policy table (every
payload type x route x direction x cross setting), alt queue (bound,
deadline expiry, FIFO by due time), per-preset budget refill maths.
Builds: `Heltec_v3_repeater`, `RAK_4631_repeater`. On-air: see the PR
checklist (retune timing per chip, actual capture rate, reply on alt,
no home TX on alt freq with an SDR, budget per sub-band).
