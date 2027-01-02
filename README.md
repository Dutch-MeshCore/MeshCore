# MeshCore Sentinel 1.0

This branch adds a local Public flood filter to the Dutch MeshCore repeater.
It runs on ESP32 and nRF52 without a network service. Twenty individually
switchable detectors share a bounded history and report packet decisions over
serial. Private messages and other channels are outside Sentinel's scope.

**[Packet reference and CLI guide](packet-reference.md)** · [Tests and implementation](sentinel/README.md) · [DMC packet filter](docs/packet_filter_reference.md)

## Which part do I need?

- **First-time operator** — [connect over USB](#first-connection) and check what is active.
- **Investigating a log entry** — [read sample decisions](packet-reference.md#worked-examples) and [look up the detector](#all-20-detectors).
- **Choosing a board** — [check measured memory use](#build-verification) and [build the matching firmware](#build-and-update).
- **Evaluating the filter** — [compare blocking and review results](#sentinel-10-test-results).

Sentinel examines parsed Public group text on flood routes. It uses local receipt
time, message content and the displayed name. It cannot verify the sender.
If Sentinel drops a packet, only this repeater stops forwarding that copy.
Other repeaters and independent Dutch MeshCore rules make their own decisions.

## First connection

1. Confirm that you have the **repeater** build for your exact board. A companion or phone app will not provide these commands.
2. Connect a data-capable USB cable. Open the board's serial port in a terminal such as PuTTY at **115200 baud**. Close other programs using that port.
3. Enter each line separately and press Enter. Omit the output prompt `>`.
4. Save the replies before changing anything. These checks are read-only.

```text
filter
filter sentinel stats
filter sentinel rules
filter sentinel research
filter sentinel names profile
filter sentinel score
```

A possible reply to the second command is shown below.

```text
> Sentinel protect filter=on dry=0 names=0 campaign=0 echo=0 repeat7d=0
```

Here the master filter is enabled, dry-run is off and Sentinel can reject
eligible traffic. A zero counter simply means no matching event has been
recorded in the current history. It says nothing about total radio traffic.

**To observe on an isolated board**, enter `filter sentinel monitor` before
connecting it to live traffic. Verify the mode with `filter sentinel stats`.
Monitor applies only to Sentinel. Other Dutch MeshCore rules remain in force.
Reboot restores Protect and all 20 switches. Check again after any reset.

**Two similarly named commands** matter when checking results. The
`names=` field in `stats` counts the original `name` detector. For learned
name parts use `filter sentinel names profile`. The short `rules` display
covers switches 1–16. Use `research` for 17–19 and the profile for 20.

## All 20 detectors

The original 19 switches are listed first. Dynamic name review is number 20.
Use the exact spelling in the **Switch** column. For example, enter
`filter sentinel names profile` to check number 20. A stem is the part of
a display name left after removing trailing digits.

| # | Switch | What can trigger it | Family | Points |
|---:|---|---|---|---:|
| 1 | `name` | A built-in display name stem followed by one to six digits | Name | 10 |
| 2 | `campaign` | The number changes on a known stem and both messages contain campaign context within 24 hours | Name | 70 |
| 3 | `echo` | A copy adds the same number of trailing spaces to both name and text within 30 minutes | Copy | 15 |
| 4 | `repeat7d` | The contextual number change occurs within seven days | Name | 30 |
| 5 | `dynamic` | A strict echo arrives within 20 minutes for one predecessor or 10 minutes for several | Copy | 55 |
| 6 | `text_only` | Only the message gains trailing spaces within 30 minutes, with at least 12 bytes of text | Copy | 45 |
| 7 | `exact` | A third identical name and message pair appears within 10 minutes | Copy | 10 |
| 8 | `chain` | A strict echo follows a version already padded by at least two spaces on each field | Copy | 65 |
| 9 | `role` | A known combination of role names and dialogue patterns matches | Name | 60 |
| 10 | `template` | Text matches a built-in phrase fingerprint | Phrase | 45 |
| 11 | `learned` | Three stems use the same normalized phrase of at least 24 bytes within a day | Phrase | 35 |
| 12 | `timer` | Extra spaces and the delay between copies follow the timing model | Review | 0 |
| 13 | `reviewed` | A phrase matches the compiled list during its validity period | Phrase | 45 |
| 14 | `burst` | Copy activity involves at least two other stems within three minutes | Review | 0 |
| 15 | `phrase` | Six consecutive words recur under two other stems within a day | Review | 0 |
| 16 | `dialogue` | A message combines several conversational cues, such as a greeting and radio terms | Review | 0 |
| 17 | `linked` | Language, copy and sequence or timing evidence occur together | Review | 0 |
| 18 | `restart` | A previously observed signal family returns after at least an hour of silence | Review | 0 |
| 19 | `reuse` | The same normalized message appears under two earlier different stems | Review | 0 |
| 20 | `names` | Reused text arrives under a name made of recently learned components | Review | 0 |

Only the strongest match in each scored family counts. Add the three family
scores, up to 100. At 70 or above, Protect requests a drop. The eight review
switches add context to the log without raising the score. A zero-point hit
can accompany a scored hit on the same packet.

## Sentinel 1.0 test results

The [tested firmware revision](https://github.com/Joehoehoepi/MeshCore/commit/e44aa70c86a76cdb37bbcc241b2b4b1ebadb4f22)
was replayed against **66,051 records per platform** with separate channel
histories. The live filter targets Public. Of 18,199 unique Public messages,
1,424 were labelled spam. Each percentage below uses those same 1,424 as
its denominator. Twelve spam labels on other channels were outside scope.

| Decision or analysis | Confirmed spam found | Recall |
|---|---:|---:|
| Protect threshold alone | 612 | 42.98% |
| Protect or a role or reuse signal | 1,245 | 87.43% |
| Above plus dynamic name review | 1,265 | 88.83% |
| Desktop reference with a different history model | 1,294 | 90.87% |
| Any signal on ESP32 | 1,315 | 92.35% |
| Any signal on nRF52 | 1,312 | 92.13% |

**Only the first row estimates automatic blocking by Sentinel.** The other
rows are offline comparisons. There is no 88.83% mode to select. Adding
dynamic names to the review set found 20 more confirmed cases and 121 more
unclassified messages. Both platforms agreed on this set.

The combined review set missed 159 confirmed cases and included 2,466
unclassified messages. It matched none of 20 known normal or 63 tentative
control messages. Treating every signal as a block would have caught seven
known normal messages. Labels were selected retrospectively. Precision and
the network-wide false positive rate remain unknown.

### Build verification

| Repeater | Static RAM used / available (bytes) | Flash used / available (bytes) |
|---|---:|---:|
| Heltec T114 | 103,444 / 235,520 (43.9%) | 570,068 / 815,104 (69.9%) |
| Heltec V4 | 136,156 / 2,097,152 (6.5%) | 1,289,041 / 6,553,600 (19.7%) |
| XIAO S3 WIO | 134,864 / 327,680 (41.2%) | 1,238,709 / 3,342,336 (37.1%) |

All three PlatformIO builds passed. ELF memory totals and image checksums
were verified. Sentinel itself occupies 42,056 bytes on nRF52 and 47,176
bytes on ESP32, already included above. Available memory is the build
environment's reported budget. Static usage cannot predict peak runtime
memory or radio performance.

Ten Python tests and the synthetic C++ checks passed. The replay preserved
previous decisions with the new advisory bit masked out. The WASI compiler
ignored the GCC-specific `noclone` attribute. These were offline tests,
with no on-air validation.

## Build and update

Build from this checkout with PlatformIO. Select one matching environment.

```sh
pio run -e Heltec_t114_repeater
pio run -e heltec_v4_repeater
pio run -e Xiao_S3_WIO_repeater
```

For [MeshCore Flasher](https://flasher.meshcore.io/) custom firmware, use the
T114 application DFU ZIP with a compatible bootloader. ESP32 application BINs
require an existing compatible bootloader and partition layout. Keep erase
disabled for application updates. Do not rename an application BIN to a
merged image. Back up settings before updating. Serial flashing requires
a supported browser and USB connection. No automatic catalog entry is implied.

Sentinel 1.0 is the filter version. The underlying MeshCore version is tracked separately.
The original project documentation follows below.

---

## About MeshCore

MeshCore is a lightweight, portable C++ library that enables multi-hop packet routing for embedded projects using LoRa and other packet radios. It is designed for developers who want to create resilient, decentralized communication networks that work without the internet.

## 🔍 What is MeshCore?

MeshCore now supports a range of LoRa devices, allowing for easy flashing without the need to compile firmware manually. Users can flash a pre-built binary using tools like Adafruit ESPTool and interact with the network through a serial console.
MeshCore provides the ability to create wireless mesh networks, similar to Meshtastic and Reticulum but with a focus on lightweight multi-hop packet routing for embedded projects. Unlike Meshtastic, which is tailored for casual LoRa communication, or Reticulum, which offers advanced networking, MeshCore balances simplicity with scalability, making it ideal for custom embedded solutions, where devices (nodes) can communicate over long distances by relaying messages through intermediate nodes. This is especially useful in off-grid, emergency, or tactical situations where traditional communication infrastructure is unavailable.

## ⚡ Key Features

* Multi-Hop Packet Routing
  * Devices can forward messages across multiple nodes, extending range beyond a single radio's reach.
  * Supports up to a configurable number of hops to balance network efficiency and prevent excessive traffic.
  * Nodes use fixed roles where "Companion" nodes are not repeating messages at all to prevent adverse routing paths from being used.
* Supports LoRa Radios – Works with Heltec, RAK Wireless, and other LoRa-based hardware.
* Decentralized & Resilient – No central server or internet required; the network is self-healing.
* Low Power Consumption – Ideal for battery-powered or solar-powered devices.
* Simple to Deploy – Pre-built example applications make it easy to get started.

## 🎯 What Can You Use MeshCore For?

* Off-Grid Communication: Stay connected even in remote areas.
* Emergency Response & Disaster Recovery: Set up instant networks where infrastructure is down.
* Outdoor Activities: Hiking, camping, and adventure racing communication.
* Tactical & Security Applications: Military, law enforcement, and private security use cases.
* IoT & Sensor Networks: Collect data from remote sensors and relay it back to a central location.

## 🚀 How to Get Started

- Watch the [MeshCore QuickStart Playlist](https://www.youtube.com/watch?v=iaFltojJrAc&list=PLshzThxhw4O4WU_iZo3NmNZOv6KMrUuF9) by The Comms Channel
- Watch the [MeshCore Technical Presentation](https://www.youtube.com/watch?v=OwmkVkZQTf4) by Liam Cottle.
- Read through our [Frequently Asked Questions](./docs/faq.md) and [Documentation](https://docs.meshcore.io).
- Flash the MeshCore firmware on a supported device.
- Connect with a supported client.

For developers:

- Install [PlatformIO](https://docs.platformio.org) in [Visual Studio Code](https://code.visualstudio.com).
- Clone and open the MeshCore repository in Visual Studio Code.
- For the LilyGO T3 STM32, see the [board build and flashing guide](./variants/lilygo_t3_stm32/README.md).
- See the example applications you can modify and run:
  - [Companion Radio](./examples/companion_radio) - For use with an external chat app, over BLE, USB or Wi-Fi.
  - [KISS Modem](./examples/kiss_modem) - Serial KISS protocol bridge for host applications. ([protocol docs](./docs/kiss_modem_protocol.md))
  - [Simple Repeater](./examples/simple_repeater) - Extends network coverage by relaying messages.
  - [Simple Room Server](./examples/simple_room_server) - A simple BBS server for shared Posts.
  - [Simple Secure Chat](./examples/simple_secure_chat) - Secure terminal based text communication between devices.
  - [Simple Sensor](./examples/simple_sensor) - Remote sensor node with telemetry and alerting.

The Simple Secure Chat example can be interacted with through the Serial Monitor in Visual Studio Code, or with a Serial USB Terminal on Android.

## ⚡️ MeshCore Flasher

We have prebuilt firmware ready to flash on supported devices.

- Launch https://meshcore.io/flasher
- Select a supported device
- Flash one of the firmware types:
  - Companion, Repeater or Room Server
- Once flashing is complete, you can connect with one of the MeshCore clients below.

## 📱 MeshCore Clients

**Companion Firmware**

The companion firmware can be connected to via BLE, USB or Wi-Fi depending on the firmware type you flashed.

- Web: https://app.meshcore.nz
- Android: https://play.google.com/store/apps/details?id=com.liamcottle.meshcore.android
- iOS: https://apps.apple.com/us/app/meshcore/id6742354151?platform=iphone
- NodeJS: https://github.com/liamcottle/meshcore.js
- Python: https://github.com/fdlamotte/meshcore-cli

**Repeater and Room Server Firmware**

The repeater and room server firmware can be set up via USB in the web config tool.

- https://config.meshcore.io

They can also be managed via LoRa in the mobile app by using the Remote Management feature.

## 🛠 Hardware Compatibility

MeshCore is designed for devices listed in the [MeshCore Flasher](https://meshcore.io/flasher)

## 📜 License

MeshCore is open-source software released under the MIT License. You are free to use, modify, and distribute it for personal and commercial projects.

## Contributing

Please submit PR's using 'dev' as the base branch!
For minor changes just submit your PR and we'll try to review it, but for anything more 'impactful' please open an Issue first and start a discussion. It is better to sound out what it is you want to achieve first, and try to come to a consensus on what the best approach is, especially when it impacts the structure or architecture of this codebase.

Here are some general principles you should try to adhere to:
* Keep it simple. Please, don't think like a high-level lang programmer. Think embedded, and keep code concise, without any unnecessary layers.
* No dynamic memory allocation, except during setup/begin functions.
* Use the same brace and indenting style that's in the core source modules. (A .clang-format is probably going to be added soon, but please do NOT retroactively re-format existing code. This just creates unnecessary diffs that make finding problems harder)

Help us prioritize! Please react with thumbs-up to issues/PRs you care about most. We look at reaction counts when planning work.

### Running unit tests

To run unit tests, run the following command:

```bash
pio test --environment native --verbose
```

## Road-Map / To-Do

There are a number of fairly major features in the pipeline, with no particular time-frames attached yet. In very rough chronological order:
- [X] Companion radio: UI redesign
- [X] Repeater + Room Server: add ACL's (like Sensor Node has)
- [X] Standardise Bridge mode for repeaters
- [ ] Repeater/Bridge: Standardise the Transport Codes for zoning/filtering
- [X] Core + Repeater: enhanced zero-hop neighbour discovery
- [ ] Core: round-trip manual path support
- [ ] Companion + Apps: support for multiple sub-meshes (and 'off-grid' client repeat mode)
- [ ] Core + Apps: support for LZW message compression
- [ ] Core: dynamic CR (Coding Rate) for weak vs strong hops
- [ ] Core: new framework for hosting multiple virtual nodes on one physical device
- [ ] V2 protocol spec: discussion and consensus around V2 packet protocol, including path hashes, new encryption specs, etc

## 📞 Get Support

- Report bugs and request features on the [GitHub Issues](https://github.com/meshcore-dev/meshcore/issues) page.
- Find additional guides and components on [my site](https://buymeacoffee.com/ripplebiz).
- Join [MeshCore Discord](https://meshcore.gg) to chat with the developers and get help from the community.
