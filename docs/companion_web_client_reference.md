# The web page of a companion

## Overview

A DMC-only feature. The companion has a page of its own: open its address in a browser on the
same network to chat, manage contacts and channels, manage repeaters, change the settings and use
the console. Nothing to install, and no internet needed.

The page is one more app on the radio. Two browsers and one app on TCP port 5000 can be connected
at once, and each gets every message and its own answers.

---

# Which boards have it

| Board | Build |
| --- | --- |
| Heltec V4 | `heltec_v4_companion_radio_web` |

These builds have Wi-Fi and no Bluetooth. Other companion builds have no page and do not change.

## First start

1. Without a Wi-Fi network the radio opens its own, `DMC-xxxx`. Its screen shows the name, the
   password and the address.
2. Join that network with a phone. The phone may warn that there is no internet: stay connected.
3. Open the address on the screen, `http://192.168.4.1`, and log in with the same password.
4. Go to Settings, Wi-Fi. Enter the name and password of your network, save, and reboot the radio
   from the page.

The radio then joins your network and its own one is gone. Its screen shows the new address.
`http://dmc-companion.local` works too on most devices.

The app port 5000 is closed on the setup network. The setup network comes back after
`set wifi.clear` and a restart, not when your network is out of reach.

Over USB (115200 baud) it also works without a phone: `set wifi.ssid <name>`,
`set wifi.pwd <password>`, `reboot`.

## Password

Each radio makes its own web password at the first start. It is on the screen as long as the setup
network is up. Later, ask for it over USB with `get web.password`.

The connection is not encrypted. Use the page on a network that you trust.

## What the page adds

| Part | What it does |
| --- | --- |
| Sending again | A direct message without a confirmation goes out again by itself. With a known route: twice over that route, then twice as a flood. Without one: three times as a flood. |
| New | A line above the first message that you have not read. |
| Air | How busy the air was in the last five minutes, and how much of that was this radio. |
| Message Filter | The [receive filter](companion_filter_reference.md) as a form, with counters. |
| Firmware Update | The radio looks for a new version and installs it by itself. |
| Language | English, Dutch or German. Starts with the language of the browser. |

Passwords can be changed on the page, not read. Messages are kept by the browser, until you clear
them there.

---

# Commands

| Command | Reply | What it does |
| --- | --- | --- |
| `get web.enabled` | `> 1` or `> 0` | Is the page on? |
| `set web.enabled <0\|1>` | `> web.enabled is now 1` | Turns the page on or off, at once and after a restart. Off closes ports 80 and 8765. |
| `get web.status` | `> web=on http://192.168.1.20 name=... browsers=1 free=... block=... lowest=...` | State, address and free memory |
| `get web.password` | `> ...` | Only over USB or Bluetooth |
| `set web.password <new>` | `> web.password updated` | 8 to 64 characters. Logs out every browser. Only over USB or Bluetooth |
| `web.password reset` | `> web.password updated` | Makes a new one. Only over USB or Bluetooth |

| Port | For | Login |
| --- | --- | --- |
| 80 | the page | web password |
| 8765 | the page's connection | only after the login |
| 5000 | apps over TCP | none |

---

# Build and test

The page is in `webui/companion`; `scripts/generate_companion_web.py` packs it into the firmware.
`scripts/companion_web_mock.py` is a simulated radio to try the page without hardware.

```
python scripts/companion_web_mock.py
node scripts/companion_words_test.js
```

A new text on the page goes in as ``T`...` `` and needs its Dutch and German in
`webui/companion/words.js`. `companion_words_test.js` tells which ones are missing.
