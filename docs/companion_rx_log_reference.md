# Companion: every packet that the radio hears

A companion tells its apps about each packet that it hears, before any filter and with every copy that comes
in: the signal, the strength and the raw bytes. That is what a map of who hears whom, or a search for a
transmitter, is made of.

Every firmware does this with the push `0x88`. That frame has no room for a packet over 173 bytes, and such
a packet is left out without a word. They are the ones with a long path or a long text. This firmware gives
those too, to an app that asks.

- An app that does not ask sees no change.
- It works over Bluetooth, USB, TCP and the web page, and on every DMC companion.
- The web page asks by itself. Long packets are on its Packets page.

---

## For app builders

All numbers are little endian. SNR and RSSI are signed bytes.

### Ask for it

After `CMD_APP_START` (1), send `56, 209, 1`.

| Answer | Meaning |
| --- | --- |
| `24, 209, 1, 1` | On. The third byte is the version of this layout, the fourth is what you get |
| `1, 6` | Other firmware, which does not have it |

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

No frame says so. The time that you received it is close: over Bluetooth a frame waits for the ones before
it, 60 ms each. On a bad TCP connection it can be up to 30 seconds late.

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
