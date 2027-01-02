# Sentinel 1.0 packet reference and CLI guide

[Branch overview](README.md) · [Base filter reference](docs/packet_filter_reference.md)

[Connect](#first-connection) · [Decisions](#will-the-repeater-forward-my-packet) · [Troubleshooting](#troubleshooting) · [Detector list](#all-20-detectors) · [Serial logs](#test-log)

CLI means command-line interface. Type commands one line at a time.
Replace placeholders such as `<rule>` with a switch from the table.

## First connection

1. Confirm that you have the **repeater** build for your exact board. A companion or phone app will not provide these commands.
2. Connect a data-capable USB cable. Open the board's serial port in a terminal such as PuTTY at **115200 baud**. Close other programs using that port.
3. Enter each line separately and press Enter. Omit the output prompt `>`.
4. Save the replies before changing anything. These checks are read-only.

```text
filter
filter sentinel stats
filter sentinel rules
filter sentinel research
filter sentinel names profile
filter sentinel score
```

A possible reply to the second command is shown below.

```text
> Sentinel protect filter=on dry=0 names=0 campaign=0 echo=0 repeat7d=0
```

Here the master filter is enabled, dry-run is off and Sentinel can reject
eligible traffic. A zero counter simply means no matching event has been
recorded in the current history. It says nothing about total radio traffic.

**To observe on an isolated board**, enter `filter sentinel monitor` before
connecting it to live traffic. Verify the mode with `filter sentinel stats`.
Monitor applies only to Sentinel. Other Dutch MeshCore rules remain in force.
Reboot restores Protect and all 20 switches. Check again after any reset.

**Two similarly named commands** matter when checking results. The
`names=` field in `stats` counts the original `name` detector. For learned
name parts use `filter sentinel names profile`. The short `rules` display
covers switches 1–16. Use `research` for 17–19 and the profile for 20.

## Will the repeater forward my packet?

Read the rows from top to bottom. This table describes Sentinel's decision
only. A local drop means this repeater declines to relay that copy. Other
repeaters can still forward it.

| Conditions | Effect on this copy |
|---|---|
| DMC master off, Sentinel off or traffic outside scope | No Sentinel inspection |
| Eligible packet with no matching signal | No Sentinel event line |
| At least one match, total below 70 | `candidate`, no Sentinel drop |
| Total at least 70, Monitor or global dry-run active | `would_block`, no Sentinel drop |
| Total at least 70, Protect active, global dry-run off | `blocked`, Sentinel rejects forwarding |

### Worked examples

The following synthetic log lines illustrate the format. Each line is one
observation, even when it contains several tags.

```text
SENTINEL,1800000001,000102030405ABFF,candidate,reuse|names|score=0
SENTINEL,1800000002,000102030405ACFF,candidate,echo|dynamic|score=55
SENTINEL,1800000003,000102030405ADFF,would_block,name|campaign|repeat7d|score=70
SENTINEL,1800000004,000102030405AEFF,blocked,role|template|score=100
```

1. Reused text and learned name parts give two review signals. Both carry zero points.
2. Echo and dynamic are in the same family. Only 55 counts, even though 15 plus 55 would reach the threshold.
3. A campaign reaches 70 on its own. The other name signals cannot raise that family further. Check mode and dry-run to understand why the packet was allowed by Sentinel.
4. Role and template come from different families. Their 60 and 45 points add up to 105, capped at 100.

### Check one detector

```text
filter sentinel names profile
> names enabled=1 hits=12 last=1800000020 runs=3 latest=5
```

This example shows an enabled switch, 12 observations in three runs and
five hits in the latest run. The last match is a Unix timestamp in seconds.
A gap over 30 minutes or a backwards clock starts another run. A run does
not represent a unique sender. Several rules may count the same message.

### Compare settings on a spare board

1. Save the current settings and serial log. Check the master switch and clock.
2. Select Monitor. If the master is off, first review the other DMC rules.
   Enabling it can change what else the repeater relays.
3. Capture a baseline with `filter sentinel score` and the selected rule's profile.
4. For a controlled test, use `filter sentinel names off`. Verify
   `enabled=0` with the profile command. This discards learned name history.
5. Restore the switch with `filter sentinel names on`. Check for
   `enabled=1` and allow the detector to learn again. Re-enabling a switch
   cannot recover discarded history.
6. Compare events over similar intervals. Count individual records once.
   For a fair comparison use the same offline input on both passes.
7. Restore the original mode and verify it. Use Protect on a live repeater
   only after reviewing the expected drops and existing network policy.

### Troubleshooting

| Symptom | What to check |
|---|---|
| No prompt | Check the data cable, serial port and 115200 baud. Close any other serial monitor. |
| Unknown command | Verify you installed the Sentinel repeater build and entered the whole command, including `filter`. |
| Counters stay at zero | Check master and mode, then confirm parsed Public flood text reaches the node. A quiet receiver and a quiet channel look alike here. |
| Only 16 switches appear | The CLI reply has limited space. Read `research` and `names profile` as well. |
| High count rises but no block occurs | Read `stats` for Monitor or dry-run. High counts include simulated decisions. |
| Name review misses a familiar name | Check for earlier matching text, learned parts, the clock and cache eviction. A familiar name alone is insufficient. |
| Stored events stop on ESP32 | At 64 KiB the file stops growing. Save it before erasing. Serial output continues. |
| Counters vanish after a restart | Histories are volatile. Check mode again. The ESP32 audit file has a separate lifetime. |
| A normal message was flagged | Save the event, mode, switch profile and time. Check whether it was actually blocked. Redact identifying data before sharing a report. |

For the latest replay and build figures see [Sentinel 1.0 test results](README.md#sentinel-10-test-results).

## Processing a packet

The master filter must be enabled. Only parsed Public group text on flood
routes enters Sentinel. It examines the displayed name, message and local
receipt time. Independent DMC rules can still reject the packet. Neither a
displayed name nor an audit hash proves who sent it.

| Command suffix after `filter sentinel` | Purpose |
|---|---|
| `stats` | Mode, gate settings and basic counters |
| `rules` | First sixteen rule switches |
| `research` | Linked, restart and reuse switches and totals, last resume times |
| `echoes`, `history`, `score` | Copy, sequence and score counters |
| `timer`, `patterns` | Timing, reviewed phrases and burst counts |
| `<rule> profile` | Per-rule hit history |
| `<rule> on`, `<rule> off` | Change a switch in RAM |
| `monitor`, `protect`, `off` | Record only, enforce the score, or bypass Sentinel |
| `clear` | Clear RAM history and counters without erasing the audit file |

The three scored families below contain twelve switches. Eight further
switches add evidence without points. These are `timer`, `burst`, `phrase`,
`dialogue`, `linked`, `restart`, `reuse` and `names`. In research output the first
number in each pair is the enable bit and the second is the hit count.
A missing or reset clock can invalidate time-based comparisons.

## CLI

Check `filter` and `filter sentinel stats` first. The DMC master filter must be enabled for Sentinel to see packets. Review existing settings before using `filter on` because it also activates existing DMC rules. On a test board, `filter dryrun on` simulates drops across **all** DMC filter rules. Do not change global dry-run on a live repeater without reviewing the effect on existing policies.

- `filter sentinel monitor` counts only.
- `filter sentinel stats` shows mode, master switch, dry-run and cumulative counters.
- `filter sentinel protect` requests drops at 70 points or higher. Master dry-run still takes precedence. Test locally first.
- `filter sentinel off` bypasses Sentinel. `filter sentinel clear` forgets observations and counters without switching mode.

All Sentinel state is in RAM. Reboot restores protect mode and clears observations. No automatic escalation or permanent block list. The five compiled name stems survive reboot.

## Reading the counters

Names counts an exact case-insensitive ASCII stem (DeBaron, VluggeJapie, ClownBassie, Adriaan, Robin) with 1–6 digits. Campaign also requires a context word in both messages and a changed number for the same stem within 24 hours of its last contextual match. Repeat7d counts the same transition within seven days, including 24-hour matches. These are overlapping counters, not identities. The five profiles use local receipt time. Clock changes can affect windows.

Echo compares the exact sender and body after removing trailing ASCII spaces. Both must gain the same positive number of spaces within 1800 seconds. A 64-bit non-cryptographic fingerprint, receipt time and padding lengths occupy 16 bytes per entry. The oldest entry is replaced after 256 ESP or 128 nRF observations. High traffic shortens effective retention. A false match is possible. No claimed hop counts are used. Short greetings, names and quotes may be legitimate. Validate before enforcement.

## All 20 detectors

The original 19 switches are listed first. Dynamic name review is number 20.
Use the exact spelling in the **Switch** column. For example, enter
`filter sentinel names profile` to check number 20. A stem is the part of
a display name left after removing trailing digits.

| # | Switch | What can trigger it | Family | Points |
|---:|---|---|---|---:|
| 1 | `name` | A built-in display name stem followed by one to six digits | Name | 10 |
| 2 | `campaign` | The number changes on a known stem and both messages contain campaign context within 24 hours | Name | 70 |
| 3 | `echo` | A copy adds the same number of trailing spaces to both name and text within 30 minutes | Copy | 15 |
| 4 | `repeat7d` | The contextual number change occurs within seven days | Name | 30 |
| 5 | `dynamic` | A strict echo arrives within 20 minutes for one predecessor or 10 minutes for several | Copy | 55 |
| 6 | `text_only` | Only the message gains trailing spaces within 30 minutes, with at least 12 bytes of text | Copy | 45 |
| 7 | `exact` | A third identical name and message pair appears within 10 minutes | Copy | 10 |
| 8 | `chain` | A strict echo follows a version already padded by at least two spaces on each field | Copy | 65 |
| 9 | `role` | A known combination of role names and dialogue patterns matches | Name | 60 |
| 10 | `template` | Text matches a built-in phrase fingerprint | Phrase | 45 |
| 11 | `learned` | Three stems use the same normalized phrase of at least 24 bytes within a day | Phrase | 35 |
| 12 | `timer` | Extra spaces and the delay between copies follow the timing model | Review | 0 |
| 13 | `reviewed` | A phrase matches the compiled list during its validity period | Phrase | 45 |
| 14 | `burst` | Copy activity involves at least two other stems within three minutes | Review | 0 |
| 15 | `phrase` | Six consecutive words recur under two other stems within a day | Review | 0 |
| 16 | `dialogue` | A message combines several conversational cues, such as a greeting and radio terms | Review | 0 |
| 17 | `linked` | Language, copy and sequence or timing evidence occur together | Review | 0 |
| 18 | `restart` | A previously observed signal family returns after at least an hour of silence | Review | 0 |
| 19 | `reuse` | The same normalized message appears under two earlier different stems | Review | 0 |
| 20 | `names` | Reused text arrives under a name made of recently learned components | Review | 0 |

Only the strongest match in each scored family counts. Add the three family
scores, up to 100. At 70 or above, Protect requests a drop. The eight review
switches add context to the log without raising the score. A zero-point hit
can accompany a scored hit on the same packet.

## Detector switches and scores

Dynamic is a strict echo within 1200 seconds for one previous version or 600 seconds
with multiple previous versions. Text_only requires a body of at least 12 UTF-8
bytes, an unchanged sender including padding, increased trailing body spaces
within 1800 seconds, and no strict match.

Sentinel starts in protect with all twenty switches on. On ESP32 and nRF52, if the
filesystem is available and no filter preferences file exists, the DMC master
filter also starts on. Its other default limits then apply, including hop and
rate limits. Existing master-off and global dry-run settings remain effective.
Reboot restores protect and all switches. The detector state lives in RAM.

Use `filter sentinel rules` to see enabled signals. Use `filter sentinel <rule> on`
or `filter sentinel <rule> off` with a name from this table. Only the strongest
enabled match per row counts. Sum the rows and cap the result at 100.

| Family | Signals and weights |
|---|---|
| Name and campaign | name 10, repeat7d 30, role 60, campaign 70 |
| Copies | exact 10, echo 15, text_only 45, dynamic 55, chain 65 |
| Phrases | learned 35, template 45, reviewed 45 |

At 70 or higher, protect requests a drop. Monitor and global dry-run still forward
for this rule. Scores are heuristic. Legitimate retries and common phrases may match.
Use `filter sentinel score` for learned hits, threshold and high-score count.
The high count includes monitor and dry-run. `filter sentinel history` shows
exact, chain, role and template. `filter sentinel echoes` shows dynamic and text_only.
Clear resets history and counters without changing mode or switches.

Exact requires two previous identical sender and body pairs including spaces in
600 seconds. Chain requires the closest strict predecessor to have at least two
spaces on both fields, including all ties. Role covers historical name and dialogue
patterns. Template compares historical phrase fingerprints. Learned matches
a normalized phrase of at least 24 UTF-8 bytes under three different name stems
within 24 hours, including the current one. Numeric suffixes are ignored.
Both targets retain 128 recent distinct learned pairs. Disabling learned
clears its own table. Shared echo and campaign history remain available.

Switch 12, `timer`, is enabled at boot and observational. Use
`filter sentinel timer` for the count and parameters, or `filter sentinel timer off`
and `filter sentinel timer on` to change it. The detector reuses the 30-minute echo
history. It selects the latest earlier second for the same sender and text without
trailing ASCII spaces. The last received version wins ties. Body padding must
increase. Sender padding must increase equally or stay fixed. For k extra body
spaces, predict 445*k seconds, subtracting 356 seconds when previous padding
was zero. Allow plus or minus 90 seconds once for the entire jump. This adds
a timer tag and counter without changing score or forwarding. A timing match
does not authenticate a sender.

Use `filter sentinel patterns` to read the reviewed and burst counters.
`filter sentinel reviewed off` disables the locally compiled phrase set.
A valid, reviewed phrase scores 45 in the same family as template and learned.
This requires a correct UTC clock. Version 1 is active from 2026-11-01 up to
2027-04-01 exclusive. It cannot update over the air. Review and rebuild for
new rules or revocations. Do not edit the generated SentinelReviewed.h by hand.

`filter sentinel burst off` disables and clears the burst history.
Burst flags a strict echo, text-only copy or timer match when two other distinct
name stems occur among the preceding eight such observations within 180 seconds.
It uses raw evidence independently of the switches for those source signals.

### Dynamic name review

Dynamic name review (`names`) is enabled by default and adds no score.
Use `filter sentinel names profile`, `filter sentinel names off` (forgets
the window) or `filter sentinel names on`. This is separate from `name`.
For Public text of 12–90 characters, repeated under different stems,
the third distinct stem teaches name components for 24 hours. Learning
takes effect in the next receipt second. A candidate needs prior reuse
and all components learned. Routine phrases and leading mentions are
excluded from candidates. Names may end in zero or two digits.
The fixed buffer holds 480 observations for up to seven days and 320
component fingerprints (up to four parts per name, ASCII case folding).
Eviction and hash collisions can affect results. Never infer identity
from a match. The detector uses under 18,000 bytes of static storage.

Sentinel 1.0 integrates the advisory reuse window. Use `filter sentinel reuse profile`,
`filter sentinel reuse on` or `filter sentinel reuse off`. Research output also
includes the reuse switch and count. Disabling reuse or clearing history forgets
all pairs. The window holds 1,024 distinct text and sender-stem pairs for up to
seven days. Two earlier different stems with the same normalized text of at
least 12 characters trigger a review signal only. Simple tests, greetings and
directed replies are exempt from this additional check. ASCII normalization
and compact fingerprints differ from the Python reference. Collisions and
legitimate repeated messages are possible. The lab module is a test reference.

Sentinel 0.8 adds two advisory switches, `linked` and `restart`.
Use `filter sentinel research` for their enable bits, totals and most recent
restart times (receipt seconds, zero if unknown). The existing `rules` output
lists the first 16 switches to fit the CLI buffer. Both additions support
`on`, `off` and `profile`. Log tags are `link` and `resume`.
Linked requires a language signal (phrase, dialogue, template, reviewed or
learned), echo or text_only, and chain, timer or burst on the same message.
Restart tracks language, echo and role (role or campaign) separately. It
marks the first observation after at least 3600 seconds since a prior one.
Several returning families on one message count once. Only enabled inputs
count. Changing a family switch or restart clears all three clocks. Loss
of reception can mimic a pause. Neither signal changes the score.

Sentinel 0.7 introduced `phrase` and `dialogue` as switches. Both are advisory.
Phrase matches a sequence of six consecutive tokens seen under two other name
stems within 24 hours. The sliding window holds 511 fragments on ESP32 and
255 on nRF52, so it may cover much less than a day. Fingerprints are 32-bit
and may collide. Dialogue flags messages with at least six tokens and three of
five categories (greeting, radio equipment, interaction, sign-off, place),
including equipment or interaction. Ordinary conversation can qualify.

Use `filter sentinel <rule> profile`, e.g. `filter sentinel phrase profile`,
for enabled state, total hits, last RTC receipt in Unix seconds, runs and
hits in the latest run. A gap over 1800 seconds or a backwards timestamp
starts a new run for that rule. Disabling a rule pauses its counters.
Clear and reboot reset all profiles. Disabling phrase clears its ring.
Burst contributes zero points. Use `on` to restore either switch.

## Interpreting the latest replay

With all switches enabled, 612 out of 1,424 labelled Public spam messages
reached the threshold (42.98%). Taking the union of threshold, role,
reuse and names hits raised review coverage to 1,265 (88.83%).
To reproduce that grouping in a serial capture, count a line once if
its score is at least 70 or its tags include `role`, `reuse` or `names`.
Match complete tags so that `name` and `names` remain distinct.
A log contains only hits. Calculating recall also needs an independent list
of labelled messages, including missed ones. See the [complete results](README.md#sentinel-10-test-results).

## Test log

Every nonzero Sentinel signal produces a serial CSV line at 115200 baud:
`SENTINEL,time,packet_hash,decision,signals`. The last signal is score=N. The time is the repeater's RTC
Unix time; the hash is the standard 8-byte MeshCore packet hash, not a node ID.
`candidate` records a weak signal; `would_block` is a score of at least 70 in
monitor or global dry-run; `blocked` means Sentinel rejected forwarding in
protect mode with dry-run disabled. Other relay rules may independently reject
packets. No private traffic, public message plaintext, or claimed hops are logged.

On ESP32 only the same events are appended to a separate file capped at 64 KiB.
The first events are retained until the cap, then only serial events continue.
Use USB serial `sentinel log` to dump stored events. Save and verify the copy
before using `sentinel log erase`, which permanently clears that file. Use PuTTY session logging to save the CSV lines
on your computer; there is no need to leave a computer connected during an ESP
test. The file survives resets, but detector state does not. On nRF52 use serial
capture instead. Sentinel's counters remain available with `filter sentinel stats`.
