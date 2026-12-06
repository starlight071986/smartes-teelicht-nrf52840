# zigbee_light – ESPHome-Licht als Zigbee-Lampe (nRF52)

Externe ESPHome-Komponente. Sie meldet ein vorhandenes ESPHome-`light` als
**Dimmable Light** (Gerätetyp 0x0101) an Zigbee. ZHA und Zigbee2MQTT erkennen es
ohne Converter als Lampe mit An/Aus und Helligkeit.

Nur für nRF52 mit Zephyr (ZBOSS aus dem nRF Connect SDK).

## Konfiguration

```yaml
external_components:
  - source: { type: local, path: components }
    components: [zigbee_light]

zigbee:
  id: zb
  sleepy: true            # optional, wird unterstützt

zigbee_light:
  - light_id: teelicht    # Pflicht: vorhandenes Licht mit Helligkeit
    name: "Teelicht"      # optional, erscheint nur im Log (siehe Grenzen)
    on_effect: "Kerze"    # optional: Effekt, der beim Einschalten über Zigbee startet
    # zigbee_id: zb       # optional, sonst automatisch
```

| Option      | Pflicht | Bedeutung |
|-------------|---------|-----------|
| `light_id`  | ja      | ID des Lichts. `binary` geht nicht, es hat keine Helligkeit. |
| `name`      | nein    | Name im Log (`dump_config`) |
| `on_effect` | nein    | Name eines Effekts des Lichts. Wird schon beim Kompilieren geprüft und in einen Index umgewandelt. |
| `zigbee_id` | nein    | ID der `zigbee`-Komponente |

Jeder Eintrag belegt einen Zigbee-Endpunkt. Auf dem nRF52 sind höchstens 8 möglich,
zusammen mit Sensoren, Schaltern usw.

### Mehrere Teelichter

[`teelicht-01.yaml`](../../teelicht-01.yaml) ist eine vollständige, eigenständige
Gerätedatei.

Für ein weiteres Teelicht kopierst du die Datei, z. B. als `teelicht-02.yaml`, und änderst
oben unter `substitutions` nur `device_name` und `friendly_name`. Der Kommentar am
Dateianfang beschreibt das Schritt für Schritt.

`zigbee: model: teelicht` bleibt bei allen Teelichtern gleich. Sonst würde
ESPHome den Gerätenamen als Model-ID verwenden, und jedes Teelicht sähe in ZHA
und Zigbee2MQTT wie ein eigener Gerätetyp aus.

## Architektur

```
            Home Assistant (ZHA / Z2M)
                    │  ZCL-Befehle ▲ Attribut-Reports
                    ▼              │
┌──────────────── ZBOSS-Thread ────┴──────────────────────────────┐
│ ZigbeeComponent::zcl_device_cb  ──► Callback-Tabelle[Endpunkt]  │
│                                       │                         │
│ ZigbeeLight::zcl_device_cb_  ◄────────┘                         │
│   • SET_ATTR_VALUE (On/Off)            → defer("zb_on_off")     │
│   • LEVEL_CONTROL_SET_VALUE (1..254)   → Attribut setzen,       │
│                                          defer("zb_level")      │
└──────────────────────────────┬──────────────────────────────────┘
                               ▼
┌──────────────── ESPHome-Loop ───────────────────────────────────┐
│ apply_on_off_() → light.turn_on()/turn_off() (+ on_effect)      │
│ apply_level_()  → make_call().set_brightness(level/254)         │
│                                                                 │
│ LightState::publish_state()  (nur bei publish = true)           │
│   └► ZigbeeLight::on_light_remote_values_update()               │
│        sync_attributes_(): remote_values → On/Off, Current Level│
│        nur bei Änderung: ZB_ZCL_SET_ATTRIBUTE + force_report()  │
└─────────────────────────────────────────────────────────────────┘
```

### Dateien

- **`__init__.py`** (Codegen)
  1. Bei der Validierung wird ein Endpunkt-Slot reserviert, wie bei `consume_endpoint`. Damit zählt die Grenze von 8 Endpunkten in der `zigbee`-Komponente.
  2. `FINAL_VALIDATE_SCHEMA` prüft das Licht: Es muss dimmbar sein, und `on_effect` muss existieren.
  3. `_add_light` erzeugt nacheinander:
     - eine globale Struktur `ZigbeeLightAttrs`, deren Felder die Attributwerte sind,
     - je eine Attributliste mit den ZBOSS-Makros für Groups, Scenes, On/Off und Level Control,
     - die Cluster-Liste (Basic und Identify fügt `zigbee_new_cluster_list` hinzu),
     - die Endpunkt-Deklaration und das C++-Objekt.

     Alles bis zur Endpunkt-Registrierung läuft ohne `await`. So sind die Globals fertig, bevor der Hub in `_ctx_to_code` (Priorität `LATE`) den Gerätekontext baut.
- **`zigbee_light_zephyr.h`**: Attributstruktur, Klasse und das Makro `ESPHOME_ZB_HA_DECLARE_DIMMABLE_LIGHT_EP`
- **`zigbee_light_zephyr.cpp`**: Logik in beide Richtungen

### Warum ein eigenes Declare-Makro?

`ESPHOME_ZB_HA_DECLARE_EP` zählt Ein- und Ausgangscluster korrekt: Bei mehreren Clustern stimmt `in_cluster_num`, und die Typ-Erzeugung für den Simple Descriptor passt. Das Makro übergibt aber als Level-Control-Kontext (CVC, „continuous value change“) nur `0, NULL`.

ZBOSS braucht diesen Kontext für die Befehle Move und Step im Level-Control-Cluster, also für das Dimmen, solange eine Taste gedrückt ist. `ESPHOME_ZB_HA_DECLARE_DIMMABLE_LIGHT_EP` ist deshalb dasselbe Makro plus `ZBOSS_DEVICE_DECLARE_LEVEL_CONTROL_CTX`, nach dem Vorbild von `ZB_HA_DECLARE_DIMMABLE_LIGHT_EP` aus ZBOSS.

### Keine Reports im Flacker-Takt

Der Kerzen-Effekt ruft alle 50 ms `perform()` mit `set_publish(false)` auf. In diesem Fall ruft `LightCall::perform()` `publish_state()` nicht auf. Der Listener wird also nie aufgerufen, und Zigbee merkt nichts.

Maßgeblich sind die `remote_values`, also die Zielwerte. Die tatsächlichen Ausgangswerte (`current_values`) werden nicht verwendet.

Zusätzlich schreibt `sync_attributes_()` nur dann ein Attribut, wenn sich der Wert wirklich geändert hat. Das unterbricht die Schleife Zigbee-Befehl → Licht → publish → Listener → Attribut. Die Umrechnung `level → level/254 → lroundf(·254)` ist verlustfrei, deshalb kommt derselbe Wert zurück.

### Zigbee → Licht im Detail

- **On/Off, Toggle:** ZBOSS hat das Attribut schon gesetzt und meldet `ZB_ZCL_SET_ATTR_VALUE_CB_ID`. Die Komponente ruft dann `turn_on()` bzw. `turn_off()` auf. Beim Einschalten aus „aus“ wird `on_effect` gesetzt. Ausschalten beendet den Effekt automatisch (`LightCall::validate_`).
- **Move to Level, Move, Step, Stop:** ZBOSS meldet `ZB_ZCL_LEVEL_CONTROL_SET_VALUE_CB_ID` mit `new_value`, bei Übergängen einmal pro Schritt. Die Komponente schreibt `Current Level` sofort, wie im Nordic-Beispiel `light_bulb`. Im Licht ändert sie nur die Helligkeit:
  - Ist das Licht aus, bleibt es aus. Der Level wird nur gespeichert, wie es ZCL vorsieht.
  - Ist das Licht an, läuft ein aktiver Effekt weiter. Er skaliert mit `remote_values.get_brightness()`.
- **„… with On/Off“:** Diese Befehle kommen als beide Callbacks an.
- **Benannte `defer`s** (`"zb_on_off"`, `"zb_level"`): Ein neuer Wert ersetzt einen, der noch nicht ausgeführt wurde. Ein Übergang über 50 Schritte erzeugt deshalb keine 50 `LightCall`s pro Loop-Durchlauf.

### Sleepy End Device

Die Komponente hat kein `loop()`. Sie verursacht also keine zusätzlichen Weckzyklen. Befehle kommen erst mit dem nächsten Data-Poll des Endgeräts an, typisch nach 3–5 s.

Reports stößt `force_report()` des Hubs an, nur wenn sich wirklich etwas geändert hat.

## Grenzen

- **`name`** geht nicht an Zigbee: On/Off und Level Control haben kein Beschreibungsattribut. Unter welchem Namen das Gerät erscheint, bestimmen Model-ID und Hersteller im Basic-Cluster (`zigbee: model:`).
- Nur Helligkeit, keine Farbtemperatur und keine Farbe. Effekte lassen sich über Zigbee nicht auswählen, es gibt nur den festen `on_effect`.
- Der **Scenes-Cluster** ist vorhanden, weil ZHA ihn für Dimmable Light erwartet. Das Speichern und Abrufen von Szenen ist nicht auf Hardware getestet.
- **Identify** löst keine sichtbare Reaktion aus, die LED blinkt also nicht.
- Die Helligkeit wird linear abgebildet: Level 1–254 entspricht 0,4 %–100 %. Die Gamma-Korrektur übernimmt wie gewohnt ESPHome (`gamma_correct`).
- Ein Zigbee-Übergang (Transition Time) wird von ZBOSS schrittweise ausgeführt. `default_transition_length` des Lichts gilt für jeden Schritt zusätzlich. Für das Teelicht ist sie `0s`, das passt.
- Beim Booten werden die wiederhergestellten Werte nur in den Attributspeicher geschrieben, ohne Report. Der Koordinator erhält sie mit dem nächsten periodischen Report oder beim nächsten Lesen.

## Abweichungen von der Vorgabe

- Geprüft gegen **ESPHome 2026.11.2** (Add-on-Version) mit nRF Connect SDK 2.9.2.
  - Gegenüber der Beschreibung im Auftrag (2026.11.1) hat sich nichts Relevantes geändert. Es gibt weiterhin keine Licht-Plattform für Zigbee, und `light/__init__.py` hat keinen Zigbee-Haken.
  - Der Switch hängt sich über `lazy_load_validator("zigbee", "validate_switch")` und `lazy_load_setup("zigbee", "setup_switch", …)` ein. Die Codegen-Funktionen heißen jetzt `add_switch` usw.
- Die Test-Konfiguration heißt `teelicht-01.yaml` und setzt den Namen über `substitutions` (siehe „Mehrere Teelichter“).

## Offene Punkte / auf Hardware zu prüfen

1. ~~Kompilieren~~ **erledigt (05.12.2026):** `esphome compile teelicht-01.yaml` mit ESPHome 2026.11.2 / sdk-nrf 2.9.2 im Add-on fehlerfrei, ohne Warnungen aus `zigbee_light`. Flash 308 KB (38,8 %), RAM 54 KB (20,7 %). Per USB-DFU auf den XIAO geflasht.
2. **Interview:** in ZHA und in Z2M (≥ 2.8.0) prüfen, ob EP1 als Dimmable Light erscheint und der Akku-Sensor auf EP2 als Analog Input.
3. **Reporting:** prüfen, ob ZHA und Z2M Reporting für On/Off und Current Level einrichten. Im Log muss `Reporting: endpoint 1, cluster_id 0x0006/0x0008` erscheinen (Log-Level VERBOSE beim Booten bzw. DEBUG beim Konfigurieren).
4. **Kein Flacker-Spam:** Bei brennender Kerze dürfen im Z2M-Log keine Nachrichten im 50-ms-Takt erscheinen. Im ESPHome-Log dürfen keine Zeilen `zigbee_light: ... Current Level ->` erscheinen.
5. **Akku-Abschaltung:** `light.turn_off` aus der ADC-Automation muss in HA als „aus“ ankommen. Je nach Poll-Intervall kann das einige Sekunden dauern.
6. **Dimmen per Taste** (Move/Step mit einer gebundenen Fernbedienung): bestätigt, dass der CVC-Kontext wirkt.
7. **Übergänge:** Z2M mit `transition: 2` testen. Die Helligkeit sollte flüssig ändern, ohne dass die Loop überläuft.
8. **Stromverbrauch** mit dem PPK2 im Standby, Vergleich mit `switch` plus `number`. Erwartet ist ein gleicher Wert, weil die Komponente kein `loop()` hat und keine eigenen Timer.
9. **Szenen** (Store/Recall) und **Gruppen** aus ZHA testen.
10. **Neustart:** Nach `RESTORE_DEFAULT_OFF` müssen die Attribute zum Licht passen. HA zeigt das spätestens nach dem nächsten Report oder Lesen.

## Phase 2 (PR an ESPHome)

- Die Klasse nach `components/zigbee/zigbee_light_zephyr.h/.cpp` verschieben, Namespace `esphome::zigbee`.
- `_add_light` und `ESPHOME_ZB_HA_DECLARE_DIMMABLE_LIGHT_EP` nach `zigbee_zephyr.py` bzw. `zigbee_zephyr.h` verschieben.
- In `zigbee/__init__.py`: `LIGHT_SCHEMA`, `validate_light` (über `consume_endpoint`) und `setup_light` ergänzen.
- In `light/__init__.py` einhaken, analog zum Switch: `lazy_load_validator("zigbee", "validate_light")` und `lazy_load_setup("zigbee", "setup_light", var, config)`. Die Einstellungen kommen dann direkt in den `light:`-Block statt in einen eigenen `zigbee_light:`-Block.
- Test-YAML anlegen unter `tests/components/zigbee/` für nRF52.
