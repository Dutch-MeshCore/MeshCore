# filter forged: drop floods that start with made-up hops (design note)

Status: approved 2026-12-25. Branch `enhancement/dmc-dev-filter-forged`. Repeater only.

## Why

Most spam on the Dutch channels comes from one generator. Name, text, channel
and entry repeater keep changing, so sender and text rules catch little of it.
What does not change: it puts 3 to 6 made-up hops at the front of the path, drawn
from one fixed list of 54 real 2-byte repeater hashes. One such hop says nothing;
three in a row do.

Measured on the EU analyzer over 30 days (2026-12-25, group texts it could read):

| | Messages |
|---|---|
| First 3 hops all on the 54-hash list | 45,792 |
| Of those, look genuine | about 22 |
| Still caught without `6ed2` and `9df4` | 40,790 (89%) |
| Genuine ones still caught without those two | 1 |
| First 4 hops on the list instead of 3 (last 7 days) | 68% of the 3-hop hits |

The genuine ones come from two operators whose 2-byte routes really start at
listed repeaters (`9df4,66c2,7167`, `6ed2,f1e4,5531`).

## Rule

A flooded GRP_TXT or GRP_DATA is not relayed when its path has at least `run`
hops (default 3) and the first `run` are all on the operator's list, in any order.

- **Channel traffic only.** In 36 sampled hours the same test also hit 12
  requests, direct messages and traces, some on what look like real routes.
- **Equal width only.** A 2-byte hop is compared with 2-byte entries, a 3-byte hop
  with 3-byte entries. Cutting a 3-byte hop down to 2 caught a genuine news bot.
  Paths with 1-byte hops are never matched.
- **No key needed.** The path is in the clear, so it works on any channel. It runs
  after the path block list and before the channel lists, rate limit and decryption.
- Follows `filter on|off` and `filter dryrun`.

- **Direct messages, optional** (added 2026-12-29, `filter forged dm on|off`, off by
  default). The generator floods direct messages too, and nothing in them can be
  read. With the recommended 52 hashes it catches 88 to 89% of four floods in
  December, and 176 of 67,274 ordinary ones (0.26%). Requests stay out: real ones
  match now and then, on nearly every day. The switch is one byte at the end of
  `/filter_prefs`, aligned past the padding that ended the file before it.

## Commands

`filter forged list [from] | add <hash,...> | remove <hash,...> | clear | run <2-8>`
and `filter stats forged`. `add` and `remove` are all or nothing: one bad hash, or
too many for the list, changes nothing. An empty list (the default) is inactive.

## Storage

128 entries of 3 bytes, two counts and `run`: 387 bytes, appended to
`/filter_prefs`. 2-byte entries come first, so no width per entry is stored.
STM32 repeaters leave the rule out (`DMC_NO_FILTER_FORGED`) but keep its bytes.

## Approaches considered

- **Extend `filter path`.** It drops on *any* listed hop, holds 16 entries and
  matches across widths: the opposite of what this needs.
- **Wait for the shared blocklist (issue 118).** Not built yet. That list can fill
  this rule later.
- **Chosen: a rule of its own with a list in the prefs.** The list is not compiled
  in: when the generator changes its list, operators change theirs without a reflash.

## Limits

It only helps where repeaters run it, and until the generator picks other hashes.

## Not in this change

Propagation to packetlog, observer and poll; MQTT/SNMP counters; Toolbox UI.
