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
* Sender name or message text of a group text (block, throttle, or dose)
* Echoes: a message you already saw, sent again as a new packet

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
| malformed, age, path | **drop** (junk) | no | no |
| sender, text, echo | **hide** (personal) | no | yes |

Junk helps nobody, so it is not passed on. A sender or text rule is one user's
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
filter on
filter off
filter reset

filter malformed
filter malformed on|off

filter age
filter age <minutes>|off

filter echo
filter echo <minutes>|off

filter path list
filter path add <hex>
filter path remove <hex>

filter sender list [from]
filter sender add <name> [secs] [prob]
filter sender remove <name>
filter sender clear

filter text list [from]
filter text add <pattern> [secs] [prob]
filter text remove <pattern>
filter text clear

filter rules

filter stats
filter stats malformed|age|path|sender|text
filter stats echo
```

Every change is saved immediately.

---

# Enabling the Filter

```text
filter on
> Filter: on
```

`filter off` keeps every setting but filters nothing. `filter reset` restores the
defaults (everything off, all lists empty); the counters are not affected.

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
* An echo does not use up what a rule with `secs` lets through.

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
`filter stats text 1` works the same way.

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

The summary says `Hidden`, but its malformed, age and path counts are drops
(see [Hidden or dropped](#hidden-or-dropped)); the wording is kept because
tools parse it. For the same reason it does not count echoes: those have their own
statistics.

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
older version loads unchanged.

A new file is written as `/cfilter.new`, checked, and then takes the place of the old
one, so a power cut while saving does not cost you the rules.

Older firmware knows 8 rules of each kind with patterns of 15 and 23 characters. Rules
beyond that are in separate parts of the file (`sender2` and `text2`), which it skips,
so it never works with half a pattern. When it saves the file, those rules are gone.

---

# Error Replies

| Reply | Cause |
| --- | --- |
| `> Filter: command error` | unknown subcommand |
| `> Filter: syntax error 'filter malformed <on \| off>'` | bad `malformed` argument |
| `> Filter: error <minutes> range is 1-10080, or off` | bad `age` argument |
| `> Filter: error <minutes> range is 1-1440, or off` | bad `echo` argument |
| `> Filter: error path prefix is 2-8 hex digits` | bad path prefix |
| `> Filter: error <pattern> max N chars` | sender pattern over 48, text pattern over 64 characters (15 and 23 on STM32) |
| `> Filter: error <secs> range is 0-65535, <prob> range is 1-100` | bad rule arguments |
| `> Filter: error bad <pattern> syntax` | unclosed `[` or `{`, a bad count or an empty alternative |
| `Failed` | duplicate entry, list full, or nothing to remove |
