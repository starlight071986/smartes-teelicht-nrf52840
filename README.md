# Smartes Teelicht mit nRF52840 – Zigbee-Variante

> **Inspiration und Original:** Dieses Projekt baut auf
> **[carsten19/carstensworld – smartes-teelicht-nrf52840](https://github.com/carsten19/carstensworld/tree/main/smartes-teelicht-nrf52840)**
> auf. Danke an Carsten für die Idee, den Kerzeneffekt und die Grundschaltung!

Ein akkubetriebenes LED-Teelicht mit realistischem Kerzenflackern. Es meldet sich in
Home Assistant als **echte dimmbare Zigbee-Lampe**, über Zigbee2MQTT oder ZHA.

![Fertig aufgebautes Teelicht: XIAO nRF52840 auf dem LiPo 502030, warmweiße LED mit 220-Ω-Widerstand und magnetischer Pogo-Pin-Ladeanschluss](docs/teelicht-aufbau-collage.jpg)

## Änderungen gegenüber dem Original

| | Original | Diese Variante |
|---|---|---|
| **Funk** | Thread (Border Router nötig) | **Zigbee** (Sleepy End Device). Wird in Zigbee2MQTT und ZHA als dimmbare Lampe erkannt. |
| **Akku** | LiPo ca. 200 mAh | **LiPo 502030, 3,7 V 250 mAh** |
| **Gehäuse** | 3D-Druck für Akkus bis ca. 32 × 20 × 6 mm | **deutlich kleiner** |
| LED | RGB-LED, gemeinsame Anode, 3 Widerstände | eine ultrahelle warmweiße 5-mm-LED mit 220 Ω |

Dazu kommen:
- eine eigene ESPHome-Komponente `zigbee_light`: ESPHome kann auf dem nRF52 von sich aus kein Licht über Zigbee anbieten;
- die Flackerstärke in 6 Stufen;
- Ladestatus, umschaltbarer Ladestrom und Akkustand in %;
- eine rote Lade-LED.

## Funktionen

- **Licht** mit An/Aus und Helligkeit. Beim Einschalten startet automatisch der Effekt „Kerze“.
- **Flackerstufe** 0–5: 0 = ruhig, 3 = normal, 5 = sehr stark. Lässt sich auch bei brennender Kerze ändern.
- **Ladestatus:** Lädt gerade oder nicht. Beim Laden leuchtet zusätzlich die RGB-LED auf dem XIAO rot.
- **Schnellladen:** Ladestrom 100 mA statt 50 mA.
- **Akkuspannung** in V und **Akku** in %. Die Prozent rechnet der Zigbee2MQTT-Converter aus der Spannung über eine LiPo-Kennlinie aus.
- **Schutz vor Tiefentladung:** Unter 3,3 V schaltet sich das Licht selbst aus. Home Assistant zeigt es dann als „aus“.
- **Sparsam:** Das Teelicht ist ein Sleepy End Device. Das Flackern erzeugt keinen Zigbee-Verkehr, gemeldet werden nur echte Zustandsänderungen.

## Bauteile

| Anzahl | Bauteil | Bezugsquelle / Hinweis |
|---|---|---|
| 1 | Seeed Studio **XIAO nRF52840** (ohne Sense) | |
| 1 | **LED 5 mm ultrahell, 40.000 mcd, 15°, klar, warmweiß** (OptoSupply) | [BerryBase](https://www.berrybase.de/optosupply-led-ultrahell-5mm-40.000mcd-150-klar-warmweiss) |
| 1 | Widerstand **220 Ω** (R1) | ¼ W |
| 1 | **1N5817** Schottky-Diode 20 V 1 A, DO-41 (D2) | Verpolschutz und Rückstromsperre am Ladeanschluss |
| 1 | **Pogo-Pin-Stecker und -Sockel, magnetisch, 2 A, mit Kabel, 2-polig** | [BerryBase](https://www.berrybase.de/berrybase-pogo-pin-stecker-und-sockel-magnetisch-2a-dc-mit-kabel/stecker-buchse-ohne-oesen/typ-2-polig) |
| 1 | **LiPo 502030**, 3,7 V, 250 mAh, **mit Schutzschaltung** | Maße ca. 5 × 20 × 30 mm |
| 1 | Gehäuse (3D-Druck) | `Korpus.stl`, `Deckel.stl`; optional Sockel: `teelicht-sockel.stl`, `teelicht-sockel-boden.stl` |

## Schaltplan

![Schaltplan](docs/schaltplan.svg)

```
Pogo +  ──►|── 1N5817 ──(Ring zum XIAO)── 5V/VUSB ┐
Pogo −  ───────────────────────────────── GND     │  Seeed XIAO nRF52840
                                                  │
3V3 ──── LED-Anode ─►|─ LED-Kathode ── 220 Ω ── D1 (P0.03)
                                                  │
LiPo + ─────────────────────────────────── BAT+   │  (Pads auf der Unterseite)
LiPo − ─────────────────────────────────── BAT−   ┘
```

- **LED:** Die Anode hängt an 3V3, die Kathode geht über R1 (220 Ω) an D1. D1 zieht die LED per PWM gegen GND, deshalb steht in der Firmware `inverted: true`.
  - Strom: etwa (3,3 V − 2,8 V − 0,15 V) / 220 Ω ≈ **1,5–2 mA**. Das reicht für ein Teelicht und schont den Akku.
  - Heller wird es mit kleinerem R1. Mehr als etwa 2–4 mA schafft ein GPIO-Pin im Standardmodus aber nicht. Für deutlich mehr Helligkeit braucht man einen MOSFET, z. B. AO3400, und die LED-Anode an BAT+.
- **Laden:** Pogo + läuft über die 1N5817 an den 5V-Pin. Der Ring der Diode, also die Kathode, zeigt zum XIAO. Der Lade-IC BQ25101 auf dem XIAO lädt dann den Akku an BAT+/BAT−.
  - Die Diode verhindert, dass bei USB-Betrieb Spannung auf die offenen Pogo-Kontakte gelangt. Sie schützt außerdem vor Verpolung.
- **Akku:** an die Pads **BAT+ / BAT−** auf der Unterseite des XIAO. Nur Akkus **mit Schutzschaltung** verwenden.

Diese Pins des XIAO nutzt die Firmware zusätzlich. Sie sind schon auf der Platine verdrahtet:

| Pin | Funktion |
|---|---|
| P0.31 | Akkuspannung (Spannungsteiler auf dem XIAO) |
| P0.14 | Freigabe der Akkumessung (LOW = an) |
| P0.17 | Ladestatus des BQ25101 (LOW = lädt) |
| P0.13 | Ladestrom: HIGH = 50 mA, LOW = 100 mA |
| P0.26 | rote LED der RGB-LED (LOW = an) |

## Repo-Inhalt

```
esphome/
  teelicht-01.yaml                  ESPHome-Konfiguration des Teelichts
  components/zigbee_light/          externe Komponente: ESPHome-Licht als Zigbee-Lampe
zigbee2mqtt/
  external_converters/teelicht.mjs  Converter mit festen Namen und Akku in %
docs/
  schaltplan.svg
  teelicht-aufbau-collage.jpg       Fotos des Aufbaus
Korpus.stl, Deckel.stl              Gehäuse (3D-Druck)
teelicht-sockel.stl,
teelicht-sockel-boden.stl           Sockel (3D-Druck)
```

## Nachbauen

### 1. Firmware bauen und flashen (ESPHome)

Voraussetzung ist **ESPHome 2026.11.2** oder neuer, z. B. das Home-Assistant-Add-on „ESPHome Device Builder“.

1. Den Inhalt von `esphome/` in deinen ESPHome-Konfigurationsordner kopieren: `teelicht-01.yaml` und den Ordner `components/`.
2. Im ESPHome-Dashboard bei `teelicht-01` auf **Install** klicken.
   - Das erste Kompilieren lädt das nRF Connect SDK und dauert entsprechend lange.
   - Auf einem Home-Assistant-Host mit wenig RAM (≤ 4 GB) während des Builds keine anderen speicherhungrigen Add-ons laufen lassen.
3. Den XIAO per USB anschließen und **Reset zweimal schnell drücken**. Er startet dann im Bootloader.
4. Zum Flashen gibt es zwei Wege:
   - Im Dashboard „Plug into the computer running ESPHome Dashboard“ wählen.
   - Alternativ die Datei `.uf2` über „Manual download“ herunterladen und auf das Laufwerk kopieren, das beim Doppel-Reset erscheint.

Die Firmware schaltet USB im Betrieb ab (`disable_usb_uart: true`), um Strom zu sparen. Für jedes weitere Update musst du deshalb vorher zweimal Reset drücken.

**Weitere Teelichter:** Baugleiche Teelichter können **dieselbe Firmware** bekommen. Zigbee unterscheidet die Geräte über die IEEE-Adresse des Chips. Wer im ESPHome-Dashboard getrennte Karten möchte, kopiert die YAML und ändert nur `device_name` und `friendly_name` unter `substitutions`. Der Kommentar am Dateianfang erklärt das. `zigbee: model: teelicht` muss bei allen Teelichtern gleich bleiben.

### 2. Zigbee2MQTT

1. Die Datei `zigbee2mqtt/external_converters/teelicht.mjs` in den Ordner `external_converters/` im Datenverzeichnis von Zigbee2MQTT kopieren. Beim HA-Add-on ist das `/config/zigbee2mqtt/external_converters/`.
2. Zigbee2MQTT neu starten.
3. **Permit join** einschalten und das Teelicht einschalten bzw. resetten. Es tritt von selbst bei.
4. Beim Gerät sollte nun „Zigbee-Teelicht (XIAO nRF52840, Kerzeneffekt)“ stehen. In Home Assistant erscheinen die Entitäten:
   - Licht
   - Flackerstufe
   - Ladestatus
   - Schnellladen 100 mA
   - Akkuspannung
   - Akku (%)

Ohne Converter funktioniert das Teelicht auch, ab Zigbee2MQTT 2.8.0 über die automatisch erzeugte Definition. Die Entitäten heißen dann aber technisch, z. B. heißt das Licht „2“, und der Akku in % fehlt.

### 3. ZHA

ZHA erkennt das Teelicht als dimmbare Lampe, die Komponente meldet den Gerätetyp „Dimmable Light“. Die Zusatz-Entitäten erscheinen als generische Analog- und Binär-Entitäten. Akku in % gibt es nur mit dem Zigbee2MQTT-Converter.

## Wissenswertes

- **Verzögerung:** Als Sleepy End Device fragt das Teelicht nur alle paar Sekunden nach neuen Befehlen. Schalten aus Home Assistant dauert deshalb typisch 3–5 s. Direkt nach Funkverkehr geht es kurzzeitig schneller.
- **Endpunkte:** Jede Entität belegt einen Zigbee-Endpunkt, auf dem nRF52 gibt es höchstens 8. Werden Entitäten hinzugefügt oder entfernt, können sich die Nummern verschieben. Dann:
  1. In der YAML einmalig `zigbee: wipe_on_boot: once` aktivieren.
  2. Flashen.
  3. Das Gerät in Zigbee2MQTT entfernen und neu anlernen.
  4. `wipe_on_boot` wieder auskommentieren, denn jeder Build mit `once` löscht erneut.
  5. Im Converter gegebenenfalls `default:` anpassen. Dort steht der Endpunkt des Lichts.
- **Namen** in der YAML nur mit ASCII-Zeichen schreiben. Umlaute gehen in den Zigbee-Beschreibungen verloren.
- **Akku in %** ist eine Schätzung aus der Spannung. Bei brennender Kerze liegt sie etwas zu niedrig.
- **Laufzeit:** Bei etwa 1,5–2 mA LED-Strom reichen 250 mAh grob für **100+ Stunden Kerzenlicht**. Der Ruhestrom ist noch nicht gemessen.

## Technischer Hintergrund

Wie die Komponente `zigbee_light` aufgebaut ist (Zigbee-Cluster, Weg der Befehle, warum das Flackern keine Reports auslöst), steht in
[`esphome/components/zigbee_light/README.md`](esphome/components/zigbee_light/README.md).

## Lizenz

MIT, siehe [LICENSE](LICENSE). Der Kerzeneffekt und die Grundschaltung stammen aus dem
[Original-Projekt](https://github.com/carsten19/carstensworld/tree/main/smartes-teelicht-nrf52840)
von Carsten Burghardt (ebenfalls MIT).
