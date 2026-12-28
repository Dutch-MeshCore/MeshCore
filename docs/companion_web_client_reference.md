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
| Share and add | A contact, a channel or this radio as a `meshcore://` link with a QR code, and "Paste a link" to add one. See below. |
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
| Screen and Buzzer, GPS, Battery | Forms for the board itself, under Settings. The page asks for them when you open Settings and shows only what the radio answers. See below. |
| Save and Restore | The settings of the radio as a file, see below. |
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

### Links and QR codes

"Share link" at a contact or channel, and "Share this radio" above the contacts, show a link and its QR code in the
[form that the MeshCore app reads](qr_codes.md). The page makes the code itself, without another server. Anyone with
the link of a channel can read that channel. When the chat has a region of its own, the link has its name too.

"Paste a link" is above the contacts and the channels. The page first shows what the link holds, and adds it after your
"Add". The region in a link goes into the settings of that chat, in this browser. The older links with a whole advert in
hex work too. A browser cannot use the camera on a page over HTTP: scan with the camera app of the phone and copy the
link.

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

### Screen, GPS and battery

- **Screen and Buzzer**: the buzzer, how long the screen stays on, the clock, the names in the list of nearby nodes,
  what the GPS button does, the backlight and e-paper. The radio does not say which kind of screen it has, so the last
  two are also there on a screen without them, where they do nothing. The commands are in
  [companion_cli.md](companion_cli.md).
- **GPS**: on or off, how often it looks for the position, when it gives up the first search, and what it found last.
  These replace `gps` and `gps_interval` under Custom Variables. A radio that does not answer `gps` keeps those.
- **Battery**: type the voltage that a meter shows. The page takes the multiplier of the radio (`adc.multiplier`), times
  that voltage, divided by what the radio measures at that moment. More than twice or less than half of what the radio
  measures is refused as a typing error. "Back to the value of the board" undoes it.

### Save and Restore

In Settings, "Save to file" makes one file with what you tick: name, default region, message filter, contacts,
channels, tuning and radio settings. The file holds the keys of your channels, so whoever has it can read them. The web
password, the Wi-Fi password, the Bluetooth PIN, the SNMP community and passwords of repeaters are never in it. A file
that has them anyway is used without them, and the page says so.

"Load from file" shows for each part what is on the radio now and what is in the file. Nothing changes until "Restore".
Contacts and channels are only added, never removed. The filter of the file replaces the one on the radio. Radio
settings go last. When the radio refuses something, the page goes on with the rest and says at the end what did not
work. Then it connects again to show what the radio has. A file can be 1 MB at most.

The private key is a choice of its own, never ticked by itself:

- **With this key someone can pose as your radio and read its direct messages.** The page asks once more before it
  saves the key, and the name of the file then ends in `-with-private-key`. The page has no encryption, so do this only
  on a network you trust. The page asks the radio for the key at that moment and keeps no copy.
- Restoring it makes the radio the node in the file. Its present identity is lost, unless you saved it first. Do not use
  two radios with the same key at the same time.
- The radio loads its contacts from storage again when it gets another key. The page first waits six seconds, so that
  the radio can store them, and puts back what is missing after that.
- The browser keeps messages per identity, so those of the old one do not show up under the new one.

A region is saved by its name. One that has a key of its own is left out, and the page says so.

---

Passwords can be changed on the page, not read. The private key only leaves the radio in a file that you save.
Messages are kept by the browser, until you clear them there.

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
