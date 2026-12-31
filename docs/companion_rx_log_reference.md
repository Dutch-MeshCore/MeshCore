# Companion: every packet that the radio hears

A companion tells its apps about each packet that it hears, before any filter and with every copy that comes
in: the signal, the strength and the raw bytes. That is what a map of who hears whom, or a search for a
transmitter, is made of.

Every firmware does this with the push `0x88`. That frame has no room for a packet over 173 bytes, and such
a packet is left out without a word. They are the ones with a long path or a long text. This firmware gives
those too, to an app that asks.

- An app that does not ask sees no change.
- It works over Bluetooth, USB, TCP and the web page, and on every DMC companion.
- It can also give the time at which the radio heard each packet.
- On an SX1262 it can give the frequency error of each packet as well. **This is a test.**
- The web page asks for both by itself. Its Packets page has the long packets, and the time that each was heard.

---

## For app builders

All numbers are little endian. SNR and RSSI are signed bytes.

### Ask for it

After `CMD_APP_START` (1), send `56, 209, 1`.

| Answer | Meaning |
| --- | --- |
| `24, 209, 1, 1` | On. The third byte is the version of this layout, the fourth is what you get |
| `1, 6` | Other firmware, which does not have it |

`56, 209, 3` also gives the time of each packet, see [below](#when-was-it-heard).

It counts for this connection, until it ends or until the next `CMD_APP_START`. `56, 209, 0` turns it off.

### What you get

A packet of up to 170 bytes comes as always:

| Offset | Size | `0x88` |
| --- | --- | --- |
| 0 | 1 | `0x88` |
| 1 | 1 | SNR x 4 |
| 2 | 1 | RSSI in dBm |
| 3 | rest | the raw packet |

A longer one comes in two frames, and not as `0x88`:

| Offset | Size | `0xD1` |
| --- | --- | --- |
| 0 | 1 | `0xD1` |
| 1 | 1 | SNR x 4 |
| 2 | 1 | RSSI in dBm |
| 3 | 1 | number of the packet, the same in all its parts. Goes on by 1, and after 255 comes 0 |
| 4 | 1 | size of the whole packet |
| 5 | 1 | place of these bytes in the packet |
| 6 | rest | bytes of the packet |

Put the bytes at their place until you have the size. Other frames can come in between. Without one of the
parts the packet is lost, so forget it when a part with another number arrives. The path of a packet is
always in the first part.

### Did I miss something?

A slow or full connection can still lose a frame. `56, 2` (stats, packets) has the number of packets that the
radio received since its start, at offset 2. When that goes up by more than the packets you got, the rest
did not reach you. This also works without asking for long packets, and then it counts the long ones too.

### When was it heard?

`0x88` and `0xD1` do not say so. The time that you received them is close: over Bluetooth a frame waits for the
ones before it, 60 ms each. On a bad TCP connection it can be up to 30 seconds late.

Send `56, 209, 3` for the time as well. The answer is `24, 209, 1, 3` and then 4 bytes: the running clock of the
radio at that moment, in ms since its start. Firmware with long packets only answers `24, 209, 1, 1`.

From then on every packet comes as `0xD2`, the short ones too, and there is no `0x88` or `0xD1` any more:

| Offset | Size | `0xD2` |
| --- | --- | --- |
| 0 | 1 | `0xD2` |
| 1 | 1 | SNR x 4 |
| 2 | 1 | RSSI in dBm |
| 3 | 1 | number of the packet, the same in all its parts. Goes on by 1, and after 255 comes 0 |
| 4 | 1 | size of the whole packet |
| 5 | 1 | place of these bytes in the packet |
| 6 | 4 | when the radio heard it, on its running clock |
| 10 | rest | bytes of the packet, up to 163 |

- **From the running clock to a real time.** Take the time at which you got a frame minus the clock in it, for the
  answer and for each packet. The smallest difference is that of the quickest frame. Add it to the clock of a
  packet and you have the time that it was heard, on your own clock. The two clocks can run apart by some seconds
  a day, so let the smallest difference go up slowly, or ask again now and then.
- **The running clock needs no set clock** and does not jump when the clock of the radio is set. It starts at 0
  when the radio starts, and again after 49.7 days. Calculate with 32 bits without a sign.
- **It is the moment that the radio took the packet in,** just after its last byte. That can be some milliseconds
  later when the radio is busy. It is not precise enough to calculate a distance from.
- **A gap in the numbers is a packet that did not reach you.** Here each packet has a number, so you see it at once.

### How far beside the frequency was it?

Every transmitter is a little beside the exact frequency, and a repeater sends with its own radio. So the
frequency error can tell which radio a packet came from, also when its path is made up. Whether it is steady
enough for that is what this has to show.

Send `56, 209, 7`. The answer has 7 as its fourth byte when the radio can measure it (SX1262), and 3 when not.
From then on every packet comes as `0xD3`. That is `0xD2` with 4 bytes more in the header:

| Offset | Size | `0xD3` |
| --- | --- | --- |
| 0 | 10 | as `0xD2`, with `0xD3` as the first byte |
| 10 | 4 | frequency error in Hz, signed. `0x80000000` = not measured |
| 14 | rest | bytes of the packet, up to 159 |

- It is our own frequency minus that of the transmitter: above 0 when the transmitter is lower than we are.
- So two radios give different values for one transmitter. Only compare values of the same radio.
- At 62.5 kHz it goes in steps of 7 to 8 Hz.
- Both drift when they get warmer or colder. Our own drift moves all transmitters by the same amount.
- Tried on a Wireless Tracker with two Heltec V4s: each stayed within 2 steps for a minute or two, the two were only
  1 step apart, and 1 kHz more on the Tracker gave 1054 Hz more for both.
- Semtech does not describe this register for the SX1262, and RadioLib says to use it with caution.

`scripts/frequency_error.py` logs it and checks on repeaters how well it works:

```bash
python scripts/frequency_error.py log 192.168.1.50 drive.csv
python scripts/frequency_error.py report drive.csv
```

It reads who sent a packet from the last hop of its path, and leaves out hops of 1 byte.

---

## Why in parts

| Link | Longest frame that arrives |
| --- | --- |
| Bluetooth, ESP32 | 173 bytes. The MTU is 176, and what is longer is cut off |
| USB, MeshCore Open | 176 bytes. A longer frame is skipped, and its bytes are then read as if they were frames |
| USB and TCP, meshcore_py | 300 bytes |
| USB and TCP, meshcore.js | no limit |
| Web page | 176 bytes in one frame |

A larger `0x88` would break the first two. The Bluetooth limit also touches the ordinary `0x88`: packets of
171 to 173 bytes lose their last 1 to 3 bytes there, unless the app asks for long packets.
