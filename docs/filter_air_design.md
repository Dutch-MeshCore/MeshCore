# filter air: airtime per neighbour, with an optional gate (design note)

Status: approved 2026-12-25. Branch `enhancement/dmc-dev-filter-air`. Repeater only.

## Why

One neighbour that transmits far too much costs every repeater that relays it
airtime of its own. Nothing showed who that neighbour is, and the existing limits
count packets per type, not airtime per neighbour.

## Rule

- **Meter, always on.** Each flood received is credited to the last hop in its
  path, over a rolling hour (12 bins of 5 minutes). Counted at reception, so
  duplicates and packets the filter drops count too.
- **Gate, off by default.** At the limit, GRP_TXT, GRP_DATA and ADVERT floods from
  that neighbour are dropped, all of them at once, until it is back under.
- **Limit** `auto` is the legal duty cycle from `DutyCycleLimits`; or 1-100%.
- Direct messages, logins, direct-routed packets and whitelisted channels pass.
- Neighbours are keyed on 2 bytes, since the origin of a packet picks the hop
  width. 1-byte hops are not metered.
- A channel flood whose hops are all on the `filter forged` list is not metered:
  it was heard from the spammer, and its last hop is somebody else's.
- Follows `filter on|off` and `filter dryrun`.

## Storage

32 neighbours of 26 bytes in RAM, not persisted. A full table gives up its
quietest entry. Two bytes in `/filter_prefs`: gate and limit. STM32 repeaters
leave it out (`DMC_NO_FILTER_AIR`) but keep the bytes.

## Approaches considered

- **Extend `dc.gate`.** It measures our own transmissions over 60 seconds and
  closes whole regions; it cannot single out a neighbour.
- **Drop a growing share above the limit.** Softer, but the operator asked for a
  plain cut-off at the limit.
- **Learn what is normal per neighbour.** A spammer that builds up slowly would
  teach it that spam is normal.
- **Chosen: a fixed limit over measured airtime**, as an option.

## Limits

A hop can be made up, so a neighbour can be framed by someone in direct range. A
gated packet is marked as seen, so a copy through another neighbour is not relayed
either. It saves our airtime and that of the nodes behind us, not the neighbour's.

## Not in this change

Propagation to packetlog, observer and poll; MQTT/SNMP counters; Toolbox UI.
