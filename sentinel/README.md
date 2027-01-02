# MeshCore Sentinel 1.0

Experimental Public flood filter for ESP32 and nRF52 repeaters, based on Dutch-MeshCore/dmc-dev at 26f5c08. No Pi or external service. No change to private messages. Normal forwarding, ACL, allow-list and earlier filter checks still apply.

## Test first

Run `bash sentinel/test.sh` from the repository root. Optional local replay with `bash sentinel/test.sh /absolute/path/to/export.csv` uses timestamp, packet_hash and text. Keep exports private. This feeds the actual plaintext parser and detector and assumes each row is Public flood traffic. It cannot simulate the radio, routing, authentication, ACL or other filters. `probe.cpp` measures standalone object size only.

Verified PlatformIO targets for 1.0 are `heltec_v4_repeater`, `Xiao_S3_WIO_repeater` and `Heltec_t114_repeater`. Review your variant, radio settings and access configuration before installation. Local builds have passed offline checks. Radio testing is pending.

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

The twelfth switch, `timer`, is enabled at boot and observational. Use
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
Use USB serial `sentinel log erase` before a new test and `sentinel log` to dump
the stored events at the end. Use PuTTY session logging to save the CSV lines
on your computer; there is no need to leave a computer connected during an ESP
test. The file survives resets, but detector state does not. On nRF52 use serial
capture instead. Sentinel's counters remain available with `filter sentinel stats`.
## Sentinel 1.0 offline name review

From the repository root run `python -B -m unittest sentinel.test_name_review`.
The Python helper in [name_review.py](name_review.py) accepts sorted batches of
receipt seconds, record ID, trusted channel label, display name and text.
It emits IDs for human review and never changes the repeater's forwarding policy.
Equal timestamps are evaluated before learning from that batch.

Use a separate run per recording. This desktop tool keeps message history in
memory for the duration of a run. Keep inputs private. The history is not
sized for a microcontroller. Name components cannot authenticate a sender.
