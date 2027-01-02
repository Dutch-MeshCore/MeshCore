# MeshCore Companion Receive Filter

## Overview

A DMC-only filter in the companion firmware that keeps junk and unwanted channel
messages from reaching the app. It is the receive-side counterpart of the
[repeater packet filter](packet_filter_reference.md) and uses the same rule
engine, list syntax and reply formats where the two overlap.

It filters on:

* Malformed group text (zero or implausible timestamp, empty text, invalid UTF-8)
* Message age (group text stamped more than N minutes in the past or future)
* Blocked path prefixes (anything relayed by one specific repeater)
* Made-up hops (channel spam that starts with hops from a fixed list)
* Sender name or message text of a group text (block, throttle, or dose), with
  senders that always come through
* Your own signatures: sender, text, route and number of hops in one rule
* Echoes: a message you already saw, sent again as a new packet
* The adverts of one node, by its public key

The filter is **disabled by default**.

Only flood traffic is filtered. Direct messages, and anything else addressed to
this node, are never touched. Content checks run on the channels the companion
holds the key for, which are exactly the channels the user sees.

---

# Hidden or dropped

A companion normally does not repeat, so for most users every filtered message
is simply not shown. The difference only matters with repeat enabled:

| Reason | Verdict | Shown in the app | Repeated (repeat on) |
| --- | --- | --- | --- |
| malformed, age, path, forged | **drop** (junk) | no | no |
| sender, text, sig, echo, key | **hide** (personal) | no | yes |

Junk helps nobody, so it is not passed on. A sender, text or key rule is one user's
taste: the message is hidden here, but still repeated for everyone else, so a
mute list on a repeating companion never censors the mesh.

---

# Command Overview

The commands run through the companion CLI: from the app's command console
(companion protocol `CMD_RUN_CLI_COMMAND`, v14+), over USB serial, or as remote
CLI from a contact that is allowed to use it.

```text
filter
filter help
filter help limits|route|content
filter on
filter off
filter reset
filter dryrun
filter dryrun on|off

filter malformed
filter malformed on|off

filter age
filter age <minutes>|off

filter echo
filter echo <minutes>|off

filter path list
filter path add <hex>
filter path remove <hex>
filter path first
filter path first <1-3>|off

filter forged list [from]
filter forged add <hash,hash,...>
filter forged remove <hash,hash,...>
filter forged run <2-8>
filter forged clear

filter key list [from]
filter key add <hex> [secs]
filter key remove <hex>
filter key clear

filter sender list [from]
filter sender add <name> [secs] [prob]
filter sender remove <name>
filter sender clear
filter sender get <n>

filter text list [from]
filter text add <pattern> [secs] [prob]
filter text remove <pattern>
filter text clear
filter text get <n>

filter rules

filter sig list [from]
filter sig add [sender=<name>] [text=<pattern>] [path=<hex>] [hops=<n or n-m>]
filter sig remove <1-8>
filter sig get <1-8>

filter allow list
filter allow add <sender>
filter allow remove <sender>
filter allow get <1-8>

filter stats
filter stats malformed|age|path|sender|text
filter stats forged|key|sig|allow|echo
```

Every change is saved immediately.

`filter help` lists the rules of the first version and does not change, because
tools read it. `filter help limits`, `filter help route` and `filter help content`
list every rule and its statistics, in the shape of the
[repeater's help groups](packet_filter_reference.md#help-groups).

---

# Enabling the Filter

```text
filter on
> Filter: on
```

`filter off` keeps every setting but filters nothing. `filter reset` restores the
defaults (everything off, all lists empty). The counters stay, except those of the
key rules and the always shown senders.

## Dry-run: count, hide nothing

```text
filter dryrun on
> Filter: dry-run on
```

Every rule counts what it would hide, and everything is still shown. Try a new rule
this way for a day, look at its counter, then switch it off with `filter dryrun off`.
While it is on, the reply to `filter` ends in `(dry-run)`. It is saved, so it is still
on after a restart. `filter help` does not name it, because that reply does not change.

---

# Malformed Group Text

```text
filter malformed on
> Filter: malformed scan on
```

Drops group text whose timestamp is zero, or more than a week off this node's
clock (only once the clock has been set), and plain text that is empty or not
valid UTF-8. These are the same checks as the repeater filter, but on every
channel the companion holds rather than on Public only.

---

# Message Age Limit

```text
filter age 60
> Filter: OK
```

Drops group text stamped more than this many minutes ago or ahead (1–10080, or
`off`). Stale messages are what a misbehaving node replays hours later; stamps
in the future are what a spammer uses to dodge the past-only check. Inactive while
this node's clock is not set; companions usually get the time from the app.

---

# Echoes

```text
filter echo 60
> Filter: OK
filter echo
> Echo: max 60m, hidden 12
```

Hides a channel message when the same sender name and text were already shown on that
channel in the last so many minutes (1–1440, or `off`). Somebody who records messages
and sends them again makes new packets of them, so the mesh does not see them as
duplicates. Spaces at the ends of the name and the text do not count.

* The first one is always shown, and after the window the next one too. Somebody, or a
  bot, that repeats a message is shown once per window.
* Only messages that were shown are remembered: the last 128 (32 on STM32), until a
  restart. An echo of a message you never received is shown.
* With no app connected, a full message queue drops its oldest channel messages. One that
  was dropped there still counts as shown.
* It also applies to senders that always come through: an echo carries their name. An echo
  does not use up what a rule with `secs` lets through.

---

# Blocked Path Prefixes

```text
filter path add A1B2
> Filter: path A1B2 added
```

Drops flood adverts, group text and group data whose path contains a repeater ID
starting with the prefix (2–8 hex digits, up to 8 prefixes). Use it when one
repeater keeps injecting junk. The path only holds the first 1, 2 or 3 bytes of
each repeater's ID (the sender picks the size). A full repeater ID catches that
repeater on 2- and 3-byte traffic, compared on the bytes the path holds. It is
never cut down to one byte, which about 1 in 256 repeaters share: to block 1-byte
traffic through it too, also add its 2-digit prefix (`A1`), which drops every
repeater starting with `A1`. Note that a blocked advert also no longer refreshes
an existing contact.

By default every hop counts, so a message that only passed through the repeater on
its way is dropped too. To drop only what *entered* the mesh there:

```text
filter path first 2
> Filter: path match first 2 hops
filter path first off
> Filter: path match any hop
```

`filter path first <1-3>` compares the prefixes with the first hops of the path only.
A sender writes the start of its own path, so this cuts a nuisance down and proves
nothing.

---

# Made-Up Hops

```text
filter forged add 011e,01c8,0490
> Filter: forged added 3, already listed 0, total 3/128
```

Some channel spam starts with hops it never took, all from one fixed list of real
repeaters. One such hop says nothing, several in a row do. This rule drops channel
traffic whose **first 3 hops are all on your list**, in any order. It is the same
rule as [on the repeater](packet_filter_reference.md#made-up-hops), with the same
commands and replies.

* A hash is 4 or 6 hex digits; up to 128 fit. Separate them with commas, without
  spaces. One bad hash and the whole command changes nothing.
* The list is empty, and the rule does nothing, until you fill it. The repeater
  manual has [the list for the Dutch channels](packet_filter_reference.md#list-for-the-dutch-spam-generator):
  three commands that work here as they are. The web page of a companion has a button
  that adds it.
* `filter forged run <2-8>` sets how many hops from the start must be listed.
* Paths with 1-byte hops never match. Adverts and direct messages are left alone.
* A command holds up to 157 characters. A longer one is refused:
  `> Filter: error command too long`.
* A long list is read in pages: a reply that ends in `more: <n>` goes on with
  `filter forged list <n>`.

**These are real repeaters, so a real sender whose route starts with 3 of them is
hidden too.** Try the list with `filter dryrun on` first, and look at the counter in
`filter stats forged`. If a real route near you starts with listed hashes, remove those.
Do not put this list in `filter path`: that drops everything that passes one of them.

For maintainers: the button on the web page uses `FORGED_NL` in `webui/companion/dmc.js`.
That list must follow `FORGED_HOPS_NL` in the Toolbox (`src/lib/config/filterCommands.ts`),
and so must the list in the repeater manual. `scripts/companion_dmc_test.js` checks that
the page and the manual are the same.

---

# Adverts of One Node

```text
filter key add a1b2c3d4
> Filter: key A1B2C3D4 added
filter key add 1122334455667788 3600
> Filter: key 1122334455667788 added
```

Hides the adverts of a node, by the start of its public key (8 to 16 hex digits). A
contact you removed then does not come back by itself, and the app no longer reports
the node. With `secs` one advert per that many seconds is shown.

* Up to 8 rules. When several match, the longest one decides.
* Only adverts that came through the mesh: a direct advert, which only your
  neighbours hear, is still shown.
* An existing contact stays, but its name, position and "last heard" are no longer
  refreshed.
* Messages of the node are not hidden. In a channel a message only carries a name:
  use a [sender rule](#sender-and-text-rules).
* A contact you add yourself, from a link or QR code, is always added.
* On a repeater a key rule also stops logins that pass through. A companion has none
  of those.

---

# Sender and Text Rules

```text
filter sender add Bot*
> Filter: sender Bot* added
filter text add ^!ping 300
> Filter: text ^!ping added
```

Rules are checked top to bottom; the first rule that decides hides the message.

| Board | Sender rules | Text rules | Sender pattern | Text pattern |
| --- | --- | --- | --- | --- |
| ESP32, RP2040 | 64 | 64 | 48 | 64 |
| nRF52 | 16 | 32 | 48 | 64 |
| STM32 | 8 | 8 | 15 | 23 |

An nRF52 companion has 28 KB of flash for its settings, contacts and channels
together, which is why it holds fewer. `filter rules` shows what fits and what is in use:

```text
filter rules
> Rules: sender 2/64 max 48, text 12/64 max 64, cut short 0
```

`cut short` counts messages for which not every pattern could be tried; see
[How many rules](packet_filter_reference.md#how-many-rules).

* **Sender**: exact name, or a prefix when it ends in `*`. Case-sensitive. Up
  to 48 characters.
* **Text**: substring, or the start of the message when it begins with `^`,
  or the end when it ends in `$`. Case-sensitive. Up to 64 characters. Write a
  space as `\s`, since the CLI splits commands at spaces.
* Both take the repeater filter's extended syntax as well: `a|b` alternatives,
  `[a-z]` / `[^0-9]` classes, `{n,m}` counts, `.{n,m}` for any characters,
  `\s` for whitespace and `\` to escape. See [Pattern syntax](packet_filter_reference.md#pattern-syntax).
  A pattern that does not parse is refused with
  `> Filter: error bad <pattern> syntax`.
* **secs** (optional): `0` (default) hides every match. Otherwise one match per
  `secs` seconds is shown and the rest are hidden, which slows a chatty bot down
  instead of muting it.
* **prob** (optional, 1–100, default 100): the share of matches the rule decides;
  the rest go on to the next rule.

`filter sender list` / `filter text list` show the rules:

```text
filter text list
^!ping throttle 300s
```

A list that does not fit in one reply ends in `..`. With a number, as in
`filter text list 1`, you get a page that ends in `more: <n>`: go on with that number.
`filter stats text 1` works the same way. `filter sender get <n>` and
`filter text get <n>` give one rule in full: its secs, its prob, how many
messages it hid, how many it let through as a throttle, and the pattern. An
unused place answers `> empty`.

```text
filter text get 1
> 300 100 41 7 ^!ping
```

## Your own signatures

A sender rule hides everything of one name, and a text rule every message with one text.
A signature combines conditions, and hides a message only when all of them match:

```text
filter sig add sender=Win* text=your\sprize path=A1B2 hops=0-3
> Filter: signature 1 added
```

| Condition | Matches |
| --- | --- |
| `sender=` | the name, with the patterns of a sender rule (up to 15 characters) |
| `text=` | the message, with the patterns of a text rule (up to 23 characters, a space is `\s`) |
| `path=` | a repeater in the route, by the start of its ID (2 to 8 hex digits); looks at the same hops as `filter path first` says |
| `hops=` | the number of hops the message took to get here: `5`, or `0-3` (0 to 63) |

At least one, in any order, each at most once. Up to 8 signatures. They only count for
channel messages, come after the sender and text rules, and let a sender on the
`filter allow` list through. Like those rules they only hide a message: with repeat
enabled it is still repeated for others.

A signature keeps its number when another one is removed. `filter sig list` shows them
with their numbers; when it ends in `, more: 5`, go on with `filter sig list 5`.
`filter sig get <1-8>` gives how many messages it matched and its conditions, or `> empty`:

```text
filter sig get 1
> 12 sender=Win* text=your\sprize path=A1B2 hops=0-3
```

`Failed` means that the same signature is there already, that all 8 places are in use, or
that there is nothing to remove.

## Senders that always come through

```text
filter allow add PA1XYZ
> Filter: allow PA1XYZ on any added
```

An exception lets a sender past every sender and text rule and every signature, for example a club
station past a rule that hides links. With `filter sender add *` it turns the filter
around: only the senders you allow are shown.

Up to 8 exceptions, with the same patterns as a sender rule but at most 15 characters. They count on every
channel, which is what `any` says; the repeater can also limit one to a channel. Junk
(malformed, age, path, forged) is dropped all the same. A name in a message can be
typed by anyone, so this is no proof of who wrote it.

`filter allow get <1-8>` gives one exception: how many messages it let through, and
the pattern. An unused place answers `> empty`.

---

# Statistics

```text
filter
> Filter on: Hidden [ Malformed: 3 | Age: 0 | Path: 12 | Sender: 41 | Text: 7 ]
```

Per topic:

| Command | Reply |
| --- | --- |
| `filter stats malformed` | `> Blocked 3 [ short:0 time:2 empty:0 utf8:1 ]` |
| `filter stats age` | `> Message age: max 60m, dropped 0` (or `> Filter: message age limit off`) |
| `filter stats echo` | `> Echo: max 60m, hidden 12` (or `> Filter: echo off`) |
| `filter stats path` | `A1B2: 12` per prefix, or `None` |
| `filter stats sender` / `text` | `Bot*: 41` per rule, with `(pass N)` for throttle passes |
| `filter stats forged` | `> Forged: 52 hashes, run 3, dropped 17` (or `> Filter: forged list empty, inactive`) |
| `filter stats key` | `A1B2C3D4 block: 3, 1122334455667788 3600s: 12` per rule, in pages like `filter key list` |
| `filter stats sig` | `1: 12, 3: 0`: the number of each signature and how many messages it matched |
| `filter stats allow` | `PA1XYZ@any: 14` per exception: messages of that sender, whether a rule would have hidden them or not |

The summary says `Hidden`, but its malformed, age and path counts are drops
(see [Hidden or dropped](#hidden-or-dropped)); the wording is kept because
tools parse it. For the same reason it does not count the made-up hops, echoes, key rules and signatures:
those have their own statistics.

Counters live in RAM and restart at zero after a reboot. A message is counted
once, even when several repeaters relay it, and a relayed copy of a message
this companion sent itself is not counted at all. A per-rule or per-prefix
count belongs to its entry: removing the entry clears it, so the next one
added in its place starts from zero.

---

# Persistent Configuration

Settings are stored as JSON in `/cfilter.json` on the companion's internal
filesystem, apart from the main `/prefs.json`. A missing file means defaults
(off). Out-of-range values in a hand-edited file are clamped on load. A file of an
older version loads unchanged, and a rule you do not use is not in the file.

A new file is written as `/cfilter.new`, checked, and then takes the place of the old
one, so a power cut while saving does not cost you the rules.

Older firmware knows 8 rules of each kind with patterns of 15 and 23 characters. Rules
beyond that are in separate parts of the file (`sender2` and `text2`), which it skips,
so it never works with half a pattern. When it saves the file, those rules are gone.

---

# What the Repeater Has and a Companion Does Not

A repeater filter decides what goes on the air again. This one decides what you see.
These rules of the repeater are therefore not here:

| Repeater rule | Why not here |
| --- | --- |
| `rate`, `flow`, `air` | They save airtime. Here they would only lose messages. |
| `hops`, `hops unscoped` | A message from far away is still for you. For new contacts the app has a hop limit of its own. |
| `hash`, `snr` | A message with short hops, or one heard faintly, is a normal message. |
| `loop` | The first copy you hear may have gone round a loop. Dropping it loses a real message; later copies are ignored anyway. |
| `channel`, `whitelist`, `watch` | The app only shows the channels you added, and the companion can read all of those. |
| `advert <hours>`, `advert time` | They need 4 and 2 KB of memory. Contacts already ignore an advert that is older than the last one; for one noisy node there is `filter key`. |
| `multipart`, `flow sweep`, `flow dead` | About traffic that a repeater passes on for others. |

---

# Error Replies

| Reply | Cause |
| --- | --- |
| `> Filter: command error` | unknown subcommand |
| `> Filter: syntax error 'filter malformed <on \| off>'` | bad `malformed` argument |
| `> Filter: syntax error 'filter dryrun <on \| off>'` | bad `dryrun` argument |
| `> Filter: error <minutes> range is 1-10080, or off` | bad `age` argument |
| `> Filter: error <minutes> range is 1-1440, or off` | bad `echo` argument |
| `> Filter: error path prefix is 2-8 hex digits` | bad path prefix |
| `> Filter: error <pattern> max N chars` | sender pattern over 48, text pattern over 64 characters (15 and 23 on STM32) |
| `> Filter: error <secs> range is 0-65535, <prob> range is 1-100` | bad rule arguments |
| `> Filter: error path first is 1-3 or off` | bad `path first` argument |
| `> Filter: error forged hash is 4 or 6 hex digits, comma separated` | a hash that is not one |
| `> Filter: error forged list is full (N/128), nothing added` | the hashes do not all fit |
| `> Filter: error forged run is 2-8` | bad `forged run` argument |
| `> Filter: error command too long` | a `forged` command over 157 characters |
| `> Filter: error key prefix is 8-16 hex digits` | bad key |
| `> Filter: error <secs> range is 0-65535 (0 = block)` | bad `secs` of a key rule |
| `> Filter: error key list is full` | 8 key rules already |
| `> Filter: error <sender> max 15 chars` | allow pattern too long |
| `> Filter: error <rule> range is 1-N` | bad number after `get`; N is what the board holds |
| `> Filter: error bad <pattern> syntax` | unclosed `[` or `{`, a bad count or an empty alternative |
| `Failed` | duplicate entry, list full, or nothing to remove |
