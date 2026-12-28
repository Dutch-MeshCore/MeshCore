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
3. Open the address on the screen, `http://192.168.4.1`.
4. Go to Settings, Wi-Fi. Enter the name and password of your network, save, and reboot the radio
   from the page.

The radio then joins your network and its own one is gone. Its screen shows the new address.
`http://dmc-companion.local` works too on most devices.

The app port 5000 is closed on the setup network. The setup network comes back after
`set wifi.clear` and a restart, not when your network is out of reach.

Over USB (115200 baud) it also works without a phone: `set wifi.ssid <name>`,
`set wifi.pwd <password>`, `reboot`.

## Password

The page opens without a password. Anyone on the same network can then read the messages, send, and
change the settings.

To close it, open Settings, Web Password, enter a password of your own and choose Set password. No
computer is needed. Every open page then has to log in with it. "Open this page without a password"
turns it off again.

Forgot it? Over USB, `get web.password` shows it and `set web.login 0` turns it off.

The password is for the page only. Apps on port 5000 never need one. The setup network always has a
password: the one on the radio's screen, which is the web password.

The connection is not encrypted. Use the page on a network that you trust.

The page can save the private key of the radio, when you choose that. Without a password on the page,
everyone on the network can ask for it, as an app on port 5000 always could.

## What the page adds

| Part | What it does |
| --- | --- |
| Sending again | A direct message without a confirmation goes out again by itself. With a known route: twice over that route, then twice as a flood. Without one: three times as a flood. |
| Chat list | In sections: favorites, channels, direct messages, room servers, repeaters and sensors, unknown senders, and contacts without messages. Tap a heading to close or open one; the last one starts closed. Beside the search: only unread chats, and the order (newest, unread first or name). |
| Search | The field above the list finds chats by name and, from two letters, messages of all chats and archived threads in this browser. A result opens the chat at that message. |
| Favorite channels | The star above a channel. This browser keeps it, the radio only has favorite contacts. |
| Remove chat | Above the chat of an unknown sender: deletes its messages from this browser. |
| Chat settings | A region, a path hash size and mute for one chat, see below. |
| Region of a message | Under a message, when the page knows it: the region of the radio, those of your chats, and `nl` with the provinces. A message that came in while the page was closed does not show it. |
| Block a sender | "⋯" under a channel message, then "Block". Messages with that name are hidden in all channels and not counted, in this browser only. The line under the name of the channel shows how many, and opens the list to unblock. |
| Quick messages | "+" beside the message field. Write your own short texts, one on each line. A tap puts one in your message; you send it yourself. This browser keeps them. |
| Positions | `52.0908,5.1222` in a message, with three decimals or more, opens the map there. "Position of this radio" under "+" puts your own in the message. |
| Dates | Between days: today, yesterday, the weekday, or the date. The date of what you read stays at the top. The arrow at the bottom goes to the newest message and counts what arrived meanwhile. |
| Rail | At the right of a long chat, with a mouse and a window of 1024 px or more: a mark for each day, or for each week or month when there are many, and an orange one for what is new. Click one to go there, or use the arrow keys. The contacts have one with letters when they are sorted by name. |
| Stop and delete | "Stop trying" under a direct message ends its later tries. "⋯" under a message has "Delete message": it is gone from this browser and no longer sent. |
| New | A line above the first message that you have not read. |
| Air | How busy the air was in the last five minutes, and how much of that was this radio. |
| Listening & Sending | Listen before sending (CAD), wait for noise, boosted reception, the receive amplifier of the board, and the sending time by the rule for the frequency. |
| Temporary Radio | Other radio settings for 1 minute up to 7 days, under Settings. The radio goes back by itself. A bar above every page shows the time left and has a button to go back now, also when another app started it. Until then you miss the messages on your normal settings. Only with firmware that has `tempradio`. |
| Status | How this radio is doing, on one page: battery, how long it is on, how busy the air is, noise, last signal, sending time, packets, network, memory and what the filter hid. The numbers follow every 10 seconds while the page is open. |
| Default Region | The region that your messages carry, such as `nl-nh`. The name is enough: the key follows from it, as on a repeater. Names that start with `$` (private regions) are refused: repeaters cannot store a key for them yet. |
| Message Filter | The [receive filter](companion_filter_reference.md) as a form, with counters. |
| Filter Templates | Ready-made filter settings, see below. |
| Firmware Update | The radio looks for a new version and installs it by itself. |
| Language | English, Dutch or German. Starts with the language of the browser. |

### Chat settings

The gear above a chat opens its settings. The browser keeps them, per channel key or contact, and the
radio stores nothing.

| Setting | What it does |
| --- | --- |
| Region | As the radio, another region by its name, or without a region. |
| Path hash size | As the radio, or 1, 2 or 3 bytes per hop. Only with firmware that has it per connection. |
| Mute | New messages of this chat are not counted. |

The page sets the region and size right before a message and puts them back right after it, with nothing
of its own in between. The later tries of a direct message keep the region and size of the first one. When
the radio does not confirm that they are back, the page makes a new connection, which starts with the
region of the radio. The line under the name of the chat shows what differs from the radio.

### Filter templates

In Settings, Filter Templates, "Get templates" loads the templates for companions from the
[DutchMeshCore Toolbox](https://toolbox.dutchmeshcore.nl/#/filter-templates). The phone or computer
with the page needs internet for that, the radio does not. Nothing is asked from the Toolbox before
you press the button.

"Load from file" does the same without internet, with a template that you or somebody else saved. A
template for a repeater works too: only the parts that a companion has are used, and the page says so.

Choose a template to see what it does. "Apply template" adds it to the rules you have. Tick "Erase my
own filter settings first" to start clean. When the rules do not all fit, nothing is changed.

A template holds values and no commands. The page checks each value and makes the commands itself.

---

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
| `get web.login` | `> 1` or `> 0` | Does the page ask for the password? Off at first. |
| `set web.login <0\|1>` | `> web.login is now 1` | On ends every open page, which then has to log in. On the page, over USB or Bluetooth |
| `set web.password <new>` | `> web.password updated` | 8 to 64 characters. Turns the login on and logs out every browser. On the page, over USB or Bluetooth |
| `web.password reset` | `> web.password updated` | Makes a new one and logs out every browser. Does not turn the login on. Only over USB or Bluetooth |

| Port | For | Login |
| --- | --- | --- |
| 80 | the page | web password, if `web.login` is on |
| 8765 | the page's connection | only after the login |
| 5000 | apps over TCP | none |

## The last 24 hours

The radio takes a sample every 5 minutes and keeps the last 288, in RAM: a restart empties them. The
first one comes 5 minutes after the start. The page asks for them with a companion frame, stats type 208,
on any connection: `56, 208, <u32 first>` gives the samples from number `first`. All numbers are little
endian.

| Offset | Size | Field |
| --- | --- | --- |
| 0 | 1 | 24 (stats) |
| 1 | 1 | 208 |
| 2 | 1 | layout version, 1 |
| 3 | 2 | seconds per sample, 300 |
| 5 | 4 | samples since the start; the newest has this number minus 1 |
| 9 | 4 | seconds since the newest sample (without samples: since the start) |
| 13 | 4 | number of the first sample in this answer |
| 17 | 1 | how many samples follow, 0 to 8 |
| 18 | 18 each | samples, oldest first |

| Offset in a sample | Size | Field |
| --- | --- | --- |
| 0 | 2 | battery in mV, 0 = unknown |
| 2 | 1 | noise floor in dBm, signed |
| 3 | 1 | last RSSI in dBm, signed |
| 4 | 1 | last SNR x 4, signed |
| 5 | 1 | 0 |
| 6 | 2 | sending time in 0.1 s |
| 8 | 2 | receiving time in 0.1 s |
| 10 | 2 | packets received |
| 12 | 2 | packets sent |
| 14 | 2 | receive errors |
| 16 | 2 | free memory in KB |

The five values from offset 6 count since the previous sample and stop at 65535.

- `first` older than what is kept: the answer starts at the oldest one. Past the newest: 0 samples, and
  the number at offset 13 is the one that was asked.
- Something can hold up the radio for longer than 5 minutes. Samples that were missed are left out, and the
  numbers of the others still tell their time. An answer stops before such a gap; asking for a number in it
  gives the samples after it. So continue at the number at offset 13 plus the number of samples, until
  that is the number at offset 5.
- Error 6: the question is too short, or the firmware does not have this.

---

# Build and test

The page is in `webui/companion`; `scripts/generate_companion_web.py` packs it into the firmware. Packed it
may take 144 KiB.
`scripts/companion_web_mock.py` is a simulated radio to try the page without hardware.

```
python scripts/companion_web_mock.py
node scripts/companion_words_test.js
```

`scripts/companion_web_smoke_*.js` are the browser tests, against that simulated radio. The first lines of each
file say how to run it.

A new text on the page goes in as ``T`...` `` and needs its Dutch and German in
`webui/companion/words.js`. `companion_words_test.js` tells which ones are missing.
