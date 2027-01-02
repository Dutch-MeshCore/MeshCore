# Webpanel

Auf ESP32-Observer-Builds stellt die Firmware ein lokales Konfigurations-Webpanel bereit
(`WebConfigServer`). Das Panel ist RAM-only: es wird kein Webzustand gespeichert, und
Änderungen laufen über die CLI-`set`-Handler.

## Was es ist

Ein lokaler Webserver auf dem Gerät, mit dem du ohne externe Verbindung konfigurieren und
den Status prüfen kannst. Nur auf ESP32-Observer-Builds verfügbar.

## Zwei Modi

- **SETUP**: SoftAP mit Captive Portal. Wird beim ersten Start ohne WiFi automatisch
  geöffnet oder manuell mit `start webconfig ap`. Dient zur Eingabe der ersten
  WiFi-Zugangsdaten.
- **LAN**: an die Stationsverbindung gebunden, sobald WiFi aktiv ist, über
  `start webconfig`, mit Anmeldung per Admin-Passwort.

## Zugriff

1. Finde die IP-Adresse mit `get link.status`.
2. Starte das Panel mit `start webconfig` und öffne `http://<ip-adresse>` im Browser.
3. Melde dich mit dem Admin-Passwort an.

Der Rest dieses Abschnitts gilt für Dev-Builds nach `v1.19.0.1`.

Öffne das Panel über die IP-Adresse des Nodes oder über einen lokalen Namen: einen Namen
ohne Punkt oder einen Namen, der auf `.local`, `.lan`, `.home`, `.home.arpa`, `.internal`,
`.localdomain` oder `.fritz.box` endet. Der Node gibt selbst keinen Namen bekannt; ein Name
funktioniert also nur, wenn dein Netzwerk ihn kennt. Bei jedem anderen Namen leitet der Node
deinen Browser zur IP-Adresse weiter.

Wenn du das Panel über einen Reverse-Proxy öffnest, lass ihn die IP-Adresse des Nodes als
`Host` senden und den `Origin`-Header entfernen. Das gilt für jeden Proxy, dessen Name oder
Port von dem abweicht, was der Node empfängt, also auch bei einem lokalen Namen wie
`http://node.lan` oder `https://node.lan:8443`. Ist das nicht eingerichtet, öffnet sich das
Panel zwar, aber die Anmeldung schlägt mit `request from another site` (Fehler 403) fehl, oder
der Node leitet deinen Browser zu seiner IP-Adresse weiter.

Bei einer Portweiterleitung im Router führt ein öffentlicher Name wie `node.example.com:8080`
zur IP-Adresse des Nodes in deinem eigenen Netzwerk. Diese Adresse öffnet sich nicht von
außen. Das Panel verwendet einfaches HTTP, also öffne es nicht zum Internet. Nutze von außen
ein VPN in dein eigenes Netzwerk.

Das Panel lässt sich nicht innerhalb einer anderen Website anzeigen, zum Beispiel in einem
Frame auf einem Dashboard.

## Was es bearbeitet

Gerätename, WiFi, MQTT-Identität und -Broker sowie weitere Observer-Einstellungen, die die
CLI bereitstellt.

## Nachbarn (Neighbours)

Dieser Tab ist in Dev-Builds nach `v1.19.0.1`.

Der Tab **Neighbours** zeigt die Repeater, die der Node direkt gehört hat, also ohne
Zwischenstation. Zu jedem Nachbarn siehst du den Namen, den Anfang des Schlüssels, Entfernung und
Richtung, das Signal (SNR) und wie lange es her ist, dass der Node ihn gehört hat. Name und
Position stammen aus dem Advert des Nachbarn selbst. Ein höherer SNR ist besser: 5 dB ist ein
stärkeres Signal als -10 dB. Die Liste wird alle 10 Sekunden aktualisiert, solange der Tab offen
ist. Die Reihenfolge bleibt gleich, solange ein Nachbar ausgewählt ist; tippe noch einmal auf seine
Zeile in der Liste, um die Auswahl aufzuheben. In manchen Browsern sortiert sich die Liste danach
erst wieder, wenn du auch woanders tippst.

Über der Liste steht eine Karte ohne Hintergrund: dein Node in der Mitte, Ringe für die
Entfernung und Norden oben. Die Karte funktioniert auch ohne Internet. Tippe auf einen Punkt oder
auf eine Zeile der Liste, um einen Nachbarn hervorzuheben. Liegen Nachbarn zu dicht beieinander,
schiebt die Karte ihre Punkte auseinander und zeichnet eine Linie zum echten Ort.

- **Du siehst keine Karte**: Der Node kennt seine eigene Position nicht, oder er hat noch keinen
  Nachbarn mit einer Position gehört, zum Beispiel kurz nach einem Neustart. Deine eigene Position
  trägst du im Tab **Radio** ein (`Latitude` und `Longitude`); speichere danach.
- **no position**: Der Nachbar sendet keine Position mit, oder der Node hat noch kein Advert von
  ihm gehört. Er steht in der Liste, aber nicht auf der Karte.
- **position unlikely**: Laut seinem Advert ist der Nachbar mehr als 200 km entfernt. So weit
  kommt ein direktes Signal fast nie, also stimmt die Position wahrscheinlich nicht. Er steht
  nicht auf der Karte.
- **last heard: unknown**: Die Uhr des Nodes wurde erst gestellt, nachdem er den Nachbarn gehört
  hatte. Nach dem nächsten Advert stimmt die Zeit wieder.

Die Liste liegt nur im Arbeitsspeicher und ist nach einem Neustart leer. Ein Room-Server ohne
Nachbartabelle hat diesen Tab nicht. Während der ersten Einrichtung über den Hotspot des Nodes
siehst du ihn auch nicht; auf einem Board mit Ethernet, bei dem du dich dafür anmeldest, schon.

## OTA-Updates

### Lokale Web-OTA

Lade selbst eine Binary über den Browser hoch (ElegantOTA):

- `start ota`: bedient die Stations-IP, wenn du im WiFi bist, sonst wird ein
  `MeshCore-OTA`-Hotspot aufgebaut.
- `start ota ap`: immer über einen Hotspot.

**In `v1.19.0.1` und älter hat diese Seite kein Passwort**: Jeder im selben Netzwerk oder Hotspot
kann Firmware hochladen. Gib `stop ota` ein, sobald du fertig bist.

In späteren Dev-Builds verlangt die Seite eine Anmeldung: Benutzer `admin` und das Admin-Passwort. Ändere zuerst das
Werkspasswort und nimm ein langes Passwort nur mit einfachen ASCII-Zeichen. Wer im selben
Netzwerk oder Hotspot mithört, kann eine abgefangene Anmeldung wiederverwenden, bis die Seite
schließt oder bis zum nächsten `start ota`. Gib deshalb `stop ota` ein, wenn du fertig bist.
Die Seite schließt auch 15 Minuten nach `start ota`.

### OTA über einen Update-Kanal (Observer/MQTT-Boards)

WiFi-Observer-Builds können eine Build vom Update-Server holen und sich selbst flashen,
ohne manuellen Upload:

- `ota check`: verfügbare Build melden.
- `ota branch`: aktuellen Kanal anzeigen.
- `ota branch dev`: künftig vom `dev`-Kanal holen.
- `ota branch stable`: künftig vom `stable`-Kanal holen.
- `ota branch default`: Kanal-Override löschen.
- `ota update`: verfügbare Build herunterladen und flashen.

Der Node meldet die Kanäle als `beta` (= `dev`) und `prod` (= `stable`); `ota branch beta` und `ota branch prod` funktionieren ebenfalls.

Diese `ota`-Befehle gibt es in Observer-Builds, in Companions mit WiFi und in Dev-Builds des
Companion Observers, nicht in einem normalen Repeater.

## Hinweise

- Das Panel nutzt einfaches HTTP; öffne es nur in einem Netzwerk, dem du vertraust.
- Schalte das Panel mit `stop webconfig` aus, wenn du fertig bist, um Speicher für MQTT freizugeben.
