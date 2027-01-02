# Custom CLI

Dit zijn de commando's die DMC bovenop upstream MeshCore toevoegt. Voor de volledige
CLI-referentie zie
[`docs/cli_commands.md`](https://github.com/Dutch-MeshCore/MeshCore/blob/dmc-dev/docs/cli_commands.md)
en
[`docs/packet_filter_reference.md`](https://github.com/Dutch-MeshCore/MeshCore/blob/dmc-dev/docs/packet_filter_reference.md).

Deze pagina beschrijft de stabiele versie, tenzij er **dev** bij staat. Die twee documenten beschrijven
de nieuwste dev-build: geeft een commando een fout, kijk dan met `ver` welke versie je draait.

## Packet filter

`filter ...` (alleen repeater). Standaard **uit**. Direct-routed pakketten en
ACL-contactpakketten worden overgeslagen. De status wordt bewaard in `/filter_prefs`.

- `filter`: status en totalen per reden
- `filter help`
- `filter on` / `filter off`
- `filter reset`
- `filter dryrun on|off` (drops tellen maar wél doorsturen; statusregel eindigt op `(dry-run)`)
- `filter types`
- `filter count`
- `filter hops <type> <max_hops>` (type `00`-`11`, hops `0`-`64`)
- `filter rate <type> <limit> <seconds> [soft]` (`soft` = probabilistische zachte afkap,
  moet kleiner zijn dan `limit`; `0` = harde afkap)
- `filter channel list|add|remove <#naam|Public>` (max. 16, alleen GRP_TXT; `add` controleert de sleutel via de MAC)
- `filter channel add hash <#naam|Public>` (alleen op de hash-byte, blokkeert ook andere kanalen met dezelfde byte)
- `filter hash <min_bytes>` (1-3, minimale path-hashgrootte)
- `filter malformed on|off` (UTF-8-/structuurvalidatie van publieke GRP_TXT)
- `filter advert <uren>` (0-720; elke node's advert hooguit één keer per venster doorgestuurd,
  `0` = uit) / `filter advert clear`
- `filter path list|add|remove <hex>` (max. 8 prefixen van 2-8 hexcijfers; blokkeert alles wat
  via een repeater met dat ID-prefix kwam)
- `filter sender add <naam> [secs] [prob]` / `remove` / `list` (max. 8; naam exact, `Bot*` = prefix;
  `secs` 0 = blokkeren, anders 1 bericht per `secs` doorlaten; `prob` 1-100 = aandeel dat de regel beslist)
- `filter text add <patroon> [secs] [prob]` / `remove` / `list` (max. 8; substring, `^` = begin van het bericht, `\s` = spatie)
- Afzender- en tekstpatronen kennen ook sets `[a-z]`, aantallen `{n,m}`, `.{n,m}`, alternatieven `a|b`, een
  afsluitende `$`, `\s` voor een spatie/witruimte (bv. `.{0,64}\s` = naam eindigt op een spatie)
  en `\`-escapes; een patroon zonder `[ { | \ $` werkt zoals voorheen
- `filter watch add|remove|list <#naam>` (max. 4 kanalen die de regels mogen lezen, naast Public)
- `filter watch add <naam> <hex-sleutel>` (privékanaal met zijn sleutel van 32/64 hex-tekens; de sleutel wordt nooit
  meer getoond)
- `filter allow add|remove <afzender> [kanaal]` / `list` (max. 8; afzender passeert de afzender-/tekstregels op
  dat kanaal, of op elk kanaal als er geen is opgegeven)
- `filter snr <dB>|off` (-30 tot 20; floods die zwakker binnenkomen niet doorsturen)
- `filter age <minuten>|off` (1-10080; groepsberichten op Public en gevolgde kanalen die ouder zijn
  dan dit, of evenveel in de toekomst liggen, worden gedropt, volgens de klok van de repeater; doet niets zolang de klok niet is gezet)
- `filter stats <topic>` met topic = `hops|rate|hash|channel|malformed|top|advert|path|air|sender|text|allow|age|snr`
  (`air` = geschatte bespaarde zendtijd)
- **dev**: `filter whitelist`, `filter key`, `filter forged` (ook `dm`), `filter air`, `filter flow`, `filter loop`,
  `filter multipart`, `filter hops unscoped`, `filter advert time`, `filter path first`, `filter rules` en
  `filter help <groep>`. Ook: 16 pad-prefixen, en tot 64 afzender- en 64 tekstregels van 48 en 64 tekens
  (stabiel: 8 van elk, 15 en 23 tekens)

### Pakkettypes

| ID | Type | ID | Type |
| --- | --- | --- | --- |
| `00` | REQ | `06` | GRP_DATA |
| `01` | RESPONSE | `07` | ANON_REQ |
| `02` | TXT_MSG | `08` | PATH |
| `03` | ACK | `09` | TRACE |
| `04` | ADVERT | `10` | MULTIPART |
| `05` | GRP_TXT | `11` | CONTROL |

## Companion filter

`filter ...` op de **companion**-firmware: verbergt rommel en ongewenste kanaalberichten voor de
app. Te versturen via de commandoconsole van de app, USB-serieel of remote CLI. Standaard **uit**;
directe berichten worden nooit gefilterd. Opgeslagen in `/cfilter.json`. Zie
[`docs/companion_filter_reference.md`](https://github.com/Dutch-MeshCore/MeshCore/blob/dmc-dev/docs/companion_filter_reference.md).

- `filter`: status en totalen per reden
- `filter help` / `filter on` / `filter off` / `filter reset`
- `filter malformed on|off` (foute tijdstempel, lege tekst of ongeldige UTF-8, op elk kanaal dat je hebt)
- `filter age <minuten>|off` (1-10080; groepsberichten ouder dan dit, of evenveel in de toekomst)
- `filter path list|add|remove <hex>` (max. 8; adverts en groepsverkeer via die repeater)
- `filter sender add <naam> [secs] [prob]` / `remove` / `list` (max. 8; `Bot*` = prefix)
- `filter text add <patroon> [secs] [prob]` / `remove` / `list` (max. 8; `^` = begin van het bericht, `\s` = spatie)
- `filter stats malformed|age|path|sender|text`
- **dev**: `filter dryrun`, `filter allow`, `filter key`, `filter forged`, `filter echo`, `filter path first` en
  `filter rules`

Met repeat aan worden malformed/age/path-berichten ook niet doorgestuurd; sender/text-regels
verbergen een bericht alleen voor jou en het wordt nog steeds doorgestuurd voor anderen.

## Companion SNMP, OTA en MAC

Op **companion**-builds die met wifi kunnen verbinden (ESP32 `*_companion_radio_wifi`, en de
ESP32 `*_companion_radio_ble`-boards met wifi). Opgeslagen in `/cnet.json`. Zie
[`docs/companion_snmp_ota_reference.md`](https://github.com/Dutch-MeshCore/MeshCore/blob/dmc-dev/docs/companion_snmp_ota_reference.md).

- `get snmp` / `set snmp on|off` (standaard **uit**; UDP 161, alleen lezen, OID-indeling van de observer)
- `get snmp.status` / `get snmp.community` / `set snmp.community <tekst>` (standaard `public`)
- `ota check` / `ota update` / `ota status` (DutchMeshCore OTA-server, HTTPS)
- `ota branch` / `ota branch stable|dev|default`
- `get mac` / `get wifi.mac` / `get ble.mac` (elke ESP32-build)

Geen OTA op boards met 4 MB flash (ThinkNode M2/M5, Xiao C3, LilyGo T-LoRa V2.1). Een nieuwe partitietabel, of een board zonder tweede app-slot, heeft nog steeds een USB-flash nodig.

## Duty-cycle region gating

`dc.gate.*`. Standaard **uit**. Werpt inter-regio-floodverkeer af wanneer de repeater
een groot deel van de tijd zendt. Transient: wordt nooit naar
de regioconfiguratie weggeschreven. Draait vóór de packet filter, dus deze drops
verschijnen niet in `filter stats`.

- `set dc.gate <on|off>` / `get dc.gate` (`1`/`0` werkt ook)
- `set dc.gate.thresh <1-100>` / `get dc.gate.thresh` (standaard 5)
- `set dc.gate.hyst <0-50>` / `get dc.gate.hyst` (standaard 2, houd hem onder de drempel)
- `get dc.gate.status` (bijv. `duty 41%, gate level 2/4`)

De drempel, de hysterese en `duty` zijn de **echte TX-duty-cycle**: het deel van de
kloktijd dat de repeater de afgelopen 60 seconden zond. Dat is iets anders dan de
duty-cycle-limiet (`set dutycycle`): die geldt per uur, uit een zendtijdreserve die de
repeater in pieken mag opmaken. De standaard `5` is de helft van wat `dutycycle 10` (360
seconden per uur) toestaat: floods tussen regio's worden afgeremd zodra de repeater meer dan
ongeveer 3 seconden per minuut zendt, ruim voordat de reserve op raakt. Drukke hubs willen
misschien tot `10`; op een 1%-subband `1`-`2`.

Eerdere DMC-builds maten een percentage van het duty-cycle-budget (standaard 70). Die
waarde wordt na de update niet overgenomen; de drempel begint dan op 5. Nodes die de vorige standaard 35 al hebben opgeslagen,
houden die tot je `set dc.gate.thresh 5` en `set dc.gate.hyst 2` geeft.

**Kom je van een build van vóór 19 oktober 2026? Geef dan `set dc.gate.hyst 2`**, ook als je
`dc.gate` pas later aanzet. Je opgeslagen hysterese (oude standaard 10) blijft bewaard, en met de
nieuwe drempel van 5 zouden geblokkeerde regio's nooit meer opengaan. Nieuwe nodes hebben hier geen last van.

## Duty cycle

DMC voegde `auto` toe en veranderde de standaard van 50% naar `auto`.

- `set dutycycle auto`: leest de sub-bandtabel van ETSI EN 300 220-2 voor 863-870 MHz en
  herberekent bij `set freq` / `set radio`. Standaard.
- Een expliciet percentage of `set af` zet `auto` uit (`af`/airtime-factor is het
  verouderde upstream-mechanisme).
- `get dutycycle`: toont de huidige instelling.

## Andere repeater-commando's

Alles hieronder staat standaard **uit** en zit sinds `v1.19.0.1` in de stabiele repeater. Uitleg en
voorbeelden staan in
[`docs/cli_commands.md`](https://github.com/Dutch-MeshCore/MeshCore/blob/dmc-dev/docs/cli_commands.md).

- **Klok uit het mesh**: `clock mesh on|off`, `clock mesh quorum <3-16>`, `clock mesh window <10-3600>`,
  `clock mesh timeout <10-1440>`, `clock mesh` (status). Zet de klok van een repeater zonder gps of
  internet met de tijd uit adverts.
- **Accubewaking**: `set bat.gate on|off`, `set bat.gate.cut <mV>`, `set bat.gate.resume <mV>`,
  `get bat.gate.status`. Stopt met doorsturen bij een lage accuspanning (standaard 3400 mV) en begint
  vanzelf weer (3600 mV).
- **Zuiniger ontvangen**: `set radio.rxps off|1|2|3`, alleen SX1262, SX1268 en LLCC68.
- **Kloksnelheid**: `set cpu.freq default|80|160|240`, alleen ESP32. Een observer weigert `80`.
- **Tweede preset**: `radio2 ...`. De repeater luistert af en toe kort op een andere preset. Dit is geen
  brug tussen twee netwerken: er is maar één radio.
- **Opdrachten voor veel repeaters tegelijk**: `fleet ...`, zie
  [`docs/fleet_reference.md`](https://github.com/Dutch-MeshCore/MeshCore/blob/dmc-dev/docs/fleet_reference.md).

## Observer / MQTT

Alleen op ESP32 observer-builds.

- **Wifi**: `set wifi.ssid <ssid>`, `set wifi.pwd <pwd>`, `set wifi.powersave ...`,
  `set wifi.ipv6 <on|off>` (IPv6 met MQTT eerst via IPv6 en terugval op IPv4; standaard `on`),
  `set wifi.txpower <2-20|default>` (limiet wifi-zendvermogen in dBm), `get wifi.status`
- **MQTT-identiteit en -routing**: `set mqtt.iata <code>`, `set mqtt.email <email>`,
  `set mqtt.owner <64-hex>`, `set mqtt<N>.preset <naam>` / `set mqtt<N>.server <...>`,
  `set mqtt<N>.iata <code>` (regiocode voor dat slot; leeg = `mqtt.iata`),
  `set mqtt.rx|tx <on|off|advert>`, `get mqtt.status`
- **MQTT extra**: `set mqtt.config <on|off>` (publiceert niet-gevoelige node-config naar het
  `config`-topic, opgeslagen in `/mqtt.json`), `set mqtt.filter.interval <60-600>`,
  `set mqtt.neighbors <auto|on|off>` (standaard `auto`: alleen naar slots waarvan de preset
  erom vraagt), `set mqtt<N>.neighbors <auto|on|off>` (per slot) en
  `set mqtt.neighbors.interval <uren>` (niet op klassieke ESP32-boards zoals Heltec V2 en T-Beam)
- **Herverbinden en self-heal**: `set mqtt.breaker.interval <10-30>` (minuten tussen pogingen
  zodra een slot niet meer herverbindt; standaard 30), `set mqtt.selfheal <on|off>` (herstart
  als MQTT vastzit in een toestand die alleen een herstart oplost; standaard `off`)
- **Diagnose**: `get crash` / `clear crash` (laatste crash uit de core dump in flash; het
  volgende statusbericht draagt hem één keer mee), `get mqtt.stacks` (vrije stack per MQTT-taak)
- **NTP**: `set mqtt.ntp <host|none>`, `get mqtt.ntp.diag`
- **Netwerkverbinding**: `get link.status` (medium, verbinding, IP, signaal en uptime;
  vervangt `get wifi.status`; toont ook het IPv6-adres als de node er een heeft), `get link.diag` (waarom Ethernet of wifi is gekozen,
  ThinkNode M7-Ethernet-builds), `get link.dns` (actieve DNS-resolvers en gateway)
- **Advertcontrole**: `set mqtt.advert.verify <on|off>` / `get mqtt.advert.verify`
  (publiceer geen adverts waarvan de handtekening niet klopt; standaard `off`)
- **Per broker**: `set mqtt<N>.filter <all|none|lijst>` (welke pakkettypes),
  `set mqtt<N>.extras <none|filter|config|all>` (of het slot de topics `filter` en `config` krijgt)
- **Meldingen**: `set alert on|off`, `set alert.hashtag <naam>` of `set alert.psk <32 hex>`, `alert test`
  (bericht op een eigen kanaal als wifi of een broker lang wegvalt; standaard `off`)
- **SNMP**: `set snmp on|off`, `set snmp.community <tekst>` (daarna herstarten; standaard `off`)
- **Webpaneel en updates**: `start webconfig [ap]` / `stop webconfig`, `ota check`, `ota update`, `ota branch`,
  zie [Webpaneel](web-panel.md)
- **Handmatige OTA**: `stop ota` (stopt een inactieve `start ota`-webserver en geeft
  poort 80 vrij; weigert tijdens een upload)

Gepubliceerde topics (suffixen op een gemeenschappelijk prefix): `status`, `packets`,
`filter`, `neighbors`, `config`.

### Companion Observer

De [Companion Observer](releases.md#companion-observer) kent dezelfde wifi-, MQTT-, NTP-,
netwerk- en diagnose-opdrachten, via de seriële USB-console, de opdrachtregel in de app en
remote admin, plus het [companionfilter](#companion-filter). Dev-builds kennen ook
`ota check`, `ota update` en `ota branch`; `v1.19.0` en ouder niet. Hij weigert `set mqtt.selfheal`; SNMP, storingsmeldingen, het webportaal en buurpublicatie zitten er niet
in.
