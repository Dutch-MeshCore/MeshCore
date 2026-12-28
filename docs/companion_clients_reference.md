# Two apps on one companion

## Overview

A DMC-only feature of the companion firmware. A companion with two connections
serves two apps side by side, for example a phone over Bluetooth and a computer
over Wi-Fi (TCP port 5000). Each app gets every message and its own answers.

There is nothing to switch on. The apps do not have to be changed.

---

# Which boards have it

| Board | Build | Connections |
| --- | --- | --- |
| Heltec V3, WSL3, V4, V4 TFT, V4 R8, Wireless Paper | `*_companion_radio_ble` | Bluetooth, Wi-Fi |
| LilyGo T-Beam S3 Supreme | `*_companion_radio_ble` | Bluetooth, Wi-Fi |
| RAK3112, Xiao S3, Xiao S3 WIO | `*_companion_radio_ble` | Bluetooth, Wi-Fi |
| ThinkNode M7 | `*_companion_radio_ble` | Bluetooth, Wi-Fi, network cable |
| ThinkNode M5 | `*_companion_radio_usb` | USB, Wi-Fi |

Other builds serve one app, as before. That includes the `*_companion_radio_wifi`
builds and the Pico W and Pico 2 W.

## Using Wi-Fi

Wi-Fi needs your network name and password. Send these in the console of your
app, then restart the radio:

```
set wifi.ssid <name>
set wifi.pwd <password>
```

`get wifi.ip` shows the address of the radio. Point the second app at that
address, port 5000. `set wifi.enabled 0` and a restart turn Wi-Fi off.

---

# Safety of TCP port 5000

**Anyone who can reach TCP port 5000 has full control of the radio.** Only
connect the radio to a network that you trust, and do not open the port to the
internet. This also goes for the network cable of the ThinkNode M7.

---

# What the apps share

| Shared | Meaning |
| --- | --- |
| Contacts | One list in the radio |
| Channels | One set in the radio |
| Settings | Radio, name, position and all other settings |
| Login at a repeater | The repeater sees one radio. A logout in one app logs out both |

# What each app gets for itself

| For itself | Meaning |
| --- | --- |
| Answers | An app sees the answers to its own questions |
| Read marks | Each app gets every message, also when the other one has read it |
| Console answers | Shown only in the app that typed the command |
| Delivery marks | Normally shown only in the app that sent the message |
| Contact list | Both can load it at the same time |
| Path hash size | An app can ask for its own, see [Path hash size](#path-hash-size) |

**What you send in one app does not show in the other app.**

The radio keeps these things per connection, not per app. A second phone on
Bluetooth continues where the first phone stopped. It does not get the messages
that the first phone already read.

If both apps log in at the same repeater at the same time, both see the result.

## Path hash size

For apps that want another path hash size than the radio, for instance per chat.
The command frame is `61, 1, <size>`:

| Size | Meaning |
| --- | --- |
| 0, 1, 2 | 1, 2 or 3 bytes per hop |
| 255 | The setting of the radio (`path.hash.mode`) again |

The radio answers OK, or error 6 (illegal argument) for another size. It counts
for all that this connection sends to the whole mesh after that: messages,
adverts, and logins and requests without a known path. It does not count for the
other app or for what the radio sends by itself. It is only kept in RAM and ends
with the connection.

Firmware without this, and builds that serve one app, answer error 1
(unsupported command). `61, 0, <size>` changes the saved setting, as before.

---

# What the other app sees after a change

| Change in one app | The other app |
| --- | --- |
| Contact added | Gets a notice |
| Contact changed, or its path reset | Gets a notice |
| Contact removed | Gets a notice |
| Channel changed | Gets no notice. Sending to that channel gives an error until it has read the channel again, for example after a reconnect |
| Radio, name, position, other settings, private key | Gets no notice. It sees the change the next time it starts |

Whether your app updates its screen at once after a notice depends on the app.

While one app loads contacts and the other removes one, the list can show a
contact twice. No contact is skipped.

---

# Messages

The radio keeps up to 256 messages for the apps. An app that was away gets the
messages it has not read when it comes back.

Text from another person's radio is an ordinary message for both apps. One
exception: if an app sent that radio a command, the answer is shown only in that
app. The radio cannot tell such an answer from a command that the person sends
to you, so a command that comes while an app waits for the answer is also shown
only in that app. If just one app is connected, it always gets the text. On the
ThinkNode M5 this is not so for an app on Wi-Fi, see
[ThinkNode M5](#thinknode-m5-over-usb).

When the memory is full, the radio drops the oldest message of the first group
that is not empty:

1. messages that every app has read, of the apps that asked for messages since
   the restart
2. messages that only some of these apps have read
3. messages that no app has read

In groups 2 and 3 channel messages go before direct messages.

The unread number on the screen of the radio counts the messages that no app has
read.

## When a message can show twice

* You move an app from Bluetooth to Wi-Fi, or back. The new connection can get
  messages that you read before and that are still in memory.
* The connection drops just after a message arrived in the app. The radio may
  send that message again.

## Restart

**Messages are kept in RAM. After a restart of the radio they are gone, also the
unread ones.**

The radio also forgets telemetry subscriptions. If a sensor sends telemetry to
your app by itself, the app must subscribe again after a restart of the radio.

---

# Answers that do not arrive

These rules also count when you use only one app.

| Situation | What happens | What to do |
| --- | --- | --- |
| Both apps ask the same repeater something at about the same time, and an answer could be for either | Neither app gets it, and asking again soon does not help | Wait two minutes in which neither app sends a console command to that repeater. Then ask again |
| A console answer arrives more than two minutes after the command, or never | It is not shown. The other app can miss its answers from that repeater in these two minutes | With one app: send the command again at once. If both apps use that repeater: wait two minutes in which neither app sends it a console command. Then ask again |
| Your app disconnects while it waits for a console answer | The answer is not shown after you reconnect | Send the command again |
| Your app disconnects while it waits for other data from a repeater | The answer may not be shown | Ask again |
| One app sends 25 or more requests in two minutes that get no answer | The answer to an old one can get lost. The other app can miss the status of a repeater with old firmware | Wait two minutes, then ask again |
| More than 32 console questions are open at once | The answer to an old one can get lost | Send the command again |

The radio remembers at most 32 open console questions, for two minutes each.
This number is for both apps together.

Most answers carry a mark that says which question they belong to. Then each app
gets its own answer, also when both ask at the same time.

---

# Good to know

## A new app over TCP

A new app over TCP takes the place of the earlier TCP app. In a rare case the new
app sees a late answer that was meant for the earlier one. The app on Bluetooth
or USB notices nothing. On the ThinkNode M7, Wi-Fi and the network cable each
have their own place.

## An app over TCP that stops reading

If a computer goes to sleep or loses Wi-Fi, its connection can stay open. The
radio does not wait for it: the other app and the mesh go on all that time.

The radio closes the connection when its send buffer is full and the app has
taken nothing for 30 seconds. On a quiet mesh the buffer fills slowly, so this
can take half an hour. Connect again to go on.

## ThinkNode M5 over USB

The radio cannot see that a program on the USB port was changed for another. Both
count as the same app. The new program continues where the old one stopped, and
can get answers that were meant for the old one.

The radio also cannot see if a program is connected to the USB port at all. So an
app on Wi-Fi never counts as the only app. If that app sent a command to another
person's radio and then connected again, a text from that person in the next two
minutes may not be shown. The same can happen if the USB port sent the command.
