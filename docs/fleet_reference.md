# Fleet jobs (repeaters)

Run one short CLI script on many DMC repeaters at once, by sending a single
signed message over a private *fleet channel*. Each repeater checks the
signature against admin keys it was given at enrolment, checks that the job is
meant for it (tags), runs it once, and can report the result back.

Off by default. A repeater that is not enrolled (`fleet off`) ignores all
fleet traffic and behaves exactly as before.

Not available on the STM32 repeaters (wio-e5, wio-e5-mini, RAK3x72, Tiny Relay,
Nucleo WL55JC): their 256 KB flash has no room for it, so `fleet` replies
`ERROR: fleet not supported on this board` there.

Design and security model: [dmc_fleet_design.md](dmc_fleet_design.md).

## Quick start

**1. Make an admin key (on your PC)** — `tools/dmc_fleet.py`, needs
`pip install cryptography pyserial`:

```
python tools/dmc_fleet.py keygen ops.key        # daily key
python tools/dmc_fleet.py keygen recovery.key   # keep offline
```

Each prints the public key in hex and base64. The `.key` files are the private
keys: anyone holding one can run jobs on your fleet. Back them up, keep them
off shared drives.

**2. Enrol each repeater (once, serial or remote admin login):**

```
fleet channel #my-fleet-name           (or 32/64 hex chars of a channel secret)
fleet key set 0 <ops public key> admin
fleet key set 1 <recovery public key> keys
fleet tags nl-ut,solar
fleet on
```

**3. Add the same channel to your companion** (the app's channel list), so it
can send on it and show acks.

**4. Send a job** through a USB-connected companion:

```
python tools/dmc_fleet.py send --port COM5 --channel-idx 2 \
    --key ops.key --channel '#my-fleet-name' \
    --target 'nl-ut' --ack errors 'set flood.max 48;set dc.gate on'
```

`--channel-idx` is the fleet channel's slot on the companion. `sign` instead
of `send` only prints the signed job as hex (for other senders).

## Repeater CLI

| Command | |
|---------|--|
| `fleet` / `fleet status` | on/off, channel set, number of keys, tags, max level, last job |
| `fleet stats` | counters (below) |
| `fleet on` / `fleet off` | `on` needs a channel |
| `fleet channel <hex>` / `fleet channel #name` | fleet channel secret |
| `fleet key` | list key slots |
| `fleet key set <0\|1> <pubkey hex or base64> <read\|config\|admin\|keys>` | pin an admin key; replacing a key resets its job history |
| `fleet key del <0\|1>` | remove a key |
| `fleet tags <a,b,c>` / `fleet tags -` | up to 8 tags, `a-z 0-9 . _ -`, 48 chars total |
| `fleet maxlevel <read\|config\|admin\|keys>` | highest level this node accepts from any key (default `config`) |
| `fleet ack.spread <0-600>` | random ack delay in seconds (default 30) |

`fleet channel` and `fleet maxlevel` only work locally / over admin login,
never from a fleet job.

## Targets

Space-separated terms: `*` every node · `tag` has tag (any of these) ·
`+tag` must have tag · `!tag` must not have tag · `@a1b2c3` public key prefix
(at least 2 bytes of hex). Examples: `*`, `nl-ut nl-gld`, `+solar !test`.

## Levels

A job runs only if **every** command is allowed at the lower of the key's
level and the node's `fleet maxlevel`; otherwise nothing runs (`deny`).

* **read** — `get …`, `ver`, `board`, `clock`, `neighbors`, `stats-*`,
  `filter` / `filter stats` / `filter list`, `fleet status|stats|key`
* **config** — `set …` (other than below), `filter …`, `advert`, `region …`,
  `clear stats`, `log start|stop`, `neighbor.remove`, `discover.neighbors`,
  `sensor set`, `powersaving on|off`, `gps …`, `fleet tags`, `fleet ack.spread`
* **admin** — `reboot`, `start ota`, `shutdown`, `poweroff`, `clkreboot`,
  `set freq|radio|tx|af|extra.sf|allow.read.only|bridge.*`, `tempradio`,
  `time`, `clock sync`, `setperm`, and any command not listed here
* **keys** — `fleet key set|del`, `fleet off`
* **never** — passwords, private key, `erase`, `region load`, `log erase`,
  bridge secret, `fleet channel|maxlevel|on`

`reboot`, `start ota`, `shutdown`, `poweroff`, `clkreboot` must be the last
command; they run after the ack has gone out.

Jobs run with remote-admin rights (as if typed over an admin login), never
with serial-console rights.

## Jobs, re-sends and counters

* A job holds at most **82 bytes** of target + script (`;` between commands,
  up to 8 commands).
* Each job has a counter per key; the tool numbers them 1, 2, 3, … and keeps
  the last one in `<key>.counter`. Use one machine per key, or copy that file.
* A node runs each job once (also across reboots). **Re-send** a job to reach
  nodes that were offline; nodes that already ran it ignore it.
* Nodes remember the last 64 jobs per key: a re-send of a job older than that
  is ignored as `stale`.
* `--strict`: the node refuses the job if it already ran a newer one (for
  changes where order matters).
* `--expires-hours` (default 72): nodes with a set clock refuse the job after
  that. Nodes without a set clock (before 2025) cannot check it.
* `--run-at <time>`: run at a set time (e.g. a coordinated 03:00 cutover),
  up to 7 days ahead. Needs a set clock (else `noclock`). The waiting job is
  lost on reboot; re-send to catch those.

## Acks

`--ack none|errors|all`; `--done` makes nodes that already ran the job say
`done` (to take attendance after a re-send).

An ack is a normal message on the fleet channel, sent back along the path
the job came in on (not flooded):

```
Node A: #7 ok a1b2c3 9f8e7d6c OK - flood.max 48
        |  |  |      |        first reply (or the failing one), truncated
        |  |  |      tag (verify-ack)
        |  |  first 3 bytes of the node's public key
        |  ok | err | deny | stale | expired | noclock | busy | done
        job counter
```

Check an ack really came from that node:
`python tools/dmc_fleet.py verify-ack --key ops.key --node <node pubkey hex> '<line>'`.

**Airtime:** acks cost airtime on every hop back. Prefer `--ack errors`, use
`all` for small targets, and avoid big fleets acking at once on a busy mesh.
Nodes wait a random 0..`ack.spread` seconds (+2 s per hop) before acking, and
send **no** ack while their duty-cycle gate is active (the job still runs).

## Keys: rotate and revoke

* New daily key: sign with the recovery key
  `fleet key set 0 <new pub base64> admin` (base64 keeps it inside 82 bytes,
  target `*`).
* Daily key leaked: recovery key signs `fleet key del 0`.
* Recovery key leaked or lost: fix per node over serial/admin login.
* New fleet channel: per node over serial/admin login.

## Stats

`fleet stats`: `rx` received · `bad` malformed/unknown key · `nt` not
targeted · `dup` already ran · `st` stale/out of order · `sig` bad
signature · `dn` denied (level/terminal order/schedule) · `ex` expired ·
`rv` verify budget hit (6/min) · `re` exec budget hit (12/hour) · `by` busy ·
`run` jobs run · `fail` jobs with an error reply · `ack` acks sent · `sup`
acks suppressed. Reset by `clear stats`.

## Interaction with other features

* The packet filter, region rules and duty-cycle gate decide what a repeater
  **forwards**; they never stop it from running a job addressed to it.
* Fleet traffic is forwarded like any channel traffic, so the filter's
  GRP_DATA limits apply to jobs travelling through a node.
