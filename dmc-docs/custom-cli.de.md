# Custom CLI

Dies sind die Befehle, die DMC zusätzlich zu Upstream-MeshCore bereitstellt. Die
vollständige CLI-Referenz findest du in
[`docs/cli_commands.md`](https://github.com/Dutch-MeshCore/MeshCore/blob/dmc-dev/docs/cli_commands.md)
und
[`docs/packet_filter_reference.md`](https://github.com/Dutch-MeshCore/MeshCore/blob/dmc-dev/docs/packet_filter_reference.md).

Diese Seite beschreibt die stabile Version, außer wenn **dev** dabeisteht. Die beiden Dokumente
beschreiben den neuesten Dev-Build: Gibt ein Befehl einen Fehler, prüfe mit `ver` deine Version.

## Packet-Filter

`filter ...` (nur Repeater). Standardmäßig **aus**. Direkt geroutete Pakete und
ACL-Kontaktpakete werden übersprungen. Der Zustand wird in `/filter_prefs` gespeichert.

- `filter`: Status und Summen je Grund
- `filter help`
- `filter on` / `filter off`
- `filter reset`
- `filter dryrun on|off` (Drops zählen, aber weiterhin weiterleiten; Statuszeile endet auf `(dry-run)`)
- `filter types`
- `filter count`
- `filter hops <type> <max_hops>` (Typ `00`-`11`, Hops `0`-`64`)
- `filter rate <type> <limit> <seconds> [soft]` (`soft` = probabilistische weiche Kappung,
  muss kleiner als `limit` sein; `0` = harte Kappung)
- `filter channel list|add|remove <#name|Public>` (bis zu 16, nur GRP_TXT; `add` prüft den Schlüssel über den MAC)
- `filter channel add hash <#name|Public>` (nur Hash-Byte, blockt auch andere Kanäle mit demselben Byte)
- `filter hash <min_bytes>` (1-3, minimale Path-Hash-Größe)
- `filter malformed on|off` (UTF-8-/Strukturvalidierung von öffentlichem GRP_TXT)
- `filter advert <stunden>` (0-720; das Advert jedes Knotens höchstens einmal pro Fenster
  weitergeleitet, `0` = aus) / `filter advert clear`
- `filter path list|add|remove <hex>` (bis zu 8 Präfixe mit 2-8 Hex-Ziffern; verwirft alles,
  was über einen Repeater mit diesem ID-Präfix kam)
- `filter sender add <name> [secs] [prob]` / `remove` / `list` (bis zu 8; Name exakt, `Bot*` = Präfix;
  `secs` 0 = blockieren, sonst eine Nachricht pro `secs` durchlassen; `prob` 1-100 = Anteil, den die Regel entscheidet)
- `filter text add <muster> [secs] [prob]` / `remove` / `list` (bis zu 8; Teilstring, `^` = Nachrichtenanfang, `\s` = Leerzeichen)
- Absender- und Textmuster kennen auch Mengen `[a-z]`, Anzahlen `{n,m}`, `.{n,m}`, Alternativen `a|b`, ein
  abschließendes `$`, `\s` für Leerraum (z. B. `.{0,64}\s` = Name endet auf ein Leerzeichen)
  und `\`-Escapes; ein Muster ohne `[ { | \ $` wirkt wie bisher
- `filter watch add|remove|list <#name>` (bis zu 4 Kanäle, die die Regeln lesen dürfen, neben Public)
- `filter watch add <name> <hex-schlüssel>` (privater Kanal mit seinem Schlüssel aus 32/64 Hex-Zeichen; der
  Schlüssel wird nie wieder angezeigt)
- `filter allow add|remove <absender> [kanal]` / `list` (bis zu 8; der Absender umgeht die Absender-/Textregeln auf
  diesem Kanal, oder auf jedem Kanal, wenn keiner angegeben ist)
- `filter snr <dB>|off` (-30 bis 20; Floods, die schwächer empfangen werden, nicht weiterleiten)
- `filter age <Minuten>|off` (1-10080; verwirft Gruppennachrichten auf Public und beobachteten
  Kanälen, die älter sind oder ebenso weit in der Zukunft liegen, nach der Uhr des Repeaters; inaktiv, solange die Uhr nicht gestellt ist)
- `filter stats <topic>` mit topic = `hops|rate|hash|channel|malformed|top|advert|path|air|sender|text|allow|age|snr`
  (`air` = geschätzte eingesparte Sendezeit)
- **dev**: `filter whitelist`, `filter key`, `filter forged` (auch `dm`), `filter air`, `filter flow`, `filter loop`,
  `filter multipart`, `filter hops unscoped`, `filter advert time`, `filter path first`, `filter rules` und
  `filter help <gruppe>`. Außerdem: 16 Pfad-Präfixe und bis zu 64 Absender- und 64 Textregeln mit 48 und
  64 Zeichen (stabil: je 8, mit 15 und 23 Zeichen)

### Pakettypen

| ID | Typ | ID | Typ |
| --- | --- | --- | --- |
| `00` | REQ | `06` | GRP_DATA |
| `01` | RESPONSE | `07` | ANON_REQ |
| `02` | TXT_MSG | `08` | PATH |
| `03` | ACK | `09` | TRACE |
| `04` | ADVERT | `10` | MULTIPART |
| `05` | GRP_TXT | `11` | CONTROL |

## Companion-Filter

`filter ...` auf der **Companion**-Firmware: blendet Müll und unerwünschte Kanalnachrichten in der
App aus. Wird über die Befehlskonsole der App, USB-Seriell oder Remote-CLI gesendet. Standardmäßig
**aus**; Direktnachrichten werden nie gefiltert. Gespeichert in `/cfilter.json`. Siehe
[`docs/companion_filter_reference.md`](https://github.com/Dutch-MeshCore/MeshCore/blob/dmc-dev/docs/companion_filter_reference.md).

- `filter`: Status und Summen pro Grund
- `filter help` / `filter on` / `filter off` / `filter reset`
- `filter malformed on|off` (falscher Zeitstempel, leerer Text oder ungültiges UTF-8, auf jedem eigenen Kanal)
- `filter age <Minuten>|off` (1-10080; Gruppennachrichten, die älter sind oder ebenso weit in der Zukunft liegen)
- `filter path list|add|remove <hex>` (bis zu 8; Adverts und Gruppenverkehr über diesen Repeater)
- `filter sender add <Name> [secs] [prob]` / `remove` / `list` (bis zu 8; `Bot*` = Präfix)
- `filter text add <Muster> [secs] [prob]` / `remove` / `list` (bis zu 8; `^` = Anfang der Nachricht, `\s` = Leerzeichen)
- `filter stats malformed|age|path|sender|text`
- **dev**: `filter dryrun`, `filter allow`, `filter key`, `filter forged`, `filter echo`, `filter path first` und
  `filter rules`

Mit aktiviertem Repeat werden malformed/age/path-Nachrichten auch nicht weitergeleitet;
sender/text-Regeln blenden eine Nachricht nur für dich aus, sie wird für andere weiterhin weitergeleitet.

## Companion SNMP, OTA und MAC

Auf **Companion**-Builds, die sich mit WLAN verbinden können (ESP32 `*_companion_radio_wifi` und
die ESP32-`*_companion_radio_ble`-Boards mit WLAN). Gespeichert in `/cnet.json`. Siehe
[`docs/companion_snmp_ota_reference.md`](https://github.com/Dutch-MeshCore/MeshCore/blob/dmc-dev/docs/companion_snmp_ota_reference.md).

- `get snmp` / `set snmp on|off` (standardmäßig **aus**; UDP 161, nur lesend, OID-Layout des Observers)
- `get snmp.status` / `get snmp.community` / `set snmp.community <Text>` (Standard `public`)
- `ota check` / `ota update` / `ota status` (DutchMeshCore-OTA-Server, HTTPS)
- `ota branch` / `ota branch stable|dev|default`
- `get mac` / `get wifi.mac` / `get ble.mac` (jeder ESP32-Build)

Kein OTA auf Boards mit 4 MB Flash (ThinkNode M2/M5, Xiao C3, LilyGo T-LoRa V2.1). Eine neue Partitionstabelle oder ein Board ohne zweiten App-Slot braucht weiterhin einen USB-Flash.

## Duty-Cycle-Region-Gating

`dc.gate.*`. Standardmäßig **aus**. Wirft Inter-Regions-Flood-Verkehr ab, wenn der
Repeater einen großen Teil der Zeit sendet. Transient: wird nie in
die Regionskonfiguration geschrieben. Läuft vor dem Packet-Filter, daher erscheinen diese
Drops nicht in `filter stats`.

- `set dc.gate <on|off>` / `get dc.gate` (`1`/`0` funktionieren auch)
- `set dc.gate.thresh <1-100>` / `get dc.gate.thresh` (Standard 5)
- `set dc.gate.hyst <0-50>` / `get dc.gate.hyst` (Standard 2, unter der Schwelle halten)
- `get dc.gate.status` (z. B. `duty 41%, gate level 2/4`)

Schwelle, Hysterese und `duty` sind der **echte TX-Duty-Cycle**: der Anteil der Uhrzeit,
in dem der Repeater in den letzten 60 Sekunden gesendet hat. Das ist nicht dasselbe wie
das Duty-Cycle-Limit (`set dutycycle`): Es gilt pro Stunde, aus einer Sendezeitreserve,
die der Repeater in Spitzen aufbrauchen darf. Der Standard `5` ist die Hälfte dessen, was
`dutycycle 10` (360 Sekunden pro Stunde) erlaubt: Floods zwischen Regionen werden gebremst,
sobald der Repeater mehr als etwa 3 Sekunden pro Minute sendet, lange bevor die Reserve
knapp wird. Belebte Hubs wollen eventuell bis `10`; auf einem 1-%-Subband `1`-`2`.

Frühere DMC-Builds maßen einen Prozentsatz des Duty-Cycle-Budgets (Standard 70). Dieser
Wert wird nach dem Update nicht übernommen; die Schwelle beginnt dann bei 5. Nodes, die den vorherigen Standard 35 gespeichert
haben, behalten ihn, bis du `set dc.gate.thresh 5` und `set dc.gate.hyst 2` eingibst.

**Du kommst von einem Build vor dem 19. Oktober 2026? Gib `set dc.gate.hyst 2` ein**, auch wenn du
`dc.gate` erst später einschaltest. Deine gespeicherte Hysterese (alter Standard 10) bleibt erhalten, und mit der
neuen Schwelle 5 würden gesperrte Regionen nie wieder geöffnet. Neue Nodes sind nicht betroffen.

## Duty-Cycle

DMC ergänzte `auto` und änderte die Vorgabe von 50% auf `auto`.

- `set dutycycle auto`: liest die Sub-Band-Tabelle von ETSI EN 300 220-2 für 863-870 MHz und
  berechnet bei `set freq` / `set radio` neu. Standard.
- Ein explizites Prozent oder `set af` schaltet `auto` aus (`af`/Airtime-Factor ist der
  veraltete Upstream-Mechanismus).
- `get dutycycle`: zeigt die aktuelle Einstellung.

## Weitere Repeater-Befehle

Alles Folgende ist standardmäßig **aus** und seit `v1.19.0.1` im stabilen Repeater. Erklärungen und
Beispiele stehen in
[`docs/cli_commands.md`](https://github.com/Dutch-MeshCore/MeshCore/blob/dmc-dev/docs/cli_commands.md).

- **Uhr aus dem Mesh**: `clock mesh on|off`, `clock mesh quorum <3-16>`, `clock mesh window <10-3600>`,
  `clock mesh timeout <10-1440>`, `clock mesh` (Status). Stellt die Uhr eines Repeaters ohne GPS oder
  Internet mit der Zeit aus Adverts.
- **Akkuwächter**: `set bat.gate on|off`, `set bat.gate.cut <mV>`, `set bat.gate.resume <mV>`,
  `get bat.gate.status`. Stoppt das Weiterleiten bei niedriger Akkuspannung (Standard 3400 mV) und
  beginnt von selbst wieder (3600 mV).
- **Sparsamer empfangen**: `set radio.rxps off|1|2|3`, nur SX1262, SX1268 und LLCC68.
- **CPU-Takt**: `set cpu.freq default|80|160|240`, nur ESP32. Ein Observer lehnt `80` ab.
- **Zweites Preset**: `radio2 ...`. Der Repeater hört ab und zu kurz auf einem anderen Preset. Das ist
  keine Brücke zwischen zwei Netzen: Es gibt nur ein Radio.
- **Aufträge für viele Repeater zugleich**: `fleet ...`, siehe
  [`docs/fleet_reference.md`](https://github.com/Dutch-MeshCore/MeshCore/blob/dmc-dev/docs/fleet_reference.md).

## Observer / MQTT

Nur auf ESP32-Observer-Builds.

- **WiFi**: `set wifi.ssid <ssid>`, `set wifi.pwd <pwd>`, `set wifi.powersave ...`,
  `set wifi.ipv6 <on|off>` (IPv6 mit MQTT zuerst über IPv6 und Rückfall auf IPv4; Standard `on`),
  `set wifi.txpower <2-20|default>` (Grenze der WiFi-Sendeleistung in dBm), `get wifi.status`
- **MQTT-Identität und -Routing**: `set mqtt.iata <code>`, `set mqtt.email <email>`,
  `set mqtt.owner <64-hex>`, `set mqtt<N>.preset <name>` / `set mqtt<N>.server <...>`,
  `set mqtt<N>.iata <code>` (Regionscode für diesen Slot; leer = `mqtt.iata`),
  `set mqtt.rx|tx <on|off|advert>`, `get mqtt.status`
- **MQTT-Extras**: `set mqtt.config <on|off>` (veröffentlicht nicht sensible Node-Konfig ins
  `config`-Topic, gespeichert in `/mqtt.json`), `set mqtt.filter.interval <60-600>`,
  `set mqtt.neighbors <auto|on|off>` (Standard `auto`: nur an Slots, deren Preset sie
  anfordert), `set mqtt<N>.neighbors <auto|on|off>` (pro Slot) und
  `set mqtt.neighbors.interval <Stunden>` (nicht auf klassischen ESP32-Boards wie Heltec V2 und T-Beam)
- **Neuverbinden und Self-Heal**: `set mqtt.breaker.interval <10-30>` (Minuten zwischen
  Versuchen, sobald ein Slot nicht mehr neu verbindet; Standard 30), `set mqtt.selfheal <on|off>`
  (Neustart, wenn MQTT in einem Zustand hängt, den nur ein Neustart löst; Standard `off`)
- **Diagnose**: `get crash` / `clear crash` (letzter Absturz aus dem Core-Dump im Flash; die
  nächste Statusmeldung trägt ihn einmal mit), `get mqtt.stacks` (freier Stack pro MQTT-Task)
- **NTP**: `set mqtt.ntp <host|none>`, `get mqtt.ntp.diag`
- **Netzwerkverbindung**: `get link.status` (Medium, Verbindung, IP, Signal und Uptime;
  ersetzt `get wifi.status`; zeigt auch die IPv6-Adresse, wenn der Node eine hat), `get link.diag` (warum Ethernet oder WiFi gewählt wurde,
  ThinkNode-M7-Ethernet-Builds), `get link.dns` (aktive DNS-Resolver und Gateway)
- **Advert-Prüfung**: `set mqtt.advert.verify <on|off>` / `get mqtt.advert.verify`
  (Adverts mit ungültiger Signatur nicht veröffentlichen; Standard `off`)
- **Pro Broker**: `set mqtt<N>.filter <all|none|liste>` (welche Pakettypen),
  `set mqtt<N>.extras <none|filter|config|all>` (ob der Slot die Topics `filter` und `config` bekommt)
- **Meldungen**: `set alert on|off`, `set alert.hashtag <name>` oder `set alert.psk <32 hex>`, `alert test`
  (Nachricht auf einem eigenen Kanal, wenn WiFi oder ein Broker lange ausfällt; Standard `off`)
- **SNMP**: `set snmp on|off`, `set snmp.community <text>` (danach neu starten; Standard `off`)
- **Webpanel und Updates**: `start webconfig [ap]` / `stop webconfig`, `ota check`, `ota update`, `ota branch`,
  siehe [Webpanel](web-panel.md)
- **Manuelles OTA**: `stop ota` (stoppt einen untätigen `start ota`-Webserver und gibt
  Port 80 frei; verweigert während eines Uploads)

Veröffentlichte Topics (Suffixe an einem gemeinsamen Prefix): `status`, `packets`,
`filter`, `neighbors`, `config`.

### Companion Observer

Der [Companion Observer](releases.md#companion-observer) kennt dieselben WiFi-, MQTT-, NTP-,
Netzwerk- und Diagnosebefehle, über die serielle USB-Konsole, die Befehlszeile der App und
Remote-Admin, dazu den [Companion-Filter](#companion-filter). Dev-Builds kennen
auch `ota check`, `ota update` und `ota branch`; `v1.19.0` und älter nicht. Er lehnt `set mqtt.selfheal` ab; SNMP, Störungsmeldungen, Webportal und Nachbar-Veröffentlichung sind
nicht eingebaut.
