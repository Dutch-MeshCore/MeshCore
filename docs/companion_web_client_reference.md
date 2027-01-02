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
| Heltec V4 with the TFT screen | `heltec_v4_tft_companion_radio_web` |
| Heltec V4 R8 | `heltec_v4_r8_companion_radio_web` |
| Heltec V3 | `Heltec_v3_companion_radio_web` |
| Heltec Wireless Stick Lite V3 | `Heltec_WSL3_companion_radio_web` |
| Heltec Wireless Tracker V1 and V1.1 | `Heltec_Wireless_Tracker_companion_radio_web` |
| Heltec Wireless Tracker V2 | `heltec_tracker_v2_companion_radio_web` |
| Seeed XIAO ESP32S3 with Wio-SX1262 | `Xiao_S3_WIO_companion_radio_web` |
| RAK3112 | `RAK_3112_companion_radio_web` |
| LilyGo T-Beam Supreme (SX1262) | `T_Beam_S3_Supreme_SX1262_companion_radio_web` |
| LilyGo T-Beam 1W | `LilyGo_TBeam_1W_companion_radio_web` |
| LilyGo T-Deck | `LilyGo_TDeck_companion_radio_web` |
| Station G2 | `Station_G2_companion_radio_web` |

These builds have Wi-Fi, and Bluetooth that is off at first. Other companion builds have no page and do not change.
The Heltec V3, the Wireless Stick Lite V3 and both Wireless Trackers have no extra memory (PSRAM): they keep 150 contacts, and 32 messages for an
app that is away. The other boards keep 350 contacts and 256 messages.

## First start

1. Without a Wi-Fi network the radio opens its own, `DMC-xxxx`. Its screen shows the name, the
   password and the address.
2. Join that network with a phone. The phone may warn that there is no internet: stay connected.
3. Open the address on the screen, `http://192.168.4.1`.
4. Go to Settings, Wi-Fi. Enter the name and password of your network, save, and press Reboot next
   to it.
5. Still in Settings, choose your country under Radio Settings. Nodes only hear each other on the
   same settings.

The radio then joins your network and its own one is gone. Its screen shows the new address.
`http://dmc-companion.local` works too on most devices.

The app port 5000 is closed on the setup network. The setup network comes back after
`set wifi.clear` and a restart, not when your network is out of reach.

Over USB (115200 baud) it also works without a phone: `set wifi.ssid <name>`,
`set wifi.pwd <password>`, `reboot`. A radio without a screen, such as the XIAO, shows the name, password and address of
its own network there at every start.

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
| Map | A page of its own. All contacts with a position, or the neighbors of a repeater: log in to it, get its neighbors and choose "Show on map". A tap on a dot tells more. |
| On the home screen | "Add to Home Screen" in the menu of the browser gives an icon. An iPhone opens it without the bars of the browser. Chrome on Android only does that for pages over HTTPS, so there it is a shortcut to the page. The page always needs the radio within reach. |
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
| Status | How this radio is doing, on one page: battery, how long it is on, how busy the air is, noise, last signal, sending time, packets, time on air, the busiest senders, network, memory and what the filter hid. The numbers follow every 10 seconds while the page is open. |
| History | Graphs on the Status page of the last hour, day, 7 days and 30 days, see below. |
| Radio Settings | A list of countries with the settings that are used there, from the list of the MeshCore apps. "Own values" opens the frequency, bandwidth, spreading factor and coding rate. |
| Default Region | The region that your messages carry, such as `nl-nh`. The name is enough: the key follows from it, as on a repeater. Names that start with `$` (private regions) are refused: repeaters cannot store a key for them yet. |
| Message Filter | One choice of what to hide, see below. |
| Filter Rules | Under Advanced: the [receive filter](companion_filter_reference.md) as a form, with counters. "My signatures" are rules with several conditions: a message is hidden only when all of them match. "Hide repeated messages" is [`filter echo`](companion_filter_reference.md#echoes): it helps only you and not the mesh, and it also hides a message that somebody sends again on purpose. |
| Filter Templates | Ready-made filter settings, see below. |
| Screen and Buzzer, GPS, Battery | Forms for the board itself, under Settings. The page asks for them when you open Settings and shows only what the radio answers. See below. |
| Save and Restore | The settings of the radio as a file, see below. |
| Firmware Update | The radio looks for a new version and installs it by itself. |
| Language | English, Dutch or German. Starts with the language of the browser. |

### Paths

The way to a contact is a list of repeaters, each as the first 1, 2 or 3 bytes of its key. A contact has two
buttons for it:

| Button | What it does |
| --- | --- |
| Set path | Make the path yourself. Choose repeaters by name, or type or paste hashes, such as `a571,0202`. Move them up or down, or remove them. All hops of one path have the same size. A path has at most 63 hops of 1 byte, 32 of 2 bytes or 21 of 3 bytes. The page says so when a hash fits more than one repeater that it knows. |
| Find path | The radio asks the contact over a flood, and shows the path there and back. Nothing changes until you choose Save path. |

"Direct, no repeaters" is for somebody you hear yourself. "Forget the path (flood)" makes the radio look for a new
one with the next message. "Copy path" and "Copy reverse" copy what you see in the list.

A repeater or room server only answers "Find path" after you logged in to it, and a person only when they share their
telemetry with you. The radio replaces a path that you made as soon as it learns another one.

### Trace and ping

A trace is a packet that goes past the repeaters of a route. Each one adds how well it heard the one before it (SNR).

| Where | What it does |
| --- | --- |
| Contacts, a repeater, "Trace" | Over the path that the radio has for it, and back the same way. Open "Route" to change it. |
| Status, "Trace" | Along a route that you make yourself. |
| Contacts, a repeater, "Ping" | There and back over one hop. The button is there when the path to the repeater is direct, or when it answered the last "Discover nearby". |

The result shows each part of the route with the signal there and back, and the time until the answer. The answer
only arrives when your radio hears the last repeater of the route itself. The page says so when nothing came back
within the time that the radio expects.

One trace runs at a time, with a pause of two seconds after it, because each one takes airtime on the whole route.
A trace has no hashes of 3 bytes: the page uses the first 2. It has at most 63 hops of 1 byte or 54 of 2 bytes,
there and back together. Repeaters older than version 1.11 only know 1 byte per hop.

### Your data

At the first visit a window tells what stays on the radio, what this browser keeps and when the page uses the internet.
It comes back at the next visit until you choose "Do not show this again". You can read it again with "Your data" under
Settings, Web Client.

### Packets

A page of its own with the last 500 packets that the radio heard, newest first and live. Each one has its time,
type, signal (SNR) and strength (RSSI), route, region, hops and size. Tap one for all fields and the raw data, which you
can copy.

| Control | What it does |
| --- | --- |
| Type of packet | Shows one type only. |
| Pause | Keeps the list as it is until you choose Continue. |
| Clear | Empties the list. |
| Show 3 new | Appears when packets came in while you read. The list does not move when you scrolled down, when the mouse is on it or when a packet is open. |

The browser keeps the list, for the last three radios, so it is still there when you load the page again. The radio does
not keep packets: what it hears while no page is open is not in the list. "Clear" and "Clear message history on this
browser" remove it. Nodes under "Newly heard" in Contacts stay in the same way, for a week and up to 200.
A region has a name when the page knows it, else it says "another region". The radio only reports packets that it
received, not the ones that it sent. Those over 173 bytes are in the list too, and the
time is that of hearing, also when the connection was slow. Click a packet for its frequency error: how far beside the
frequency of this radio it was sent. These need a radio with this firmware:
see [every packet that the radio hears](companion_rx_log_reference.md).

### Managing a repeater

These come with the tools that you get after a login on a repeater or room server.

| Function | What it does |
| --- | --- |
| Last answers | Status and telemetry stay in this browser, for the last 40 nodes. After a login the page shows them with their age, until you choose Refresh. Passwords are never kept. "Clear message history on this browser" removes the answers, and so does "Log out of node" for that node. |
| Remove, at a neighbor | Only for an admin of a repeater. The neighbor comes back when the repeater hears it again. |
| View as guest | Only for an admin of a repeater. Shows the parts that a guest gets, with the telemetry that a guest gets. "Back to admin" goes back. Your login on the repeater does not change. |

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

### History and graphs

Under the numbers on the Status page: air in use and own sending with the most the radio may send, noise
floor, the last RSSI and SNR, packets received and sent, packets by type, receive errors, battery and free memory. A graph
only shows when the radio gives its value.

- Point at a graph, touch it, or go to it with Tab and use the arrow keys to read a value. Home and End go
  to the first and the last one.
- Under each graph are the lowest, average and highest value of what it shows. For packets, a step that is
  not complete does not count for those; `13 / 30 min` is how much of a step is known.
- "Packets by type" counts every packet that was heard, also the copies through other repeaters. The numbers
  under it are for the whole graph, or for the step you point at. Requests are also the answers to them.
- A dotted line is a restart of the radio.
- An empty part is a time of which nothing is known. The page only collects while it is open, once a
  minute. Firmware that keeps samples itself fills in what happened in the last 24 hours, for as long as it
  did not restart. Such a sample counts for 5 minutes.
- The browser keeps a value per minute for a day, and per 15 minutes for 30 days: about 170 KB for each
  radio, for the last three radios. "Clear graphs" removes them, and so does "Clear message history on this
  browser". What the radio still has does not come back after that.

"Busiest senders" are the names in adverts and channel messages, and the contacts that fit the hash in other
packets, counted while the page is open. After a day the count starts again when you open the page. Copies through several repeaters count once. "Repeaters heard
directly" counts the last hop of each flood packet, and adverts that came straight from a repeater.

### The Settings page

The first screen has what most people need: name, country, region, Wi-Fi, Bluetooth, message filter, web
password, language, and Save and Restore. Everything else is under Advanced, in five groups that open with
one tap: Radio and region, Filter rules and templates, Contacts and telemetry, This device, and
Management. The browser remembers which groups are open. The list at the side, or "Jump to…" on a phone,
goes to any part and opens its group.

### Message filter

Under Message Filter you choose what the radio hides:

| Choice | Hides |
| ------ | ----- |
| Nothing, the filter is off | Nothing. Your rules stay on the radio. |
| Broken and late messages | Damaged text, and messages more than an hour old or ahead. |
| Known spam names | The names that the Dutch spam uses. |
| Spam on the Dutch channels | Those names, damaged text, two patterns of spam text, and made-up hops. |
| My own rules | What you made yourself under Filter Rules. |

The second, third and fourth choice are templates of the Toolbox. "Save filter" loads the latest version. Without
internet the page uses the copy in the firmware, and says so. A choice replaces the rules on the radio. When
those are your own, the page asks first.

The filter works on this radio only. It keeps your own chats readable, and does not make the mesh quieter.

### Filter templates

In Settings, Advanced, Filter Templates, "Get templates" loads the templates for companions from the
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

### Bluetooth, and the screen of the radio

Bluetooth is off at first, because it takes about 50 KB of memory. Turn it on under Settings, on the screen, or with
`set ble.enabled 1`. One app can then connect over Bluetooth, next to the page and an app on port 5000. The PIN is on
the first page of the screen. On a radio without a screen it is 123456 until you change it on the page. The radio remembers the choice. Turning Bluetooth off ends the connection at once, but the
memory only comes back after a restart.

On a radio with little memory and Bluetooth on, a browser can briefly show "The radio is busy" while another one loads
the page. It tries again by itself after two seconds.

A phone that was paired with this radio on other firmware can refuse to connect. Let the phone forget the radio in its
Bluetooth settings, and pair again.

Radios with a screen have a page to switch each of these on or off with a long press: Bluetooth, CAD, the filter and
the web page. They are the same settings as here.

### Clock

A companion has no idea of the time after a restart: it starts at the time of its newest contact. An app or this page
sets the clock when it connects. For a radio that runs on its own there are two more ways, both off by default:

- **Over Wi-Fi (NTP)**: asks a time server when the radio has Wi-Fi, and again every 3 hours. The server is
  `pool.ntp.org`, or your own: a name or an IPv4 address. Only that one server is asked, so with a server on your own
  network the radio does not need the internet for this. A time from before this firmware was built is refused.
  While the server answers, the clock follows it in both directions, and an app that connects does not change it.
- **From the mesh**: as `clock mesh` on a repeater, see [cli_commands.md](cli_commands.md). When five nodes agree on the
  time in their signed adverts, the radio sets its clock to that. It does so only when nothing else has set the clock
  since the restart: no app, NTP or GPS. Turn it off and on to have it look again.

A repeater remembers the time of the last request of this radio, and refuses an older one. After a clock that was
ahead is set back, a login on such a repeater can be refused until the time has caught up.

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
| `get ble.enabled` / `set ble.enabled <0\|1>` | `> ble.enabled is now 1` | Bluetooth, off at first. Works at once, or answers `Error: not enough free memory, reboot and try again` |
| `get ntp` / `set ntp <on\|off>` | `> off` | Time over Wi-Fi, off at first |
| `get ntp.server` / `set ntp.server <name>` | `> pool.ntp.org` | A name or an IPv4 address of up to 63 characters, or `none` for the default |
| `get ntp.status` | `> synced 125s ago, step +3s` | Or `off`, `no Wi-Fi`, `waiting for an answer` or `wrong time from the server`. The step is how far the clock was off. |
| `clock mesh` | `> on, waiting, src 3/5 w300s t360m, last never, now ... UTC` | Time from the mesh, off at first. `on`, `off`, `quorum`, `window` and `timeout` as on a repeater |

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
| 17 | 1 | how many samples follow, 0 to 5 |
| 18 | 30 each | samples, oldest first |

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
| 18 | 2 | heard: channel messages and channel data |
| 20 | 2 | heard: direct messages |
| 22 | 2 | heard: adverts |
| 24 | 2 | heard: confirmations and paths |
| 26 | 2 | heard: requests and answers |
| 28 | 2 | heard: other packets |

All values from offset 6, except the free memory, count since the previous sample and stop at 65535.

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
may take 160 KiB.
`scripts/companion_web_mock.py` is a simulated radio to try the page without hardware.

```
python scripts/companion_web_mock.py
node scripts/companion_words_test.js
node scripts/companion_install_test.js
```

`scripts/companion_web_smoke_*.js` are the browser tests, against that simulated radio. The first lines of each
file say how to run it.

A new text on the page goes in as ``T`...` `` and needs its Dutch and German in
`webui/companion/words.js`. `companion_words_test.js` tells which ones are missing.
