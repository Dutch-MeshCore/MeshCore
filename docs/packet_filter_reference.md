# MeshCore Simple Repeater Packet Filter

## Overview

The filter can selectively block forwarded packets based on:

* Hop count
* Per-packet-type rate limits
* Per-flow rate limits (one token bucket per conversation, ahead of the per-type limits)
* Login sweeps (one key logging in to many nodes) and requests to a node that
  no longer answers
* Per-origin advert window (each node's advert at most once per N hours)
* Minimum SNR of a received flood
* Blocked path prefixes (isolate one upstream repeater)
* Full public key of an advert's origin or a login's sender (block or throttle
  one node)
* Channel floods, and optionally flooded direct messages, whose first hops are
  all on a list of made-up hops
* Airtime: channel traffic and adverts from a neighbour that used up its hourly
  airtime
* Minimum path hash size
* Looped floods (the same repeater twice in the path)
* Name of a group channel (block list), or a channel whitelist that relays
  only the listed channels
* Sender name or message text of a group text (block, throttle, or dose),
  with allow exceptions for senders that must always get through
* Malformed group text messages
* Packet type

A **dry-run** mode counts every drop but still forwards, so a setting can be
sized before it is enforced. Every drop also adds the packet's estimated
time-on-air to a **saved airtime** counter.

The filter is **disabled by default**.

Direct-routed packets bypass the filter, except the full-key rules, and the
per-flow limits when `filter flow direct on` puts them under those. Priority packets involving known ACL contacts
are also exempt, except from the per-flow limits, where they get a wider bucket.

Configuration and statistics are kept apart. Every `filter <setting>` command
shows and changes a setting; every `filter stats <topic>` command reports what
that setting actually dropped. See [Statistics](#statistics).

## STM32 repeaters (256 KB flash)

The STM32 repeaters (wio-e5, wio-e5-mini, RAK3x72, Tiny Relay, Nucleo WL55JC)
have too little flash for every rule. They are built with `DMC_FILTER_LITE`,
which leaves these out:

| Left out | Commands | Stats topic |
| -------- | -------- | ----------- |
| Per-flow limits, login sweep, dead-target hold | `filter flow ...` (incl. `flow sweep`, `flow dead`) | `flow`, `sweep`, `dead` |
| Channel whitelist | `filter whitelist ...` | `whitelist` |
| Advert timestamp check | `filter advert time ...` | the `Advert time` line of `advert` |
| Un-scoped hop limits | `filter hops unscoped ...` | `unscoped` |
| Multipart check | `filter multipart ...` | `multipart` |
| Watch list | `filter watch ...` (the sender/text rules read Public only) | - |
| Allow exceptions | `filter allow ...` | `allow` |
| First hops only | `filter path first ...` (the 16-prefix path list stays) | the `First` line of `path` |
| Full-key rules | `filter key ...` | `key` |
| Made-up hops | `filter forged ...` | `forged` |
| Airtime per neighbour | `filter air ...` | `air gate` |
| Many and long sender and text rules: these boards keep 8 of each, of 15 and 23 characters | `filter rules`, `filter sender\|text clear`, a number after `list` | the number after `sender` / `text` |

Everything else stays: hops, rate (with soft cutoff), snr, message age, advert
window, path, loop, hash, channel block list, sender and text rules, malformed,
dry-run and the saved-airtime count.

On those boards a left-out command or stats topic replies
`> Filter: <name> not supported on this board`, and `filter help` and its
groups do not list it, so a tool that reads the help sees what the board can do.
Settings of those rules in `/filter_prefs` are kept as they are, and have no
effect, so a file moved between boards loses nothing.

---

# Command Overview

| Command | Purpose |
| ------- | ------- |
| `filter` | Status and the drop totals per reason |
| `filter help` | Core commands and the help groups |
| `filter help <group>` | One group's settings and stats topics (see [Help groups](#help-groups)) |
| `filter on` / `filter off` | Enable or disable filtering |
| `filter reset` | Restore all settings to their defaults |
| `filter dryrun` | Current dry-run state |
| `filter dryrun on` / `filter dryrun off` | Count drops without dropping (see [Dry-run](#dry-run)) |
| `filter types` | List the packet type IDs |
| `filter count` | Hop and rate drops per packet type |
| `filter hops` | Current hop limits |
| `filter hops <type> <max_hops>` | Set a hop limit |
| `filter hops unscoped` | Extra hop limits for un-scoped floods |
| `filter hops unscoped <type> <max_hops>` / `... <type> off` | Set or clear one (see [Un-scoped hop limits](#un-scoped-hop-limits)) |
| `filter multipart` / `filter multipart on` / `filter multipart off` | MULTIPART must also meet its carried type's hop limits (see [Multipart check](#multipart-check)) |
| `filter rate` | Current rate limits (incl. soft cutoff) |
| `filter rate <type> <limit> <secs> [soft]` | Set a rate limit (optional soft cutoff) |
| `filter channel list` | Blocked channels |
| `filter channel add [hash]` / `filter channel remove` | Block or unblock a channel (by key, or by hash byte only) |
| `filter whitelist` | Whitelist help |
| `filter whitelist on` / `filter whitelist off` | Relay only the whitelisted channels' group text and group data, or every channel (see [Channel Whitelist](#channel-whitelist)) |
| `filter whitelist list` | Whitelisted channels |
| `filter whitelist add [hash] <#name \| Public \| hex byte>` / `filter whitelist remove <name>` | Add or remove a whitelisted channel |
| `filter whitelist limit` | Daily limit for channels not on the whitelist (see [Daily limit](#daily-limit-for-unlisted-channels)) |
| `filter whitelist limit <1-9999>` / `filter whitelist limit off` | Let each unlisted channel send this many group packets a day, or drop them all |
| `filter whitelist limit hour <0-23>` | UTC hour of the daily check (default 0) |
| `filter whitelist limit list` / `filter whitelist limit reset` | Counted and blocked hash bytes; release them all |
| `filter hash` | Current minimum path hash size |
| `filter hash <bytes>` | Set the minimum path hash size |
| `filter loop` | Current loop check state |
| `filter loop on` / `filter loop off` | Drop floods that went round a loop of repeaters (see [Loop Check](#loop-check)) |
| `filter malformed` | Current malformed scan state |
| `filter malformed on` / `filter malformed off` | Enable or disable the malformed scan |
| `filter advert` | Current per-origin advert window and cache fill |
| `filter advert <hours>` | Set the window (0-720 h; 0 = off) |
| `filter advert clear` | Forget every remembered advert origin (window and advert time) |
| `filter advert time` | Current advert timestamp check, skew and cache fill |
| `filter advert time on` / `... off` / `... <minutes>` | Drop replayed or future-stamped adverts (see [Advert timestamp check](#advert-timestamp-check)) |
| `filter flow` | Current per-flow limits |
| `filter flow on` / `filter flow off` | Enable or disable the per-flow limits (see [Per-Flow Limits](#per-flow-limits)) |
| `filter flow <req\|conv\|group\|anon> <burst> <secs>` | Set one flow class's bucket (burst 0-255, 0 = class off; 1-3600 s) |
| `filter flow direct on` / `filter flow direct off` | Also limit direct-routed packets |
| `filter flow acl <1-16>` | Multiplier for flows to or from access-list contacts |
| `filter flow clear` | Forget every tracked flow (and the sweep and dead-target tables) |
| `filter flow sweep <targets> <minutes>` / `filter flow sweep off` | Login sweep budget: one key logs in to at most `targets` nodes per window (see [Login sweep](#login-sweep)) |
| `filter flow dead <requests> <minutes>` / `filter flow dead off` | Hold a request flow that got no reply to one request per `minutes` (see [Dead targets](#dead-targets)) |
| `filter snr` | Current minimum SNR and its drops |
| `filter snr <dB>` / `filter snr off` | Do not relay floods heard below this SNR (-30 to 20 dB; see [Minimum SNR](#minimum-snr)) |
| `filter path list` | Blocked path prefixes |
| `filter path add <hex>` / `filter path remove <hex>` | Block or unblock a path prefix |
| `filter path first [1-3 \| off]` | Match the prefixes against only the first hops of the path, or any hop (see [First hops only](#first-hops-only)) |
| `filter key list [from]` | Full-key rules (a long list in pages) |
| `filter key add <hex> [secs]` / `filter key remove <hex>` | Block (`secs` 0 or left out) or throttle a node by its public key prefix, 8-16 hex digits (see [Full-Key Rules](#full-key-rules)) |
| `filter key clear` | Remove every full-key rule |
| `filter forged list [from]` | The list of made-up hops (a long list in pages) |
| `filter forged add <hash,...>` / `filter forged remove <hash,...>` | Add or remove 2- or 3-byte hop hashes, comma separated (see [Made-Up Hops](#made-up-hops)) |
| `filter forged clear` | Empty the list |
| `filter forged run <2-8>` | How many hops from the start must all be listed (default 3) |
| `filter forged dm [on\|off]` | Also drop flooded direct messages that start with listed hops (default off; see [Direct messages](#direct-messages)) |
| `filter air` | Airtime per neighbour over the past hour, busiest first (see [Airtime per Neighbour](#airtime-per-neighbour)) |
| `filter air gate <on\|off>` | Stop relaying channel traffic and adverts from a neighbour at the limit (default off) |
| `filter air limit <1-100\|auto>` | The limit, in percent of an hour (default `auto`: the legal one) |
| `filter air clear` | Forget every neighbour's airtime |
| `filter rules` | How many sender and text rules are in use, and how many and how long they can be on this board |
| `filter sender list` / `filter sender list <n>` | Sender rules, in evaluation order; with a number a page that starts at rule `n` |
| `filter sender add <name> [secs] [prob]` | Block, throttle or dose a sender (see [Sender and text rules](#sender-and-text-rules)) |
| `filter sender remove <name>` / `filter sender clear` | Remove one sender rule, or all of them |
| `filter text list [n]` / `filter text add <pattern> [secs] [prob]` / `filter text remove <pattern>` / `filter text clear` | The same for message text |
| `filter watch list` | Channels the rules can read (Public plus the watch list) |
| `filter watch add <#name>` / `filter watch remove <#name>` | Add or remove a channel the rules read |
| `filter watch add <name> <hex key>` | Add a private channel by its key (see [Private channels](#private-channels)) |
| `filter allow list` | Allow exceptions |
| `filter allow add <sender> [channel]` / `filter allow remove <sender> [channel]` | Let a sender past the sender/text rules (see [Allow exceptions](#allow-exceptions)) |
| `filter age` | Current message age limit and its drops |
| `filter age <minutes>` / `filter age off` | Drop group texts stamped more than this far in the past or future (1-10080 min; see [Message age limit](#message-age-limit)) |
| `filter stats <topic>` | Drops for one topic, in detail |

## Help groups

A remote CLI reply holds at most 160 bytes, too little for every subcommand
on one line. `filter help` therefore lists the core commands and the help
groups, and `filter help <group>` lists one group: its settings on the first
line, their `filter stats` topics on the second.

```text
filter help
> filter [help|on|off|reset|dryrun|types|count|stats]
> filter help [limits|route|channels|content]

filter help limits
> filter [hops|rate|snr|age|advert|multipart|flow]
> filter stats [hops|rate|snr|age|advert|unscoped|multipart|flow|sweep|dead]
```

| Group | Settings | Stats topics |
| ----- | -------- | ------------ |
| `limits` | hops (incl. `hops unscoped`), rate, snr, age, advert (incl. `advert time`), multipart, flow (incl. `flow sweep`, `flow dead`), air | hops, rate, snr, age, advert, unscoped, multipart, flow, sweep, dead |
| `route` | path, loop, hash, key, forged | path, loop, hash, key, forged |
| `channels` | channel, whitelist, watch | channel, whitelist |
| `content` | sender, text, allow, malformed | sender, text, allow, malformed |

The Toolbox reads these replies to find out which filter features a radio
has, so the group names, the names in them and the two-line format do not
change; a new feature only adds names (or, when a group is full, a new group).
The one exception is a board that does not build a rule: on the STM32
repeaters the groups leave out the rules those boards lack (see
[STM32 repeaters](#stm32-repeaters-256-kb-flash)), and those commands reply
`not supported on this board`.

An unknown group returns the `filter help` reply. A new rule is added to one
group, so only that group's reply grows; the first line of `filter help` keeps
its `> filter [help|...` shape.

Commands that change a setting reply `> Filter: OK` unless noted otherwise.

---

# Enabling the Filter

Display the current status:

```text
filter
> Filter on: Blocked [ Hops: 326 | Rate: 0 | Channel: 0 | Hash: 8097 | Malformed: 0 ]
```

Enable filtering:

```text
filter on
> Filter: on
```

Disable filtering:

```text
filter off
> Filter: off
```

Reset all settings to their defaults:

```text
filter reset
> Filter: preferences reset
```

This resets the settings, not the counters. Statistics are cleared by
`clear stats` and on reboot.

## Dry-run

Not sure a limit is right? Turn on dry-run: every rule is evaluated and every
drop is **counted exactly as it would be**, but the packet is still forwarded.

```text
filter dryrun on
> Filter: dry-run on
```

While it is on, the status line carries a marker so the counters are not
mistaken for real drops:

```text
filter
> Filter on: Blocked [ Hops: 3 | Rate: 12 | Channel: 1 | Hash: 0 | Malformed: 2 ] (dry-run)
```

Watch `filter stats <topic>` and `filter stats air` until the numbers look
right, then switch it off to enforce:

```text
filter dryrun off
> Filter: dry-run off
```

Dry-run is persisted like every other setting, so a repeater left in dry-run
stays in dry-run across a reboot. Default: `off`.

---

# Packet Types

Display the supported packet types:

```text
filter types
```

| ID | Type      |
| -- | --------- |
| 00 | REQ       |
| 01 | RESPONSE  |
| 02 | TXT_MSG   |
| 03 | ACK       |
| 04 | ADVERT    |
| 05 | GRP_TXT   |
| 06 | GRP_DATA  |
| 07 | ANON_REQ  |
| 08 | PATH      |
| 09 | TRACE     |
| 10 | MULTIPART |
| 11 | CONTROL   |

---

# Hop Count Filtering

Display current limits:

```text
filter hops
[TYPE: MAX_HOPS]
00: 8
01: 8
02: 8
03: 8
04: 8
05: 32
06: 8
07: 8
08: 8
09: 8
10: 8
11: 8
```

Set the maximum hop count for a packet type:

```text
filter hops <type> <max_hops>
```

Example:

```text
filter hops 05 16
> Filter: OK
```

A flood packet that already carries `max_hops` hops is not relayed, so the
copies this repeater sends carry at most `max_hops`. Hops are counted as path
entries, whatever the path hash size (a 3-hop path of 2-byte hashes is 3
hops). `0` stops the type entirely. The type and the count must be whole
numbers: anything else, `GRP_TXT` for example, is refused.

The drops this limit caused are reported by `filter stats hops`.

Default limits:

| Packet Type | Max Hops |
| ----------- | -------- |
| REQ         | 8        |
| RESPONSE    | 8        |
| TXT_MSG     | 8        |
| ACK         | 8        |
| ADVERT      | 8        |
| GRP_TXT     | 32       |
| GRP_DATA    | 8        |
| ANON_REQ    | 8        |
| PATH        | 8        |
| TRACE       | 8        |
| MULTIPART   | 8        |
| CONTROL     | 8        |

## Un-scoped hop limits

A second, usually lower, hop limit per packet type that applies to
**un-scoped floods** only: a plain `FLOOD`, or a `TRANSPORT_FLOOD` with
transport code 0 (which region matching treats the same way). Scoped floods
and direct packets keep only the normal `filter hops` limit. The use case is
keeping un-scoped logins and requests local while scoped ones may travel
further:

```text
filter hops unscoped 07 1
> Filter: OK
filter hops unscoped 00 2
> Filter: OK
filter hops unscoped
> Unscoped max hops: 00:2,07:1
```

`max_hops` is `0` to `64` and counts like `filter hops`: an un-scoped flood
that already carries `max_hops` hops is not relayed, and `0` stops un-scoped
floods of the type entirely, also from direct neighbours. `off` clears the
limit again. A packet must pass both limits, so an un-scoped limit above the
normal one has no effect.

```text
filter stats unscoped
[TYPE: DROPS(MAX)]
00: 14(2)
07: 233(1)
```

Lists every type that has a limit or dropped something; a cleared limit shows
`(off)` until the counters are reset.

Default: off for every type.

## Multipart check

A MULTIPART packet carries a fragment of another payload type, named in the
low four bits of its first payload byte. Without this check only MULTIPART's
own limits apply, so wrapping a type in MULTIPART would get it past that
type's hop limits. With it on, a MULTIPART packet must also pass the
`filter hops` and `filter hops unscoped` limits of the type it carries:

```text
filter multipart on
> Filter: multipart check on
filter stats multipart
> Multipart on, dropped 3 [ 00: 2, 07: 1 ]
```

The drops are listed per carried type. Only the hop limits of the carried type
are applied: its rate budget is left to the packets of that type itself, and
MULTIPART's own hop and rate limits still apply as before. A MULTIPART that
names an unknown type or MULTIPART itself is judged on MULTIPART's limits
alone.

Note: the current MeshCore routing code does not relay MULTIPART floods at
all (multipart ACKs travel direct, and direct packets are never filtered), so
today this check has nothing to drop. It is there so the gap stays closed if
multipart floods are ever relayed.

Default: off.

---

# Rate Limiting

Display current configuration:

```text
filter rate
[TYPE: LIMIT,SECS,SOFT]
00: 5,60,0
01: 5,60,0
02: 20,60,0
03: 5,60,0
04: 10,60,0
05: 20,60,0
06: 5,60,0
07: 5,60,0
08: 5,60,0
09: 5,60,0
10: 5,60,0
11: 5,60,0
```

The third column is the **soft cutoff** (see below); `0` means it is off.

Configure a rate limit:

```text
filter rate <type> <limit> <seconds> [soft]
```

Example:

```text
filter rate 05 20 60
> Filter: OK
```

The drops this limit caused are reported by `filter stats rate`.

This allows up to **20 Group Text packets every 60 seconds**.

Setting the limit to **0** disables rate limiting for that packet type.

All arguments must be whole numbers. Do not use a window of `0` seconds: it
restarts on every packet, so the limit never applies. Set the limit to `0`
instead to turn rate limiting off. A window longer than `2147483647` seconds
is stored as `2147483647`.

Group Text (type 05) is counted last: after the channel block list, the
malformed scan, the age limit and the sender/text rules. Traffic those already
drop never uses up the group-text budget that the remaining channels share.

## Soft cutoff

By default a rate limit is a hard cutoff: once a type reaches its limit inside
the window, every further packet of that type is dropped until the window rolls.
That closes the door abruptly and takes legitimate traffic down with the abuse.

The optional `[soft]` argument turns the drop into a gradual ramp. Below `soft`
every packet is forwarded; between `soft` and the hard `limit` the forward
probability falls linearly to zero; at or above `limit` nothing is forwarded.

```text
filter rate 05 20 60 15
> Filter: OK
```

Group Text now forwards normally up to 15 per minute, then tapers off, reaching
a full stop at 20. `soft` must be **less than** `limit`; `0` (the default) keeps
the hard cutoff. The setting is per packet type and is stored in `/filter_prefs`
like the rest of the rate configuration.

Default limits:

| Packet Type | Limit     |
| ----------- | --------- |
| REQ         | 5 / 60 s  |
| RESPONSE    | 5 / 60 s  |
| TXT_MSG     | 20 / 60 s |
| ACK         | 5 / 60 s  |
| ADVERT      | 10 / 60 s |
| GRP_TXT     | 20 / 60 s |
| GRP_DATA    | 5 / 60 s  |
| ANON_REQ    | 5 / 60 s  |
| PATH        | 5 / 60 s  |
| TRACE       | 5 / 60 s  |
| MULTIPART   | 5 / 60 s  |
| CONTROL     | 5 / 60 s  |

---

# Per-Origin Advert Window

The per-type rate limit caps the *total* advert budget, so a node that
re-advertises every few minutes eats the budget and legitimate nodes get
dropped with it. The advert window works per node instead: **each origin's
flood advert is forwarded at most once every N hours**. It still passes each
node's advert once per window, so every node stays reachable through this
repeater.

Display the current window:

```text
filter advert
> Filter: advert origin window 0h (cache 0/2048)
```

Set the window:

```text
filter advert <hours>
```

Example:

```text
filter advert 48
> Filter: OK
```

Each origin is now re-flooded at most once every 48 hours. Allowed values are
`0` to `720` hours (30 days); `0` or `off` turns the window off, and changing it
forgets every remembered origin. Origins are keyed on the advert's full
32-byte public key.

The memory used is fixed (4 KB) however many nodes advertise: the window is
cut into 8 time slices, and each slice remembers the origins that passed in it
as a compact bit pattern rather than a list. Consequences:

* A repeat inside the window is always caught, also with thousands of nodes.
* An origin is held back for at least the window and at most one slice (1/7
  of the window) longer.
* Rarely a node that never passed looks like one that did, and its advert is
  held back until the slices responsible age out. The cache is sized for
  2048 origins per window, where that happens to about 2 adverts in 100;
  beyond it the share rises gradually.
* `cache` counts the origins remembered in the current window.

The cache lives in RAM, so after a reboot every origin gets one free pass.

Forget every remembered origin without changing the window:

```text
filter advert clear
> Filter: advert cache cleared
```

The window runs *before* the per-type advert rate limit, so a repeat advert
never consumes the budget of a legitimate one. An origin's window only starts
when its advert is actually relayed: an advert the rate limit dropped is not
held back for the rest of the window as well. Drops are reported by
`filter stats advert`.

Default:

```text
0 (off)
```

## Advert timestamp check

Every advert carries its origin's clock time, and a node stamps each new
advert later than the one before. With the timestamp check on, a relayed
advert is dropped when:

* **replay**: its timestamp is not newer than the last advert relayed from the
  same origin, i.e. an old (validly signed) advert played back; or
* **future**: it is stamped more than `skew` minutes ahead of this repeater's
  clock. This half only works once the repeater's clock is set (after
  2026-01-01); before that nothing is judged to be in the future.

An origin whose own clock looks unset (stamped before 2026-01-01) is never
treated as a replay: such a node starts from the same boot date after every
restart.

```text
filter advert time on
> Filter: advert time on
filter advert time 30
> Filter: OK
filter advert time
> Filter: advert time on, skew 30m (cache 87/256)
```

`skew` is `1` to `10080` minutes (one week); the default is `60`.

The Bloom-style advert window cannot hold a value per origin, so the last
relayed timestamps live in a table of their own: 256 origins in 2 KB of RAM,
keyed on a salted hash of the full public key. When it is full, the origin
with the oldest timestamp is forgotten; a forgotten origin is simply not
checked for replays until it is relayed again. Only adverts that are really
relayed are remembered, so an advert some other check dropped never blocks
the next one. A timestamp remembered while this repeater's clock was still
unset is ignored once the clock is set, if it lies further ahead than `skew`.
`filter advert clear` forgets these too, and so does a reboot.

The check runs before the per-origin window and the advert rate limit, so a
replay never starts a window or uses up the advert budget. Drops show on the
second line of `filter stats advert`.

Default: off.

---

# Per-Flow Limits

The per-type rate limits are shared by everyone: one pair of nodes polling
each other eats the whole REQ budget, and every other node's requests are
dropped with theirs. The per-flow limits give **each conversation its own token
bucket**, checked before the shared per-type limit, so the noisy flow runs dry
while everyone else keeps their share.

A flow is one of four classes, keyed on what is readable in the clear:

| Class | Packet types | Keyed on |
| ----- | ------------ | -------- |
| `req` | REQ, RESPONSE | destination hash + source hash |
| `conv` | TXT_MSG, PATH | destination hash + source hash |
| `group` | GRP_TXT | channel hash + first relay hop (the sender is encrypted, so the repeater it entered the mesh by stands in for it) |
| `anon` | ANON_REQ (logins) | destination hash + sender public key prefix |

Each class has a **burst** (how many packets a flow may send back to back) and
a **period** (seconds for an empty bucket to refill completely). A request and
its response travel in opposite directions, so they are two flows.

```text
filter flow on
filter flow
> Filter: flow on, direct off, acl x4, req 3/60s, conv 6/20s, group 10/12s, anon 4/150s
```

Defaults: off; `req 3/60s`, `conv 6/20s`, `group 10/12s`, `anon 4/150s`; direct
off; ACL multiplier 4. `req 3/60s` lets one node ask another three things in a
row, then one more every 20 s.

Change one class, or turn it off with a burst of 0:

```text
filter flow req 5 60
filter flow group 0 12
```

## Direct-routed packets

The filter never touches direct-routed packets, so a node polling another over
a learned route is invisible to it. `filter flow direct on` puts direct-routed
packets under the per-flow limits (and only those): a direct packet and a flood
of the same flow share one bucket.

```text
filter flow direct on
```

## Access-list contacts

Packets to or from a contact on the repeater's access list skip the rest of
the filter, but not the per-flow limits: their flows get a bucket and refill
rate multiplied by `filter flow acl` (1-16, default 4). Only a saved access-list
entry with a role above guest counts; a guest or shared-password login does
not. `req` and `conv` packets carry only 1-byte hashes, so another node sharing
a contact's hash byte gets the same multiplier; `anon` is matched on the full
key, and `group` has no identity to match.

```text
filter flow acl 8
```

## Machine-made timing

A flow whose packets keep arriving at a steady cadence (four intervals in a row
of at least 5 s, each within 500 ms or 1/16 of the one before, whichever is
more) is marked machine-made and refills at **half the rate**. One irregular
interval takes two steps off the count, so a poller that misses one beat stays
marked, while a person who happened to type at an even pace drops out again.
`filter stats flow` shows how many tracked flows are marked.

## Table

The repeater tracks up to 32 flows in a fixed 512-byte table (16 bytes a flow,
the same on every platform). A new flow takes an empty slot, else one whose
bucket has refilled completely (forgetting it changes nothing), else the least
recently seen flow, which then starts again with a full bucket when it returns.
`filter stats flow` counts those evictions; a steadily rising count means more
live flows than the table holds. The table lives in RAM; `filter flow clear`
and `filter flow off` empty it.

Per-flow drops follow `filter dryrun`, count toward the saved airtime, and are
reported by `filter stats flow`.

## Login sweep

A login (ANON_REQ) carries the sender's full public key. A node that logs in to
one repeater after another, trying a password on each, shows up here as one key
reaching many different destinations. The sweep budget lets one key log in to
at most `targets` different nodes per window through this repeater:

```text
filter flow sweep 4 60
> Filter: OK
filter flow sweep off
> Filter: flow sweep off
```

* `targets` is `1` to `8`; `minutes` is `1` to `1440`. The window starts at the
  key's first login and lasts `minutes`; the next login after that starts a new
  one.
* Logins to a node the key already used in its window always pass: retrying a
  password on one node is left to the per-flow `anon` bucket.
* A key on the repeater's access list (a saved entry with a role above guest)
  is exempt.
* Up to 16 keys are tracked in RAM (320 bytes). When the table is full, the key
  whose window started longest ago is forgotten.

A key is free to make, so this stops a careless or scripted sweep, not someone
who uses a new key for every node. The other way round, a relay cannot check
that a login really comes from the key it carries: someone who knows a node's
public key (every advert shows it) can send logins in its name and use up its
budget, so that node's logins to *new* nodes are dropped here until the window
ends. Keep the window short (an hour or less), and put the keys that must
always get through on the access list.

## Dead targets

Companion apps and scripts keep asking nodes for status, telemetry or a login
long after the node has left the mesh, and every one of those requests is a
flood. The dead-target hold watches flooded request flows A->B (REQ, and
logins) and the replies B->A (RESPONSE, PATH or TXT_MSG, flooded or direct)
that pass through this repeater.
Once the last `requests` requests of a flow saw no reply, it is **held**: one
request per `minutes` still goes through, the rest are dropped.

```text
filter flow dead 5 10
> Filter: OK
filter flow dead off
> Filter: flow dead off
```

* `requests` is `1` to `50`; `minutes` is `1` to `1440`.
* Any reply from B to A clears the flow at once, also when the reply comes
  back direct-routed through this repeater. The one request let through per
  period makes sure a node that returns is found again.
* A flow with no request for 24 hours starts over.
* Flows are matched on the 1-byte hashes of both ends (a login's sender on the
  first byte of its key), the same bytes the reply carries the other way
  round.
* Requests to or from an access-list contact are never held.
* Direct-routed requests are never counted or held, also with
  `filter flow direct on`: a request over a learned route is often answered
  with a bare ACK (a room server's keep-alive is), which carries no hashes to
  match. A node that stops answering makes its callers fall back to flooding,
  and that is what this check is for.
* A request this repeater drops for another reason (a rate limit, the per-flow
  limits, ...) is not counted, so the repeater never holds a flow over gaps it
  caused itself.
* Up to 32 flows are tracked in RAM (384 bytes). A full table gives up the
  least recently active flow that is not held, so the held ones stay put.

Replies that travel back by another route never pass this repeater, and nor do
replies the repeater turns away before the packet filter runs (`flood.max`, an
unknown region, loop detection, the battery gate), so a node that is answered
that way looks dead from here. Requests and replies are not authenticated
either: forged requests can get a pair held, and a forged reply clears a hold.
That is why a held flow is slowed down rather than cut off; keep `requests`
high enough that a short gap does not trip it.

Both checks run before the per-flow limits and work whether those are on or
off. The sweep check looks at direct-routed logins only with
`filter flow direct on`, like the per-flow limits. Both follow
`filter on`/`off` and `filter dryrun`; like the full-key rules, they only use
up a key's budget or count a request when the packet is really relayed.
`filter flow clear` forgets both tables; drops are reported by
`filter stats sweep` and `filter stats dead`.

---

# Minimum SNR

A flood heard very faintly usually comes from far away, where other repeaters
are closer to it and relay it anyway. With a minimum SNR set, the repeater
does not relay a flood it heard below that signal-to-noise ratio:

```text
filter snr
> Filter: min SNR off
filter snr -7.5
> Filter: OK
```

Values run from `-30` to `20` dB, in the radio's quarter-dB steps (`-7`,
`-7.5`, `-7.25`); `off` turns the check off. Direct-routed packets and
priority packets of ACL contacts are never affected. Drops are reported by
`filter stats snr`.

Set it with care: a repeater at the edge of the mesh may be the *only* one
that hears a weak node. Try it in [dry-run](#dry-run) first.

Default:

```text
off
```

---

# Blocked Path Prefixes

Every flood packet carries the IDs of the repeaters that relayed it. When one
upstream repeater keeps injecting junk, block its ID prefix and everything that
travelled through it is dropped here, without needing the key to any channel.

List the blocked prefixes:

```text
filter path list
A1B2,C3
```

With nothing blocked the reply is `None`.

Block a prefix:

```text
filter path add <hex>
```

Example:

```text
filter path add a1b2
> Filter: path A1B2 added
```

A prefix is 2 to 8 hex digits (1 to 4 bytes), case-insensitive. Up to
**16 prefixes** can be blocked. A packet is dropped when **any** entry of its
path starts with a blocked prefix (or, with `filter path first`, any of its
first few entries).

Unblock a prefix:

```text
filter path remove A1B2
> Filter: path A1B2 removed
```

Two things to know:

* A prefix is compared against one path entry at a time, aligned to the
  packet's path hash size (chosen by whoever sent the packet). `A1B2` is one
  2-byte ID: it matches an entry starting `A1B2`, never the two 1-byte entries
  `A1` then `B2`. A prefix **longer** than a 2- or 3-byte hash matches an entry
  equal to its first bytes, so a full repeater ID (`A1B2C3D4`) catches that
  repeater on 2-byte (`A1B2`) and 3-byte (`A1B2C3`) traffic.
* A longer prefix is never cut down to a **1-byte** entry: one byte is shared
  by about 1 in 256 repeaters, and a nearby one that happens to share it would
  be blocked too. To block 1-byte traffic through a repeater, add its 2-digit
  prefix (`A1`) as well, knowing it drops every repeater starting with `A1`;
  or drop 1-byte traffic altogether with `filter hash 2`.

Drops per prefix are reported by `filter stats path`.

## First hops only

The first entries of a path are the repeaters where a packet entered the mesh;
the later ones only passed it on. To drop traffic that *comes from* a known-bad
area without hitting traffic that merely *travels through* it, match the
prefixes against the first hops only:

```text
filter path first 2
> Filter: path match first 2 hops
filter path first off
> Filter: path match any hop
```

* `<n>` is 1 to 3: entry 1 is the first repeater that relayed the packet. A
  path shorter than `<n>` is checked whole.
* The same list is used; the setting only changes which entries are compared.
  `off` (the default) compares every entry, as before.
* Matching is otherwise unchanged, the 1-byte rule included: a 2-digit prefix
  matches a 1-byte entry, a longer one never does. That rule stays because a
  1-byte hash is shared by about one repeater in 256; looking at only the first
  hops makes a chance match less likely than in the whole path, not unlikely
  enough to cut a full repeater ID down to one byte. To catch 1-byte traffic
  entering through an area, add its repeaters' 2-digit prefixes, knowing each
  one also catches every other repeater starting with them.
* It applies to every flood packet the path list applies to; direct and
  priority packets are never touched.

**The path is not proof of where a packet came from.** Each repeater adds its
own ID, but the sender writes the start of the path and can put any IDs there,
or none. A sender that wants to can make its traffic look as if it entered
somewhere else, so this is a way to cut down a nuisance, not a guarantee.

`filter stats path` gets a second line with how many packets were relayed
because the blocked prefix was only further along their path. The eight extra
prefixes (9 to 16) add 41 bytes to `/filter_prefs`; with the list's working
copy and per-prefix counters, the setting and the larger list take about
160 bytes of RAM, the same on every platform (ESP32, nRF52, STM32).

---

# Full-Key Rules

Every other rule in the filter sees a node only by the 1-byte hash in front of
its packets, a byte it shares with about one node in 256. Two packet types carry
their origin's **full public key** in the clear:

* **ADVERT**: the advertising node's key;
* **ANON_REQ** (a login to a repeater, room server or sensor): the sender's key.

A full-key rule matches the start of that key, 4 to 8 bytes (8 to 16 hex
digits), and either **blocks** every matching packet or **throttles** it to one
packet per `secs` seconds. Use it for one node that floods adverts or keeps
trying to log in everywhere, without touching anyone who shares its hash byte.

```text
filter key add a1b2c3d4
> Filter: key A1B2C3D4 added
filter key add 1122334455667788 600
> Filter: key 1122334455667788 added
filter key list
A1B2C3D4 block, 1122334455667788 600s
```

`secs` is `0` to `65535`; `0` (or leaving it out) blocks. Adding a prefix that
is already listed changes its `secs`. Up to **16 rules**. When several rules
match one key, the **longest** prefix decides, so a narrower rule can make an
exception to a broader one:

```text
filter key add a1b2c3d4            # block everything starting A1B2C3D4 ...
filter key add a1b2c3d4e5f6 3600   # ... but let this one node advertise once an hour
```

A throttle counts per rule, not per key: a 4-byte prefix normally belongs to a
single node. Only a packet that is really relayed uses up the period: one that
a later rule drops (the advert window, a rate limit, ...) leaves it for the
next.

Sixteen long prefixes do not fit one reply, so `filter key list` (and
`filter stats key`) show as many rules as fit and end with `more: <n>` when
there are more; `filter key list <n>` goes on from the `n`-th rule:

```text
filter key list
A1B2C3D4E5F60708 3600s, 1122334455667788 600s, ..., more: 7
filter key list 7
0102030405060708 block, ...
```

Remove one rule, or all of them:

```text
filter key remove a1b2c3d4
> Filter: key A1B2C3D4 removed
filter key clear
> Filter: key rules cleared
```

Full-key rules are checked **first**, before every other rule and the per-flow
limits, so a blocked packet never uses up a flow or rate budget. Unlike the rest
of the filter they also apply to **direct-routed** logins, and to packets to or
from access-list contacts: a rule is an explicit decision about one node. They
follow `filter on`/`off` and `filter dryrun`, and only decide about packets this
repeater relays: a blocked node can still log in to this repeater itself.

Drops per rule are reported by `filter stats key`.

---

# Made-Up Hops

A sender writes the start of its own path, so spam can carry hops it never took.
One generator behind most spam on the Dutch channels puts 3 to 6 made-up hops in
front, all from one fixed list of real repeater hashes. One such hop says
nothing; several in a row do. `filter forged` drops a channel flood (GRP_TXT or
GRP_DATA) when the **first 3 hops are all on your list**, in any order:

```text
filter forged add 011e,01c8,0490
> Filter: forged added 3, already listed 0, total 3/128
filter forged list
011E,01C8,0490
filter forged remove 01c8
> Filter: forged removed 1, not listed 0, total 2/128
filter forged clear
> Filter: forged list cleared
```

* A hash is 4 or 6 hex digits (2 or 3 bytes); up to **128** fit. Separate them
  with commas, **without spaces**. One bad hash, or more than fit, and the whole
  command changes nothing.
* The list is empty, and the rule inactive, until you fill it.
* A hop is only compared with entries of its own width: `011E` never matches the
  3-byte hop `011E8D`. Paths with 1-byte hops never match.
* `filter forged run <2-8>` sets how many hops from the start must be listed
  (default 3). A path shorter than that is relayed.
* Direct messages are left alone unless you turn on
  [`filter forged dm`](#direct-messages). Adverts, requests, logins and every other
  type are always left alone, and so are direct-routed packets.
* Nothing is decrypted, so it also works on channels this repeater has no key for.
  For the same reason `filter allow` cannot make an exception to it.
* A long list is read in pages: a reply ending in `more: <n>` goes on with
  `filter forged list <n>`.

This differs from [`filter path`](#blocked-path-prefixes), which drops a flood of
any type when any **one** hop matches. Do not put this list there: these are real
repeaters, and everything passing through them would be dropped.

## Direct messages

```text
filter forged dm on
> Filter: forged dm on
```

The same kind of generator also floods direct messages. Those are encrypted, so
no text or sender rule can read them: the path is the only thing to go by. The
other tool, a rate limit on type `02`, slows real direct messages down too.

With `filter forged dm on` a **flooded** direct message (TXT_MSG) whose first `run`
hops are all listed is dropped like a channel message: the same list, the same
`run`, the same place in the order of checks, and it follows `filter on`/`off` and
`filter dryrun`. It is **off** by default, and `filter forged dm off` turns it off
again without touching the list.

* **Never dropped:** direct-routed messages, and requests, responses, path returns,
  acks, adverts and logins, whatever their route.
* **Access-list contacts pass.** A message to or from a contact on this repeater's
  access list is relayed before this rule is reached. The match is on the 1-byte
  hashes of sender and receiver, so each contact also lets through about 1 in 128
  unrelated messages.
* **You cannot lock yourself out of this repeater.** Messages addressed to it are
  handled before the filter, which only decides what is relayed. Commands to
  *another* repeater do travel through the filter: if you manage one over a flood
  that starts with listed repeaters, be on this repeater's access list or keep
  the option off.

Measured with the [list of 52 hashes below](#list-for-the-dutch-spam-generator) on
packets heard in the Netherlands (2-byte hashes, flooded, 3 or more hops):

| | Direct messages | First 3 hops all listed |
| --- | --- | --- |
| Flood of 5/6 December 2026 | 13,902 | 12,382 (89%) |
| Flood of 14 December 2026 | 3,488 | 3,107 (89%) |
| Flood of 18 December 2026 | 6,567 | 5,821 (89%) |
| Flood of 29 December 2026, 06:40-08:50 UTC | 4,641 | 4,084 (88%) |
| Ordinary, 1 November to 29 December without those floods | 67,274 | 176 (0.26%) |

So expect about 1 in 400 ordinary flooded direct messages to be dropped as well.
Adding the two hashes that list leaves out raises that to 280 (0.42%), and the
extra ones repeat the same few routes, so they look like real traffic.

Requests are not included on purpose: real ones start with listed hops now and
then, spread over nearly every day.

**The list belongs to real repeaters**, so a real message can match. Run with
`filter dryrun on` first and look at the second line of `filter stats forged`. The
sender can change its hops at any time; then this stops working until the list is
replaced.

With the option on, [`filter air`](#airtime-per-neighbour) also stops counting
direct messages made up entirely of listed hops against the last one.

## List for the Dutch spam generator

Measured on 2026-12-25 against 30 days of channel messages from the EU analyzer,
this list catches about 40,800 messages:

```text
filter forged add 011e,01c8,0490,055f,0990,0c1e,1113,133e,238f,2519,3131,38c9,4747,47dd,54b7,5531,57ba,5a1c
filter forged add 64d4,66c2,6767,6a61,7167,77a8,79e9,7d01,7e57,8364,8888,89e4,8b47,94f0,9633,985d,9a31,a299
filter forged add a303,ad3f,b133,b464,b4f5,bf0c,cce5,d2af,d2de,ded4,e280,f0cb,f1e4,f4cd,f6c1,fb74
```

The generator also uses `6ed2` and `9df4`. They are left out on purpose: real
2-byte routes in Noord-Holland start `6ED2,F1E4,5531` and `9DF4,66C2,7167`, and
with them listed about 22 genuine messages were caught. Without them 1 was, and
89% of the spam still is.

**These are real repeaters.** A sender whose traffic really starts at three of
them in a row, with 2-byte hops, is dropped too. Try the list with
`filter dryrun on` first (this holds for the whole filter: no rule drops anything
meanwhile), and remove the hashes real routes near you start with. The generator
can change its list at any time; then this one stops working and needs replacing.

Drops are reported by `filter stats forged`.

---

# Airtime per Neighbour

The repeater adds up how long each neighbour has been transmitting over the past
hour. The last hop of a flood's path is the repeater it was just heard from, so
every copy received counts for that hop, duplicates and dropped packets included.

```text
filter air
> Air: limit 10%, gate off
A1B2 11.4% over, C3D4 4.1%, 0E1F 0.6%
```

With the gate on, a neighbour that reaches the limit is cut off: channel messages
(GRP_TXT), channel data (GRP_DATA) and adverts that come in through it are no
longer relayed, until enough of its airtime is over an hour old.

```text
filter air gate on
> Filter: air gate on
filter air limit
> Filter: air limit auto (10%)
```

* The gate is **off** by default. The meter always runs, also with `filter off`.
* `auto` is the legal duty cycle of the tuned frequency: 10% (360 seconds an hour)
  on 869.4-869.65 MHz. Outside 863-870 MHz there is none, and the gate does
  nothing until you set a limit: `filter air limit <1-100>`.
* Direct messages, logins and their replies, direct-routed packets and channels on
  an active whitelist still pass.
* A neighbour that keeps sending stays blocked: what is dropped is metered too.
* Neighbours are told apart by the first 2 bytes of their hash. Floods with 1-byte
  hops, or without a hop yet, are neither metered nor gated.
* The 32 busiest neighbours are kept, in RAM: after a reboot, or
  `filter air clear`, counting starts at zero.
* Time expires in steps of 5 minutes, so the window is 55 to 60 minutes.
* On a repeater with a second radio preset, only the home preset is metered.

**Before you turn the gate on:**

* **A dropped message is gone.** A copy of it arriving through another neighbour
  counts as a duplicate and is not relayed either.
* **It hits busy repeaters, not only bad ones.** A well-placed repeater mostly
  sends other people's traffic. Look at `filter air` for a few days first, or use
  `filter dryrun on` (which holds for the whole filter).
* **Hops can be made up.** Someone in direct range can end a path with another
  repeater's hash and use up its airtime here. Channel floods made up entirely of
  hops on the [`filter forged`](#made-up-hops) list are not counted (nor are direct
  messages, with `filter forged dm on`), so fill that list; other made-up hops are.
* **It is an indication, not proof.** Packets that name no sender are missed, and
  the EU rules allow other techniques instead of a duty cycle.

Drops are reported by `filter stats air gate`; `filter stats air` is still the
airtime saved by the whole filter.

---

# Sender and Text Rules

Group texts decrypt to `SenderName: message text`. A sender rule matches the
name, a text rule matches the message, and each rule either **blocks** every
match, **throttles** it (one match per N seconds slips past, the rest are
dropped), or **doses** it (the rule decides only a percentage of its matches).
This is the tool for one bot flooding a channel you would rather keep: slow it
down instead of muting the channel.

```text
filter sender add <name> [secs] [prob]
filter text add <pattern> [secs] [prob]
```

| Argument | Meaning |
| -------- | ------- |
| `name` | Sender name, exact and case-sensitive. End it with `*` for a prefix (`Bot*` matches `Bot1`, `BotXY`); a lone `*` matches every sender. Up to 48 characters ([15 on some boards](#how-many-rules)). See also [Pattern syntax](#pattern-syntax). |
| `pattern` | Text to find anywhere in the message, case-sensitive. Start it with `^` to match only at the beginning, end it with `$` to match only at the end. No literal spaces (the CLI splits at them): write `\s` for a space. Up to 64 characters ([23 on some boards](#how-many-rules)). See also [Pattern syntax](#pattern-syntax). |
| `secs` | `0` (default) blocks. `1`–`65535` throttles: one matching message per that many seconds passes, the excess is dropped. |
| `prob` | `1`–`100` (default `100`): the share of matches the rule decides. `50` drops half. `0` is rejected: remove the rule instead. |

Examples:

```text
filter sender add SpamBot            # drop everything SpamBot says
filter sender add Bob 60             # Bob gets one message a minute; the rest is dropped
filter sender add Bot* 0 50          # every Bot… name loses half its messages
filter text add ^BEACON              # drop messages that start with BEACON
filter text add RX_in_place 600      # at most one such report per 10 minutes
filter sender remove Bob
```

How the rules are applied:

* Sender rules are evaluated top to bottom, then text rules, on every group
  text the repeater can decrypt. **The first rule that decides drops the
  packet.** A rule that *steps aside* (a failed dosing roll, or a throttle pass
  within budget) leaves the decision to the next rule, so a throttled sender
  can still be caught by a later catch-all.
* A throttle window is not extended by over-rate messages: a sender pushing
  hard still gets exactly one pass per window. Throttle state lives in RAM, so
  the first match after a reboot is a free pass.
* Dosing rolls per received packet with the same random source as the soft
  cutoff; a retransmitted copy rolls again.
* Only **plain** group texts carry a `Sender: text` shape. Binary group data,
  adverts and everything else never match a sender or text rule.
* Adding a rule that already exists, or beyond the [limit of the
  board](#how-many-rules), fails.

## How many rules

| Board | Sender rules | Text rules | Sender pattern | Text pattern |
| ----- | ------------ | ---------- | -------------- | ------------ |
| ESP32 (all kinds), RP2040 | 64 | 64 | 48 | 64 |
| nRF52 | 32 | 64 | 48 | 64 |
| STM32 ([list](#stm32-repeaters-256-kb-flash)) | 8 | 8 | 15 | 23 |

An nRF52 keeps all its settings in 28 KB of flash, so it has fewer sender rules;
the text rules are the ones that run out. `filter rules` shows what the radio at
hand can do and how much of it is in use:

```text
filter rules
> Rules: sender 3/64 max 48, text 40/64 max 64, cut short 0
```

To hide many phrases, put several in one rule with `|`: phrases of about 20
characters fit three to a rule, so 64 rules hold close to 200 of them.

A list that does not fit in one reply is read in pages. The last item of a page is
`more: <n>`, the number to go on with:

```text
filter text list 1
goedemorgen\sallemaal|wie\sis\ser\swakker block,test\s[0-9]{1,3}$ block,more: 3
filter text list 3
koop\snu throttle 600s
```

`filter stats sender <n>` and `filter stats text <n>` work the same way. Without a
number both commands reply as they always did: what fits, with `..` at the end when
that is not everything.

**A limit on the work per message.** A radio that is busy with patterns can miss the
next packet. All patterns together therefore get a fixed amount of work per message:
about 35 ms at worst on an nRF52, less on an ESP32. That is plenty for 64 rules with
ordinary phrases. When it runs out, the remaining patterns with special characters count
as *no match* and the message is forwarded; plain patterns are always tried. `cut short`
in `filter rules` counts those messages. If it goes up, look for patterns with several
wide counts such as `.{0,64}` and make them narrower. `clear stats` sets it to zero.

## Pattern syntax

Beyond the forms above, a sender name or text pattern can use:

| Syntax | Meaning | Example |
| ------ | ------- | ------- |
| `[abc]` `[a-z]` `[^0-9]` | One character from the set (with `^`: not from it) | `Bot[0-9]` matches `Bot7` |
| `x{n}` `x{n,}` `x{n,m}` | The previous character or set exactly n, at least n, or n to m times (0-64) | `Bot[0-9]{2,4}` |
| `.{n,m}` | Any characters, counted (a `.` without a count is a plain dot) | `^BEACON.{0,6}#` |
| `a\|b` | Either alternative; each one follows the sender/text rules on its own | `^ping$\|^test$` |
| `$` at the end | Text must end here (text rules) | `!!!$` |
| `\s` | One whitespace character (space, tab, line break); also inside a set. The CLI splits commands on spaces, so this is the only way to match a space | `koop\snu`, `.{0,64}\s` (sender ending in a space) |
| `\c` | The character `c` literally (a `\` at the very end is a plain backslash) | `5\$`, `Bob\*` |

A pattern without `[`, `{`, `|`, `\` or `$` is matched exactly as before.
Matching is byte by byte, so a set holds plain ASCII characters, not
multi-byte emoji. Before `\s` existed, `\s` meant a plain `s`; a rule
written that way now matches whitespace instead. A pattern with broken syntax (`Bot[0-9`, `a{2`) is refused
with `> Filter: error bad <pattern> syntax`. The matcher works within a fixed
step budget, so no pattern can stall the repeater: one that runs out counts
as *no match* and the message is forwarded (see [How many rules](#how-many-rules)).

Names that end in a space look like an existing name and are a common way to
impersonate someone. To drop them, and the replies that mention them:

```text
filter sender add .{0,64}\s          # sender name ends in whitespace
filter text add @\[.{1,32}\s\]      # a mention like @[Name ] ...
```

## Allow exceptions

An allow exception lets a sender's messages past every sender and text rule,
for example a club station that must always get through a catch-all:

```text
filter allow add <sender> [channel]
filter allow remove <sender> [channel]
filter allow list
```

`sender` takes the same patterns as a sender rule, up to 15 characters. `channel` is `Public`, a
channel on the watch list (a private one by its name), or a `#name`; leave it
out (or write `any`) for every channel the rules read. Remove an exception
with the same channel it was added with.

```text
filter sender add *                  # nobody may talk ...
filter allow add PA1XYZ Public       # ... except PA1XYZ on Public
> Filter: allow PA1XYZ on Public added
filter allow list
PA1XYZ@Public
filter stats allow
PA1XYZ@Public: 14
```

An exception only skips the sender and text rules. The rate limit, the
message age limit and channel blocking still apply. Up to **8** exceptions;
like the rules they match the name *in the message*, not a verified identity.
`filter stats allow` counts every message from a sender an exception covers,
whether or not a rule would have dropped it.

## Which channels the rules can read

The rules only see traffic the repeater can decrypt. **Public** is always
readable. For a `#name` channel the key is derived from the name, exactly as
the companion apps do, so add it to the watch list and it becomes readable too:

```text
filter watch add #bots
> Filter: watch #bots added
filter watch list
Public (11),#bots (a3)
```

The name must start with `#`, since the key is derived from the whole name;
`filter watch add bots` is refused. A name without `#` is only accepted
together with a key (below).

Channels share a one-byte hash, so a watched channel may share it with another
watched channel or with Public. Every key with the packet's hash byte is tried
until one opens it, so each of them is read.

Up to **4** watched channels. A watched channel is *read*, not blocked; to block one use
`filter channel add`. A message on a watched channel is only decrypted when
at least one sender or text rule exists or the [message age limit](#message-age-limit)
is on, so the watch list costs nothing until you use it.

### Private channels

A private channel has a random key instead of one derived from a name. Add it
with that key, as 32 hex digits (128-bit) or 64 hex digits (256-bit), and a
name of your choice to refer to it:

```text
filter watch add ops 8b3387e9c5cdea6ac9e5edbaa115cd72
> Filter: watch ops added (private key)
filter watch list
Public (11),#bots (a3),ops (5f key)
```

The key is never shown again: not in the reply, the list or the statistics.
It is stored in `/filter_prefs` (like the companion apps store their channel
keys), so anyone with access to the repeater's admin CLI or its flash can read
the channel. Only add a key you are entitled to use, and remove it with
`filter watch remove ops`, which also wipes it from the file.

Drops per rule are reported by `filter stats sender` and `filter stats text`;
throttle passes are shown alongside.

---

# Channel Blocking

List blocked channels, with the channel hash byte the filter matches on:

```text
filter channel list
#bot (a3),#test (5c hash)
```

`hash` marks an entry added with `filter channel add hash` (see below).

With nothing blocked the reply is `None`. Drops per channel are reported by
`filter stats channel`.

Add a blocked channel:

```text
filter channel add <channel_name>
```

Examples:

```text
filter channel add #bot
> Filter: channel #bot added
```

The channel hash is one byte, so about one channel in 256 shares it with
`#bot`. A packet with a matching hash byte is therefore only dropped when its
MAC also checks out under the key of `#bot` (the key the apps derive from the
name). Other channels with the same hash byte are still forwarded.

A channel name starts with `#` (the key is derived from the whole name, `#`
included), or is `Public`. Any other name, `bots` or `public` for example,
would block a channel no app uses, so it is refused with
`> Filter: error channel is #name or Public`. A name is at most 31
characters, including the `#`; a longer one is refused with `Failed`.

Block on the hash byte alone, including every other channel that shares it:

```text
filter channel add hash <channel_name>
```

Example:

```text
filter channel add hash #test
> Filter: channel #test added (hash only)
```

Adding a channel that is already on the list switches it between the two
modes. Entries saved by older firmware load as key entries.

Remove a blocked channel:

```text
filter channel remove <channel_name>
```

Example:

```text
filter channel remove #test
> Filter: channel #test removed
```

Up to **16 channels** can be blocked.

Only **Group Text (GRP_TXT)** and **Group Data (GRP_DATA)** packets are
affected. Group data only gets the channel match: the malformed scan, the age
limit and the sender and text rules read group text alone.

---

# Channel Whitelist

The block list cannot keep up when new channels keep appearing. A repeater
that should carry only a few channels lists those instead: with the whitelist
on and at least one entry, a group text or group datagram is relayed only when
its channel is on the list.

```text
filter whitelist add Public
> Filter: whitelist Public added
filter whitelist add #regio-noord
> Filter: whitelist #regio-noord added
filter whitelist on
> Filter: whitelist on
filter whitelist list
Public (11),#regio-noord (5F)
```

An entry matches the way a block list entry does:

* `add <#name | Public>`: the hash byte, and the MAC must check out under the
  channel's key, so another channel that only shares the hash byte is not let
  through.
* `add hash <#name | Public>`: the hash byte alone, so every channel sharing it
  passes too. Listed with `hash`.
* `add <hex byte>`, for example `add 5A` or `add 0x5a`: a private channel, which has no
  `#name` to derive its key from, by its hash byte. It always matches on the
  byte alone (about one channel in 256 shares it) and is listed as
  `5A (5A hash)`. The channel hash byte of a private channel is shown by the
  apps, and by `filter watch list` once the channel is watched with its key.

Adding an entry again switches its mode, as with the block list. Remove one by
the name it is listed under (`filter whitelist remove 5A` for a hash byte).

Rules:

* Only **Group Text (GRP_TXT)** and **Group Data (GRP_DATA)** packets are
  affected. Direct messages, adverts, ACKs, paths, requests and trace are never
  touched. A group datagram too short to hold a channel hash and a MAC is left
  alone.
* **Public and watched channels are not special.** Public is relayed only when
  it is on the list, and a channel on the watch list (`filter watch`) is only
  read by the content rules, not let through. List them explicitly.
* The block list (`filter channel`) is checked first: a channel on both lists
  is dropped and counted under `filter stats channel`.
* An empty whitelist has no effect, even when switched on
  (`> Filter: whitelist on (empty, no effect)`), so removing the last entry
  relays every channel again.
* Dry-run is honoured: the drop is counted, and the packet still relayed.
* Group text that the whitelist lets through still faces the malformed scan,
  the age limit, the sender and text rules and the rate limit.
* Group data that it lets through still faces the rate limit. Packets the
  channel lists drop, text or data, do not use up the rate limit's budget.

The whitelist is not the same as `filter allow`: an allow exception lets a
*sender* past the sender and text rules, while the whitelist decides which
*channels* are relayed at all.

Drops are reported by `filter stats whitelist`. Up to **16 channels** can be
listed, the same as the block list.

## Daily limit for unlisted channels

A strict whitelist drops a new channel's very first message. With a daily
limit an unlisted channel may still send a few group texts or datagrams a
day, and only a channel that floods is blocked:

```text
filter whitelist limit 20
> Filter: whitelist limit 20/day, check 00 UTC in 13h41m, blocked 0
filter whitelist limit hour 4
> Filter: whitelist limit check 04 UTC
```

* Each unlisted channel may send `<n>` (1-9999) group packets per day. The
  next one is dropped, and so is every later one until the daily check.
* At the daily check a channel that went over **stays blocked one more day**;
  every other channel starts the new day with a fresh budget. A blocked channel
  is still counted, so one that keeps sending more than `<n>` a day stays
  blocked until it has a quiet day.
* Channels are counted by their **hash byte**, the only thing a repeater can
  see of a channel it has no key for. Channels that share a hash byte (about
  one in 256) **share one budget**, and a flood on one blocks the others too.
  A private channel that must never be blocked belongs on the whitelist.
* Listed channels are never counted. The block list still wins, and with the
  whitelist off or empty the limit does nothing.
* `filter whitelist limit off` drops every unlisted packet again, as without a
  limit, and forgets the counts.

The daily check runs at the set UTC hour (`filter whitelist limit hour`,
default 0). It does not trust the clock alone:

* Two checks are always at least **20 hours of uptime** apart, so a clock that
  is corrected forwards, or jumps back and forth over the check hour, cannot
  release a channel early.
* If **26 hours of uptime** pass without a check (the clock went back and the
  check hour came round twice in one day, say), the check runs anyway. After
  such a late check the following checks move back to the set hour within a
  few days.
* Without a set clock (it is set by the companion app or `clock sync`), the
  check runs every 24 hours of uptime. Setting the clock later is not taken as
  passing the check hour.

The counts and blocks are kept in RAM and **start afresh at every reboot**.
They change with almost every group packet, so storing them would mean a
flash write per message or a block lost anyway on a crash; after a reboot the
clock may also be unset, so a stored block could not be timed. A channel that
is still flooding is blocked again as soon as it uses up its new budget. The
limit and the check hour themselves are stored.

```text
filter whitelist limit list
3A:412 over, C3:2 held, 7F:12, 01:3
```

Blocked hash bytes come first: `over` went over today, `held` went over the day
before and is blocked for today. Then every byte that sent something today,
most first. `filter whitelist limit reset` releases every byte at once.
Over-budget drops count as whitelist drops, honour dry-run and add to the
saved airtime; `filter stats whitelist` gets a second line with the limit's own
counts. The counts take about 570 bytes of RAM, whether the limit is on or off.

---

# Minimum Path Hash Size

Display the current value:

```text
filter hash
> Filter: minimal 1 bytes path hash size
```

Configure the minimum path hash size:

```text
filter hash <bytes>
```

Allowed values:

```text
1
2
3
```

Example:

```text
filter hash 2
> Filter: OK
```

Packets containing fewer path hash bytes than configured are discarded.

Be careful with this one. Nodes flood with 1-byte path hashes by default, so a
minimum of `2` discards nearly all flood traffic rather than just the abusive
part. `filter stats hash` shows exactly that.

Default:

```text
1
```

---

# Loop Check

A flood that went round a loop of repeaters carries the same repeater in its
path twice. With the loop check on, the repeater does not relay such a flood:

```text
filter loop
> Filter: loop check off
filter loop on
> Filter: loop check on
```

Only paths with 2- or 3-byte hashes are checked. With 1-byte hashes two
different repeaters share a hash once in 256, so on a long path a repeat does
not show a loop, and those floods are never touched. Direct-routed packets and
priority packets of ACL contacts are never affected.

The core setting `set loop.detect` only looks for *this* repeater's own ID in
the path. The loop check catches a loop between any repeaters on the way,
before the packet comes round to this one.

The check runs right after the [minimum path hash size](#minimum-path-hash-size)
and before the path block, hop limits and rate limits, so a looped flood never
uses up the rate budget of its packet type. It follows `filter on` / `filter off`
and [dry-run](#dry-run), and its drops count toward the saved airtime. Drops
are reported by `filter stats loop`.

Default:

```text
off
```

---

# Malformed Group Message Filtering

Display the current setting:

```text
filter malformed
> Filter: malformed text scan off
```

Enable validation:

```text
filter malformed on
> Filter: malformed scan on
```

Disable validation:

```text
filter malformed off
> Filter: malformed scan off
```

When enabled, Group Text packets are checked for:

* Valid timestamp
* Timestamp within ±1 week
* Valid message structure
* Non-empty text
* Valid UTF-8 encoding

The ±1 week check is skipped while the repeater's clock has not been set (see
[Message age limit](#message-age-limit)); a zero timestamp is always rejected.
The malformed scan reads the Public channel only. A packet the Public key cannot
open (a private channel whose hash byte happens to equal Public's, `11`) is not
judged and passes.

Default:

```text
off
```

---

# Message Age Limit

Drops group texts whose timestamp is more than a set number of minutes away
from the repeater's clock, in either direction. Old messages that are replayed
or trickle in late are not repeated again, and neither are messages stamped
ahead of time (a spammer setting the date days into the future).

```text
filter age 60
> Filter: OK
filter age
> Message age: max 60m, dropped 0
filter age off
> Filter: OK
```

* Range **1-10080 minutes** (one week). `off` or `0` turns it off. Default: off.
* It checks the time the **sender** put in the message against the repeater's
  own clock. The same limit applies to stamps in the future: with
  `filter age 60` a message stamped more than an hour ahead is dropped too.
* Only channels the repeater can read are checked: **Public**, plus every
  channel on the [watch list](#which-channels-the-rules-can-read) (`#name` or
  private). Direct
  messages and other channels are encrypted with keys the repeater does not
  have, so their age cannot be read and they are never dropped by this.
* It works independently of `filter malformed`.

**The repeater's clock must be right.** A repeater without a battery-backed
clock or GPS starts at a default date after a reboot, until it is synced (for
example with `clock sync` from a companion app). While the clock reads earlier
than 2026, the age limit does nothing, and `filter age` shows
`(clock not set, inactive)`. A clock that is set but wrong makes the limit
wrong in the same way, so check `clock` before relying on it. A repeater that
cannot be synced by hand can take its time from the adverts it hears with
`clock mesh on` (see the CLI reference); that time is plausible, not
authoritative.

**Choose a margin for other people's clocks.** A phone or node whose clock runs
behind stamps its messages in the past, one whose clock runs ahead stamps them
in the future. With a tight limit either kind is dropped. Start generous (for example `filter age 60`), try it with
`filter dryrun on`, and check `filter stats age` before going lower.

---

# Statistics

Display filter status:

```text
filter
> Filter on: Blocked [ Hops: 3 | Rate: 12 | Channel: 1 | Hash: 0 | Malformed: 2 ]
```

Display per-packet-type statistics:

```text
filter count
[TYPE: HOPS, RATE]
00: 0, 0
01: 0, 0
02: 0, 0
03: 0, 0
04: 0, 0
05: 2, 10
06: 0, 0
07: 0, 0
08: 0, 0
09: 0, 0
10: 0, 0
11: 0, 0
```

Meaning:

* Packet Type 05 (Group Text)
* 2 packets blocked by hop limit
* 10 packets blocked by rate limiting

## Per-topic detail

`filter` answers *how much was dropped*; `filter stats <topic>` answers *why,
and against which setting*. Each topic gets its own reply, so it has room for
detail that would not fit on the summary line.

```text
filter stats
> filter stats [top|air|<topic>]
> topics: filter help [limits|route|channels|content]
```

`top` and `air` belong to no group; every other topic is listed by
`filter help <group>` (see [Help groups](#help-groups)). An unknown topic
returns that same reply.

Until something has actually been dropped, each topic says so rather than
printing an empty table:

| Command | Reply when nothing was dropped |
| ------- | ------------------------------ |
| `filter stats hops` | `> Filter: no hop drops recorded` |
| `filter stats rate` | `> Filter: no rate drops recorded` |
| `filter stats hash` | `> Filter: no path hash drops recorded` |
| `filter stats malformed` | `> Filter: no malformed drops recorded` |
| `filter stats top` | `> Filter: no source drops recorded` |
| `filter stats channel` | `None`, when no channels are blocked |
| `filter stats advert` | `> Filter: advert origin limit off`, when the window is 0 (the advert time line follows) |
| `filter stats path` | `None`, when no prefixes are blocked |
| `filter stats air` | `> Filter: no airtime saved yet` |
| `filter stats sender` / `filter stats text` | `None`, when no rule is set |
| `filter stats age` | `> Filter: message age limit off`, when no limit is set |
| `filter stats allow` | `None`, when no exception is set |
| `filter stats snr` | `> Filter: min SNR off`, when no minimum is set |
| `filter stats loop` | `> Filter: loop check off`, or `> Filter: loop check on, no loops dropped` |
| `filter stats whitelist` | `> Filter: whitelist off`, when the whitelist is off |
| `filter stats unscoped` | `> Filter: no unscoped hop limits` |
| `filter stats multipart` | `> Filter: multipart check off` |
| `filter stats key` | `None`, when no full-key rule is set |
| `filter stats sweep` / `filter stats dead` | the state line with zero drops |

The counters live in RAM, so this is also what you see after a reboot or a
`clear stats`.

### hops and rate

Only the packet types that dropped something are listed, with the limit that
caused it in brackets:

```text
filter stats hops
[TYPE: DROPS(MAX)]
04: 326(8)
05: 8097(32)

filter stats rate
[TYPE: DROPS(LIMIT/SECS)]
02: 12(20/60)
```

Type 05 dropped 8097 packets against a hop limit of 32; type 02 dropped 12
against a limit of 20 per 60 seconds. That is the whole question — *is this
limit doing work, and is it set right* — in one line.

### hash

```text
filter stats hash
> Blocked 8097 [1B:8097 2B:0 3B:0]
  Top types: 04:5012 05:2100 02:985
```

The split is the path hash size the dropped packets carried. A large `1B`
figure against a minimum of 2 means the setting is rejecting ordinary traffic
rather than abuse — nodes flood with 1-byte path hashes by default.

### channel

```text
filter stats channel
#bot (a3): 412, #test (5c): 0
```

### whitelist

```text
filter stats whitelist
> Whitelist: on, 3 channels, dropped 2210
```

An empty list adds `(empty, inactive)` after the channel count. Whitelist drops
are not part of the `filter` summary line. With a
[daily limit](#daily-limit-for-unlisted-channels) a second line shows how many
unlisted packets were relayed within their budget and dropped over it (those
are part of `dropped` above), and how many hash bytes are blocked now:

```text
filter stats whitelist
> Whitelist: on, 3 channels, dropped 2210
  Limit 20/day: passed 340, over 412, blocked 2
```

### malformed

```text
filter stats malformed
> Blocked 12 [ short:1 time:8 empty:0 utf8:3 ]
```

The reasons match the checks in order: payload too short, timestamp zero or
outside the one-week window, plain-text message with no text, and text that is
not valid UTF-8.

### top

```text
filter stats top
> Top drops: a3:412 5c:288 11:190
```

The source identities responsible for the most drops, worst first. The value on
the left is the 1-byte identity hash, which is all a packet carries, so distinct
nodes sharing a leading byte are counted together — treat it as a lead, not as
proof of which node is responsible.

Sources can only be attributed where the payload carries an identity: adverts,
and REQ, RESPONSE, TXT\_MSG, ANON\_REQ and PATH packets. ACK and TRACE hold no
identity and group traffic is encrypted, so those drops appear only in the
totals.

### advert

```text
filter stats advert
> Advert origins: window 48h, dropped 132, cache 87/2048
> Advert time: on, skew 60m, replay 12, future 3
```

The window in force, the adverts dropped because their origin had already
passed inside it, and how many origins the cache remembers against the number
it is sized for (more still work; see [Per-Origin Advert Window](#per-origin-advert-window)).
The second line is the [advert timestamp check](#advert-timestamp-check): its
state and skew, and the adverts it dropped as replays and as stamped too far
ahead.

### flow

```text
filter stats flow
> flow on, tracked 12/32, machine 1, evicted 0, drops req: 41, conv: 3, group: 0, anon: 6, direct: 9
```

Flows currently holding information (bucket not yet full again) against the
table size, how many of them are marked machine-made, live flows pushed out by
a full table, and the drops per class. `direct` counts the drops that were
direct-routed packets (they are included in the class counts as well). See
[Per-Flow Limits](#per-flow-limits).

### sweep and dead

```text
filter stats sweep
> sweep on, keys 3/16, drops 12
filter stats dead
> dead on, flows 9/32, held 2, drops 41, revived 1
```

`sweep`: the keys inside a live window against the table size, and the logins
dropped for going over the budget. `dead`: the flows tracked against the table
size, how many of them are held, the requests dropped while held, and how many
held flows a reply brought back. See [Login sweep](#login-sweep) and
[Dead targets](#dead-targets).

### key

```text
filter stats key
> A1B2C3D4 block: 37, 1122334455667788 600s: 4
```

Each full-key rule and the packets it dropped (for a throttle rule, the ones
beyond its one per `secs`). Removing or changing a rule resets its count. Like
`filter key list` it ends with `more: <n>` when not every rule fits;
`filter stats key <n>` shows the rest. See [Full-Key Rules](#full-key-rules).

### snr

```text
filter stats snr
> Min SNR: -7.5dB, dropped 204
```

### loop

```text
filter stats loop
> Loop check on: dropped 61
  Types: 05:40, 04:15, 02:6
```

The total, then the packet types the looped floods carried, most first. Drops
counted before the check was turned off stay visible until `clear stats`.

### age

```text
filter stats age
> Message age: max 60m, dropped 37
```

The limit in force and the group texts it dropped. While the clock is not set
the line ends in `(clock not set, inactive)`.

### path

```text
filter stats path
A1B2: 412, C3: 0
```

Drops per blocked prefix, so you can tell which entry is doing the work.
With [`filter path first`](#first-hops-only) on, a second line counts the
packets that were relayed because a blocked prefix was only further along the
path:

```text
filter stats path
A1B2: 412, C3: 0
  First 2 hops: relayed 87 with a match further on
```

### forged

```text
filter stats forged
> Forged: 52 hashes, run 3, dropped 17
  Direct messages: on, dropped 230
```

The first line counts channel floods, the second says whether
[`filter forged dm`](#direct-messages) is on and counts direct messages. With nothing listed the reply is `> Filter: forged list empty, inactive`.

### air gate

```text
filter stats air gate
> Air gate: on, limit 10%, dropped 17, over limit 2: A1B2, C3D4
```

The neighbours over the limit right now are listed with the gate off too.

### sender and text

```text
filter sender list
Bob throttle 60s,Bot* block 50%,SpamBot block

filter stats sender
Bob: 12 (pass 3), Bot*: 40, SpamBot: 5
```

The setting view shows each rule's mode; the stats view shows the drops it
caused and, for a throttle, how many messages it let pass within budget.

### air

```text
filter stats air
> Filter: saved airtime 214500 ms (3m 34s)
```

The estimated time-on-air the dropped packets would have taken to retransmit,
using the same estimate the repeater bills its own airtime with. In dry-run it
is what the drops *would* have saved. This is usually the number that matters
on a shared channel.

## Limits

Counters saturate rather than wrap, so a busy repeater reports `4294967295`
instead of rolling back to a small number. A per-entry count (channel, path
prefix, sender or text rule) belongs to the entry: removing it clears its
count, so the next entry added in its place starts from zero. The totals keep
every drop. Any reply clipped by the 160-byte
reply buffer ends in `..`.

Statistics are reset together with the repeater statistics.

---

# Publishing statistics over MQTT (observer builds)

On observer/MQTT firmware the filter statistics are also published as a single
JSON message to a dedicated **`filter`** topic (the same topic prefix as the
`status`/`packets`/`neighbors` messages, with the suffix `filter`). This lets an
analyzer monitor a repeater's shaping live, instead of polling `filter stats`
over RF. Unlike the CLI reply there is no single-packet size limit, so the whole
counter set plus the per-type configuration is sent uncut.

The message carries: an identity envelope (`origin`, `origin_id`, `timestamp`,
`uptime_secs`, `boot_id`, `enabled`, `dryrun`); `totals` per reason (`hops`,
`rate`, `channel`, `hash`, `malformed`, `advert`, `path`, `sender`, `text`, `age`, `snr`, `allow`, `loop`, `whitelist`, `unscoped`, `multipart`, `advert_time`, `flow`, `key`, `sweep`, `dead`, `forged`, `forged_dm`, `air_gate`); `air_ms`, the
estimated time-on-air the drops saved; per-type `hops` and `rate` drops
(non-zero types only); the `hash` size split and top blocked types;
`malformed` reasons; per-channel `channels`; the worst `top_sources`; the
`advert` window state; the `age` limit state; the blocked `paths` with their drops; the `senders` and
`texts` rules with their drops and passes, the `watch` list (and
`watch_private`), the `allow` exceptions and the `snr` minimum; a `config`
block with each type's `limit`/`secs`/`soft`/`hops_max`; a `region_gate`
block with the live duty-cycle region-gating state; a `battery_gate` block
with the live battery-gate state; `clock_mesh`, `radio2` and `fleet`
blocks with the state of those repeater features; and the state of the
[loop check](#loop-check), [channel whitelist](#channel-whitelist),
[un-scoped hop limits](#un-scoped-hop-limits), [multipart check](#multipart-check),
[advert timestamp check](#advert-timestamp-check), [per-flow limits](#per-flow-limits) with the
[login sweep](#login-sweep) and [dead-target hold](#dead-targets), the
[daily limit for unlisted channels](#daily-limit-for-unlisted-channels), `filter path first`,
the [made-up hops](#made-up-hops), the [airtime gate](#airtime-per-neighbour) and the [full-key rules](#full-key-rules)
(`loop`, `whitelist` with `whitelist.limit`, `unscoped`, `multipart`, `advert.time`, `flow` with
`flow.sweep` and `flow.dead`, `path_first`, `forged`, `air_gate`, `keys`).

### dryrun, advert, age, paths, air_ms

```json
"dryrun": false,
"air_ms": 214500,
"advert": { "window_h": 48, "cache": 87, "cache_size": 256 },
"age": { "max_mins": 60, "clock_set": true },
"paths": [ { "prefix": "A1B2", "drops": 412 }, { "prefix": "C3", "drops": 0 } ]
```

| Field | Meaning |
| --- | --- |
| `dryrun` | `true` while [dry-run](#dry-run) is on: every counter in the message then reports what *would* have been dropped, and nothing was. |
| `totals.advert` | Adverts dropped by the [per-origin advert window](#per-origin-advert-window). |
| `totals.path` | Packets dropped by the [blocked path prefixes](#blocked-path-prefixes). |
| `air_ms` | Cumulative estimated time-on-air (ms) the drops saved, same estimate as `filter stats air`; in dry-run, what they would have saved. |
| `advert.window_h` | The configured window in hours, `0` = off. |
| `advert.cache` / `advert.cache_size` | Origins currently remembered and the cache capacity; `cache` at capacity means the oldest origins are being forgotten early. |
| `paths[]` | One entry per blocked prefix (upper-case hex) with its drops. Omitted when nothing is blocked. |
| `totals.sender` / `totals.text` | Drops by the [sender and text rules](#sender-and-text-rules). |
| `senders[]` / `texts[]` | One entry per rule, in evaluation order: `pattern`, `secs` (0 = block), `prob`, `drops`, and `pass` (throttle passes within budget). At most 8 of each: with more rules, those with the most drops. Omitted when no rule is set. |
| `rules` | `senders` and `texts`: how many rules are in use. `senders_max` and `texts_max`: how many this board [can hold](#how-many-rules). `cut`: messages for which not every pattern could be tried, `cut short` in `filter rules`. |
| `watch[]` | Channel names the rules may read besides Public. Omitted when empty. |
| `watch_private[]` | The names from `watch[]` that are [private channels](#private-channels) (a stored key). The key itself is never published. Omitted when there are none. |
| `totals.allow` / `allow[]` | Group texts an [allow exception](#allow-exceptions) kept from the sender/text rules, in total and per exception: `pattern`, `channel` (`any`, `Public`, a watched channel's name, or `null` when the channel is no longer on the watch list), `hash` (the channel hash byte, absent for `any`) and `hits`. `allow[]` is omitted when none is set. |
| `totals.snr` / `snr.min_db` | Flood packets not relayed because they were heard below the [minimum SNR](#minimum-snr), and the configured minimum in dB (`null` = off). |
| `totals.age` | Group texts dropped by the [message age limit](#message-age-limit). |
| `age.max_mins` | The configured limit in minutes, `0` = off. |
| `age.clock_set` | `false` while the repeater's clock is not set; the limit is then inactive and drops nothing. |

Because the counters are cumulative and saturate, an analyzer derives drop
**rates** by differencing consecutive samples, and uses `boot_id`/`uptime_secs`
to detect a reboot (counter reset) and rebaseline. The `config.soft` vs
`config.limit` pair distinguishes the probabilistic soft cutoff (graceful
shaping) from a hard block.

### region_gate

The current state of duty-cycle **region gating** (see
[Duty-cycle region gating](cli_commands.md#duty-cycle-region-gating) and
`get dc.gate.status` in the CLI docs).
Unlike the drop counters this is instantaneous state, not a cumulative counter,
so it is read directly each sample:

```json
"region_gate": {
  "enabled": true,
  "duty": 74,
  "level": 2,
  "max_level": 4,
  "threshold": 70,
  "hysteresis": 10
}
```

| Field | Meaning |
| --- | --- |
| `enabled` | Whether the feature is switched on (`set dc.gate 1`). |
| `duty` | Live TX duty cycle, 0–100 % of the permitted airtime budget. |
| `level` | Outer region layers currently gated: `0` = none, `1` = wildcard `*`, higher = broader named regions inward. Always protects the innermost cluster and the home region. |
| `max_level` | Highest gate level this repeater's region hierarchy allows (`0` when it has no named regions and thus never gates). |
| `threshold` | Config: start gating when `duty` exceeds this. |
| `hysteresis` | Config: recover (re-open regions) once `duty` falls below `threshold − hysteresis`. |

Plotting `duty` and `level` across the mesh shows, live, which repeaters are
shedding inter-region traffic and how hard — the intended congestion signal.
`enabled: false` means the repeater is not gating; `duty` is still reported and
is useful on its own.

### battery_gate

The current state of the [battery gate](cli_commands.md#battery-gate-repeater-only)
(`get bat.gate.status` in the CLI). Always present; read `enabled` first.

```json
"battery_gate": {
  "enabled": true,
  "state": "suspended",
  "mv": 3381,
  "cut_mv": 3400,
  "resume_mv": 3600,
  "secs_in_state": 1260,
  "suspends": 1,
  "held": 412
}
```

| Field | Meaning |
| --- | --- |
| `enabled` | Whether the gate is switched on (`set bat.gate on`). |
| `state` | `forwarding` or `suspended` (not relaying other nodes' traffic). |
| `mv` | Last battery reading the gate used; `null` when the board has no battery reading (it then never suspends) or the gate has not read it yet. |
| `cut_mv` / `resume_mv` | Config: suspend below `cut_mv`, resume at or above `resume_mv`. |
| `secs_in_state` | Seconds since the last change of `state` (or since the gate was switched on). |
| `suspends` | Times relaying was suspended. Cumulative; reset by `clear stats` and on reboot. |
| `held` | Packets not relayed while suspended. Cumulative, saturating; reset by `clear stats` and on reboot. |

### loop, whitelist, unscoped, multipart, advert.time, flow, path_first, forged, air_gate, keys

State and drops of the rules added after the first release of the topic. Every
block is always present (read `enabled` first; `unscoped` has none and its lists
are empty until a limit is set) except `keys`, which is left out while no key rule
is set, and each rule's drop total is in `totals` next to the older rules. Settings are in these blocks too, not in the `config` topic.

```json
"totals": { "loop": 30, "whitelist": 44, "unscoped": 9, "multipart": 0, "advert_time": 15, "flow": 307,
            "key": 12, "sweep": 3, "dead": 41, "forged": 17, "forged_dm": 230, "air_gate": 8 },
"loop": { "enabled": true, "types": { "02": 20, "05": 10 } },
"whitelist": { "enabled": true, "channels": 3,
               "limit": { "per_day": 20, "hour": 0, "passed": 61, "over": 44, "checks": 2, "blocked": 1 } },
"unscoped": { "hops_max": { "04": 2, "05": 0 }, "drops": { "04": 9 } },
"multipart": { "enabled": false },
"advert": { "window_h": 48, "cache": 87, "cache_size": 256,
            "time": { "enabled": true, "skew_mins": 60, "replay": 11, "future": 4 } },
"flow": { "enabled": true, "direct": false, "acl_mult": 4,
          "classes": { "req": { "burst": 3, "secs": 60, "drops": 100 },
                       "conv": { "burst": 6, "secs": 20, "drops": 200 },
                       "group": { "burst": 10, "secs": 12, "drops": 0 },
                       "anon": { "burst": 4, "secs": 150, "drops": 7 } },
          "direct_drops": 25, "evicted": 2,
          "table": { "tracked": 18, "slots": 32, "machine": 5 },
          "sweep": { "targets": 3, "mins": 60, "drops": 3, "tracked": 2 },
          "dead": { "requests": 5, "mins": 10, "drops": 41, "revived": 2, "tracked": 9, "held": 1 } },
"path_first": { "hops": 1, "later": 6 },
"forged": { "listed": 52, "run": 3, "dm": true },
"air_gate": { "enabled": true, "limit": 10, "over": 1 },
"keys": [ { "prefix": "A1B2C3D4", "secs": 0, "drops": 9 },
          { "prefix": "0102030405060708", "secs": 30, "drops": 3 } ]
```

| Field | Meaning |
| --- | --- |
| `totals.loop` / `loop.types` | Floods dropped by the [loop check](#loop-check), in total and by payload type (two-digit key, non-zero types only). |
| `loop.enabled` | `filter loop on`. |
| `totals.whitelist` | Group texts and group data dropped because their channel is not on the [whitelist](#channel-whitelist). |
| `whitelist.enabled` / `channels` | `filter whitelist on`, and the entries on the list. `enabled` with `channels` `0` is inactive: nothing is dropped. |
| `totals.unscoped` / `unscoped.drops` | Un-scoped floods dropped by [`filter hops unscoped`](#un-scoped-hop-limits), in total and by payload type (non-zero types only). |
| `unscoped.hops_max` | The limit per payload type, only for the types that have one. `0` is a limit (drop every un-scoped flood of that type), not "off". |
| `totals.multipart` / `multipart.enabled` | Drops by the [multipart check](#multipart-check), and whether it is on. |
| `totals.advert_time` | `advert.time.replay` + `advert.time.future`, saturating. Separate from `totals.advert` (the per-origin window). |
| `advert.time.enabled` / `skew_mins` | `filter advert time on`, and how many minutes ahead of the repeater's clock an advert may be. |
| `advert.time.replay` / `future` | Adverts not newer than the last relayed one of that origin, and adverts stamped too far ahead. |
| `totals.flow` | Packets dropped by the [per-flow limits](#per-flow-limits), the sum of the four `flow.classes[*].drops`. |
| `flow.enabled` / `direct` / `acl_mult` | `filter flow on`, whether direct-routed packets are limited too, and the bucket multiplier for access-list flows. |
| `flow.classes.<req\|conv\|group\|anon>` | Per flow class: `burst` (packets back to back, `0` = class not limited), `secs` (to refill an empty bucket) and `drops`. |
| `flow.direct_drops` | Of the class drops, those on direct-routed packets (only non-zero with `direct` on). |
| `flow.table` | `tracked`: flows in the table that still hold state; `slots`: the table size; `machine`: tracked flows judged machine-made. `tracked` close to `slots` means busy flows can push each other out. |
| `flow.evicted` | Live flows pushed out of a full table. |
| `totals.sweep` / `flow.sweep` | Logins dropped by the [login sweep](#login-sweep). `targets` is the budget per key (`0` = off), `mins` the window, `tracked` the login keys inside a live window. |
| `totals.dead` / `flow.dead` | Requests dropped by the [dead-target hold](#dead-targets). `requests` is the unanswered count that starts a hold (`0` = off), `mins` the hold period, `revived` the held flows a reply brought back, `tracked` the flows watched and `held` those held now. |
| `whitelist.limit` | The [daily limit for unlisted channels](#daily-limit-for-unlisted-channels): `per_day` group packets per hash byte (`0` = off), `hour` of the UTC check, `passed` relayed within the budget, `over` dropped as over budget or blocked, `checks` daily checks since boot, `blocked` hash bytes blocked now. The `over` packets are also in `totals.whitelist`. |
| `path_first` | `filter path first`: `hops` is how many hops from the origin a blocked prefix counts on (`0` = any hop), `later` the packets relayed because the prefix only sits further on. Drops stay in `totals.path`. |
| `totals.forged` / `forged` | Channel floods dropped because they start with [made-up hops](#made-up-hops); direct messages are not in this count. `listed` is the number of hashes on the list (`0` = inactive), `run` how many hops from the start must all be listed. The hashes themselves are not published. |
| `totals.forged_dm` / `forged.dm` | Direct messages dropped by the same rule, and whether [`filter forged dm`](#direct-messages) is on. Both are always present; a firmware without them does not have the option. |
| `totals.air_gate` / `air_gate` | Channel traffic and adverts dropped by the [airtime gate](#airtime-per-neighbour). `limit` is in percent of an hour, `null` when the frequency has no legal limit and none is set (nothing is dropped then); `over` is the number of neighbours at the limit now, counted with the gate off too. |
| `totals.key` / `keys[]` | Packets dropped by the [full-key rules](#full-key-rules), in total and per rule in slot order: `prefix` (upper-case hex, 8 to 16 digits), `secs` (`0` = block, else one packet per `secs`) and `drops`. `keys` is omitted when no rule is set. |

The message is at most about 10.2 KB with every counter at its maximum and every
list full (the bridge buffer is 12 KB; a test asserts a 1 KB margin), so it is
always sent whole.

### clock_mesh, radio2, fleet

State of [mesh clock sync](cli_commands.md) (`clock mesh`), the second LoRa
preset (`radio2 status` / `radio2 stats`) and [fleet jobs](fleet_reference.md)
(`fleet stats`). Always present; read `enabled` first.

```json
"clock_mesh": { "enabled": true, "state": "standby", "source": "NTP", "sources": 0, "quorum": 5,
                "syncs": 0, "last_sync": null, "last_step_s": 0, "refused": 0, "rejected": 2 },
"radio2": { "enabled": true, "state": "home", "queue": 1, "queue_size": 8,
            "rx": [1520, 37], "tx": [880, 12], "air_s": [410, 9], "cross_in": 30, "cross_out": 11,
            "windows": { "run": 140, "skipped": 3, "cut": 0 },
            "drops": { "full": 0, "expired": 1, "listen": 0, "pool": 0 } },
"fleet": { "enabled": true, "busy": false, "rx": 6, "run": 4, "failed": 0, "bad": 0, "untargeted": 1,
           "dup": 1, "stale": 0, "bad_sig": 0, "denied": 0, "expired": 0, "rate_limited": 0,
           "busy_refused": 0, "acks": 4, "ack_suppressed": 0 }
```

| Field | Meaning |
| --- | --- |
| `clock_mesh.state` | `off`, `waiting` (collecting adverts for the first sync), `synced` (the mesh set the clock) or `standby` (someone else owns the clock). |
| `clock_mesh.source` | In `standby` only: `clock already set`, `set by admin`, `GPS`, `NTP` (an NTP server answered; on observers this is the usual state) or `set elsewhere`. |
| `clock_mesh.sources` / `quorum` | Distinct origins in the current batch, and how many must agree. |
| `clock_mesh.syncs` / `last_sync` / `last_step_s` | Times the mesh set the clock, the RTC time right after the last one (`null` = never) and the step it made in seconds. |
| `clock_mesh.refused` / `rejected` | Re-syncs refused as too large a step; samples ignored as implausible. |
| `radio2.state` | `off`, `home`, `waiting` (for home to go quiet before a window) or `alt` (on the second preset). |
| `radio2.queue` / `queue_size` | Packets waiting for the alt preset, and the queue capacity. |
| `radio2.rx` / `tx` / `air_s` | Per preset, `[home, alt]`: packets received and sent, and TX airtime in seconds. |
| `radio2.cross_in` / `cross_out` | Packets carried alt → home and home → alt. |
| `radio2.windows` / `drops` | Alt windows run, skipped and cut short; packets for alt dropped because the queue was full, they expired, alt is listen-only, or the packet pool was empty. |
| `fleet.enabled` / `busy` | Fleet jobs switched on (with a channel set); a job running or scheduled. |
| `fleet.*` counters | Same as `fleet stats`: jobs received, run, failed; refused as malformed, not for this node, duplicate, stale, bad signature, denied, expired, rate-limited (`rate_limited` = verify + exec limits), or busy (`busy_refused`); acks sent and suppressed (duty-cycle or battery gate). |

All counters are cumulative and reset by `clear stats` and on reboot.

The `config` topic carries the matching settings: `radio.rxps`,
`power.cpu_freq` (configured, `0` = build default) and `power.cpu_mhz` (the
clock now), `clock_mesh` (`enabled`, `quorum`, `window`, `timeout`), `radio2`
(`enabled`, `freq`, `bw`, `sf`, `cr`, `period_s`, `window_ms`, `wait_ms`,
`ttl_s`, `tx`, `cross`, `dir`) and `fleet.enabled`. Fleet keys and the fleet
channel secret are never published.

## Interval

```text
set mqtt.filter.interval <seconds>
```

Publishes every `<seconds>` (clamped to the 60–600 s band); `0` disables the
topic. Default **60 s**. Read it with `get mqtt.filter.interval`. The value is
stored in `/mqtt.json`.

---

# Publishing statistics over SNMP (observer builds)

Observer builds with SNMP on (`set snmp on`, UDP 161, read-only SNMPv2c) expose the
filter counters of a repeater under `.1.3.6.1.4.1.99999.7.x.0`. The group is
registered on repeaters only. Numbers are never reused: new values are appended.
Counter32 values saturate at 4294967295 and reset on `clear stats` and on reboot,
like the CLI counters. Integer 0/1 values are flags. Values are refreshed every 2 s.

| OID (`.7.x.0`) | Type | Value |
| --- | --- | --- |
| `.1` | Integer | filter on (0/1) |
| `.2` | Integer | dry-run on (0/1) |
| `.3` / `.4` | Counter32 | hop-limit drops / rate-limit drops, all payload types |
| `.5` / `.6` / `.7` | Counter32 | channel / hash / malformed drops |
| `.8` / `.9` | Counter32 | advert window / blocked path drops |
| `.10` / `.11` / `.12` | Counter32 | sender rule / text rule / message age drops |
| `.13` | Counter32 | estimated TX airtime saved (ms) |
| `.14` | Integer | loop check on |
| `.15` | Counter32 | loop check drops |
| `.16` | Integer | channel whitelist on |
| `.17` | Integer | channels on the whitelist |
| `.18` | Counter32 | whitelist drops |
| `.19` | Counter32 | un-scoped hop limit drops, all payload types |
| `.20` | Integer | multipart check on |
| `.21` | Counter32 | multipart check drops |
| `.22` | Integer | advert timestamp check on |
| `.23` | Integer | advert skew allowed (minutes) |
| `.24` / `.25` | Counter32 | advert replay drops / advert future drops |
| `.26` | Integer | per-flow limiter on |
| `.27` | Integer | limiter also covers direct packets |
| `.28` | Integer | access-list multiplier |
| `.29` / `.30` / `.31` / `.32` | Counter32 | flow drops: req / conv / group / anon |
| `.33` | Counter32 | flow drops on direct packets |
| `.34` | Integer | flows tracked now |
| `.35` | Integer | flow table size |
| `.36` | Integer | tracked flows judged machine-made |
| `.37` | Counter32 | flows evicted from a full table |
| `.38` | Integer | whitelist daily limit per hash byte (`0` = off) |
| `.39` | Integer | whitelist limit check hour (UTC) |
| `.40` / `.41` | Counter32 | unlisted-channel packets relayed within the limit / dropped over it |
| `.42` | Integer | hash bytes blocked by the limit now |
| `.43` | Integer | `filter path first` hops (`0` = any hop) |
| `.44` | Counter32 | packets relayed because a blocked prefix only sits further on |
| `.45` | Integer | full-key rules set |
| `.46` | Counter32 | full-key rule drops |
| `.47` | Integer | login sweep targets per key (`0` = off) |
| `.48` | Integer | login sweep window (minutes) |
| `.49` | Counter32 | login sweep drops |
| `.50` | Integer | login keys tracked now |
| `.51` | Integer | dead-target requests before a hold (`0` = off) |
| `.52` | Integer | dead-target hold period (minutes) |
| `.53` / `.54` | Counter32 | dead-target drops / held flows a reply revived |
| `.55` / `.56` | Integer | dead-target flows tracked now / held now |
| `.57` | Integer | hashes on the made-up hops list (`0` = inactive) |
| `.58` | Integer | hops from the start that must all be listed |
| `.59` | Counter32 | made-up hops drops, channel floods only |
| `.60` | Integer | airtime gate on |
| `.61` | Integer | airtime limit in tenths of a percent of an hour (`100` = 10%, `0` = no limit) |
| `.62` | Counter32 | airtime gate drops |
| `.63` | Integer | neighbours at the airtime limit now |
| `.64` | Integer | made-up hops rule also drops direct messages (`filter forged dm`) |
| `.65` | Counter32 | made-up hops drops, direct messages only |
| `.66` | Integer | sender rules in use |
| `.67` | Integer | text rules in use |
| `.68` | Counter32 | messages for which not every sender and text pattern could be tried |

The battery gate has its own group, `.11.x.0` (see
[Battery gate](cli_commands.md#battery-gate-repeater-only)).

---

# Persistent Configuration

Filter settings are stored in:

```text
/filter_prefs
```

The following settings persist across reboots:

* Filter enabled/disabled
* Hop limits
* Rate limits
* Blocked channels
* Channel whitelist (on/off and its entries), its daily limit and check hour
* Minimum hash size
* Malformed message filtering
* Dry-run
* Advert window (hours)
* Blocked path prefixes and `filter path first`
* The list of made-up hops, its run and `filter forged dm`
* The airtime gate and its limit
* Sender rules, text rules, allow exceptions and the watch list (including private channel keys)
* Minimum SNR
* Message age limit
* Loop check
* Per-flow limits (on/off, class buckets, direct, ACL multiplier)

Files written by older firmware are shorter; the settings they do not contain
load at their defaults.

Up to 8 sender rules of at most 15 characters, and up to 8 text rules of at most 23,
are in `/filter_prefs`. A longer list, or one with a longer pattern, gets a file of
its own: `/filter_senders` or `/filter_texts`. Such a file is written next to the old
one, checked, and only then takes its place, so a power cut while saving costs at most
the last change. Adding a rule writes that one list and nothing else. With the storage
full, `add` replies `> Filter: error rules not saved, storage full` and the rule is not
added.

* **After an update** the rules you had are there, unchanged.
* **Back to older firmware:** it reads the first 8 rules that are short enough for it.
  A longer pattern is left out and never cut short, because half a pattern would block
  far more messages. The long lists stay in their files. Update again and they are
  back, together with what you changed in the meantime.
* **A damaged file** is not used. The radio then has the same first 8 short rules.
 The advert origin cache, the flow table and the
whitelist limit's counts and blocks are not persisted.

---

# Recommended Configuration

In any case, if you want to block the spammer (July 2026), make sure to use the following, which is included in the busy repeater example, but not in the typical repeater.

```text
filter rate 02 5 60
```

## Typical Public Repeater

```text
filter on
filter hash 1
filter malformed on
filter rate 05 20 60
filter rate 02 20 60
filter hops 05 32
```

## Busy or Abused Repeater

```text
filter on
filter hash 2
filter malformed on
filter rate 05 10 60
filter rate 02 5 60
filter rate 04 5 60
filter advert 24
filter hops 05 16
filter hops 02 16
filter hops 04 8
```

Take into account that `filter hash 2` will block (not forward) all "legacy" packets that are not using multibyte paths.

## Blocking a Noisy Channel

```text
filter channel add <channel_name>
```

Monitor the output of:

```text
filter
filter stats channel
```

to understand the effect. `filter stats channel` reports the drops per blocked
channel, so you can tell which entry is doing the work. Take into account that this will prevent your repeater from forwarding the packet to other repeaters and companions, but it will still receive them.

---

## Slowing One Sender Down Instead of Muting Them

```text
filter watch add #test
filter sender add Bob 60
filter stats sender          # Bob: <drops> (pass <passes>)
```

Bob still gets one message a minute through this repeater. Like every sender
rule this matches the *name in the message*, not a verified identity: a
renamed sender evades it.

## Isolating One Upstream Repeater

```text
filter path add <hex prefix>
```

Monitor `filter stats path` to confirm the entry is doing the work, and
remember that a short prefix also catches every other repeater whose ID starts
the same way. When the problem is a whole area that *injects* junk, and its
repeaters also relay good traffic from elsewhere, list them and add
`filter path first 1` (or 2) so only what entered the mesh there is dropped.

## Sizing a Setting Before Enforcing It

```text
filter dryrun on
... apply the settings you are considering ...
filter stats air
filter dryrun off
```

Nothing is dropped while dry-run is on; the counters show what *would* be.

---

# Important Notes

* Filtering is disabled by default. You have to enable it.
* In dry-run every drop is counted but nothing is dropped; the status line ends in `(dry-run)`.
* Only forwarded packets are filtered.
* Direct-routed packets bypass the filter, except the per-flow limits with `filter flow direct on`.
* Channel blocking only affects `GRP_TXT` packets.
* Malformed message validation only applies to `GRP_TXT` packets.
* Rate limits are applied per packet type, not per sender. The advert window (per origin) and the per-flow limits (per conversation) are the exceptions.
* Path prefixes are matched against one path entry at a time; a prefix longer than a 2- or 3-byte hash matches an entry equal to its first bytes, and is never cut down to a 1-byte entry.
* The made-up hops rule only drops channel floods (`GRP_TXT`, `GRP_DATA`) and, with `filter forged dm on`, flooded direct messages (`TXT_MSG`), and only compares hops with list entries of the same width.
* The airtime gate only drops channel traffic and adverts, and only knows the neighbour a packet was heard from, not who wrote it.
* Sender and text rules read only Public and watched channels (`#name` or private), only plain group texts, and match names as text, not verified identities.
* The minimum SNR applies to every relayed flood; direct-routed and priority packets bypass it.
* The loop check only reads paths with 2- or 3-byte hashes; floods with 1-byte hashes are never dropped by it.
* The message age limit reads the same channels and trusts the repeater's clock; it is inactive while that clock is not set.
* Statistics live in RAM only. They are cleared on reboot and by `clear stats`, and they are never written to `/filter_prefs`.
* Counters saturate at their maximum rather than wrapping around to zero.
* A reply that does not fit the 160-byte CLI buffer ends in `..`.
* `filter <setting>` shows and changes a setting; `filter stats <topic>` reports what it dropped.

---

# Error Replies

| Reply | Cause |
| ----- | ----- |
| `> Filter: command error` | Unrecognised subcommand |
| `> Filter: error forged hash is 4 or 6 hex digits, comma separated` | A bad hash in `filter forged add` or `remove`; nothing was changed |
| `> Filter: error forged list is full (<n>/128), nothing added` | The hashes do not all fit |
| `> Filter: error air limit is auto or 1-100` | `filter air limit` outside `1`-`100`, or not a number |
| `> Filter: air gate on, but this frequency has no limit: ...` | The gate is on, but `auto` knows no legal limit here: it drops nothing until you set one |
| `> Filter: error forged run is 2-8` | `filter forged run` outside `2`-`8`, or not a number |
| `> Filter: error <type> range is 0-11` | Packet type outside `00`–`11`, or not a number |
| `> Filter: error <max_hops> range is 0-64` | Hop limit outside `0`–`64`, or not a number |
| `> Filter: error <limit> and <soft> range is 0-65535` | Rate limit or soft cutoff out of range, or not a number |
| `> Filter: error <secs> must not be negative` | Negative rate window |
| `> Filter: error hash bytes range is 1-3` | Minimum path hash size outside `1`–`3`, or not a number |
| `> Filter: error <hours> range is 0-720` | Advert window outside `0`–`720`, or not a number or `off` |
| `> Filter: error <minutes> range is 1-10080, or off` | Message age limit out of range or not a number |
| `> Filter: error path prefix is 2-8 hex digits` | Path prefix empty, odd-length, longer than 4 bytes, or not hex |
| `> Filter: error <secs> range is 0-65535, <prob> range is 1-100` | Sender/text rule argument out of range or not a number |
| `> Filter: error <pattern> max 48 chars` / `max 64 chars` | Sender name or text pattern too long (15 and 23 on STM32 boards) |
| `> Filter: error rules not saved, storage full` | No room on flash for the list of sender or text rules; an added rule is taken back |
| `> Filter: error bad <pattern> syntax` | Unclosed `[` or `{`, a bad count or an empty alternative |
| `> Filter: error <sender> max 15 chars` | Allow exception sender pattern too long |
| `> Filter: error <hex key> is 32 or 64 hex digits` | Private channel key of the wrong length or not hex |
| `> Filter: error <dB> range is -30 to 20, or off` | Minimum SNR out of range or not a number |
| `> Filter: error <burst> range is 0-255 (0 = off)` | Flow class burst out of range or not a number |
| `> Filter: error <secs> range is 1-3600` | Flow class period out of range or not a number |
| `> Filter: error <acl> range is 1-16` | Flow ACL multiplier out of range or not a number |
| `> Filter: syntax error 'filter flow <class> <burst> <secs>'` | A flow class without both numbers |
| `> Filter: syntax error 'filter flow direct <on \| off>'` | Wrong argument |
| `> Filter: syntax error 'filter malformed <on \| off>'` | Wrong argument |
| `> Filter: syntax error 'filter dryrun <on \| off>'` | Wrong argument |
| `> Filter: syntax error 'filter loop <on \| off>'` | Wrong argument |
| `> Filter: syntax error 'filter hops <type> <max_hops>'` | Wrong number of arguments |
| `> Filter: syntax error 'filter rate <type> <limit> <secs> [soft]'` | Wrong number of arguments, or a window that is not a number |
| `> Filter: error whitelist is #name, Public or a hash byte` | `filter whitelist add` with a name that is not a `#name`, `Public` or two hex digits with an optional `0x` (also `add hash` without a name) |
| `> Filter: error channel is #name or Public` | `filter channel add` with a name that does not start with `#` and is not `Public` (also `filter channel add hash` without a name) |
| `> Filter: error watch is #name, or <name> <hex key>` | `filter watch add` without a key and with a name that does not start with `#` |
| `> Filter: syntax error 'filter channel [list \| add [hash] \| remove] <#name \| Public>'` | Wrong number of arguments |
| `Failed` | `filter channel add` with the list full or a name over 31 characters, or `remove` with no such channel; `filter path add` with the list full or the prefix already blocked, or `remove` with no such prefix; the same for `filter sender`, `filter text`, `filter watch`, `filter allow` and `filter whitelist` (`watch add Public` also fails: it is always watched; `allow add` fails for a channel that is not Public, watched or a `#name`, and `allow remove` needs the channel the exception was added with) |

An unknown `filter stats` topic is not an error: it returns the list of topics.
