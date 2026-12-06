// Zigbee2MQTT-Converter für die ESPHome-Zigbee-Teelichter (nRF52840).
//
// Gilt automatisch für JEDES Gerät mit Zigbee-Modell "teelicht"
// (ESPHome: zigbee: model: teelicht). Ersetzt die automatisch erzeugte
// Definition und sorgt für feste, lesbare Namen in Home Assistant:
//   - Licht ohne Endpunkt-Suffix (statt "2")
//   - Flackerstufe, Ladestatus, Schnellladen, Akkuspannung (V) und Akku (%)
//
// Endpunkt-Belegung der Firmware (teelicht-01.yaml, Stand 05.12.2026):
//   EP1 genAnalogOutput  Flackerstufe 0..5
//   EP2 genOnOff + genLevelCtrl (+ Groups/Scenes)  Licht
//   EP3 genBinaryInput   Ladestatus (BQ25101 CHG)
//   EP4 genBinaryOutput  Schnellladen 100 mA
//   EP5 genAnalogInput   Akkuspannung in V
// Jeder Cluster kommt nur auf einem Endpunkt vor. Die Extends finden ihren
// Endpunkt deshalb selbst über den Cluster (utils.determineEndpoint). Nur das
// Licht braucht "default: 2", weil Z2M Befehle ohne Endpunkt sonst an EP1 schickt.
// Ändert sich die Belegung in der Firmware, muss nur "default" angepasst werden.

import * as m from "zigbee-herdsman-converters/lib/modernExtend";
import * as exposes from "zigbee-herdsman-converters/lib/exposes";

const e = exposes.presets;

// LiPo-Spannung (Ruhespannung, 1 Zelle) -> Ladezustand in %.
// Grobe Kennlinie, 0 % bei 3,3 V = Abschaltschwelle der Firmware.
const LIPO_CURVE = [
    [4.2, 100],
    [4.1, 90],
    [4.0, 78],
    [3.9, 62],
    [3.8, 45],
    [3.7, 25],
    [3.6, 10],
    [3.5, 4],
    [3.3, 0],
];

function lipoPercent(volt) {
    if (volt >= LIPO_CURVE[0][0]) return 100;
    for (let i = 1; i < LIPO_CURVE.length; i++) {
        const [vHi, pHi] = LIPO_CURVE[i - 1];
        const [vLo, pLo] = LIPO_CURVE[i];
        if (volt >= vLo) {
            return Math.round(pLo + ((volt - vLo) / (vHi - vLo)) * (pHi - pLo));
        }
    }
    return 0;
}

export default {
    zigbeeModel: ["teelicht"],
    model: "teelicht",
    vendor: "ESPHome",
    description: "Zigbee-Teelicht (XIAO nRF52840, Kerzeneffekt)",
    endpoint: () => ({default: 2}),
    extend: [
        m.light({
            effect: false,
            powerOnBehavior: false, // Firmware kennt kein StartUpOnOff
            configureReporting: true,
        }),
        m.numeric({
            name: "flackerstufe",
            label: "Flackerstufe",
            cluster: "genAnalogOutput",
            attribute: "presentValue",
            description: "Stärke des Kerzenflackerns (0 = ruhig, 3 = normal, 5 = sehr stark)",
            valueMin: 0,
            valueMax: 5,
            valueStep: 1,
            access: "ALL",
            reporting: {min: "MIN", max: "MAX", change: 1},
        }),
        m.binary({
            name: "ladestatus",
            label: "Ladestatus",
            cluster: "genBinaryInput",
            attribute: "presentValue",
            valueOn: ["ON", 1],
            valueOff: ["OFF", 0],
            description: "Akku wird geladen",
            access: "STATE_GET",
            reporting: {min: "MIN", max: "MAX", change: 1},
        }),
        m.binary({
            name: "schnellladen",
            label: "Schnellladen 100 mA",
            cluster: "genBinaryOutput",
            attribute: "presentValue",
            valueOn: ["ON", 1],
            valueOff: ["OFF", 0],
            description: "Ladestrom 100 mA statt 50 mA",
            access: "ALL",
            entityCategory: "config",
            reporting: {min: "MIN", max: "MAX", change: 1},
        }),
        m.numeric({
            name: "akkuspannung",
            label: "Akkuspannung",
            cluster: "genAnalogInput",
            attribute: "presentValue",
            description: "Akkuspannung",
            unit: "V",
            precision: 2,
            access: "STATE_GET",
            entityCategory: "diagnostic",
            reporting: {min: "MIN", max: "MAX", change: 0.02},
            // Zusätzlich zur Spannung den Ladezustand in % veröffentlichen.
            fzConvert: (model, msg, publish, options, meta) => {
                const v = msg.data.presentValue;
                if (typeof v !== "number") return;
                const volt = Math.round(v * 100) / 100;
                return {akkuspannung: volt, battery: lipoPercent(volt)};
            },
        }),
        // Nur das Expose für "battery" (Wert kommt aus fzConvert oben).
        {exposes: [e.battery()], isModernExtend: true},
    ],
};
