# Custom CLI

These are the commands DMC adds on top of upstream MeshCore. For the full CLI reference see
[`docs/cli_commands.md`](https://github.com/Dutch-MeshCore/MeshCore/blob/dmc-dev/docs/cli_commands.md)
and
[`docs/packet_filter_reference.md`](https://github.com/Dutch-MeshCore/MeshCore/blob/dmc-dev/docs/packet_filter_reference.md).

This page describes the stable version, unless it says **dev**. Those two documents describe the
latest dev build: if a command gives an error, check with `ver` which version you run.

## Packet filter

`filter ...` (repeater only). **Off** by default. Direct-routed packets and ACL-contact
packets bypass it. State is persisted to `/filter_prefs`.

- `filter`: status and per-reason totals
- `filter help`
- `filter on` / `filter off`
- `filter reset`
- `filter dryrun on|off` (count drops but keep forwarding; the status line ends in `(dry-run)`)
- `filter types`
- `filter count`
- `filter hops <type> <max_hops>` (type `00`-`11`, hops `0`-`64`)
- `filter rate <type> <limit> <seconds> [soft]` (`soft` = probabilistic soft cutoff, must be
  less than `limit`; `0` = hard cutoff)
- `filter channel list|add|remove <#name|Public>` (up to 16, GRP_TXT only; `add` checks the key via the MAC)
- `filter channel add hash <#name|Public>` (hash byte only, also blocks other channels sharing that byte)
- `filter hash <min_bytes>` (1-3, minimum path-hash size)
- `filter malformed on|off` (UTF-8 / structure validation of public GRP_TXT)
- `filter advert <hours>` (0-720; each node's advert forwarded at most once per window,
  `0` = off) / `filter advert clear`
- `filter path list|add|remove <hex>` (up to 8 prefixes of 2-8 hex digits; drops everything
  that came through a repeater whose ID starts with it)
- `filter sender add <name> [secs] [prob]` / `remove` / `list` (up to 8; exact name, `Bot*` = prefix;
  `secs` 0 = block, else pass one message per `secs`; `prob` 1-100 = share of matches the rule decides)
- `filter text add <pattern> [secs] [prob]` / `remove` / `list` (up to 8; substring, `^` = start of message, `\s` = space)
- Sender and text patterns also take `[a-z]` sets, `{n,m}` counts, `.{n,m}`, `a|b` alternatives, a closing `$`,
  `\s` for whitespace (e.g. `.{0,64}\s` = name ends in a space) and `\` escapes; a pattern without `[ { | \ $` matches as before
- `filter watch add|remove|list <#name>` (up to 4 channels the rules may read, besides Public)
- `filter watch add <name> <hex key>` (private channel by its 32/64 hex digit key; the key is never shown again)
- `filter allow add|remove <sender> [channel]` / `list` (up to 8; sender skips the sender/text rules on
  that channel, or on every channel when none is given)
- `filter snr <dB>|off` (-30 to 20; do not relay floods heard below this SNR)
- `filter age <minutes>|off` (1-10080; drop group texts on Public and watched channels older than
  this, or as far in the future, by the repeater's clock; inactive while the clock is not set)
- `filter stats <topic>` where topic = `hops|rate|hash|channel|malformed|top|advert|path|air|sender|text|allow|age|snr`
  (`air` = estimated airtime saved)
- **dev**: `filter whitelist`, `filter key`, `filter forged` (also `dm`), `filter air`, `filter flow`, `filter loop`,
  `filter multipart`, `filter hops unscoped`, `filter advert time`, `filter path first`, `filter rules` and
  `filter help <group>`. Also: 16 path prefixes, and up to 64 sender and 64 text rules of 48 and 64
  characters (stable: 8 of each, 15 and 23 characters)

### Packet types

| ID | Type | ID | Type |
| --- | --- | --- | --- |
| `00` | REQ | `06` | GRP_DATA |
| `01` | RESPONSE | `07` | ANON_REQ |
| `02` | TXT_MSG | `08` | PATH |
| `03` | ACK | `09` | TRACE |
| `04` | ADVERT | `10` | MULTIPART |
| `05` | GRP_TXT | `11` | CONTROL |

## Companion filter

`filter ...` on the **companion** firmware: hides junk and unwanted channel messages from the
app. Sent from the app's command console, USB serial or remote CLI. **Off** by default; direct
messages are never filtered. Saved to `/cfilter.json`. See
[`docs/companion_filter_reference.md`](https://github.com/Dutch-MeshCore/MeshCore/blob/dmc-dev/docs/companion_filter_reference.md).

- `filter`: status and per-reason totals
- `filter help` / `filter on` / `filter off` / `filter reset`
- `filter malformed on|off` (bad timestamp, empty text or invalid UTF-8, on every channel you hold)
- `filter age <minutes>|off` (1-10080; group text older than this, or as far in the future)
- `filter path list|add|remove <hex>` (up to 8; adverts and group traffic relayed by that repeater)
- `filter sender add <name> [secs] [prob]` / `remove` / `list` (up to 8; `Bot*` = prefix)
- `filter text add <pattern> [secs] [prob]` / `remove` / `list` (up to 8; `^` = start of message, `\s` = space)
- `filter stats malformed|age|path|sender|text`
- **dev**: `filter dryrun`, `filter allow`, `filter key`, `filter forged`, `filter echo`, `filter path first` and
  `filter rules`

With repeat enabled, malformed/age/path messages are not repeated either; sender/text rules only
hide a message from you and it is still repeated for others.

## Companion SNMP, OTA and MAC

On **companion** builds that can join Wi-Fi (ESP32 `*_companion_radio_wifi`, and the ESP32
`*_companion_radio_ble` boards with Wi-Fi). Saved to `/cnet.json`. See
[`docs/companion_snmp_ota_reference.md`](https://github.com/Dutch-MeshCore/MeshCore/blob/dmc-dev/docs/companion_snmp_ota_reference.md).

- `get snmp` / `set snmp on|off` (**off** by default; UDP 161, read-only, observer OID layout)
- `get snmp.status` / `get snmp.community` / `set snmp.community <text>` (default `public`)
- `ota check` / `ota update` / `ota status` (DutchMeshCore OTA server, HTTPS)
- `ota branch` / `ota branch stable|dev|default`
- `get mac` / `get wifi.mac` / `get ble.mac` (every ESP32 build)

No OTA on 4 MB flash boards (ThinkNode M2/M5, Xiao C3, LilyGo T-LoRa V2.1). A new partition table, or a board without a second app slot, still needs a USB flash.

## Duty-cycle region gating

`dc.gate.*`. **Off** by default. Sheds inter-region flood traffic when the repeater is
transmitting a large share of the time. Transient: never written to the region config. Runs
before the packet filter, so these drops do not appear in `filter stats`.

- `set dc.gate <on|off>` / `get dc.gate` (`1`/`0` work too)
- `set dc.gate.thresh <1-100>` / `get dc.gate.thresh` (default 5)
- `set dc.gate.hyst <0-50>` / `get dc.gate.hyst` (default 2, keep it below the threshold)
- `get dc.gate.status` (e.g. `duty 41%, gate level 2/4`)

The threshold, hysteresis and `duty` are the **true TX duty cycle**: the share of
wall-clock time the repeater spent transmitting over the last 60 seconds. That is not the
duty-cycle limit (`set dutycycle`): the limit applies per hour, from an airtime reserve the
repeater may spend in bursts. The default `5` is half of what `dutycycle 10` (360 seconds
per hour) allows: inter-region floods are shed once the repeater transmits more than about
3 seconds per minute, long before the reserve runs low. Busy hubs may want up to `10`; on
a 1% sub-band use `1`-`2`.

Earlier DMC builds measured a percentage of the duty-cycle budget (default 70). That value
is not carried over by the update; the threshold then starts at 5. Nodes that stored the previous default 35 keep it
until you run `set dc.gate.thresh 5` and `set dc.gate.hyst 2`.

**Coming from a build before 19 October 2026? Run `set dc.gate.hyst 2`**, also if you only turn
`dc.gate` on later. Your stored hysteresis (old default 10) is carried over, and with the new
threshold of 5 gated regions would never re-open. New nodes are not affected.

## Duty cycle

DMC added `auto` and changed the default from 50% to `auto`.

- `set dutycycle auto`: reads the ETSI EN 300 220-2 sub-band table for 863-870 MHz and
  re-derives on `set freq` / `set radio`. Default.
- Setting an explicit percentage or `set af` turns `auto` off (`af`/airtime-factor is the
  deprecated upstream mechanism).
- `get dutycycle`: shows the current setting.

## Other repeater commands

Everything below is **off** by default and in the stable repeater since `v1.19.0.1`. Explanation and
examples are in
[`docs/cli_commands.md`](https://github.com/Dutch-MeshCore/MeshCore/blob/dmc-dev/docs/cli_commands.md).

- **Clock from the mesh**: `clock mesh on|off`, `clock mesh quorum <3-16>`, `clock mesh window <10-3600>`,
  `clock mesh timeout <10-1440>`, `clock mesh` (status). Sets the clock of a repeater without GPS or
  internet from the time in adverts.
- **Battery gate**: `set bat.gate on|off`, `set bat.gate.cut <mV>`, `set bat.gate.resume <mV>`,
  `get bat.gate.status`. Stops relaying at a low battery voltage (default 3400 mV) and starts again by
  itself (3600 mV).
- **Receive power saving**: `set radio.rxps off|1|2|3`, SX1262, SX1268 and LLCC68 only.
- **CPU clock**: `set cpu.freq default|80|160|240`, ESP32 only. An observer refuses `80`.
- **Second preset**: `radio2 ...`. The repeater briefly listens on another preset now and then. This is
  not a bridge between two networks: there is only one radio.
- **Jobs for many repeaters at once**: `fleet ...`, see
  [`docs/fleet_reference.md`](https://github.com/Dutch-MeshCore/MeshCore/blob/dmc-dev/docs/fleet_reference.md).

## Observer / MQTT

ESP32 observer builds only.

- **WiFi**: `set wifi.ssid <ssid>`, `set wifi.pwd <pwd>`, `set wifi.powersave ...`,
  `set wifi.ipv6 <on|off>` (IPv6 with IPv6-first MQTT and IPv4 fallback; default `on`),
  `set wifi.txpower <2-20|default>` (WiFi TX power cap in dBm), `get wifi.status`
- **MQTT identity and routing**: `set mqtt.iata <code>`, `set mqtt.email <email>`,
  `set mqtt.owner <64-hex>`, `set mqtt<N>.preset <name>` / `set mqtt<N>.server <...>`,
  `set mqtt<N>.iata <code>` (region code for that slot; empty = `mqtt.iata`),
  `set mqtt.rx|tx <on|off|advert>`, `get mqtt.status`
- **MQTT extras**: `set mqtt.config <on|off>` (publishes non-sensitive node config to the
  `config` topic, stored in `/mqtt.json`), `set mqtt.filter.interval <60-600>`,
  `set mqtt.neighbors <auto|on|off>` (default `auto`: only to slots whose preset asks for
  it), `set mqtt<N>.neighbors <auto|on|off>` (per slot) and
  `set mqtt.neighbors.interval <hours>` (not on classic ESP32 boards such as the Heltec V2 and T-Beam)
- **Reconnects and self-heal**: `set mqtt.breaker.interval <10-30>` (minutes between retries
  once a slot stopped reconnecting; default 30), `set mqtt.selfheal <on|off>` (reboot when
  MQTT is stuck in a state only a reboot clears; default `off`)
- **Diagnostics**: `get crash` / `clear crash` (last panic from the flash core dump; the next
  status message carries it once), `get mqtt.stacks` (free stack per MQTT task)
- **NTP**: `set mqtt.ntp <host|none>`, `get mqtt.ntp.diag`
- **Network link**: `get link.status` (medium, connection, IP, signal and uptime;
  replaces `get wifi.status`; shows the IPv6 address too when the node has one), `get link.diag` (why Ethernet or WiFi was chosen,
  ThinkNode M7 Ethernet builds), `get link.dns` (live DNS resolvers and gateway)
- **Advert check**: `set mqtt.advert.verify <on|off>` / `get mqtt.advert.verify`
  (skip publishing adverts whose signature fails; default `off`)
- **Per broker**: `set mqtt<N>.filter <all|none|list>` (which packet types),
  `set mqtt<N>.extras <none|filter|config|all>` (whether the slot gets the `filter` and `config` topics)
- **Alerts**: `set alert on|off`, `set alert.hashtag <name>` or `set alert.psk <32 hex>`, `alert test`
  (message on a channel of your own when WiFi or a broker stays away; default `off`)
- **SNMP**: `set snmp on|off`, `set snmp.community <text>` (reboot afterwards; default `off`)
- **Web panel and updates**: `start webconfig [ap]` / `stop webconfig`, `ota check`, `ota update`, `ota branch`,
  see [Web Panel](web-panel.md)
- **Manual OTA**: `stop ota` (stops an idle `start ota` web server and frees port 80;
  refuses during an upload)

Published topics (suffixes off a common prefix): `status`, `packets`, `filter`,
`neighbors`, `config`.

### Companion Observer

The [Companion Observer](releases.md#companion-observer) answers the same WiFi, MQTT, NTP,
network-link and diagnostics commands, from the USB serial console, the app's command line
and remote admin, plus the [companion filter](#companion-filter). Dev builds also
have `ota check`, `ota update` and `ota branch`; `v1.19.0` and older do not. It refuses `set mqtt.selfheal`; SNMP, fault alerts, the web portal and neighbour publishing are not
built in.
