# Webpaneel

Op ESP32 observer-builds serveert de firmware een lokaal configuratie-webpaneel
(`WebConfigServer`). Het paneel is RAM-only: er wordt geen webstatus bewaard, en
wijzigingen lopen via de CLI-`set`-handlers.

## Wat het is

Een lokale webserver op het apparaat waarmee je zonder externe verbinding kunt
configureren en controleren. Alleen beschikbaar op ESP32-observer-builds.

## Twee modi

- **SETUP**: SoftAP met captive portal. Wordt automatisch geopend bij de eerste keer
  opstarten zonder wifi, of handmatig met `start webconfig ap`. Bedoeld om de eerste
  wifigegevens in te voeren.
- **LAN**: gebonden aan de stationsverbinding zodra wifi actief is, via `start webconfig`,
  met login op het admin-wachtwoord.

## Toegang

1. Zoek het IP-adres met `get link.status`.
2. Start het paneel met `start webconfig` en open `http://<ip-adres>` in de browser.
3. Log in met het admin-wachtwoord.

De rest van dit deel geldt voor dev-builds na `v1.19.0.1`.

Open het paneel op het IP-adres van de node of op een lokale naam: een naam zonder punt, of
een naam die eindigt op `.local`, `.lan`, `.home`, `.home.arpa`, `.internal`, `.localdomain`
of `.fritz.box`. De node maakt zelf geen naam bekend; een naam werkt alleen als je netwerk
die kent. Gebruik je een andere naam, dan stuurt de node je browser door naar het IP-adres.

Open je het paneel via een reverse proxy, laat die dan het IP-adres van de node als `Host`
meesturen en de `Origin`-header verwijderen. Dit geldt voor elke proxy waarvan de naam of de
poort afwijkt van wat de node ontvangt, dus ook bij een lokale naam zoals `http://node.lan` of
`https://node.lan:8443`. Is dit niet ingesteld, dan opent het paneel wel, maar mislukt het
inloggen met `request from another site` (fout 403), of stuurt de node je browser door naar
zijn IP-adres.

Bij een doorgestuurde poort op je router leidt een publieke naam zoals `node.example.com:8080`
naar het IP-adres van de node in je eigen netwerk. Dat adres opent niet van buitenaf. Het
paneel gebruikt gewoon HTTP, dus zet het niet open naar het internet. Gebruik van buitenaf een
VPN naar je eigen netwerk.

Het paneel kan niet binnen een andere website worden getoond, bijvoorbeeld in een frame op
een dashboard.

## Wat het bewerkt

Apparaatnaam, wifi, MQTT-identiteit en -brokers, en andere observer-instellingen die de
CLI beschikbaar stelt.

## Buren (Neighbours)

Dit tabblad zit in dev-builds na `v1.19.0.1`.

Het tabblad **Neighbours** toont de repeaters die de node rechtstreeks heeft gehoord, dus zonder
tussenstap. Per buur zie je de naam, het begin van de sleutel, de afstand en richting, het
signaal (SNR) en hoe lang geleden de node hem hoorde. Naam en positie komen uit de advert van de
buur zelf. Een hogere SNR is beter: 5 dB is een sterker signaal dan -10 dB. De lijst ververst elke
10 seconden zolang het tabblad open is. De volgorde blijft staan zolang een buur gekozen is; tik nog
een keer op zijn regel in de lijst om de keuze op te heffen. In sommige browsers sorteert de lijst
daarna pas weer als je ook ergens anders tikt.

Boven de lijst staat een kaart zonder achtergrond: je node in het midden, ringen voor de afstand
en het noorden boven. De kaart werkt ook zonder internet. Tik op een stip of op een regel in de
lijst om een buur aan te wijzen. Staan buren te dicht op elkaar, dan schuift de kaart hun stippen
uit elkaar en loopt er een lijn naar de echte plek.

- **Je ziet geen kaart**: de node weet zijn eigen positie niet, of hij hoorde nog geen buur met een
  positie, bijvoorbeeld vlak na een herstart. Je eigen positie vul je in op het tabblad **Radio**
  (`Latitude` en `Longitude`); sla daarna op.
- **no position**: de buur stuurt geen positie mee, of de node hoorde nog geen advert van hem. Hij
  staat wel in de lijst, maar niet op de kaart.
- **position unlikely**: volgens zijn advert staat de buur meer dan 200 km weg. Zo ver komt een
  rechtstreeks signaal bijna nooit, dus waarschijnlijk klopt de positie niet. Hij staat niet op
  de kaart.
- **last heard: unknown**: de klok van de node is pas gelijkgezet nadat hij de buur hoorde. Na de
  volgende advert klopt de tijd weer.

De lijst staat alleen in het geheugen en is na een herstart leeg. Een room server zonder
burentabel heeft dit tabblad niet. Tijdens de eerste instelling via de hotspot van de node zie je
het ook niet; op een board met ethernet, waar je daarvoor inlogt, zie je het dan wel.

## OTA-updates

### Lokale web-OTA

Upload zelf een binary via de browser (ElegantOTA):

- `start ota`: serveert op het stations-IP als je op wifi zit, anders wordt een
  `MeshCore-OTA` hotspot opgezet.
- `start ota ap`: altijd via hotspot.

**In `v1.19.0.1` en ouder heeft deze pagina geen wachtwoord**: iedereen op hetzelfde netwerk of de
hotspot kan firmware uploaden. Geef `stop ota` zodra je klaar bent.

In dev-builds daarna vraagt de pagina om een login: gebruiker `admin` en het admin-wachtwoord. Wijzig eerst het
fabriekswachtwoord en kies een lang wachtwoord met alleen gewone ASCII-tekens. Wie meeluistert
op hetzelfde netwerk of de hotspot kan een onderschepte login hergebruiken tot de pagina sluit
of tot de volgende `start ota`. Geef dus `stop ota` als je klaar bent. De pagina sluit ook
15 minuten na `start ota`.

### OTA via update-kanaal (observer/MQTT-boards)

WiFi-observer-builds kunnen een build ophalen van de update-server en zichzelf flashen,
zonder handmatige upload:

- `ota check`: rapporteer de beschikbare build.
- `ota branch`: toon het huidige kanaal.
- `ota branch dev`: haal voortaan van het `dev`-kanaal.
- `ota branch stable`: haal voortaan van het `stable`-kanaal.
- `ota branch default`: wis de kanaaloverride.
- `ota update`: download de beschikbare build en flash die.

De node meldt de kanalen als `beta` (= `dev`) en `prod` (= `stable`); `ota branch beta` en `ota branch prod` werken ook.

Deze `ota`-commando's zitten in observer-builds, in companions met wifi en in dev-builds van de
Companion Observer, niet in een gewone repeater.

## Opmerkingen

- Het paneel gebruikt gewoon HTTP; open het alleen op een netwerk dat je vertrouwt.
- Schakel het paneel uit met `stop webconfig` als je klaar bent, om geheugen vrij te maken voor MQTT.
