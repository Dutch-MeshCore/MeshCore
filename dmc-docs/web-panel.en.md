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

1. Find the IP address with `get wifi.status`.
2. Open the panel in a browser.
3. Log in with the admin password.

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

## OTA updates

### Local web OTA

Upload a binary yourself through the browser (ElegantOTA):

- `start ota`: serves on the station IP when on WiFi, otherwise raises a `MeshCore-OTA`
  hotspot.
- `start ota ap`: always via a hotspot.

The page asks for a login: user `admin` and the admin password. Change the factory password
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

These `ota` commands are available on observer builds only.

## Notes

- The panel uses plain HTTP; open it only on a network you trust.
- Turn the panel off when done to free memory for MQTT.
