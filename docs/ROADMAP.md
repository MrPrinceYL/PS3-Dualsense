# Roadmap: DualSense wie ein echter PS3-Controller

Ziel: Der DualSense verhält sich 1:1 wie ein DualShock 3. Ein Controller, Port 1,
PS-Taste, Bewegung, Vibration, Koppeln per USB-Kabel. Keine Port-7-Zuweisung,
kein zweiter (virtueller) Controller, keine Tastenkombinationen.

Zielsystem für Tests: CECH-2004B, 4.84 Rebug REX (CEX-Kernel), Cobra 8.1.

## Warum ein neuer Weg nötig ist

Das Plugin legt bisher einen zweiten, virtuellen Controller (LDD-Pad) an. Davon
kommen alle Umwege: zweite Controller-Nummer, Port-7-Zuweisung, Syscall 573, die
Apps hängen lässt, `device_type = 5`, das manche Spiele ablehnen (siehe
`ARQUITETURA.md`, `PESQUISA.md`). Ein 1:1-Verhalten gibt es nur, wenn der
**eigene Pad-Treiber des Systems** den DualSense wie einen DS3 behandelt. Dazu
müssen wir die Stelle finden, an der das System die HID-Reports des Controllers
in Pad-Daten übersetzt, und dort ansetzen.

## Prioritäten

| # | Ziel | Status |
|---|------|--------|
| P0 | **Stabilität:** kein Freeze beim Start, auch nicht beim Einschalten per PS-Taste | erledigt (`fix/bt-boot-freeze`, auf der Konsole getestet) |
| P1 | **Ein Controller, nativ:** PS-Taste direkt am echten Pad, Port 1, kein virtueller Pad, keine Port-7-Zuweisung | Recherche |
| P2 | **Bewegungssteuerung (Sixaxis)** über denselben nativen Pad | offen |
| P3 | **Vibration** über denselben nativen Pad (`cellPadSetActDirect` → DualSense-Output-Report) | offen |
| P4 | **Koppeln per USB-Kabel** wie beim DS3 (Kabel rein → gekoppelt) | offen |
| P5 | **Lightbar / Player-LEDs** zeigen die Spielernummer wie die DS3-LEDs; Akkustand im XMB | offen |
| P6 | **Aufräumen:** alten LDD-Pfad entfernen, Konfiguration vereinfachen, README, Release | offen |

## P1: Vorgehen

1. Im LV2-Dump (4.84 CEX) den Pfad HID-Report → Pad-Daten finden: Wo der Kernel
   DS3-Reports parst und wo DS4/DualSense (`054c:05c4`, `054c:0ce6`) als
   generischer Pad landen (Typ 1, Capability 0).
2. Prüfen, ob das PS-Bit dort verworfen wird und an welcher Stelle es sich ohne
   zweiten Pad einspeisen lässt (Kernel-Hook per Cobra/PS3MAPI-Poke aus dem
   VSH-Plugin, nur für die eigenen VID/PIDs, mit Rückfallebene).
3. Erst lesend auf der Konsole verifizieren (Peek), dann schreibend.
4. Abbruchkriterium: Lässt sich der Übersetzungspfad nicht sicher patchen,
   bleibt der LDD-Pfad, aber mit dem virtuellen Pad fest auf einem hohen Port und
   ohne Eingaben außer der PS-Taste.

### Befunde (4.84 CEX, LV2-Dump + VSH-Prozess-Dump, 2026-12-21)

- Die Übersetzung HID-Report → Pad passiert **im Kernel**, im `HidGamepadMgr`
  (Code um `0xD62F8`–`0xE1044`), nicht in `libio`. `libio` (im VSH-Prozess bei
  ~`0x620000`, TOC `0x705648`) enthält keine VID/PID-Logik.
- `FUN_DAAB0` (Attach eines HID-Gamepads) liest den **HID-Report-Deskriptor**
  und baut daraus die Zuordnung: Generic Desktop `0x30–0x39` (Achsen/Hat),
  Simulation `0xBA/0xBB`, Vendor-Page `0xFF00` Usages `0x20–0x2F` (DS3-artige
  Druck-/Sensorwerte). Der DualSense läuft über diesen generischen Pfad; die
  PS-Taste, die Bewegungssensoren und die Vibration fallen dabei weg.
- Sonderbehandlung gibt es nur für `054C:05C4` (DS4 v1: Keepalive-Output-Report
  `0x14` jede Sekunde, `FUN_D889C`) und `054C:03D5` (Move). `0x09CC` (DS4 v2)
  und `0x0CE6` (DualSense) kennt 4.84 nicht.
- `FUN_DA7BC` nimmt jeden Input-Report entgegen, puffert ihn und reicht ihn an
  die Pad-Verarbeitung weiter (`FUN_DF3FC`, `FUN_D51A4`).
- DS3 über Bluetooth läuft über einen eigenen Pfad (`FUN_F0388`, PIDs
  `0x0268`/`0x042F`, Gerätename „PlayStation(R) Controller“).

**Folgerung für P1–P3:** Ein Hook in `FUN_DA7BC` (bzw. der Deskriptor-Auswertung
in `FUN_DAAB0`) nur für `054C:0CE6`/`0DF2`/`09CC` kann PS-Taste, Sixaxis
(Vendor-Usages `0x20–0x2F`) und Output-Reports (Vibration, LEDs) nativ
nachrüsten. Dann gibt es nur einen Controller, und das System behandelt ihn
selbst. Technik: Kernel-Code laden wie bei PS3-WiFi-Dongle (`rtdrv`, Symbole über
Codemuster, Rückfallebene).

Jeder Schritt wird auf der Konsole getestet, bevor der nächste beginnt. Jeder
Kernel-Eingriff bekommt einen Schalter in `ds45pad.txt` und wird beim Start nur
angewendet, wenn die Firmware-Signatur des Codes exakt passt.
