# T1000-E Tracker – Übergabe (Stand 2026-10-23)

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
