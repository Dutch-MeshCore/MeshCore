# Web Panel

On ESP32 observer builds the firmware serves a local configuration web panel
(`WebConfigServer`). The panel is RAM-only: no web state is persisted, and changes go
through the CLI `set` handlers.

## What it is

A local web server on the device that lets you configure and check status without an
external connection. Available only on ESP32 observer builds.

## Two modes

- **SETUP**: SoftAP with a captive portal. Raised automatically on first boot with no WiFi,
  or manually with `start webconfig ap`. Used to enter the first WiFi credentials.
- **LAN**: bound to the station connection once WiFi is up, via `start webconfig`, with
  admin-password login.

## Access

1. Find the IP address with `get link.status`.
2. Start the panel with `start webconfig` and open `http://<ip-address>` in a browser.
3. Log in with the admin password.

The rest of this section applies to dev builds after `v1.19.0.1`.

Open the panel by the IP address of the node or by a local name: a name without a dot, or a
name that ends in `.local`, `.lan`, `.home`, `.home.arpa`, `.internal`, `.localdomain` or
`.fritz.box`. The node does not announce a name itself, so a name works only if your network
knows it. If you use any other name, the node sends your browser to the IP address.

If you open the panel through a reverse proxy, let the proxy send the IP address of the node
as `Host` and remove the `Origin` header. This applies to every proxy whose name or port
differs from what the node receives, so also to a local name such as `http://node.lan` or
`https://node.lan:8443`. If this is not set up, the panel opens but login fails with
`request from another site` (error 403), or your browser is sent to the IP address of the node.

With a port forward on your router, a public name such as `node.example.com:8080` leads to the
IP address of the node in your own network. That address does not open from outside.
The panel uses plain HTTP, so do not open it to the internet. From outside, use a VPN to your
own network.

The panel cannot be shown inside another website, for example in a frame on a dashboard.

## What it edits

Device name, WiFi, MQTT identity and brokers, and other observer settings that the CLI
exposes.

## Neighbours

This tab is in dev builds after `v1.19.0.1`.

The **Neighbours** tab shows the repeaters that the node heard directly, so without a hop in
between. For each neighbour you see the name, the start of the key, the distance and direction,
the signal (SNR) and how long ago the node heard it. Name and position come from the neighbour's
own advert. A higher SNR is better: 5 dB is a stronger signal than -10 dB. The list refreshes every
10 seconds while the tab is open. The order stays the same while a neighbour is selected; tap its
row in the list again to clear the selection. In some browsers the list then sorts again only after
you also tap somewhere else.

Above the list is a map without a background: your node in the middle, rings for the distance and
north at the top. The map also works without internet. Tap a dot or a row in the list to highlight
a neighbour. If neighbours are too close together, the map moves their dots apart and draws a line
to the real place.

- **You see no map**: the node does not know its own position, or it has not heard a neighbour with
  a position yet, for example right after a restart. Fill in your own position on the **Radio** tab
  (`Latitude` and `Longitude`) and save.
- **no position**: the neighbour does not send a position, or the node has not heard an advert
  from it yet. It is in the list, but not on the map.
- **position unlikely**: according to its advert, the neighbour is more than 200 km away. A direct
  signal almost never gets that far, so the position is probably wrong. It is not on the map.
- **last heard: unknown**: the clock of the node was set only after it heard the neighbour. After
  the next advert the time is right again.

The list is kept in memory only and is empty after a restart. A room server without a neighbour
table does not have this tab. You do not see it during the first setup through the hotspot of the
node either; on a board with Ethernet, where you log in for that setup, you do see it.

## OTA updates

### Local web OTA

Upload a binary yourself through the browser (ElegantOTA):

- `start ota`: serves on the station IP when on WiFi, otherwise raises a `MeshCore-OTA`
  hotspot.
- `start ota ap`: always via a hotspot.

**In `v1.19.0.1` and older this page has no password**: anyone on the same network or hotspot can
upload firmware. Run `stop ota` as soon as you are done.

In later dev builds the page asks for a login: user `admin` and the admin password. Change the factory password
first and use a long one with plain ASCII characters only. Someone who listens on the same
network or hotspot can reuse a captured login until the page closes or the next `start ota`,
so run `stop ota` when you are done. The page also closes 15 minutes after `start ota`.

### OTA over an update channel (observer/MQTT boards)

WiFi observer builds can pull a build from the update server and flash themselves, without
a manual upload:

- `ota check`: report the available build.
- `ota branch`: show the current channel.
- `ota branch dev`: pull from the `dev` channel from now on.
- `ota branch stable`: pull from the `stable` channel from now on.
- `ota branch default`: clear the channel override.
- `ota update`: download the available build and flash it.

The node reports the channels as `beta` (= `dev`) and `prod` (= `stable`); `ota branch beta` and `ota branch prod` work too.

These `ota` commands are in observer builds, in companions with WiFi and in dev builds of the
Companion Observer, not in a plain repeater.

## Notes

- The panel uses plain HTTP; open it only on a network you trust.
- Turn the panel off with `stop webconfig` when done, to free memory for MQTT.
