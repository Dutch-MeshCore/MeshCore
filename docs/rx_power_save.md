# Power knobs for solar repeaters: `radio.rxps` and `cpu.freq`

Two optional settings that cut idle current on repeaters and room servers.
Both are **off by default**: a node that never sets them behaves exactly as
before, including the board's normal CPU clock.

They work together with the existing `powersaving` setting (ESP32 light
sleep / nRF52 event wait). On an ESP32, `powersaving` takes the biggest chunk
off by letting the CPU sleep. Once the CPU sleeps, the radio is the largest
constant load left, and that is what `radio.rxps` reduces.

## `radio.rxps`: receive duty cycle

```
get radio.rxps
set radio.rxps off|1|2|3
```

Supported radios: **SX1262, SX1268, LLCC68** (the chip's own RX duty-cycle
mode). Other radios (SX127x, LR1110/LR1121, LR2021, STM32WL, ESP-NOW) reply
`unsupported`. The setting takes effect immediately, is stored in
`/prefs.json` (`radio.rxps`), and is applied again at boot.

Instead of listening all the time, the radio listens for a short window,
sleeps, and repeats. A sender's preamble is long enough that at least one
listen window always falls inside it. When the radio hears a preamble it stays
awake and receives the packet normally.

### The guard math

`P` = the sender's preamble in symbols. MeshCore (v1.16 and later) sends 32
symbols at SF5-8 and 16 at SF9-12. `m` = the number of symbols the radio needs
to hear to detect a preamble. The level sets `m`:

| level | m (SF7-12) | m (SF5/6) | idea |
|---|---|---|---|
| 1 | 12 | 16 | extra margin |
| 2 | 8 | 12 | the Semtech minimum preamble length |
| 3 | 6 | 10 | the minimum a LoRaWAN receive window listens for |

Two rules decide the timing:

1. **Capture.** Worst case, the preamble starts just too late in one listen
   window to be detected there. The next window must still fall inside it with
   `m` symbols to spare, so the whole time the radio is not listening per cycle
   (sleep plus the wake-up and TCXO start-up time) is at most `P - 2m` symbols.
2. **Post-preamble timeout.** After detecting a preamble, the chip waits
   `2 × rx + sleep` for the header and goes back to sleep if none arrives. The
   rest of the preamble, the sync word and the explicit header (plus one
   symbol margin) must fit in that time. The listen window is lengthened until
   they do.

If `P - 2m` leaves no real sleep time (less than the TCXO start-up time plus
1 ms), the radio stays in continuous receive and `get radio.rxps` says
`inactive`. The math is recomputed every time receive is restarted, so
`set radio`, temporary radio params and SF changes are picked up automatically.

The native test `test_rx_powersave` checks every SF (5-12), several bandwidths
and every level at 1/8-symbol phase steps, and confirms no preamble start can
be missed.

### What it gives (BW, SF → share of time listening, listen/sleep ms)

Computed for a 5 ms TCXO (Heltec V3/V4 and most SX1262 modules):

| preset | level 1 | level 2 | level 3 |
|---|---|---|---|
| SF8 / 62.5 kHz (DMC default) | 63% (55/33) | 42% (47/66) | 34% (42/82) |
| SF7 / 62.5 kHz | 64% | 43% | 36% |
| SF7 / 125 kHz | 66% | 46% | 39% |
| SF9-11 (16-symbol preamble) | inactive | inactive | ~71% |

At SF9 and above, MeshCore uses a 16-symbol preamble, so there is barely any
room to sleep. The feature is mainly useful at SF7 and SF8.

### Estimated current (SX1262, datasheet figures, not measured yet)

| | continuous RX | level 2 @ SF8/62.5 | level 3 @ SF8/62.5 |
|---|---|---|---|
| RX, DC-DC, normal gain (4.6 mA) | 4.6 mA | ~2.0 mA | ~1.7 mA |
| RX, DC-DC, boosted gain (5.3 mA) | 5.3 mA | ~2.3 mA | ~1.9 mA |

The estimate includes the TCXO start-up each cycle (~5 ms at ~1.5 mA). Sleep
current (~1 µA) is negligible. Front-end modules and LNAs that the board keeps
powered (for example the Heltec V4 FEM) are not switched by the duty cycle, so
their current stays the same.

### Trade-offs and caveats

- **Older senders.** Firmware older than v1.16 sends a 16-symbol preamble at
  SF7/8 too. With `radio.rxps` on, packets from such nodes can be missed: at
  level 2 and SF8 they are caught in only part of the phases. Only turn it on
  when the nodes around you run v1.16 or later.
- **Noise floor.** Each RSSI read has to wait for the next listen window, so with `rxps` on
  the noise floor is measured in one ~30 ms burst of continuous receive every
  60 s instead of continuously (`RXPS_NOISE_FLOOR_INTERVAL_MS`). The floor in
  `stats-radio` (serial only) updates more slowly.
- **`int.thresh` and `cad`.** Both still work. Before each transmit the radio
  is woken and listens again, so the RSSI or CAD check runs on a live receiver.
- **Weak signals.** Detection with only `m` symbols has less margin near the
  sensitivity limit than continuous receive, where the whole preamble is
  available. Level 1 keeps the most margin. Packets at the edge of range
  are the first to be lost.
- **Latency.** None to speak of: a packet is received as soon as its preamble
  is caught, which is always within the preamble.

## `cpu.freq`: ESP32 CPU clock

```
get cpu.freq
set cpu.freq default|80|160|240
```

ESP32 only. `240` is refused on the ESP32-C3/C6/H2 (max 160 MHz). Clocks below
80 MHz are not offered, because they slow the APB bus and break WiFi, BLE and
UART timing. The new clock applies immediately, is stored in `/prefs.json`
(`power.cpu_mhz`) and is applied again at boot. `default` (or `0`) returns to
the clock the firmware was built with. nRF52, RP2040 and STM32 reply
`unsupported`.

Many ESP32 boards are already built at 80 MHz (`ESP32_CPU_FREQ=80`: Heltec V3,
V4, CT62, tracker, and others). On those, the setting only lets you go up.
The saving is on boards built at the ESP-IDF default of 240 MHz.

Estimated ESP32-S3 module current with the radio idle and WiFi/BLE off
(datasheet order of magnitude, not measured):

| clock | CPU awake | with `powersaving on` (mostly light sleep) |
|---|---|---|
| 240 MHz | ~40-50 mA | a few mA, mostly radio + board |
| 160 MHz | ~30-35 mA | same |
| 80 MHz | ~20-25 mA | same |

With `powersaving on`, the CPU sleeps most of the time and the clock matters
less. Without it, the clock is the largest knob. A lower clock makes packet
processing take longer. 80 MHz is fine for repeating. Observer builds
refuse 80 MHz, because secure broker connections then time out; use 160 there.

## Toward single-digit mA on an ESP32 repeater

1. `powersaving on`: the CPU light-sleeps between packets.
2. `set radio.rxps 2` (at SF7/8, with v1.16+ neighbours): radio from ~4.6 to ~2 mA.
3. `set cpu.freq 80` on boards that are built at 240 MHz (not on observers, see above).
4. Board losses (LDO quiescent current, LEDs, the display, a USB-serial chip)
   set the floor. Measure the whole board before and after.

## Needs hardware testing

- Real current figures on a Heltec V3/V4 and a RAK4631 with each level.
- Packet loss at each level against continuous receive, including weak links
  and senders running older firmware.
- Boards with RXEN/TXEN pin-driven RF switches (E22 modules and similar), and
  boards with an external FEM/LNA.
