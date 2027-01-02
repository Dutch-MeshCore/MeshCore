# CLI Commands

This document provides an overview of CLI commands that can be sent to MeshCore Repeaters, Room Servers and Sensors.

## Navigation

- [Operational](#operational)
- [Neighbors](#neighbors-repeater-only)
- [Posts](#posts-room-server-only)
- [Statistics](#statistics)
- [Logging](#logging)
- [Information](#info)
- [Packet Filter](#packet-filter-repeater-only)
- [Fleet Jobs](#fleet-jobs-repeater-only)
- [Companion Receive Filter](#companion-receive-filter-companion-only)
- [Companion SNMP, OTA and MAC](#companion-snmp-ota-and-mac-companion-only)
- [Configuration](#configuration)
  - [Radio](#radio)
  - [System](#system)
  - [Routing](#routing)
  - [ACL](#acl)
  - [Region Management](#region-management-v110)
    - [Region Examples](#region-examples)
  - [GPS](#gps-when-gps-support-is-compiled-in)
  - [Sensors](#sensors-when-sensor-support-is-compiled-in)
  - [Bridge](#bridge-when-bridge-support-is-compiled-in)
  - [Ethernet](#ethernet-when-ethernet-support-is-compiled-in)

---

## Operational

### Reboot the node
**Usage:** 
- `reboot`

**Note:** No reply is sent.

---

### Power-off the node
**Usage:**
- `poweroff`, or
- `shutdown`

**Note:** No reply is sent.

---

### Reset the clock and reboot
**Usage:**
- `clkreboot`

**Note:** No reply is sent.

---

### Sync the clock with the remote device
**Usage:** 
- `clock sync`

---

### Display current time in UTC
**Usage:**
- `clock`

---

### Set the time to a specific timestamp
**Usage:** 
- `time <epoch_seconds>`

**Parameters:**
- `epoch_seconds`: Unix epoch time

---

### Mesh clock sync (repeater only)
Lets a repeater without GPS, NTP or a battery-backed clock set its clock from the timestamps in the signed adverts it hears. Off by default; with it off the repeater behaves exactly as before.

**Usage:**
- `clock mesh` — status
- `clock mesh on` / `clock mesh off`
- `clock mesh quorum <3-16>` — distinct advert origins that must agree (default `5`)
- `clock mesh window <10-3600>` — agreement window around the median, in seconds (default `300`)
- `clock mesh timeout <10-1440>` — a sample drops out of the batch after this many minutes (default `360`)

**How it works:**
- Every advert whose signature verifies is one sample, at most one per origin (the newest counts). Shared contacts are ignored.
- A timestamp earlier than the firmware build date, or more than 5 years after it, is rejected (this drops other clockless nodes, which advertise a 2024 date).
- Samples are carried forward by the repeater's own uptime, so one heard an hour ago still counts for "now".
- When at least `quorum` origins lie within `window` seconds of the batch median, and they are more than half of the batch, the clock is set to their median.
- The first sync only happens while the clock is still unset (earlier than the firmware build date). A clock that was already set at boot, set by an admin (`time`, `clock sync`) or set by GPS (enabled with a fix) is never overridden: the status shows `standby`. Turn the feature off and on to have it look again.
- After its own sync it checks again every 6 hours and corrects drift of 30 seconds up to 10 minutes; a larger difference is refused as suspect. If the clock moves more than 60 seconds away from where the sync put it, something else set it and mesh sync stands down.

**Defaults:** a quorum of 5 is reached within an hour or two on a typical mesh, while quorums of 30 and more were never reached: most adverts a repeater hears come from the same handful of neighbours. A 5 minute window absorbs flood delay and clocks that are a minute or two off, and is precise enough for `filter age` and the malformed timestamp check, which work in minutes and days.

**Status:** e.g. `> on, waiting, src 3/5 w300s t360m, last never, now 20:50 15/5/2024 UTC`, `> on, synced, src 0/5 w300s t360m, last 14:00 4/12/2026 +2y202d, now 14:02 4/12/2026 UTC` (sources in the batch / quorum, window, timeout, time and step of the last sync), `> on, standby (set by admin), now 14:02 4/12/2026 UTC` (`clock already set`, `set by admin`, `GPS`, `NTP` on observer builds once an NTP server answered, or `set elsewhere`), or `> off, now ...`.

**Note:** public adverts are not a root of trust. Anyone can create identities and sign adverts with any timestamp, so a mesh-synced clock is a plausible time, not an authoritative one; the quorum and majority only make it harder to push a wrong time. A wrong clock makes `filter age` drop or pass the wrong messages, so use GPS, a battery-backed clock or `clock sync` from a companion where accuracy matters. Once synced, the clock is past 2026-01-01, so `filter age` and the malformed timestamp check (both inactive on an unset clock) start working.

---

### Send a flood advert
**Usage:** 
- `advert`

---

### Send a zero-hop advert
**Usage:**
- `advert.zerohop`

---

### Start an Over-The-Air (OTA) firmware update
**Usage:**
- `start ota`: serves the ElegantOTA web upload page on the selected Ethernet or Wi-Fi IP when connected, otherwise raises the `MeshCore-OTA` Wi-Fi hotspot. The manual-OTA session stops after 15 minutes unless an upload is in progress.
- `start ota ap`: always raises the `MeshCore-OTA` Wi-Fi hotspot, even when joined to a network. Use this when the network applies client isolation and the station IP isn't reachable.
- `stop ota`: stops an idle manual-OTA web server, releases port 80, and re-enables automatic network switching. It refuses while a firmware upload is in progress.

**ESP32 repeaters, room servers and sensors:** `start ota` opens an update page, and the reply shows its address: `Started: http://<address>/update`. On a network that is the address of the node, on the `MeshCore-OTA` hotspot `192.168.4.1`.

- The page asks for a login: user `admin` and the admin password. Without an admin password the reply is `Error: set an admin password first` and the page does not open.
- Change the factory password first (`password <new password>`). Use a long one with plain ASCII characters only.
- A password changed while the page is open counts from the next `start ota`.
- `start ota` while the page is open starts the 15 minutes again and ends all earlier logins. Opening the page or logging in does not extend them. If the reply is `Error: secure random source unavailable`, nobody can log in: run `start ota` again.
- To upload with `curl`, add `--digest` and send the MD5 of the file before the file: `curl --digest -u admin -F "MD5=<md5 of the file>" -F "file=@firmware.bin" http://<address>/update`
- The page uses plain HTTP and the hotspot has no password. Someone who listens on the same network or hotspot can reuse a captured login until the page closes or the next `start ota`, so run `stop ota` when you are done. The node restarts by itself after an upload. The page can stay at 100%: check the new version with `ver`.

### Online firmware update (observer builds)

- `ota check`: runs a background manifest check. On the serial console the result is printed when the check ends; the WebConfig terminal and LoRa remote admin (repeater and room server) wait for it and reply once with the result. A check within 60 seconds of the last one answers from that result (including errors) and shows its age; after that a fresh check runs. Does not flash or stop the bridge. `ota update` refuses while a check runs; retry after it finishes.
- `ota update`: downloads and flashes the newer build, then reboots. Refuses builds that change the partition table (flash those by cable).
- `ota branch`: shows the selected channel, the channel this build came from, and the manifest URL.
- `ota branch prod` (alias `stable`) / `ota branch beta` (alias `dev`): pull future updates from that channel. The choice is saved; run `ota update` to switch.
- `ota branch poll`: select the polling channel on supported repeater builds.
- `ota branch default`: follow the channel this build came from.

See [MQTT_IMPLEMENTATION.md](../MQTT_IMPLEMENTATION.md#firmware-updates-ota) for replies and channel-switch rules.

---

### Erase/Factory Reset
**Usage:**
- `erase`

**Serial Only:** Yes

**Warning:** _**This is destructive!**_

---

## Neighbors (Repeater Only)

### List nearby neighbors
**Usage:** 
- `neighbors`

**Note:** The output of this command is limited to the 8 most recent adverts.

**Note:** Each line is encoded as `{pubkey-prefix}:{timestamp}:{snr*4}`

---

### Remove a neighbor
**Usage:** 
- `neighbor.remove <pubkey_prefix>`

**Parameters:** 
- `pubkey_prefix`: The public key of the node to remove from the neighbors list

---

### Discover zero hop neighbors

**Usage:** 
- `discover.neighbors`

---

### Discover neighbor scopes (MQTT observer, PSRAM only)

Refreshes the zero-hop neighbor table, then queries each neighbor for its region
scopes and publishes the assembled table to the MQTT `neighbors` topic once.

**Usage:**
- `discover.scopes`

**Note:** Requires an MQTT observer build with the neighbors feature compiled in
(all PSRAM boards, plus non-PSRAM boards built with `MQTT_NEIGHBORS_WITHOUT_PSRAM`).
Elsewhere it replies `Err - neighbors not enabled in this build`. If a
`discover.neighbors` refresh is already in flight, the scope pass is queued behind it.

Find more information in [neighbour_discovery_reference.md](neighbour_discovery_reference.md), including the periodic-publishing commands, the `neighbors` topic, and the published message format.

---

## Posts (Room Server Only)

### Post a message as the room server
**Usage:**
- `room.post <message>`

**Parameters:**
- `message`: The text of the post

**Note:** The post is stored and pushed to logged-in clients like a client's post, with the room server as its author.

---

## Statistics

### Clear Stats
**Usage:** `clear stats`

---

### System Stats - Battery, Uptime, Queue Length and Debug Flags
**Usage:** 
- `stats-core`

**Serial Only:** Yes

**Note:** Output format: `{"battery_mv":<mV>,"uptime_secs":<secs>,"errors":<flags>,"queue_len":<count>}`

**Note:** On a repeater with the [battery gate](#battery-gate-repeater-only) on, two fields are added: `"bat_gate":"forwarding"|"suspended"` and `"bat_gate_held":<packets not relayed while suspended>`.

**Note:** `errors` is a bitmask shown as "Debug flags" in the app's repeater status.

| Value | Flag | Meaning |
|-------|------|---------|
| 1 | `ERR_EVENT_FULL` | A packet failed to send because the memory pool was full. |
| 2 | `ERR_EVENT_CAD_TIMEOUT` | After waiting 4 seconds for a gap, a packet was transmitted into a busy network. |
| 4 | `ERR_EVENT_STARTRX_TIMEOUT` | The radio was out of receive mode for more than 8 seconds. |
| 8 | `ERR_EVENT_WATCHDOG_RESET` | nRF52 only: the watchdog restarted the node. Shown in the app's repeater status, not by `stats-core`. |
| 16 | `ERR_EVENT_RADIO_WATCHDOG` | The [radio watchdog](#view-or-change-the-radio-watchdog-interval) reset a radio that had stopped receiving. This was 8 in older firmware. |

Flags stay set until the node reboots or `clear stats` is run. `clear stats` doesn't clear `ERR_EVENT_WATCHDOG_RESET`.

---

### Radio Stats - Noise floor, Last RSSI/SNR, Airtime, Receive errors
**Usage:** `stats-radio`

**Serial Only:** Yes

---

### Packet stats - Packet counters: Received, Sent
**Usage:** `stats-packets`

**Serial Only:** Yes

---

## Logging

### Begin capture of rx log to node storage
**Usage:** `log start`

---

### End capture of rx log to node storage
**Usage:** `log stop`

---

### Erase captured log
**Usage:** `log erase`

---

### Print the captured log to the serial terminal
**Usage:** `log`

**Serial Only:** Yes

---

## Info

### Get the Version
**Usage:** `ver`

---

### Show the hardware name
**Usage:** `board`

---

## Fleet Jobs (Repeater Only)

Run signed CLI jobs on many repeaters at once over a fleet channel. Off by default. Full guide: [fleet_reference.md](fleet_reference.md).

**Usage:**
- `fleet` / `fleet status` — state and last job
- `fleet stats` — counters
- `fleet on` / `fleet off`
- `fleet channel <hex secret>` / `fleet channel #name` (local / admin login only)
- `fleet key` — list key slots
- `fleet key set <0|1> <pubkey hex or base64> <read|config|admin|keys>`
- `fleet key del <0|1>`
- `fleet tags <a,b,c>` / `fleet tags -`
- `fleet maxlevel <read|config|admin|keys>` (local / admin login only, default `config`)
- `fleet ack.spread <0-600>` — seconds, default 30

---

## Packet Filter (Repeater Only)

The packet filter drops flood (multi-hop) packets that exceed configurable limits before they are repeated, reducing channel congestion. All settings are persisted to `/filter_prefs` and survive reboots.

Find more information in [packet_filter_reference.md](packet_filter_reference.md)

Configuration and statistics are kept apart: `filter <setting>` shows and changes a setting, `filter stats <topic>` reports what that setting dropped.

**STM32 repeaters** (wio-e5, wio-e5-mini, RAK3x72, Tiny Relay, Nucleo WL55JC) leave out `filter flow`, `filter whitelist`, `filter advert time`, `filter hops unscoped`, `filter multipart`, `filter watch`, `filter allow`, `filter path first`, `filter key`, `filter forged` and `filter air` for lack of flash; those reply `> Filter: <name> not supported on this board`. See [STM32 repeaters](packet_filter_reference.md#stm32-repeaters-256-kb-flash).

---

### Enabling and resetting
**Usage:**
- `filter help` — the core commands and the help groups
- `filter help <group>` — one group's settings and their `filter stats` topics; groups: `limits` (hops, rate, snr, age, advert, multipart, flow, air), `route` (path, loop, hash, key, forged), `channels` (channel, whitelist, watch), `content` (sender, text, allow, malformed)
- `filter on`
- `filter off`
- `filter reset` — restore the default settings (counters are not affected)
- `filter dryrun` / `filter dryrun <on|off>` — count drops but keep forwarding, to size a setting before enforcing it
- `filter types` — list the packet type IDs used by `hops`, `rate` and `count`

**Note:** The filter is disabled by default. Direct-routed packets and packets involving known ACL contacts always bypass it. While dry-run is on the status line ends in `(dry-run)`.

---

### Status
**Usage:**
- `filter` — status and drop totals per reason
- `filter count` — hop and rate drops per packet type

**Example:**
```text
filter
> Filter on: Blocked [ Hops: 326 | Rate: 0 | Channel: 0 | Hash: 8097 | Malformed: 0 ]
```

**Note:** Statistics live in RAM and are cleared by `clear stats` and on reboot.

---

### Drop statistics per topic
**Usage:**
- `filter stats` — the topics outside the groups (`top`, `air`); the rest are listed per group by `filter help <group>`
- `filter stats hops`
- `filter stats rate`
- `filter stats hash`
- `filter stats channel`
- `filter stats malformed`
- `filter stats top`
- `filter stats advert` — drops by the per-origin advert window
- `filter stats path` — drops per blocked path prefix
- `filter stats air` — estimated time-on-air the drops saved (in dry-run: would have saved)
- `filter stats sender [from]` / `filter stats text [from]`: drops (and throttle passes) per sender/text rule; with a number in pages that end in `, more: <n>`
- `filter stats age` — group texts dropped by the message age limit (`filter age <minutes>|off`)
- `filter stats allow` — per allow exception, the messages from senders it covers
- `filter stats snr` — floods dropped by the minimum SNR
- `filter stats loop` — looped floods dropped by the loop check, per packet type
- `filter stats whitelist` — group texts dropped because their channel is not whitelisted
- `filter stats unscoped` — un-scoped floods dropped per type by `filter hops unscoped`, with the limit in brackets
- `filter stats multipart` — MULTIPART packets dropped per carried type by `filter multipart`

**Example:**
```text
filter stats hops
[TYPE: DROPS(MAX)]
04: 326(8)
05: 8097(32)
```

**Note:** `hops` and `rate` list only the packet types that dropped something, with the limit that caused it in brackets. `top` lists the source identity hashes responsible for the most drops; a packet only carries a 1-byte identity hash, so nodes sharing a leading byte are counted together — it is a lead, not proof. See [packet_filter_reference.md](packet_filter_reference.md) for which payload types can be attributed.

---

### Hop limits
**Usage:**
- `filter hops` — show the current limits
- `filter hops <type> <max_hops>`

**Parameters:**
- `type`: Packet type ID, `00`–`11`. See `filter types`.
- `max_hops`: `0`–`64`. Flood packets that already carry this many hops are dropped.

**Note:** The drops are reported by `filter stats hops`.

---

### Un-scoped hop limits
**Usage:**
- `filter hops unscoped` — list the types that have one
- `filter hops unscoped <type> <max_hops>|off`

**Parameters:**
- `type`: Packet type ID, `00`–`11`. See `filter types`.
- `max_hops`: `0`–`64`; `off` clears it. Default: off for every type.

**Note:** Applies to un-scoped floods only (a plain flood, or a transport flood with code 0). Scoped floods and direct packets keep the normal `filter hops` limit, so e.g. `filter hops unscoped 07 1` keeps un-scoped logins local while scoped ones travel further. Drops are reported by `filter stats unscoped`.

---

### Multipart check
**Usage:**
- `filter multipart` — show the current state
- `filter multipart on|off`

**Note:** Off by default. When on, a MULTIPART packet must also pass the `filter hops` and `filter hops unscoped` limits of the payload type it carries, so wrapping a type in MULTIPART does not get it past them. Drops are reported per carried type by `filter stats multipart`. The current routing code does not relay MULTIPART floods at all, so today the check has nothing to drop; it guards against that changing.

---

### Rate limits
**Usage:**
- `filter rate` — show the current limits
- `filter rate <type> <limit> <seconds> [soft]`

**Parameters:**
- `type`: Packet type ID, `00`–`11`.
- `limit`: Packets allowed per window; `0` disables rate limiting for that type.
- `seconds`: Length of the window. A window of `0` restarts on every packet, so the limit never applies; set `limit` to `0` instead.
- `soft` (optional): Soft cutoff. Above this count the packet is forwarded with a probability that ramps linearly to zero at `limit`, instead of a hard drop. Must be less than `limit`; `0` (default) keeps the hard cutoff.

**Note:** Rate limits apply per packet type, not per sender. The drops are reported by `filter stats rate`.

---

### Channel filtering (GRP_TXT, GRP_DATA)
**Usage:**
- `filter channel list`
- `filter channel add <#name | Public>`
- `filter channel add hash <#name | Public>`
- `filter channel remove <#name | Public>`

**Parameters:**
- `name`: Channel name to block, starting with `#` (the key is derived from the whole name, `#` included), or `Public` for the public channel. Any other name is refused. Group-text and group-data packets on a blocked channel are dropped.

**Note:** Up to 16 channels can be blocked. The value in brackets is the channel hash byte. A plain `add` drops a packet only when its MAC also checks out under the channel's key, so other channels sharing the hash byte (about one in 256) are still forwarded. `add hash` drops on the hash byte alone and is listed with `hash`; adding a listed channel again switches its mode. Drops per channel are reported by `filter stats channel`.

---

### Channel whitelist (GRP_TXT, GRP_DATA)
**Usage:**
- `filter whitelist` — show the usage
- `filter whitelist on` / `filter whitelist off`
- `filter whitelist list`
- `filter whitelist add <#name | Public | hex byte>`
- `filter whitelist add hash <#name | Public>`
- `filter whitelist remove <name>`
- `filter whitelist limit` — show the daily limit for unlisted channels
- `filter whitelist limit <1-9999>` / `filter whitelist limit off`
- `filter whitelist limit hour <0-23>`
- `filter whitelist limit list` / `filter whitelist limit reset`

**Parameters:**
- `name`: A channel name starting with `#`, `Public`, or a private channel's hash byte as two hex digits (for example `5A` or `0x5a`).
- `limit`: Group packets an unlisted channel may send per day (default `off`: none).
- `hour`: UTC hour of the daily check (default `0`).

**Example:**
```text
filter whitelist add Public
filter whitelist add #regio-noord
filter whitelist on
> Filter: whitelist on
```

**Note:** When on and not empty, only group texts and group data on a listed channel are relayed; an empty list has no effect. Matching is the same as `filter channel`: a plain `add` also checks the MAC under the channel's key, `add hash` and a hex byte match the hash byte alone. Public and watched channels (`filter watch`) are relayed only when listed. The block list is checked first, dry-run is honoured, and all other packet types (direct messages, adverts, ACKs, paths, requests, trace) are never affected. Not to be confused with `filter allow`, which lets a sender past the sender/text rules. Up to 16 channels. Drops are reported by `filter stats whitelist`.

**Daily limit:** With `filter whitelist limit <n>`, an unlisted channel may still send `n` group packets a day before it is blocked. Channels are counted by hash byte, so channels sharing a hash byte share one budget. A channel that went over stays blocked until the daily check and then one more day; one that keeps going over stays blocked. The check runs at `hour` UTC but never less than 20 hours of uptime after the previous one (no early release when the clock is corrected), at the latest after 26 hours, and every 24 hours of uptime while the clock is unset. Counts and blocks live in RAM and start afresh at a reboot; the limit and hour are saved. `list` shows the blocked (`over`, `held`) and counted hash bytes, `reset` releases them all. Dry-run is honoured; `filter stats whitelist` adds a line with the limit's counts.

---

### Minimum path hash size
**Usage:**
- `filter hash` — show the current minimum
- `filter hash <min_bytes>`

**Parameters:**
- `min_bytes`: Minimum path hash size, `1`–`3`. Flood packets carrying a smaller path hash are dropped.

**Note:** Nodes flood with 1-byte path hashes by default, so a minimum of `2` discards nearly all flood traffic rather than just the abusive part. `filter stats hash` splits the drops by the path hash size they carried, which shows exactly that.

---

### Malformed message scanning
**Usage:**
- `filter malformed` — show the current state
- `filter malformed on`
- `filter malformed off`

**Note:** When enabled, group-text packets on the public channel are decrypted and dropped if their timestamp is zero or more than a week off (once the clock is set), or their text is empty or not valid UTF-8. `filter stats malformed` splits the drops by rejection reason.

---

### Per-origin advert window
**Usage:**
- `filter advert` — show the window and how many origins are remembered
- `filter advert <hours>|off`
- `filter advert clear` — forget every remembered origin, keeping the window

**Parameters:**
- `hours`: `0`–`720`; `0` or `off` turns the window off. Changing it forgets every origin.

**Note:** Each origin's flood advert (keyed on its full public key) is relayed at most once per window. The window starts only when an advert is actually relayed, so one the advert rate limit dropped is not held back as well. The cache lives in RAM. Drops are reported by `filter stats advert`.

---

### Advert timestamp check
**Usage:**
- `filter advert time` — show the state, skew and cache fill
- `filter advert time on|off`
- `filter advert time <skew minutes>`

**Parameters:**
- `skew minutes`: `1`–`10080`. Default: `60`.

**Note:** Off by default. Drops a relayed advert whose timestamp is not newer than the last one relayed from the same origin (a replay), or that is more than `skew` minutes ahead of the repeater's clock (only once that clock is set). Origins whose own clock looks unset are never treated as replays. The last timestamps of up to 256 origins are kept in RAM (2 KB); `filter advert clear` forgets them. Drops are reported on the second line of `filter stats advert`.

---

### Per-flow limits
**Usage:**
- `filter flow` — show the settings
- `filter flow on|off`
- `filter flow <req|conv|group|anon> <burst> <secs>`
- `filter flow direct on|off`
- `filter flow acl <multiplier>`
- `filter flow clear` — forget every tracked flow
- `filter flow sweep <targets> <minutes>|off`
- `filter flow dead <requests> <minutes>|off`
- `filter stats flow` — tracked flows, machine-made flows, evictions and drops per class
- `filter stats sweep` / `filter stats dead`

**Parameters:**
- `burst`: `0`–`255` packets a flow may send back to back; `0` turns the class off.
- `secs`: `1`–`3600`, seconds for an empty bucket to refill completely.
- `multiplier`: `1`–`16` (default `4`), bucket and refill multiplier for flows to or from saved, non-guest access-list contacts.
- `targets`: `1`–`8`, different nodes one login key may log in to per window; `minutes`: `1`–`1440`, the window.
- `requests`: `1`–`50`, unanswered requests before a flow is held; `minutes`: `1`–`1440`, one request per this period passes while held.

**Default:** off; `req 3/60s`, `conv 6/20s`, `group 10/12s`, `anon 4/150s`; direct off; sweep off; dead off.

**Note:** Each conversation gets its own token bucket, checked before the shared per-type rate limit: `req` = REQ/RESPONSE and `conv` = TXT_MSG/PATH keyed on destination + source hash, `group` = group text keyed on channel hash + first relay hop, `anon` = logins keyed on destination + sender key prefix. With `direct on` direct-routed packets are limited too (the rest of the filter still ignores them). Flows with machine-like timing refill at half the rate. Up to 32 flows are tracked in RAM (512 bytes). `sweep` caps how many different nodes one login key reaches through this repeater (repeats to a used node pass; access-list keys exempt). `dead` holds a flooded REQ/login flow A→B whose last `requests` relayed requests saw no reply from B to A; any RESPONSE, PATH or TXT_MSG from B to A clears it, and a flow quiet for 24 h starts over. Both work with `flow` on or off and keep their own tables (320 + 384 bytes). Follows `filter on/off` and `filter dryrun`. See [packet_filter_reference.md](packet_filter_reference.md#per-flow-limits).

---

### Minimum SNR
**Usage:**
- `filter snr` — show the current minimum
- `filter snr <dB>|off`

**Parameters:**
- `dB`: `-30` to `20`, in quarter-dB steps (`-7`, `-7.5`, `-7.25`).

**Note:** A flood heard below this SNR is not relayed. Direct-routed and priority packets are never affected. Drops are reported by `filter stats snr`.

---

### Loop check
**Usage:**
- `filter loop` — show the current state
- `filter loop <on|off>`

**Default:** `off`

**Note:** Drops a flood whose path holds the same repeater hash twice: it went round a loop of repeaters. Only 2- and 3-byte path hashes are checked (1-byte hashes collide too often to show a loop); direct-routed and priority packets are never affected. Unlike `set loop.detect`, which only looks for this repeater's own ID, it catches a loop between any repeaters on the way. It runs before the rate limits, so a looped flood never uses up a rate budget. Drops are reported by `filter stats loop`. See [packet_filter_reference.md](packet_filter_reference.md#loop-check).

---

### Blocked path prefixes
**Usage:**
- `filter path list`
- `filter path add <hex>`
- `filter path remove <hex>`
- `filter path first` — show which hops are matched
- `filter path first <1-3>` / `filter path first off`

**Parameters:**
- `hex`: Repeater ID prefix, 2–8 hex digits (whole bytes). Up to 16 prefixes.
- `first`: Match only the first 1–3 hops of the path (where the packet entered the mesh), or `off` (default) for any hop.

**Note:** Drops flood packets whose path contains a repeater ID starting with the prefix; with `first <n>`, only when one of the first `n` path entries does, so traffic that merely passes through a blocked repeater later on is still relayed. See [packet_filter_reference.md](packet_filter_reference.md#blocked-path-prefixes) for how a prefix is matched against the packet's path hash size (unchanged by `first`, including the 1-byte rule). The sender writes the start of a path and can forge it, so `first` reduces a nuisance rather than guaranteeing where traffic came from. Drops per prefix are reported by `filter stats path`, which adds a line with how many packets `first` let through.

---

### Full-key rules (ADVERT, ANON_REQ)
**Usage:**
- `filter key list [from]`
- `filter key add <hex> [secs]`
- `filter key remove <hex>`
- `filter key clear`
- `filter stats key [from]` — drops per rule

**Parameters:**
- `hex`: Public key prefix, 8–16 hex digits (4–8 bytes). Up to 16 rules.
- `secs`: `0`–`65535`. `0` (the default) blocks; otherwise one matching packet is relayed per `secs` seconds.
- `from`: the rule to start the list at; a reply that cannot hold every rule ends with `more: <n>`.

**Note:** Matches the full public key carried by adverts (the origin) and logins (the ANON_REQ sender). The longest matching prefix decides. Checked before every other filter rule, for flood and direct packets, and also for access-list contacts. Follows `filter on/off` and `filter dryrun`. See [packet_filter_reference.md](packet_filter_reference.md#full-key-rules).

---

### Made-up hops (GRP_TXT, GRP_DATA, optionally TXT_MSG)
**Usage:**
- `filter forged list [from]`
- `filter forged add <hash,hash,...>`
- `filter forged remove <hash,hash,...>`
- `filter forged clear`
- `filter forged run <2-8>`
- `filter forged dm`
- `filter forged dm <on|off>`
- `filter stats forged`: list size, run and drops, then the direct message switch and its drops

**Parameters:**
- `hash`: A path hash of 4 or 6 hex digits (2 or 3 bytes), comma separated without spaces. Up to 128.
- `run`: How many hops from the start of the path must all be on the list. Default `3`.
- `dm`: `on` also drops flooded direct messages (TXT_MSG) that start with listed hops. Default `off`.
- `from`: the entry to start the list at; a reply that cannot hold every entry ends with `more: <n>`.

**Note:** Drops a channel flood whose first `run` hops are all listed, in any order. Empty (inactive) by default. Hops are only compared with entries of the same width. With `dm on`, messages to or from an access-list contact are still relayed; direct-routed messages, requests, logins and every other type are never dropped by this rule. For the list and its false positives see [packet_filter_reference.md](packet_filter_reference.md#made-up-hops).

---

### Airtime per neighbour (GRP_TXT, GRP_DATA, ADVERT)
**Usage:**
- `filter air`: the neighbours heard in the past hour and their airtime, busiest first
- `filter air gate <on|off>`
- `filter air limit <1-100|auto>`
- `filter air clear`: forget every neighbour's airtime
- `filter stats air gate`: drops, and which neighbours are over the limit now

**Parameters:**
- `gate`: `on` stops relaying channel traffic and adverts from a neighbour at the limit, until it is back under it. Default `off`.
- `limit`: percent of an hour. Default `auto`, the legal duty cycle of the tuned frequency (10% on 869.4-869.65 MHz; none outside 863-870 MHz).

**Note:** Direct messages, logins, direct-routed packets and whitelisted channels still pass. See [packet_filter_reference.md](packet_filter_reference.md#airtime-per-neighbour).

---

### Sender and text rules (GRP_TXT)
**Usage:**
- `filter rules`
- `filter sender list [from]`
- `filter sender add <pattern> [secs] [prob]`
- `filter sender remove <pattern>`
- `filter sender clear`
- `filter text list [from]`
- `filter text add <pattern> [secs] [prob]`
- `filter text remove <pattern>`
- `filter text clear`

**Parameters:**
- `pattern`: Sender: exact name, `*` at the end for a prefix (up to 48 characters). Text: substring, `^` at the start or `$` at the end to anchor it (up to 64 characters). Both take the extended syntax (`a|b`, `[a-z]`, `{n,m}`, `\s` whitespace, `\` escapes); see [Pattern syntax](packet_filter_reference.md#pattern-syntax).
- `secs` (optional): `0` (default) drops every match; otherwise one match per `secs` seconds passes (throttle), `0`–`65535`.
- `prob` (optional): `1`–`100` (default `100`), the share of matches the rule decides.
- `from` (optional): the rule to start at, counted from 1. The reply is then a page that ends in `,more: <n>` when there is more. Without it the reply is what fits, ending in `..` when that is not everything.

**Limits:** `filter rules` replies `> Rules: sender 3/64 max 48, text 40/64 max 64, cut short 0`: rules in use, rules that fit, longest pattern, and messages for which not every pattern could be tried. ESP32 and RP2040: 64 sender and 64 text rules. nRF52: 32 and 64. STM32: 8 and 8 with patterns of 15 and 23 characters; there `filter rules` replies `> Filter: rules not supported on this board`, and `clear` and `from` do not exist.

**Note:** Rules are checked top to bottom. They read only Public and watched channels, and only plain group texts. Drops (and throttle passes) per rule are reported by `filter stats sender` / `filter stats text`.

---

### Watched channels
**Usage:**
- `filter watch list`
- `filter watch add <#name>`
- `filter watch add <name> <hex key>` — a private channel by its key (32 or 64 hex digits)
- `filter watch remove <name>`

**Note:** Channels the sender/text rules and the age limit can read, besides Public, which is always read. Up to 4. Without a key the name must start with `#`. A private key is stored but never shown again.

---

### Allow exceptions
**Usage:**
- `filter allow list`
- `filter allow add <sender> [channel]`
- `filter allow remove <sender> [channel]`

**Parameters:**
- `sender`: A sender pattern, as for `filter sender`, up to 15 characters.
- `channel` (optional): `Public`, a watched channel's name, or a `#name`; omitted or `any` means every channel the rules read.

**Note:** Up to 8. An exception only skips the sender and text rules, not the rate limit, the age limit, channel blocking or the channel whitelist (`filter whitelist`, which picks channels, not senders). Remove one with the channel it was added with. Counts are reported by `filter stats allow`.

---

### Message age limit
**Usage:**
- `filter age` — show the limit and its drops
- `filter age <minutes>|off`

**Parameters:**
- `minutes`: `1`–`10080`; `0` or `off` turns it off.

**Note:** Drops group text stamped more than this many minutes before or after the repeater's clock, on Public and watched channels. Inactive while the clock is not set. Drops are reported by `filter stats age`.

---

## Second Preset: radio2 (Repeater Only)

`radio2` lets a repeater with one LoRa chip visit a second preset in short,
scheduled windows: to listen there and, by policy, to carry adverts and
group-channel floods between the two networks (for example two neighbouring
countries' presets at a border). The normal preset stays the home preset; the
radio only leaves it when nothing is being sent or received and the home send
queue is empty. **Off by default**; settings are stored in `prefs.json`.

DMs, ACKs, path returns and traces never cross. Traffic heard on the second
preset is never repeated there, only carried home. Replies to requests made on
the second preset go out on the second preset. The packet filter, hop limits,
region scopes and `dc.gate` apply to both presets, and each preset has its own
duty-cycle budget (from its own frequency when `dutycycle` is automatic).

**This is not a bridge.** There is one radio, so the repeater only hears the
second preset during its windows (about 5 % of the time with the defaults).
Adverts are re-sent regularly and usually get across; a one-off channel message
on the second preset is mostly missed. Use it to make a neighbouring network's
nodes visible, not to link two meshes.

**Cost:** the repeater cannot hear the home preset for `window` every `period`
(5 % with the defaults), so direct messages routed through it are lost during a
window. Do not use it on a backbone hop.

**Commands:**
- `radio2` — show the settings
- `radio2 params <freq>,<bw>,<sf>,<cr>` — the second preset, e.g. `radio2 params 869.618,62.5,8,8`
- `radio2 on` / `radio2 off`
- `radio2 period <10-3600>` — seconds between windows (default `60`)
- `radio2 window <500-60000>` — ms per window (default `3000`, capped to a quarter of the period)
- `radio2 wait <0-30000>` — ms to wait for home to go quiet before skipping a window (default `2000`)
- `radio2 ttl <0-7200>` — seconds a packet may wait for the second preset (default `0` = 2 periods)
- `radio2 tx on|off` — `off` = listen only on the second preset (default `on`)
- `radio2 cross none|adverts|channels|all` — what may cross (default `all`)
- `radio2 dir in|out|both` — `in` = second preset to home, `out` = home to second preset (default `both`)
- `radio2 status` — state, seconds to the next window, queue, windows run/skipped/cut, drops
- `radio2 stats` — per-preset RX/TX counts and airtime, packets crossed in/out
- `radio2 stats reset`

A `WARN` in `radio2 status` means the window is shorter than twice the airtime
of a full-size packet on the second preset. Power saving stays awake while
`radio2` is on, and `tempradio` pauses it.

## Companion Receive Filter (Companion Only)

The DMC companion firmware has its own `filter` command that keeps junk and unwanted channel messages out of the app. It is sent through the app's command console (`CMD_RUN_CLI_COMMAND`), USB serial, or remote CLI. Settings are persisted to `/cfilter.json`. Disabled by default; direct and addressed traffic is never filtered.

Find more information in [companion_filter_reference.md](companion_filter_reference.md)

**Usage:**
- `filter` — status: `> Filter on: Hidden [ Malformed: N | Age: N | Path: N | Sender: N | Text: N ]`
- `filter help`
- `filter on` / `filter off`
- `filter reset` — restore the defaults (counters are not affected)
- `filter malformed` / `filter malformed <on|off>` — drop group text with a bad timestamp, empty text or invalid UTF-8, on every channel the companion holds
- `filter age` / `filter age <minutes>|off` — drop group text stamped more than this many minutes in the past or future (1–10080)
- `filter echo` / `filter echo <minutes>|off`: hide a channel message that was already shown in the last minutes with the same sender and text (1–1440)
- `filter path list|add|remove <hex>` — drop flood adverts and group traffic relayed by a repeater whose ID starts with the prefix (2–8 hex digits, up to 8)
- `filter sender list [from]|add <name> [secs] [prob]|remove <name>|clear`: hide group text by sender (`Bot*` = prefix)
- `filter text list [from]|add <pattern> [secs] [prob]|remove <pattern>|clear`: hide group text by content (`^` = start of message)
- `filter rules`: rules in use, rules that fit and longest pattern, same reply as the repeater. ESP32: 64 sender and 64 text rules; nRF52: 16 and 32; STM32: 8 and 8 (15 and 23 characters)
- `filter stats malformed|age|path|sender|text` — what each setting filtered, in the same formats as the repeater filter

**Note:** Malformed, age and path filtering *drop* a packet: with repeat enabled it is not repeated either. Sender and text rules only *hide* it: it is still repeated for others.

---

## Companion SNMP, OTA and MAC (Companion Only)

DMC companion builds that can join Wi-Fi (ESP32 `*_companion_radio_wifi`, and the ESP32 `*_companion_radio_ble` boards with Wi-Fi) have an SNMP agent and pull OTA from the DutchMeshCore OTA server. Sent through the app's command console, USB serial or remote CLI. Settings are persisted to `/cnet.json`.

Find more information in [companion_snmp_ota_reference.md](companion_snmp_ota_reference.md)

**Usage:**
- `get snmp` / `set snmp <on|off>` — read-only SNMPv2c agent on UDP 161, off by default; same OID layout as the observer firmware
- `get snmp.status` — `off`, `on, waiting for Wi-Fi` or `running on udp/161`
- `get snmp.community` / `set snmp.community <text>` — default `public`; not readable over remote CLI
- `ota check` — is a newer build published for this board?
- `ota update` — check, then download, flash and reboot (HTTPS, verified)
- `ota status` — `idle`, `starting` or the last failure
- `ota branch` / `ota branch <stable|dev|default>` — the OTA channel
- `get mac` / `get wifi.mac` / `get ble.mac` — factory MAC addresses (every ESP32 build; `n/a` elsewhere)

**Note:** An update with a different partition table, or on a board without a second app slot, needs a USB flash. Boards with 4 MB flash (ThinkNode M2/M5, Xiao C3, LilyGo T-LoRa V2.1) have no OTA.

---

## Configuration

### Radio

#### View or change this node's radio parameters
**Usage:**
- `get radio`
- `set radio <freq>,<bw>,<sf>,<cr>`

**Parameters:**
- `freq`: Frequency in MHz
- `bw`: Bandwidth in kHz
- `sf`: Spreading factor (5-12)
- `cr`: Coding rate (5-8)

**Set by build flag:** `LORA_FREQ`, `LORA_BW`, `LORA_SF`, `LORA_CR`

**Default:** `869.618,62.5,8,5`

**Note:** Requires reboot to apply

**Notes:** These settings control the setup of the radio parameters.
Refer to the node's manual for the correct settings to use.
**Setting a value too high or too low may violate the laws in your country.**

---

#### View or change this node's transmit power
**Usage:**
- `get tx`
- `set tx <dbm>`

**Parameters:**
- `dbm`: Power level in dBm (1-22)

**Set by build flag:** `LORA_TX_POWER`

**Default:** Varies by board

**Notes:** This setting only controls the power level of the LoRa chip. Some nodes have an additional power amplifier stage which increases the total output.
Refer to the node's manual for the correct setting to use.
**Setting a value too high may violate the laws in your country.**

---

#### Change the radio parameters for a set duration
**Usage:** 
- `tempradio <freq>,<bw>,<sf>,<cr>,<timeout_mins>`

**Parameters:**
- `freq`: Frequency in MHz (300-2500)
- `bw`: Bandwidth in kHz (7.8-500)
- `sf`: Spreading factor (5-12)
- `cr`: Coding rate (5-8)
- `timeout_mins`: Duration in minutes (must be > 0)

**Notes:** These settings control the setup of the radio parameters.
Refer to the node's manual for the correct settings to use.
**Setting a value too high or too low may violate the laws in your country.**

**Note:** This is not saved to preferences and will clear on reboot

---

#### View or change this node's frequency
**Usage:**
- `get freq`
- `set freq <frequency>`

**Parameters:**
- `frequency`: Frequency in MHz

**Default:** `869.618`

**Note:** Requires reboot to apply
**Serial Only:** `set freq <frequency>`

---

#### View or change this node's rx boosted gain mode (SX12xx and LR1110, v1.14.1+)
**Usage:**
- `get radio.rxgain`
- `set radio.rxgain <state>`

**Parameters:**
  - `state`: `on`|`off`

**Default:** `on`

**Temporary Note:** If you upgraded from an older version to 1.14.1 without erasing flash, this setting is `off` because of [#2118](https://github.com/meshcore-dev/MeshCore/issues/2118)

---

#### View or change the receive duty cycle (rx power save)
**Usage:**
- `get radio.rxps`
- `set radio.rxps <level>`

**Parameters:**
- `level`: `off`, or `1` (most margin) to `3` (most saving)

**Default:** `off`

**Notes:**
- SX1262, SX1268 and LLCC68 only. Other radios reply `unsupported`. Applies immediately.
- The radio sleeps between short listen windows. The window is computed from SF, bandwidth and preamble so a preamble is always caught. At SF9 and above there is little or no room to sleep.
- Nodes on firmware older than v1.16 send a shorter preamble at SF7/8, and their packets can be missed.
- See [rx_power_save.md](rx_power_save.md) for the math, figures and trade-offs.

---

#### View or change the LoRa FEM receive-path gain state on supported boards
**Usage:**
- `get radio.fem.rxgain`
- `set radio.fem.rxgain <state>`

**Parameters:**
- `state`: `on`|`off`

**Notes:**
- This controls the external LoRa FEM receive-path LNA where the board supports it.
- This is separate from `radio.rxgain`, which controls the radio chip receive gain mode.
- On a repeater a successful change restarts the noise floor estimate once the radio is idle, so it follows the change in gain at once instead of staying at the old level.

---

#### View or change the LoRa FEM transmit-path gain state on supported boards
**Usage:**
- `get radio.fem.txgain`
- `set radio.fem.txgain <state>`

**Parameters:**
- `state`: `on`|`off`

**Notes:**
- This controls a software-selectable external LoRa FEM transmit gain where the board supports it.
- On Station G3, remove the PA PL1 jumper to allow software control. `on` selects PA PL1 high/short and `off` selects PA PL1 low/open. The PA PL2 hardware jumper determines whether this switches between power levels 1/3 or 2/4.
- Select an operating level and SX1262 transmit power that comply with local RF limits and the Station G3 power-supply requirements.
- The setting is saved immediately, but on Station G3 the level is applied to the hardware at the start of the next transmit, so that the PA supply rail is never re-targeted while the PA is being driven. `get` reports the configured state, which may lead the hardware until the node next transmits.

---

#### View the fan state, or change how it is driven, on supported boards
**Usage:**
- `get fan`
- `set fan <mode>`
- `set fan.lo <celsius>`
- `set fan.hi <celsius>`

**Parameters:**
- `mode`: `on`|`off`|`auto`
- `celsius`: `fan.lo` is 0-100 and must be below `fan.hi`; `fan.hi` is at most 120 and must be above `fan.lo`

**Default:** `auto`, with `fan.lo` 30 and `fan.hi` 36

**Notes:**
- Currently the T-Beam 1W, the only board with a fan under software control.
- `get fan` reports the mode, the measured temperature, whether the fan is running, and the remaining cooldown, e.g. `> auto 52.4C fan=on cd=18s`. The temperature reads `n/a` when the NTC value is implausible.
- In `auto` the fan starts at `fan.hi` and stops at `fan.lo`; the gap between them is what keeps it from chattering around one threshold.
- `fan.lo` and `fan.hi` are set-only: `get fan` reports the mode and current state, not the thresholds.

---

#### View or change extra side-detector spreading factors (LR2021 only)
**Usage:**
- `get extra.sf`
- `set extra.sf <sf1> [<sf2> <sf3>]`

**Parameters:**
- `sf1`, `sf2`, `sf3`: Up to 3 space-separated spreading factors for LR2021 side detectors

**Notes:**
- Only available on builds with `USE_LR2021` defined.
- `get extra.sf` prints the configured spreading factors as a comma-separated list, or `No extra SF configured` if none are set.

---

### System

#### View or change this node's name
**Usage:**
- `get name`
- `set name <name>`

**Parameters:**
- `name`: Node name

**Set by build flag:** `ADVERT_NAME`

**Default:** Varies by board

**Note:** Advertised names can use up to 23 bytes when location is included and 31 bytes otherwise. Emoji and Unicode characters may take more than one byte. Names that exceed the available advert space are truncated at a valid UTF-8 code point boundary.

---

#### View or change this node's latitude
**Usage:**
- `get lat`
- `set lat <degrees>`

**Set by build flag:** `ADVERT_LAT`

**Default:** `0`

**Parameters:**
- `degrees`: Latitude in degrees

---

#### View or change this node's longitude
**Usage:**
- `get lon`
- `set lon <degrees>`

**Set by build flag:** `ADVERT_LON`

**Default:** `0`

**Parameters:**
- `degrees`: Longitude in degrees

---

#### View or change this node's identity (Private Key)
**Usage:**
- `get prv.key`
- `set prv.key <private_key>`

**Parameters:**
- `private_key`: Private key in hex format (64 hex characters)

**Serial Only:**
- `get prv.key`: Yes
- `set prv.key`: No

**Note:** Requires reboot to take effect after setting

---

#### Change this node's admin password
**Usage:**
- `password <new_password>`

**Parameters:**
- `new_password`: New admin password

**Set by build flag:** `ADMIN_PASSWORD`

**Default:** `password`

**Note:** Command reply echoes the updated password for confirmation.

**Note:** Any node using this password will be added to the admin ACL list.

---

#### View or change this node's guest password
**Usage:**
- `get guest.password`
- `set guest.password <password>`

**Parameters:**
- `password`: Guest password

**Set by build flag:** `ROOM_PASSWORD` (Room Server only)

**Default:** `<blank>`

---

#### View or change this node's read-only password
**Usage:**
- `get ro.password`
- `set ro.password <password>`
- `set ro.password` (clears it)

**Parameters:**
- `password`: Read-only password, must differ from the admin and guest passwords

**Default:** `<blank>` (read-only logins disabled)

**Note:** Repeater and Sensor only. Logins with this password get the read-only role (full telemetry, subscriptions) but are not saved to the ACL, so changing it revokes access after the next reboot. On a sensor, location is withheld from these logins.

**Note:** On a sensor, a blank guest password disables guest logins.

---

#### View or change this node's owner info
**Usage:**
- `get owner.info`
- `set owner.info <text>`

**Parameters:**
- `text`: Owner information text

**Default:** `<blank>`

**Note:** `|` characters are translated to newlines

**Note:** An app gets the firmware version, node name and owner info in one answer of at most 163 bytes. If they are longer together, the end of the owner info is left out of the answer. `get owner.info` shows the whole text.

**Note:** Requires firmware 1.12+

---

#### Fine-tune the battery reading
**Usage:**
- `get adc.multiplier`
- `set adc.multiplier <value>`

**Parameters:**
- `value`: ADC multiplier (0.0-10.0)

**Default:** `0.0` (value defined by board)

**Note:** Returns "Error: unsupported by this board" if hardware doesn't support it

---

#### View this node's public key
**Usage:** `get public.key`

---

#### View this node's firmware version
**Usage:** `ver`

---

#### View this node's configured role
**Usage:** `get role`

---

#### View or change this node's power saving flag (Repeater Only)
**Usage:**
- `powersaving`
- `powersaving on`
- `powersaving off`

**Parameters:** 
- `on`: enable power saving
- `off`: disable power saving

**Default:** `off`

**Note:** When enabled, device enters sleep mode between radio transmissions

---

#### View or change the CPU clock (ESP32)
**Usage:**
- `get cpu.freq`
- `set cpu.freq <mhz>`

**Parameters:**
- `mhz`: `default`, `80`, `160` or `240` (`240` not on ESP32-C3/C6/H2)

**Default:** `default` (the clock the firmware was built with)

**Notes:**
- ESP32 only. Other boards reply `unsupported`. Applies immediately and again at boot.
- Observer (MQTT) builds refuse `80`: WiFi, TLS broker sessions and the web config server need `160` or more. A stored `80` is ignored there at boot.
- See [rx_power_save.md](rx_power_save.md).

---

### Routing

#### View or change this node's repeat flag
**Usage:**
- `get repeat`
- `set repeat <state>`

**Parameters:**
  - `state`: `on`|`off`

**Default:** `on`

---

#### View or change this node's advert path hash size
**Usage:**
- `get path.hash.mode`
- `set path.hash.mode <value>`

**Parameters:**
- `value`: Path hash size (0-2)
  - `0`: 1 Byte hash size (256 unique ids)[64 max flood]
  - `1`: 2 Byte hash size (65,536 unique ids)[32 max flood]
  - `2`: 3 Byte hash size (16,777,216 unique ids)[21 max flood]
  - `3`: DO NOT USE (Reserved) 

**Default:** `0`

**Note:** the 'path.hash.mode' sets the low-level ID/hash encoding size used when the repeater adverts. This setting has no impact on what packet ID/hash size this repeater forwards, all sizes should be forwarded on firmware >= 1.14. This feature was added in firmware 1.14

**Temporary Note:** adverts with ID/hash sizes of 2 or 3 bytes may have limited flood propagation in your network while this feature is new as v1.13.0 firmware and older will drop packets with multibyte path ID/hashes as only 1-byte hashes are supported. Consider your install base of firmware >=1.14 has reached a criticality for effective network flooding before implementing higher ID/hash sizes. 

---

#### View or change this node's loop detection
**Usage:**
- `get loop.detect`
- `set loop.detect <state>`

**Parameters:**
- `state`: 
  - `off`: no loop detection is performed
  - `minimal`: packets are dropped if repeater's ID/hash appears 4 or more times (1-byte), 2 or more (2-byte), 1 or more (3-byte)
  - `moderate`: packets are dropped if repeater's ID/hash appears 2 or more times (1-byte), 1 or more (2-byte), 1 or more (3-byte)
  - `strict`: packets are dropped if repeater's ID/hash appears 1 or more times (1-byte), 1 or more (2-byte), 1 or more (3-byte)
  
**Default:** `off`

**Note:** When it is enabled, repeaters will now reject flood packets which look like they are in a loop. This has been happening recently in some meshes when there is just a single 'bad' repeater firmware out there (probably some forked or custom firmware). If the payload is messed with, then forwarded, the same packet ends up causing a packet storm, repeated up to the max 64 hops. This feature was added in firmware 1.14

**Example:** If preference is `loop.detect minimal`, and a 1-byte path size packet is received, the repeater will see if its own ID/hash is already in the path. If it's already encoded 4 times, it will reject the packet.  If the packet uses 2-byte path size, and repeater's own ID/hash is already encoded 2 times, it rejects. If the packet uses 3-byte path size, and the repeater's own ID/hash is already encoded 1 time, it rejects. 

---

#### View or change the retransmit delay factor for flood traffic
**Usage:**
- `get txdelay`
- `set txdelay <value>`

**Parameters:**
- `value`: Transmit delay factor (0-2)

**Default:** `0.5`

**Note:** When multiple nearby repeaters all hear the same flood packet, each waits a random amount of time before retransmitting to avoid simultaneous collisions. This factor scales the size of that random window. Higher values reduce collision risk at the cost of added latency. `0` disables the window entirely.

---

#### View or change the retransmit delay factor for direct traffic
**Usage:**
- `get direct.txdelay`
- `set direct.txdelay <value>`

**Parameters:**
- `value`: Direct transmit delay factor (0-2)

**Default:** `0.3` (Repeater) - `0.2` (Room Server, Sensor)

**Note:** Same collision-avoidance random window as `txdelay`, but applied to direct (non-flood, routed) traffic. The default is lower because direct packets are addressed to a specific next hop, so far fewer nodes compete to retransmit them.

---

#### [Experimental] View or change the processing delay for received traffic
**Usage:**
- `get rxdelay`
- `set rxdelay <value>`

**Parameters:**
- `value`: Receive delay base (0-20)

**Default:** `0.0`

**Note:** When enabled, repeaters that received a flood packet with a weak signal are held in a delay queue before processing, while those that received it with a strong signal process it immediately. This gives strong-signal paths forwarding priority. By the time weak-signal nodes process their copy, the packet may have already propagated and will be suppressed as a duplicate, reducing redundant retransmissions.

---

#### View or change the duty cycle limit
**Usage:**
- `get dutycycle`
- `set dutycycle <value>`
- `set dutycycle auto`

**Parameters:**
- `value`: Duty cycle percentage (1-100), or `auto` to follow the regulatory limit of the configured frequency

**Default:** `auto`

In `auto` the limit comes from the sub-band the node is tuned to, and it is
re-derived as soon as `set freq` or `set radio` changes that frequency. The
table only covers the 863-870 MHz SRD band of ETSI EN 300 220-2; on any other
frequency `auto` means no limit.

| Sub-band (MHz) | Limit |
| --- | --- |
| 863.0 - 865.0 | 0.1% |
| 865.0 - 868.0 | 1% |
| 868.0 - 868.6 | 1% |
| 868.7 - 869.2 | 0.1% |
| 869.4 - 869.65 | 10% |
| 869.7 - 870.0 | 1% |
| gaps between the rows above | 0.1% |

A frequency exactly on a boundary takes the lower of the two sub-bands.

Setting an explicit percentage, or setting `af`, turns `auto` off and that
value stays in force until `set dutycycle auto` restores it. `get dutycycle`
reports which of the two is active.

**Examples:**
- `set dutycycle auto` — follow the sub-band of the configured frequency (default)
- `set dutycycle 100` — no duty cycle limit
- `set dutycycle 50` — 50% duty cycle
- `set dutycycle 10` — 10% duty cycle
- `set dutycycle 1` — 1% duty cycle

> **Note:** Added in firmware v1.15.0. `auto`, and the default changing from 50% to `auto`, added in the DMC fork.

---

#### Duty-cycle region gating

Autonomously sheds inter-region flood traffic when this repeater is transmitting a
large share of the time, protecting the local cluster during high-traffic or disruption
events — no admin access needed once configured. Opt-in and **off by default**.

It reuses the existing [Region Management](#region-management-v110) hierarchy.
When the TX duty cycle rises above the threshold, regions are gated from the
outermost layer inward — the wildcard `*` first, then the broadest named regions
— always keeping the innermost cluster and the operator's home region open. As
the duty cycle falls below `threshold − hysteresis`, regions re-open
inside-out, with a small random per-step delay so nearby repeaters don't all
recover in lockstep. The gate is transient: it is never written to the region
config, so a `region save` or a reboot mid-event can never make a deny permanent.

**Usage:**
- `set dc.gate <on|off>` — enable or disable the feature (`1`/`0` work too)
- `get dc.gate` — show whether it is on or off
- `set dc.gate.thresh <1-100>` — TX duty cycle (% of wall-clock time spent transmitting) above which gating starts
- `get dc.gate.thresh`
- `set dc.gate.hyst <0-50>` — recovery margin in percentage points: regions re-open below `(threshold − hysteresis)`
- `get dc.gate.hyst`
- `get dc.gate.status` — live TX duty cycle over the last 60 seconds, and current gate level (`level/max`)

**Defaults:** off; threshold `5`; hysteresis `2` (so recovery begins below 3%).
Keep the hysteresis below the threshold: at or above it, `threshold − hysteresis` is 0
and gated regions never re-open.

**What the percentage measures:**

`dc.gate.thresh`, `dc.gate.hyst` and the `duty` in `get dc.gate.status` are the
repeater's **true TX duty cycle**: the share of wall-clock time it spent
transmitting over the last 60 seconds (six 10-second slots). `duty 4%` means it
transmitted for about 2.4 seconds in the last minute. The gate checks the duty
cycle every 10 seconds and moves at most one region layer per check.

This is not the same as the duty-cycle limit
([`set dutycycle`](#view-or-change-the-duty-cycle-limit)). The limit applies per
hour, from an airtime reserve that refills continuously: with `dutycycle 10` the
repeater may transmit for 360 seconds per hour, and it may spend that reserve in
bursts. A burst can push the 60-second duty cycle far above the limit; once the
reserve runs low, TX pacing holds the repeater to the limit on its own.

The default of `5` is half of the 10% a repeater on the EU 869.4-869.65 MHz sub-band may
sustain. Gating starts as soon as a repeater transmits more than about 3 seconds per
minute, so inter-region floods are shed long before the 360-second reserve runs low and
the local cluster keeps most of the budget. Busy hubs may trip it in normal bursts; raise
the threshold there. Suggested thresholds:

- 10% sub-band (`dutycycle auto` around 869.5 MHz): the default `5`, or up to `10` for busy hubs.
- 1% sub-band (36 seconds per hour): `1`-`2`, with hysteresis `0`-`1`.
- No duty-cycle limit (`dutycycle 100`, or `auto` outside 863-870 MHz): `35`-`50`,
  to protect channel capacity rather than a legal budget.

> **Upgrading:** earlier DMC builds measured a percentage of the duty-cycle budget
> used, with default `70`. That value is stored under a different key and is not
> carried over: after upgrading, the threshold starts at the new default `5`.
> Re-set it if you had tuned it. Builds that already stored the previous default `35`
> keep it; run `set dc.gate.thresh 5` and `set dc.gate.hyst 2` to move to the new default.
>
> **Coming from a build before 19 October 2026, run `set dc.gate.hyst 2`**, also if you only
> turn `dc.gate` on later. Your stored hysteresis (old default `10`) is carried over, and with the
> new threshold `5` gated regions would never re-open. New nodes are not affected.

**Examples:**
- `set dc.gate on` — turn gating on
- `set dc.gate.thresh 50` — only start shedding once the repeater transmits half the time
- `set dc.gate.hyst 1` — with threshold `5`, re-open regions once the duty cycle drops below 4%
- `get dc.gate.status` — e.g. `> duty 41%, gate level 2/4`

**Notes:**
- The innermost (deepest) region layer and the configured home region are never gated.
- A repeater with no named regions (wildcard only) never gates — the wildcard *is* its local cluster.
- On observer/MQTT builds the live state is also published in the `region_gate` block of the [`filter` MQTT message](packet_filter_reference.md#region_gate).

**How it interacts with the packet filter:**

Region gating and the [packet filter](#packet-filter-repeater-only) are
complementary and run in a fixed order on each flood packet — region gating
first, the packet filter second:

1. Region gating decides whether the packet's **region** may flood at all
   (config deny **or** the transient duty-cycle gate). A gated region's packets
   are dropped here.
2. Only packets that pass then reach the packet filter, which applies its
   per-type hop/rate limits, soft cutoff and channel/source blocks.

Because a region-gated packet is dropped *before* the filter sees it, the two
never double-count: region-gating drops do **not** appear in the `filter stats`
counters (watch the gate via `get dc.gate.status` or the `region_gate` MQTT
block instead). They also can't conflict — both only ever *deny* forwarding,
never re-enable it.

They shed on different axes: region gating is coarse and load-adaptive
(*whose* traffic, driven by this repeater's own TX duty cycle), while the filter
is fine-grained and policy-driven (*what* traffic, by configured limits). Running
both is defense-in-depth and recommended; just note that both shed **flood**
traffic, so on a saturated repeater they stack — keep the filter's limits for
locally-relevant types generous if you rely on region gating as the first-line
congestion response. Region gating is off by default, so enabling it layers on
top of an existing filter configuration without disturbing it. Directed
(non-flood) traffic is never region-gated.

**Notes:** Refer to the node's manual for the correct settings to use.
**Setting a value too high may violate the laws in your country.**

---

#### Battery gate (repeater only)

Stops this repeater relaying other nodes' traffic when its battery runs low, and
starts relaying again by itself once the battery has recovered. While suspended
the repeater stays reachable: it keeps advertising, accepts admin logins, answers
CLI and status requests and reports telemetry. Only relaying (flood and direct)
stops. Opt-in and **off by default**; when off, no extra battery readings are
taken and the repeater behaves exactly as before.

**Usage:**
- `set bat.gate <on|off>` — enable or disable the feature (`1`/`0` work too)
- `get bat.gate` — show whether it is on or off
- `set bat.gate.cut <mV>` — suspend relaying below this battery voltage (at least 2000, and below `bat.gate.resume`)
- `get bat.gate.cut`
- `set bat.gate.resume <mV>` — resume relaying at or above this voltage (above `bat.gate.cut`, at most 30000)
- `get bat.gate.resume`
- `get bat.gate.status` — on/off, state, last reading, thresholds, seconds in the current state, how often it suspended and how many packets it held back

**Defaults:** off; cut `3400` mV; resume `3600` mV (a single Li-ion cell). Set
your own values for LiFePO4 or multi-cell packs.

**How it decides:**

The battery is read every 10 seconds. The repeater suspends after 6 readings in a
row (one minute) below the cut, and resumes after 6 readings in a row at or above
the resume voltage. A reading between the two thresholds changes nothing, and any
reading that breaks a run starts the count again, so a voltage sag while
transmitting or a short charging spike never flips the state.

Boards without a battery reading (they report below 1000 mV) never suspend;
`get bat.gate.status` then shows `no battery reading`. If the reading disappears
while suspended, the repeater resumes relaying rather than staying deaf.

**Examples:**
- `set bat.gate on`
- `set bat.gate.cut 3200` then `set bat.gate.resume 3500` — LiFePO4-style thresholds
- `get bat.gate.status` — e.g. `> on, suspended, 3381 mV, cut 3400/resume 3600 mV, for 1260s, suspended 1x, held 412`

**Notes:**
- When moving both thresholds up, set `bat.gate.resume` first; moving both down, set `bat.gate.cut` first (the resume voltage must always stay above the cut).
- The gate runs after the hop limits, region checks and loop detection, and before the [packet filter](#packet-filter-repeater-only). `held` therefore counts only packets the repeater would otherwise have relayed (before filtering); they do **not** appear in `filter stats`, and a suspended repeater spends none of the filter's rate budget. It is independent of [duty-cycle region gating](#duty-cycle-region-gating); both only ever deny relaying.
- While suspended, the "disabled" bit in the features byte of the repeater's anonymous clock reply is set, the same as with `set repeat off`.
- With the gate on, `stats-core` gains `"bat_gate":"forwarding"|"suspended"` and `"bat_gate_held":<count>`. `clear stats` resets the held and suspended counts, not the state.
- Turning the gate off while suspended resumes relaying at once. After a reboot the repeater starts relaying and suspends again after a minute if the battery is still low.
- On observer/MQTT builds the live state is published in the `battery_gate` block of the [`filter` MQTT message](packet_filter_reference.md#battery_gate), and the settings in the `battery_gate` block of the `config` message.
- With SNMP, a repeater registers `.11.x.0` under the DMC base: `.11.1` on (0/1), `.11.2` suspended (0/1), `.11.3` last reading in mV (`0` when off or no reading), `.11.4` cut mV, `.11.5` resume mV (Integer), `.11.6` times suspended and `.11.7` packets held (Counter32).

---

#### View or change the airtime factor (duty cycle limit)
> **Deprecated** as of firmware v1.15.0. Use [`get/set dutycycle`](#view-or-change-the-duty-cycle-limit) instead.

**Usage:**
- `get af`
- `set af <value>`

**Parameters:**
- `value`: Airtime factor (0-9). After each transmission, the repeater enforces a silent period of approximately the on-air transmission time multiplied by the value. This results in a long-term duty cycle of roughly 1 divided by (1 plus the value). For example:
  - `af = 1` → ~50% duty
  - `af = 2` → ~33% duty
  - `af = 3` → ~25% duty
  - `af = 9` → ~10% duty
  You are responsible for choosing a value that is appropriate for your jurisdiction and channel plan (for example EU 868 Mhz 10% duty cycle regulation).

  Setting `af` turns off `set dutycycle auto`. `get af` reports the factor
  that is actually in force, so while `dutycycle` is on `auto` it reports the
  one derived from the frequency rather than the stored value.

**Default:** `1.0`, used only while `dutycycle` is not on `auto`

---

#### View or change the local interference threshold
**Usage:**
- `get int.thresh`
- `set int.thresh <value>`

**Parameters:**
- `value`: Interference threshold value

**Default:** `0.0`

---

#### Enable or disable hardware Channel Activity Detection (CAD)
**Usage:**
- `get cad`
- `set cad <on|off>`

**Description:** When enabled, the radio performs a hardware Channel Activity Detection scan before transmitting and defers if the channel is busy. Runs independently of `int.thresh` — either, both, or none may be active.

**Parameters:**
- `on|off`: Enable or disable hardware CAD

**Default:** `off`

---

#### View or change the AGC Reset Interval
**Usage:**
- `get agc.reset.interval`
- `set agc.reset.interval <value>`

**Parameters:**
- `value`: Interval in seconds, 0-1020, rounded down to a multiple of 4 (17 becomes 16). 0 to disable.

**Default:** `0.0`

---

#### View or change the radio watchdog interval
**Usage:**
- `get radio.watchdog`
- `set radio.watchdog <minutes>`

**Parameters:**
- `minutes`: `0` to disable, or `1-120` minutes

**Default:** `5`

**Note:** On quiet meshes, increasing this can reduce false recoveries when no traffic is expected.

---

#### View or change the display timeout
**Usage:**
- `get display.timeout`
- `set display.timeout <seconds>`

**Parameters:**
- `seconds`: `0` to keep the display on permanently, or `1-3600` seconds of inactivity before it blanks

**Default:** `60`

**Note:** Observer builds with a display only. The change applies immediately and restarts the
countdown. Tap the panel or press the USER button to wake or blank it by hand.

---

#### Rotate the display 180 degrees
**Usage:**
- `get display.flip`
- `set display.flip <state>`

**Parameters:**
- `state`: `0`/`off` (as built) or `1`/`on` (rotated 180 degrees)

**Default:** `0`

**Note:** Observer builds with a display only, for a board mounted the other way up. This is
persisted config, so it survives a firmware update - a node that looks upside down after an
update may simply still be carrying `display.flip 1`. The boot log reports the current state.

---

#### Enable or disable Multi-Acks support
**Usage:**
- `get multi.acks`
- `set multi.acks <state>`

**Parameters:**
- `state`: `0` (disable) or `1` (enable)

**Default:** `0`

---

#### View or change the flood advert interval
**Usage:**
- `get flood.advert.interval`
- `set flood.advert.interval <hours>`

**Parameters:**
- `hours`: Interval in hours (3-168)

**Default:** `47` (Repeater, Room Server) - `0`, disabled (Sensor)

---

#### View or change the zero-hop advert interval
**Usage:**
- `get advert.interval`
- `set advert.interval <minutes>`

**Parameters:**
- `minutes`: Interval in minutes rounded down to the nearest multiple of 2 (61 becomes 60) (60-240)

**Default:** `2` on a factory-fresh node, then `0` (disabled) once configured.

**Note:** A new install ships with a 2 minute zero-hop advert interval. Saving
any setting resets an interval below the 60 minute minimum to `0`, on the
assumption that the node has now been deliberately configured. To keep zero-hop
adverts running, set an explicit value in the 60-240 range.

---

#### Limit the number of hops for a flood message
**Usage:**
- `get flood.max`
- `set flood.max <value>`

**Parameters:**
- `value`: Maximum flood hop count (0-64)

**Default:** `64`

---

#### Limit the number of hops for an unscoped flood message
**Usage:**
- `get flood.max.unscoped`
- `set flood.max.unscoped <value>`

**Parameters:**
- `value`: Maximum flood hop count (0-64) for a packet without a scope (no region set)

**Default:** `64` - (`0xFF` indicates it hasn't been set, will track flood.max until it is.)

**Note:** An alternative to `region denyf *`, setting `flood.max.unscoped` to a lower value such as `3` would allow for local unscoped messages to propagate, while preventing noisy neighbors from flooding a local region.

---

#### Limit the number of hops for an advert flood message
**Usage:**
- `get flood.max.advert`
- `set flood.max.advert <value>`

**Parameters:**
- `value`: Maximum flood hop count (0-64) for an advert packet

**Default:** `8`

---

### ACL

#### Add, update or remove permissions for a companion
**Usage:** 
- `setperm <pubkey> <permissions>`

**Parameters:**
- `pubkey`: Companion public key
- `permissions`: 
  - `0`: Guest
  - `1`: Read-only
  - `2`: Read-write
  - `3`: Admin

**Note:** Removes the entry when `permissions` is omitted

---

#### View the current ACL
**Usage:** 
- `get acl`

**Serial Only:** Yes

---

#### View or change this room server's 'read-only' flag
**Usage:**
- `get allow.read.only`
- `set allow.read.only <state>`

**Parameters:**
- `state`: `on` (enable) or `off` (disable)

**Default:** `off`

---

### Region Management (v1.10.+)

#### Bulk-load region lists
**Usage:** 
- `region load`
- `region load <name> [flood_flag]`

**Parameters:**
- `name`: A name of a region. `*` represents the wildcard region

**Note:** `flood_flag`: Optional `F` to allow flooding

**Note:** Indentation creates parent-child relationships (max 8 levels)

**Note:** `region load` with an empty name will not work remotely (it's interactive)

---

#### Save any changes to regions made since reboot
**Usage:** 
- `region save`

---

#### Allow a region
**Usage:** 
- `region allowf <name>`

**Parameters:** 
- `name`: Region name (or `*` for wildcard)

**Note:** Setting on wildcard `*` allows packets without region transport codes

---

#### Block a region
**Usage:** 
- `region denyf <name>`

**Parameters:** 
- `name`: Region name (or `*` for wildcard)

**Note:** Setting on wildcard `*` drops packets without region transport codes

---

#### Show information for a region
**Usage:** 
- `region get <name>`

**Parameters:**
- `name`: Region name (or `*` for wildcard)

---

#### View or change the home region for this node
**Usage:** 
- `region home`
- `region home <name>`

**Parameters:**
- `name`: Region name

---

#### View or change the default scope region for this node
**Usage:** 
- `region default`
- `region default {name|<null>}`

**Parameters:**
- `name`: Region name,  or <null> to reset/clear

---

#### Create a new region
**Usage:** 
- `region put <name> [parent_name]`

**Parameters:**
- `name`: Region name
- `parent_name`: Parent region name (optional, defaults to wildcard)

**Note:** In firmware **v1.15.0** and later, `region put` enables flooding for that region by default (you do not need a separate `region allowf <name>` after each `put`). On **v1.14.0** and earlier, new regions may still require `region allowf` for flooding—see [`region allowf`](#allow-a-region).

---

#### Define region hierarchy (single line)
**Usage:**
- `region def <token> [<token> ...]`

**Parameters (tokens):** Space-separated. A logical **cursor** starts at the wildcard `*`.

- **`name`** — Create `name` as a child of the current cursor (equivalent to `region put name` with the cursor as parent). Cursor moves to `name`.
- **`name|jump`** *(or `name,jump`)* — Create `name` as a child of the current cursor, then move the cursor to `jump` (must already exist on the node, or have been created earlier in this command). `jump` is **not** the parent of `name`; use this form to pop back up and start another branch.

**Behavior:** Each created region defaults to flood-allowed (same as `region put`). The reply is the resulting region tree (same format as bare `region`); review it before running `region save` to persist. On error, the reply is `Err - ...` and any regions placed before the failure remain on the node, just like a partial chain of `region put`.

**Existing regions:** `region def` does not clear the existing tree — if a name already exists, its parent is updated to the current cursor; otherwise a new region is created. To start from scratch, `region remove` the unwanted regions first.

**Limits:** Repeater serial accepts one line up to **160 characters**. For larger trees, split across multiple `region def` commands; the cursor resets to `*` between commands, so lead the next command with `child|ancestor` to reposition. Each token splits at most once on `|` — `region def a|b|c|d` is not a flat-list shorthand; see the flat-list example below.

**Example — linear chain** (each token becomes a child of the previous):
```
region def a b c d e
region save
```

**Example — branched tree** (equivalent to `region put a`, `region put b a`, `region put c b`, `region put d c`, `region put e b`, `region put f e`):
```
region def a b c d|b e f
region save
```

**Example — error and partial state:**
```
region def a b c|nope d
```
The reply is `Err - unknown jump: nope`. `a`, `b`, and `c` were placed before the failure; `d` was not. Run `region` to inspect, then re-run with a corrected jump or repair with `region remove` / `region put`.

**Example — flat list** (each region a child of `*`). Use `|*` after each token to pop the cursor back to the root before the next token:
```
region def a|* b|* c|* d|* e|* f
region save
```

---

#### Remove a region
**Usage:** 
- `region remove <name>`

**Parameters:**
- `name`: Region name

**Note:** Must remove all child regions before the region can be removed 

---

#### View all regions
**Usage:** 
- `region list <filter>`

**Serial Only:** Yes

**Parameters:**
- `filter`: `allowed`|`denied`

**Note:** Requires firmware 1.12+

---

#### Dump all defined regions and flood permissions
**Usage:** 
- `region`

**Serial Only:** For firmware older than 1.12.0

---

### Region Examples

**Example 1: Using F Flag with Named Public Region**
```
region load
#Europe F
<blank line to end region load>
region save
```

**Explanation:**
- Creates a region named `#Europe` with flooding enabled
- Packets from this region will be flooded to other nodes

---

**Example 2: Using Wildcard with F Flag**
```
region load 
* F
<blank line to end region load>
region save
```

**Explanation:**
- Creates a wildcard region `*` with flooding enabled
- Enables flooding for all regions automatically
- Applies only to packets without transport codes

---

**Example 3: Using Wildcard Without F Flag**
```
region load 
*
<blank line to end region load>
region save
```
**Explanation:**
- Creates a wildcard region `*` without flooding
- This region exists but doesn't affect packet distribution
- Used as a default/empty region

---

**Example 4: Nested Public Region with F Flag**
```
region load 
#Europe F
  #UK
    #London
    #Manchester
  #France
    #Paris
    #Lyon
<blank line to end region load>
region save
```

**Explanation:**
- Creates `#Europe` region with flooding enabled
- Adds nested child regions (`#UK`, `#France`)
- All nested regions inherit the flooding flag from parent

---

**Example 5: Wildcard with Nested Public Regions**
```
region load 
* F
  #NorthAmerica
    #USA
      #NewYork
      #California
    #Canada
      #Ontario
      #Quebec
<blank line to end region load>
region save
```

**Explanation:**
- Creates wildcard region `*` with flooding enabled
- Adds nested `#NorthAmerica` hierarchy
- Enables flooding for all child regions automatically
- Useful for global networks with specific regional rules

---
### GPS (When GPS support is compiled in)

#### View GPS state
**Usage:**
- `gps`

**Note:** Reports the requested state, receiver activity, last-fix status (last fix gives number of sats and how long ago was the fix), and mode. In periodic mode, `waiting` means the receiver is off between acquisitions; the last fix remains available. `off(hw)` means a hardware GPS switch is off.

---

#### Change GPS state
**Usage:**
- `gps <state>`

**Parameters:**
- `state`: `on`|`off`

**Default:** `off`, except on boards built with `GPS_DEFAULT_ON` (SenseCAP Solar), where the first boot turns it `on`. That includes nodes upgraded from older firmware. A later `gps off` is kept across reboots.

---

#### View or change the GPS acquisition period
**Usage:**
- `gps period`
- `gps period <value>`

**Parameters:**
- `value`: `0` for continuous tracking, or a period. The value can be postfixed with `s`, `m`, `h` or `d` to specify the unit (seconds by default).

**Note:** A periodic acquisition stops after receiving a valid fix, then resumes after the configured period. Without a fix it stops after 5 minutes (`GPS_PERIODIC_ACQUISITION_TIMEOUT_MS`), or, until the first fix since boot, after the first fix timeout (see `gps firstfix`).

---

#### View or change the first fix timeout
**Usage:**
- `gps firstfix`
- `gps firstfix <value>`

**Parameters:**
- `value`: `0` for no limit, or a duration up to `1d`. The value can be postfixed with `s`, `m`, `h` or `d` to specify the unit (seconds by default).

**Default:** `1h` (`GPS_FIRST_FIX_TIMEOUT_MS`)

**Note:** In periodic mode, limits an acquisition until the first valid fix since boot. A cold start can take much longer than the usual 5 minutes with a weak sky view; after the limit the GPS sleeps for the period and tries again. Saved with the other GPS settings.

---

#### View the last GPS fix
**Usage:**
- `gps fix`

**Output:**
- `> Fix (n sat): <lat>, <lon>`: the GPS currently has a fix.
- `> Last fix <age> ago (n sat)[, acq <time>]: <lat>, <lon>`: position of the last valid fix; `acq` is shown only while the receiver is running and shows how for how long the gps has been trying to get a fix.
- `> No fix[, acq <time>]`: no valid fix since the node started.

**Note:** Ages and durations are given in `s`, `m` or `h`.

---

#### Sync this node's clock with GPS time
**Usage:** 
- `gps sync`

---

#### On demand GPS fix
**Usage:**
- `gps once`
- `gps once -s`

**Parameters:**
- `-s`: also sync this node's clock with GPS time (as `gps sync`)

**Note:** Starts an acquisition now. If the GPS is off, it is switched and kept on until a valid fix and then turned off.

**Reply:** `OK - turning on and acquiring` (GPS was off), `OK - waking gps` (periodic mode, receiver off between acquisitions) or `OK - gps already on`. `Error, gps hw switch off` if a hardware GPS switch is off, `Error, gps once not supported`.

---

#### View GPS time to first fix statistics
**Usage:**
- `gps fix_stats`

**Output:** `> ttf:<last>/<max> ok:<n> miss:<n>`: last and maximum time between a start of the GPS and its first valid fix, then the last count of consecutive starts with a fix (`ok`) or without one (`miss`).

---

#### View GPS diagnostics
**Usage:**
- `gps diag`

---

#### GPS anti-spoofing guard (When built with `GPS_GUARD`)
With `GPS_GUARD`, a fix becomes the node's last fix (position, telemetry, adverts) only after it passes plausibility checks: a position on Earth (latitude within ±90°, longitude within ±180°), at least `GPS_GUARD_MIN_SATS` satellites, HDOP ≤ `GPS_GUARD_MAX_HDOP10`/10, inside the optional build-time region (`GPS_GUARD_LAT_MIN/MAX`, `GPS_GUARD_LON_MIN/MAX`), within the fence around the node's configured `lat`/`lon` (if set), no jump faster than `GPS_GUARD_MAX_SPEED_KMH`, and `GPS_GUARD_STABLE_FIXES` consistent fixes in a row. An unverified position is never reported.

GPS time is written to the clock only while such a fix is current, never earlier than the firmware build date, and, once the clock holds a plausible time (from the build date to 10 years after it), only within `GPS_GUARD_TIME_MAX_STEP` seconds for the first sync and within clock drift (`GPS_GUARD_TIME_DRIFT_BASE` s + `GPS_GUARD_TIME_DRIFT_PPM`) afterwards. Setting the clock manually (`time`, `clock sync`) resets that anchor. A clock outside that window (e.g. a bogus date in 2080) is corrected by the first trusted fix.

Covers serial NMEA receivers (`MicroNMEALocationProvider`).

**Usage:**
- `gps guard`: status, e.g. `> ok 7sat time ok +1s`, `> rej region time rej nofix`, `> ok 7sat time wait` (last check passed, no current trusted fix to check again, e.g. GPS asleep between periodic fixes), or `... ALERT gps-clk +3600s 75m` when a trusted fix has disagreed with the clock by the same offset for `GPS_GUARD_ALERT_MIN` minutes.
- `gps guard on`, `gps guard off`: turn the guard on or off (saved, default on). While off, every fix and GPS time is accepted and `gps guard` shows `off`.
- `gps guard accept`: while an alert is active, confirm that the GPS time is right and apply it to the clock.
- `gps fence`, `gps fence <metres>`: fence radius around the configured `lat`/`lon` (`0` = off). Default `GPS_GUARD_FENCE_M` (1000); a value set here is saved.
- `gps ref`: the reference position; follows `set lat`, `set lon` and `gps setloc`.

---

#### Set this node's location based on the GPS coordinates
**Usage:** 
- `gps setloc`

---

#### View or change the GPS advert policy
**Usage:**
- `get advert.loc`
- `set advert.loc <policy>`
- `gps advert`
- `gps advert <policy>`

**Parameters:** 
- `policy`: `none`|`share`|`prefs` 
  - `none`: don't include location in adverts
  - `share`: share gps location (from SensorManager)
  - `prefs`: location stored in node's lat and lon settings (can be different from gps value)

**Default:** `prefs`

**Note:** `gps advert` command is the old format but is only accessible when a gps is attached to the unit. It has been kept for compatibility but one should prefer using `get/set` commands instead.

---

### Sensors (When sensor support is compiled in)

#### View the list of sensors on this node
**Usage:** `sensor list [start]`

**Parameters:**
- `start`: Optional starting index (defaults to 0)

**Note:** Output format: `<var_name>=<value>\n`

---

#### View or change the value of a sensor
**Usage:** 
- `sensor get <key>`
- `sensor set <key> <value>`

**Parameters:**
- `key`: Sensor setting name
- `value`: The value to set the sensor to

---

### Bridge (When bridge support is compiled in)

#### View the compiled bridge type
**Usage:** `get bridge.type`

---

#### View or change the bridge enabled flag
**Usage:**
- `get bridge.enabled`
- `set bridge.enabled <state>`

**Parameters:**
- `state`: `on`|`off`

**Default:** `off`

---

#### Add a delay to packets routed through this bridge
**Usage:**
- `get bridge.delay`
- `set bridge.delay <ms>`

**Parameters:**
- `ms`: Delay in milliseconds (0-10000)

**Default:** `500`

---

#### View or change the source of packets bridged to the external interface
**Usage:**
- `get bridge.source`
- `set bridge.source <source>`

**Parameters:**
- `source`:
  - `logRx`: bridges received packets
  - `logTx`: bridges transmitted packets

**Default:** `logTx`

> **Note:** For MQTT bridges, use `mqtt.rx` and `mqtt.tx` instead of `bridge.source`. These provide independent per-direction control and support both RX and TX simultaneously. `bridge.source` still works as a convenience alias for MQTT (setting `bridge.source rx` sets `mqtt.rx on` + `mqtt.tx off`, and vice versa), but `mqtt.rx`/`mqtt.tx` are preferred.

---

#### View or change MQTT RX packet uplinking
**Usage:**
- `get mqtt.rx`
- `set mqtt.rx <on|off>`

**Parameters:**
- `on`: uplink received (RX) packets to MQTT brokers
- `off`: disable RX packet uplinking

**Default:** `on`

---

#### View or change MQTT TX packet uplinking
**Usage:**
- `get mqtt.tx`
- `set mqtt.tx <on|off|advert>`

**Parameters:**
- `on`: uplink all transmitted (TX) packets to MQTT brokers
- `advert`: uplink only this node's own advert packets (self-originated advertisements only — forwarded adverts from other nodes are filtered out)
- `off`: disable TX packet uplinking

**Default:** `advert` on repeaters and room servers; `on` on companion observers, which originate their own traffic

> **Note:** `mqtt.rx` and `mqtt.tx` take effect immediately — no restart required. Both can be enabled simultaneously.

---

#### View or change MQTT advert signature filtering
**Usage:**
- `get mqtt.advert.verify`
- `set mqtt.advert.verify <on|off>`

**Parameters:**
- `on`: verify the Ed25519 signature of each received advert and skip publishing any that fail (the same check the mesh applies before relaying)
- `off`: publish received adverts as heard

**Default:** `off`

> **Note:** Adverts are uploaded before the mesh validates them, so a frame corrupted over the air that still passes the LoRa CRC is published with a mangled name or location. Leaving this off keeps that corruption visible to collectors; turning it on hides it from them. Dropped adverts are counted as `badsig=` in `get mqtt.stats`. Takes effect immediately.

---

#### View or change periodic neighbors publishing (MQTT observer, PSRAM only)
**Usage:**
- `get mqtt.neighbors`
- `set mqtt.neighbors <auto|on|off>`

**Parameters:**
- `auto`: run the periodic cycle only while a slot uses a preset whose broker asks for
  neighbor data (`cascadiamesh`, `chimesh`, `comchan`, `dutchmeshcore-1`,
  `dutchmeshcore-2`, `meshat.se`, `meshcore-analyzer-eu`, `meshmapper`,
  `rflab`, `virginiamesh`) or is set with
  `mqtt<N>.neighbors on`, and publish it only to those slots
- `on`: periodically discover neighbor scopes and publish the neighbor table to every
  connected slot's `neighbors` topic
- `off`: disable periodic neighbors publishing

**Default:** `auto`

> **Note:** Requires a build with the neighbors feature compiled in (all PSRAM
> boards, plus non-PSRAM boards built with `MQTT_NEIGHBORS_WITHOUT_PSRAM`);
> elsewhere this replies `Err - neighbors not enabled in this build`. Non-PSRAM
> builds publish at most 20 neighbours per pass to bound internal-DRAM use, and
> set `truncated` with the true `total_neighbors` when the table is larger.
> The setting is read live by the mesh
> loop — no restart required; enabling it triggers a discovery on the next pass.
> In `auto`, `get mqtt.neighbors` shows `auto (active)` or `auto (inactive)`.
> While the periodic cycle runs, `get mqtt.status` gains a trailing
> `nbr: <next>/<last>` field (time to next publish, and how the last publish went).
> A manual `discover.scopes` publishes to every connected slot not set
> `mqtt<N>.neighbors off`, in any mode. Per-slot overrides are described below.
>
> Before `auto` existed the default was `off`. Nodes that never changed it upgrade to
> `auto`; so do nodes set to `off` on that older firmware, because both were stored
> as the same value. An `off` set on this firmware survives a rollback and
> re-upgrade, unless a setting is changed while the older firmware runs.

---

#### View or change neighbors for one MQTT slot (MQTT observer, PSRAM only)
**Usage:**
- `get mqtt<N>.neighbors`
- `set mqtt<N>.neighbors <auto|on|off>`

**Parameters:**
- `N`: slot number, 1–6
- `auto`: follow `mqtt.neighbors` — send when it is `on`, or when it is `auto` and this
  slot's preset asks for neighbor data
- `on`: send periodic snapshots to this slot (unless `mqtt.neighbors` is `off`)
- `off`: never send neighbor snapshots to this slot, including manual `discover.scopes`

**Default:** `auto`

> **Note:** `get` also shows whether periodic snapshots currently reach the slot, e.g.
> `> auto (periodic: yes)`. Applies live; no restart needed. Use `on` to send
> neighbors to a custom broker without sending them to every other slot.

---

#### View or change the frequency error for one MQTT slot (MQTT observer)
**Usage:**
- `get mqtt<N>.freqerror`
- `set mqtt<N>.freqerror <auto|on|off>`

**Parameters:**
- `N`: slot number, 1–6
- `auto`: send it to the DutchMeshCore brokers and the EU analyzer (`dutchmeshcore-*`,
  `meshcore-analyzer-eu`), and to no other broker, a custom one included
- `on`: send it to this slot
- `off`: do not send it to this slot

**Default:** `auto`

> **Note:** adds `"freq_error"` to the packet messages, in Hz and as text like `SNR` and
> `RSSI`, e.g. `"freq_error":"-112"`. It is our own frequency minus that of the
> transmitter, so it is above 0 when the transmitter is lower than we are. Only compare
> values of the same observer. The field is left out of sent packets, and on radios that do
> not measure it: only SX1262, SX1268, LLCC68 and SX1276 do. `get` also shows if this slot
> gets it, e.g. `> auto (sent: yes)`. Applies live; no restart needed.

---

#### View or change the neighbors publish interval (MQTT observer, PSRAM only)
**Usage:**
- `get mqtt.neighbors.interval`
- `set mqtt.neighbors.interval <hours>`

**Parameters:**
- `hours`: how often to publish the neighbor table (12–336, default 24)

**Default:** `24` (hours)

> **Note:** Out-of-range values are rejected (not clamped). Requires a PSRAM board.

---

#### Publish the node config to MQTT (MQTT observer)
**Usage:**
- `get mqtt.config`
- `set mqtt.config <on|off>`

**Parameters:**
- `on` / `1`: publish this node's configuration to the `config` MQTT topic. Anything else disables it.

**Default:** `on` for a new install. A node that upgrades keeps its saved setting, or `off` if it had none.

**Description:** Publishes the node's non-sensitive configuration as one JSON message on the `config` topic: identity and advert intervals, the radio block, repeat limits, region-gate state, battery-gate settings, `radio.rxps`, `power.cpu_freq`/`cpu_mhz`, the `clock_mesh` and `radio2` settings, `fleet.enabled`, and the region/scope table. No credentials, keys, or WiFi settings are included; `owner_key` is a public key. It does include the owner info, and the location if the node already shares that in its adverts. Only slots whose `mqtt<N>.extras` includes `config` get it; by default those are the `dutchmeshcore-*`, `meshcore-analyzer-eu` and `custom` presets. To turn it off: `set mqtt.config off`, or for one broker `set mqtt<N>.extras none`. Stored in `/mqtt.json`.

---

#### View or change the filter-stats publish interval (MQTT observer)
**Usage:**
- `get mqtt.filter.interval`
- `set mqtt.filter.interval <seconds>`

**Parameters:**
- `seconds`: how often to publish the packet-filter drop statistics to the `filter` MQTT topic. `0` disables the topic; any other value is clamped into the 60–600 s band.

**Default:** `60` (seconds)

**Description:** Publishes the full packet-filter drop-counter set plus per-type configuration as one JSON message on the `filter` topic, for live analyzer monitoring. See [packet_filter_reference.md](packet_filter_reference.md#publishing-statistics-over-mqtt-observer-builds). Changing it restarts the bridge. Stored in `/mqtt.json`.

---

#### Recover one MQTT broker (Observer only)

Use `mqtt1 recover` to request one reconnect for slot 1. Substitute the affected
slot number. The standard CLI access rules apply, including remote admin on a
repeater or room server and authorized CLI contacts on a companion.

`> mqtt1: reconnect requested` means the MQTT task accepted the request.
Use `get mqtt1.diag` to check the result. The bridge leaves other brokers
connected and limits manual recovery to one attempt per slot per minute.
See [Recover one broker](../MQTT_IMPLEMENTATION.md#recover-one-broker).

---

#### View or change the MQTT reconnect probe interval (MQTT observer only)
**Usage:**
- `get mqtt.breaker.interval`
- `set mqtt.breaker.interval <minutes>`

**Parameters:**
- `minutes`: how often a slot that has stopped reconnecting tries its broker again (10–30)

**Default:** `30` (minutes)

> **Note:** A disconnected slot retries after 10 s, 30 s, 1 min, 2 min, then every 5 min. After three more failed 5-minute retries it stops and waits this interval between single attempts. This setting does not change how often WiFi reconnects (every 5 min at most). When WiFi reconnects, each disconnected slot retries right away. Takes effect immediately; out-of-range values are rejected.

---

#### View or change MQTT self-heal (MQTT observer only)
**Usage:**
- `get mqtt.selfheal`
- `set mqtt.selfheal <on|off>`

**Default:** `off`

> **Note:** When the observer is stuck in a state only a reboot clears, the node sends an alert and reboots 1 min later. The states are a bridge stop that never completed (10 min), an MQTT client that could not be stopped (30 min), and every slot down for 2 h while NTP shows the internet is reachable. The all-slots-down hold adds up to 30 min of per-node random delay, chosen once at boot. Slots refused by their broker (wrong credentials) do not count. A node must be up 30 min first, each consecutive self-heal reboot doubles the wait (up to 8x), and after 5 in a row it only alerts. All-slots-down gets one reboot per outage, and only if no self-heal reboot of any cause has occurred since the last healthy period; after that it only alerts. Ten healthy minutes resets the count and re-arms all-slots-down, either with a connected slot or with the bridge deliberately off and clean. `get` also shows the last self-heal cause and count, or `none`. The repeater keeps working in all of these states.

---

#### Start or stop the web panel (MQTT observer only)
**Usage:**
- `start webconfig`
- `start webconfig ap`
- `stop webconfig`

**Description:**
- `start webconfig` serves the web panel on the node's network address, with the admin password as login. On a node that has not been set up yet it starts the first setup: over Ethernet with a setup code, without a network connection on a setup hotspot.
- `start webconfig ap` always starts the setup hotspot `MeshCore-Setup-XXXX`, which has no login. On WiFi, run `set bridge off` first. The hotspot stops by itself after 10 minutes without a connected device.
- `stop webconfig` stops the web panel. It also pauses `webconfig.autostart` until the next reboot.

> **Note:** Open the web panel by the IP address of the node or by a local name. A local name is a name without a dot, or a name that ends in `.local`, `.lan`, `.home`, `.home.arpa`, `.internal`, `.localdomain` or `.fritz.box`. The node does not announce a name itself, so a name works only if your network knows it. Under any other name the node sends the browser to its IP address, which does not open from outside your network, and refuses the `/api/` requests (421). A POST request whose `Origin` header differs from its `Host` header is refused with `request from another site` (403). A reverse proxy whose name or port differs from what the node receives, also with a local name, must therefore send the IP address of the node as `Host` and remove the `Origin` header; otherwise login fails.

---

#### View or change webconfig autostart (MQTT observer only, ESP32 with PSRAM)
**Usage:**
- `get webconfig.autostart`
- `set webconfig.autostart <on|off>`

**Default:** `off`

> **Note:** Only boards with PSRAM support this; on others `set` is refused and `get` shows `off (needs PSRAM)`, because an always-on portal takes internal heap the MQTT TLS connections need. When on, the node starts the LAN web portal by itself on every boot once its network has an address (admin password login, same as `start webconfig`), and retries every 30 s if the start fails. It never raises the open setup AP. The autostarted portal does not pin the network route, so Ethernet/WiFi failover and WiFi stall recovery keep working. `stop webconfig` pauses autostart until the next reboot. While the portal runs it holds port 80, so `start ota` needs `stop webconfig` first. Turning it off does not stop a running portal.

---

#### View or change the NTP server (MQTT observer only)
**Usage:**
- `get mqtt.ntp`
- `set mqtt.ntp <hostname>`
- `set mqtt.ntp none`

**Description:** Sets the primary NTP server used for clock sync (required for JWT MQTT auth). On `set`, the device attempts an immediate sync of the just-configured server (primary only, so a typo fails fast) when WiFi is connected and the MQTT bridge is running.

**Fallbacks:** If the primary fails, the firmware tries `pool.ntp.org`, `time.google.com`, `time.cloudflare.com`, `time.aws.com`, and `time.nist.gov` in order (skipping duplicates).

**Default:** `pool.ntp.org` (when unset or `none`)

---

#### Diagnose NTP server connectivity (MQTT observer only)
**Usage:**
- `get mqtt.ntp.diag`

**Description:** Probes every configured NTP server (the custom primary, if set, plus the built-in fallbacks) and reports whether each responds. This is a pure connectivity diagnostic — it does **not** change the system clock. The command returns immediately: it reports the last completed probe and starts a fresh one in the background when the results are missing or more than 30 seconds old. A read taken while a probe is running says so; read again a few seconds later for the fresh results.

- **Serial console:** prints a detailed table with each server's reported UTC time (or `FAIL`).
- **Over LoRa:** returns the probe number and its age, then a compact `<server> ok|fail` list, one per line.

Requires WiFi connected and the MQTT bridge running.

---

#### Diagnose IP connectivity (ESP32 MQTT observer only)

- `get link.diag` shows the selected link and its diagnostics.
- `get link.dns` shows the active DNS servers, selected link, and gateway.
- `ping` or `ping gw` tests the selected link's IPv4 gateway.
- `ping <ipv4>` tests another destination, such as `ping 1.1.1.1`. Hostnames are refused, so the test never depends on DNS; use `get mqtt.ntp.diag` to check name resolution.
- `get link.ping` shows progress or the last result, including its age, reply count, and average round-trip time when replies arrive: `> ping #1 4s ago gw 192.168.1.1: 3/3 replies, avg 9ms`, or `0/3 replies (no answer)` when nothing came back.
- Observers send `meshcore-<node name>-<first 6 hex digits of the public key>` as their DHCP hostname on Wi-Fi and Ethernet, so the router's lease list shows the node name. A rename reaches the router after the next reboot.

Both ping commands work over serial and LoRa remote admin. On the serial console the result is also printed by itself when the session ends, and the WebConfig terminal and LoRa remote admin (repeater and room server) wait for it and reply once with the result, up to 20 seconds later. `get link.ping` reads it again. The start command returns at once with a request number and sends three 32-byte ICMP echoes in the background, with a one-second interval and timeout. Only one session can run at a time.

---

#### View MQTT task stack headroom (MQTT observer only)
**Usage:**
- `get mqtt.stacks`

**Output:** `> stk b=<bytes> l=<bytes> m1=<bytes> ...`, e.g. `> stk b=4032 l=3340 m1=1668 m2=1628`. Each value is the stack high-water mark (free bytes) for the MQTT bridge task (`b=`), the main loop task (`l=`, shown when the command runs from the loop task), the AsyncTCP task when it exists (`a=`), and each enabled slot's MQTT client task (`m1=` and so on). Fields that are not available are omitted.

---

#### View the last crash report (MQTT observer only)
**Usage:**
- `get crash`

**Output:** `> task=<name> pc=<hex> exc=<n> va=<hex> sha=<hex> bt=<hex> <hex> ...`, e.g. `> task=loopTask pc=42011bae exc=28 va=0000f8ba sha=1a499497 bt=42011bae 42003879 4200911a`, or `> none` when there is no dump and `> none (dump unreadable)` when a dump exists but could not be read back. After a panic the node reads the saved core dump from flash and shows the faulting task, program counter, exception cause, faulting address, the first 8 hex digits of the firmware's ELF SHA-256, and the backtrace addresses. A trailing `!` means the backtrace was flagged corrupt.

---

#### Erase the stored crash dump (MQTT observer only)
**Usage:**
- `clear crash`

**Output:** `OK - crash dump cleared`, or `ERR: crash dump erase failed`. Erases the core dump from flash and drops the record. The dump is also erased automatically after the first status message that carried it.

---

#### View or change the speed of the bridge (RS-232 only)
**Usage:**
- `get bridge.baud`
- `set bridge.baud <rate>`

**Parameters:**
- `rate`: Baud rate (`9600`, `19200`, `38400`, `57600`, or `115200`)

**Default:** `115200`

---

#### View or change the channel used for bridging (ESPNow only)
**Usage:**
- `get bridge.channel`
- `set bridge.channel <channel>`

**Parameters:**
- `channel`: Channel number (1-14)

---

#### Set the ESP-Now secret
**Usage:** 
- `get bridge.secret`
- `set bridge.secret <secret>`

**Parameters:**
- `secret`: ESP-NOW bridge secret, up to 15 characters

**Default:** Varies by board

---

#### View the bootloader version (nRF52 only)
**Usage:** `get bootloader.ver`

---

#### View power management support
**Usage:** `get pwrmgt.support`

---

#### View the current power source
**Usage:** `get pwrmgt.source`

**Note:** Returns an error on boards without power management support.

---

#### View the boot reset and shutdown reasons
**Usage:** `get pwrmgt.bootreason`

**Note:** Returns an error on boards without power management support.

---

#### View the boot voltage
**Usage:** `get pwrmgt.bootmv`

**Note:** Returns an error on boards without power management support.

---

### Ethernet (when Ethernet support is compiled in)

Ethernet support is available on RAK4631 boards with a RAK13800 (W5100S) Ethernet module. Use the `_ethernet` firmware variants (e.g. `RAK_4631_repeater_ethernet`) to enable this feature.

---

#### View Ethernet connection status
**Usage:**
- `eth.status`

**Output:**
- `ETH: <ip>:<port>` when connected (e.g. `ETH: 192.168.1.50:23`)
- `ETH: not connected` when Ethernet is not active

**Notes:**
- Available on repeater and room server firmware only. Companion radio ethernet firmware does not expose a CLI.
- The Ethernet interface obtains an IP address via DHCP automatically on boot.
- A TCP server listens on port 23 (default) for CLI connections.
- Connect with any TCP client (e.g. `nc`, PuTTY) to access the same CLI available over serial.

---
