# DutchMeshCore Firmware

DutchMeshCore liefert Repeater-Firmware für das niederländische MeshCore-Netzwerk in
drei Varianten: Repeater mit Filtern (`dmc-dev`), Repeater mit Filtern und PacketLog
(`dmc-dev-packetlog`) und Observer mit On-Device-MQTT und OTA (`dmc-observer-dev`).
Dazu kommen zwei Companion-Builds: der Companion mit Empfangsfilter (`dmc-dev`) und der
Companion Observer, ein WiFi-Companion und MQTT-Observer in einem (`dmc-observer-dev`).
Siehe [Releases](releases.md).

## Ich möchte

- Ein Board auswählen: [Boards](boards.md)
- Firmware flashen: [Releases](releases.md)
- Von älterer Firmware aktualisieren: [Migration](migration.md)
- Über den Browser konfigurieren: [Webpanel](web-panel.md)
- Automatisieren oder skripten: [Repeater-API](api.md)
- Firmware selbst bauen: [Lokale Builds](local-builds.md)
- DMC-spezifische Befehle: [Custom CLI](custom-cli.md)

## Endanwender-Anleitungen

Beginne bei [Boards](boards.md), um Hardware zu wählen, flashe über
[Releases](releases.md), [migriere](migration.md) ein vorhandenes Gerät und
konfiguriere es über die serielle Konsole oder mit der
[Toolbox](https://toolbox.dutchmeshcore.nl). Ein Observer hat auch ein
[Webpanel](web-panel.md).

## Entwicklerhinweise

Baue Firmware lokal mit PlatformIO: siehe [Lokale Builds](local-builds.md). Die Befehle,
die DMC zusätzlich zu Upstream bereitstellt, stehen in [Custom CLI](custom-cli.md).

## Aktueller Umfang

DutchMeshCore ist ein reiner Downstream-Fork von
[meshcore-dev/MeshCore](https://github.com/meshcore-dev/MeshCore). Änderungen fließen von
Upstream ein, nie umgekehrt. Der Basis-Branch ist `dmc-dev`, aktuell mit der
Upstream-Firmware `v1.19.0` synchronisiert. Die aktuelle DMC-Version ist `v1.19.0.1`. Builds
melden zum Beispiel `v1.19.0.1-dutchmeshcore.nl-<hash>`; Dev-Builds tragen eine
Kanalmarkierung: `v1.19.0.1-dev-dutchmeshcore.nl-<hash>`. Diese Seite dokumentiert die
DMC-Ergänzungen; allgemeine MeshCore-Konzepte findest du im Upstream-Projekt.

## DutchMeshCore-Verweise

- [MeshWiki](https://meshwiki.nl) (Wiki und Regionsübersicht)
- [Discord](https://discord.dutchmeshcore.nl) (Community)
- [dutchmeshcore.nl](https://dutchmeshcore.nl) (Hauptseite)
- [Toolbox](https://toolbox.dutchmeshcore.nl) (Kanäle, MQTT, Flasher und mehr)
