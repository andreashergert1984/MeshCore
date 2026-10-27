# T1000-E Tracker – Übergabe (Stand 2026-10-27)

## Neu 27.10.: Routen aus gehörten Adverts + Rückweg-Hinweis

- **Verbindungsgraph** (`src/helpers/TrackerRouteGraph.{h,cpp}`): Jeder gehörte Advert liefert seinen
  Laufweg (Absender, dann jede Weiterleitung). Jedes Paar darin ist eine Funkverbindung, die gerade
  funktioniert hat. Der Tracker sammelt sie (48 Knoten, 96 Kanten, nur RAM) und sucht per Dijkstra
  die kürzeste Kette von seinen aktuellen Nachbarn zum Anchor (Heim-Repeater). Nachbar zählt nur,
  wenn < 2 h alt und < 1,5 km von der Stelle, wo er gehört wurde; Repeater-Kanten gelten 48 h.
- **Geografie nur als Notnagel**: reicht der Graph nicht bis zum Anchor, nimmt der Tracker den
  erreichbaren Repeater, der am nächsten an zuhause steht (und näher als er selbst), und hängt den
  Anchor an, aber nur wenn dieser geratene letzte Link < 5 km ist.
- **Rückweg-Hinweis** (`src/helpers/TrackerPathHint.h`): Jeder Direkt-Versuch trägt die Umkehrung
  seines Pfades mit (`rp`). Die Base übernimmt ihn **vor** dem ACK als Pfad zurück zum Tracker
  (`BaseChatMesh::onDirectTextRecv`, Companion `MyMesh::onDirectTextRecv`). Damit kommt das ACK
  über denselben (frischen) Weg zurück statt über den veralteten gespeicherten Pfad.
  **Braucht die neue Firmware auch auf der HA-Base (Heltec V4)**; eine Stock-Base ignoriert das Feld.
- **Kandidaten-Reihenfolge** (max. 3 direkt, dann Flood, max. 5 Versuche):
  gespeichert (0) → Graph (4) → Advert umgekehrt (1) → Geo (5) → Anchor (2) → Flood (3).
  Über 2 km von der letzten ACK-Position fallen nur „gespeichert" und „Anchor" weg; Graph/Advert/Geo
  bleiben, weil sie aus dem stammen, was der Tracker *hier* hört.
- **Neue Felder**: TRK1 Feld 10 = Rückweg-Hinweis (`1:c7a3f2` = Hash-Breite 1, Hops ab Base; leer bei
  Flood), Feld 11 = Graphgröße `Knoten/Kanten`. JSON: `"rp"`, `"g"` (nur wenn es in 160 Zeichen passt).
- **Neue Slot-Werte** in `slot`: 4 = Graph, 5 = Geo (0–3 unverändert).
- **Funkstillen-Bericht** TRK1 Feld 12: `<aufgegebene Beacons>/<max. frische Nachbarn>/<max. Direktkandidaten>`, nur im ersten
  durchkommenden Beacon nach einer Funkstille (sonst leer). `x/0/0` = nichts zu hören (Abdeckung), `x/2/3` = Repeater
  da, Routen versucht, trotzdem kein ACK (Routing/Rückweg).
- Nebenbei: `hasMotion()/clearMotion()` jetzt virtuell im `SensorManager` (vorher baute der Branch
  auf GPS-Boards außer T1000e nicht, z. B. Heltec V4).
- Tests: `pio test -e native -f test_tracker_route_graph` (13 Fälle).
- Builds: `t1000e_companion_radio_ble` (RAM 63,2 %, Flash 46,4 %), `_usb`, `heltec_v4_companion_radio_usb`.

---



Für die Session mit Zugriff auf Home Assistant (HA). Firmware-Seite ist fertig und gebaut,
**auf Funk/Hardware noch nicht getestet** und **noch nicht auf den Tracker geflasht**.

## Kurzfassung

- Branch `feature/t1000e-tracker`, Basis jetzt Upstream **companion-v1.18.0** (Merge `8a8d858f`),
  Version-String `v1.18.0-tracker`, Build-Datum 23 Oct 2026. Repeater des Users laufen 1.18.0.
- Tracker-Verbesserungen: Commit `29c71bac` (lokal, nicht gepusht).
- Der Tracker schickt Positions-Beacons als **verschlüsselte Direktnachricht** (Text) an den
  HA-Companion (Public-Key-Präfix `19a80995d232`, 6 Byte), ACK-gesichert mit Retries.
  Ohne bekannten Companion-Kontakt: Fallback als Gruppennachricht auf Kanal 0.
- Zusätzlich wird bei Intervall- und Motion-Beacons ein Flood-Advert mit Position gesendet.

## Was die HA-Seite wissen/tun muss

### 1. Beacon-Format (JSON, Default)

```json
{"type":"tracker","event":"interval","lat":48.123456,"lon":11.123456,"alt":512,
 "batt_mv":4012,"time":1761234567,"slot":2,"tries":1,"q":0}
```

- `event`: `interval` | `motion` | `distance` | `backlog` | `debug` (debug nur mit Build-Flag, Standard aus).
- `time`: Unix-Zeit der **Position**. Bei `backlog` ist das die ursprüngliche Aufnahmezeit, nicht der
  Sendezeitpunkt. HA sollte nach `time` einsortieren, nicht nach Empfangszeit.
- `slot` / `tries` / `q` sind **neu** (rein additiv, alte Parser sollten weiter laufen):
  - `slot` = Weg des *vorherigen* ACK-bestätigten Beacons: 0 gespeicherter Pfad, 1 Advert-abgeleiteter Pfad,
    2 Anchor-Hop, 3 Flood. `-1` solange noch kein ACK kam.
  - `tries` = wie viele Sendeversuche dieses vorherigen Beacons nötig waren (0 = noch keiner).
  - `q` = Anzahl Positionen, die der Tracker gerade in der Warteschlange hat (noch nicht zugestellt).
- Mit Debug-Flag kommen zusätzlich `gps` und `int` (Intervall in s) im JSON.

### 2. Kompaktes Format (optional, Build-Flag `-D TRACKER_COMPACT_PAYLOAD`)

Eine CSV-Zeile, ca. halbe Größe / halbe Airtime:

```
TRK1,<event>,<lat>,<lon>,<alt>,<batt_mv>,<time>,<slot>,<tries>,<q>
TRK1,interval,48.123456,11.123456,512,4012,1761234567,2,1,0
```

Nur aktivieren, wenn der HA-Parser dafür vorhanden ist (Erkennung am Präfix `TRK1,`). Standardmäßig AUS.

### 3. Empfohlene HA-Auswertung

- Dedupe: gleiche `(time, lat, lon)` ignorieren – bei Retries kann dieselbe Nachricht mehrfach ankommen
  (gleicher Timestamp, steigende Attempt-Nummer).
- Out-of-order erlaubt: Backlog-Einträge kommen nach neueren Live-Beacons an.
- `slot`/`tries` als Sensor oder Log-Reihe mitschreiben. **Das ist der eigentliche Zweck:** nach 1–2 Wochen
  Fahrt sieht man, ob Advert-Pfad (1) und Anchor (2) überhaupt gewinnen oder meist Flood (3) nötig ist.
  Wenn 1/2 nie gewinnen, kann der Aufwand im Code wieder raus.
- `q > 0` über längere Zeit = Tracker hat Funkloch-Positionen gesammelt, kommen nach.
- Batterie: `batt_mv` (T1000-E LiPo, ca. 3300–4200 mV).

## Verhalten des Trackers (Zeitgeber)

| Auslöser | Regel |
|---|---|
| `interval` | `gps_interval` (Default 900 s, erlaubt 60–3599 s). Wenn 10 min ohne Bewegung **und** <50 m von der letzten bestätigten Position: Intervall wird auf 1800 s gestreckt. Bewegung → sofort zurück. |
| `motion` | Beschleunigungssensor, max. alle 5 min |
| `distance` | >300 m seit der letzten **ACK-bestätigten** Position, min. 2 min Abstand; nach Totalausfall 10 min Pause |
| `backlog` | nur nach einem erfolgreichen Live-ACK, eine Position alle ~4 s, max. 2 Versuche je Replay |

Sendeleiter pro Beacon: gespeicherter Pfad → aus Advert umgekehrter Pfad → Anchor-Hop (letzter Repeater
vor dem Companion) → Flood (bis 4 Versuche). Über 2 km von der letzten ACK-Position wird direkt geflutet.

Warteschlange: Ring mit 24 Positionen (`TRACKER_BACKLOG_SIZE`), älteste fallen bei Überlauf raus; Duplikate
(<50 m und <30 min zur zuletzt eingereihten) werden nicht aufgenommen.

## Build-Flags (alle optional)

| Flag | Wirkung |
|---|---|
| `TRACKER_COMPANION_KEY_HEX='"19a80995d232"'` | Companion-Key-Präfix (Default = bisheriger HA-Companion) |
| `TRACKER_COMPACT_PAYLOAD` | CSV statt JSON (siehe oben) |
| `TRACKER_ANCHOR_HOP_HEX='"3fa2c104"'` | Anchor-Hop fest vorgeben (Repeater-Key-Anfang); sonst wird er gelernt |
| `TRACKER_PATH_HASH_MODE=1` | setzt `path_hash_mode` beim Boot (0=1 Byte, 1=2, 2=3). Nur wenn **alle** Repeater auf der Strecke Multibyte-Hashes können |
| `TRACKER_IDLE_AFTER_SECS` / `TRACKER_IDLE_INTERVAL_SECS` | 600 / 1800 |
| `TRACKER_BACKLOG_SIZE` | 24, 0 = aus |
| `TRACKER_DEBUG_BEACON_MINS` | 0 = aus; sendet sonst Debug-Beacons ohne GPS-Fix |

Flags in `variants/t1000-e/platformio.ini` unter `[env:t1000e_companion_radio_ble]` bzw. `_usb` in `build_flags` eintragen.

## Build & Flash

```bash
cd /home/andreas/git/github.com/meshcore-dev/MeshCore
pio run -e t1000e_companion_radio_ble                       # bauen
pio run -e t1000e_companion_radio_ble -t upload --upload-port /dev/ttyACM0   # flashen
```

- Tracker muss dafür im Bootloader sein (erscheint als USB `239a:8029 T1000-E-BOOT`, Port `/dev/ttyACM0`).
- Zuletzt geflasht wurde `v1.18.0-tracker` **vor** dem Commit `29c71bac`; die neuen Funktionen sind also
  noch nicht auf dem Gerät. Gebaut und kompiliert wurden: `t1000e_companion_radio_ble`, `_usb`
  (auch mit `TRACKER_COMPACT_PAYLOAD` + `TRACKER_PATH_HASH_MODE=1`) und `Xiao_C3_companion_radio_usb`.
- Gewählte Variante war BLE (weil dafür schon ein Build existierte); USB-Variante ist ebenfalls gebaut.

## Offene Punkte / Entscheidungen

1. **Neue Firmware flashen** (Tracker in den Bootloader bringen) und im Feld testen.
2. **HA-Parser**: `slot`/`tries`/`q` mitschreiben; Dedupe + Sortierung nach `time` für Backlog sicherstellen.
3. Entscheiden, ob `TRACKER_COMPACT_PAYLOAD` aktiviert wird (spart ca. 50 % Airtime; braucht HA-Parser für `TRK1,`).
4. Entscheiden, ob `TRACKER_PATH_HASH_MODE=1` sinnvoll ist (Voraussetzung: Repeater-Strecke komplett Multibyte-fähig).
5. Nach 1–2 Wochen `slot`-Verteilung auswerten und Sendeleiter ggf. vereinfachen.
6. Nicht umgesetzt: GPS-Duty-Cycling (Strom sparen im Ruhezustand) – würde in den Sensor-Manager
   (`variants/t1000-e/target.cpp`) eingreifen.

## Bekannte Einschränkungen / Hinweise

- Nach totalem Funkausfall wird der alte gespeicherte Pfad im Kontakt wiederhergestellt statt Flood zu
  hinterlassen (gewollt: nächster Versuch beginnt wieder mit dem gespeicherten Pfad).
- Antwort-ACKs laufen über den Rückweg des Companion zum Tracker; ist dieser veraltet, kommt trotz
  zugestelltem Beacon evtl. kein ACK an → Tracker wiederholt (HA sieht dann Duplikate, siehe Dedupe).
- Bei Tracker-ACK wird der Eintrag in `processAck` vorzeitig beendet; das UI-Listener-Callback läuft
  davor (Reihenfolge wurde angepasst).
- Die Routing-Änderungen (Advert-Kandidat, Anchor, 2-km-Regel) sind aus dem Paketverhalten hergeleitet,
  nicht gemessen. Die `slot`-Statistik soll genau das belegen.
- Zusätzliche Entwurfsnotizen: `TRACKER_IMPROVEMENTS.md` (älter, noch untracked).
