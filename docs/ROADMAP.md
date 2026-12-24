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
| P1 | **Ein Controller, nativ:** PS-Taste direkt am echten Pad, Port 1, kein virtueller Pad, keine Port-7-Zuweisung | **erledigt** (`MODE = NATIVE`) |
| P2 | **Bewegungssteuerung (Sixaxis)** über denselben nativen Pad | **erledigt** (`ds5k`, BT und USB) |
| P3 | **Vibration** über denselben nativen Pad (`cellPadSetActDirect` → DualSense-Output-Report) | **erledigt** (`ds5k`) |
| P4 | **Koppeln per USB-Kabel** wie beim DS3 (Kabel rein → gekoppelt), Port bleibt beim Einstecken | **erledigt** (`ds5p`: Kopplung, BT nach Neustart, Wecken per PS-Taste, Übergabe BT → USB auf demselben Port; Vibration und Bewegung per Kabel; am Kabel ausgeschaltet bzw. eingesteckt nur Laden mit orange pulsierender Lichtleiste, PS-Taste verbindet) |
| P5 | **Lightbar / Player-LEDs** wie die DS3-LEDs; **PS-Menü (PS-Taste halten)** mit allen DS3-Optionen, Akkustand | **erledigt** (LEDs, Lightbar, Akku per ioctl 4 im DS3-Format, Menü-Flag `0x800` wie beim Move) |
| P7 | **PS2-Emulator** (`ps2_netemu`): Bluetooth, PS-Taste, USB | **erledigt** (`ps2_netemu/`, Installation per Doppelklick; seit v3.1.5 1:1 wie in der XMB: Koppeln, Kabel-Übergabe, Nur-Laden, Vibration, LEDs, Akku, Bewegung, Druck) |
| P8 | **DualShock 4** in XMB und PS3-Spielen, gemischt mit DS3 und DualSense | **experimentell** (`ds4k`, `ds4p`, v3.2.0; ohne DS4 gebaut, nur der DualSense ist getestet). Koppeln per Kabel über Feature 0x12/0x13 und den echten SDP-Record des DS4 (psdevwiki). PS2-Emulator ebenso experimentell (`nex` dafür nach `0x2D0000` verschoben, DS4-Schlüssel in `ds4_keys.bin`). Kabel-Übergabe, Nur-Laden, Aufwecken und "Controller ausschalten" in XMB (`ds4p`/`ds4k`) und PS2 (`nex`); Schlüssel gehen in beide Richtungen (ds4p `key_mac`/`itag`) |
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

### Live gemessen (2026-12-21, DualSense per Bluetooth)

- Gamepad-Objekt des DualSense: Manager `**(TOC 0x34BB60)` = `0x4F2A00`, Slot 0
  → Objekt (hier `0x660800`), Zustand `*(+0xB0)`, Roh-Report `*(+0xC0)`.
- **Der Kernel-Zustand enthält die PS-Taste**: ✕ → Bits `0x00000002`,
  PS → `0x00001000` (HID-Taste 13). Verloren geht sie erst danach, in der
  Schicht, die den Zustand an VSH/Spiele weitergibt.
- `libio` (VSH, ~`0x620000`) liest das 0x54-Byte-Format nicht direkt; die
  Weitergabe läuft über eine Kernel-Schnittstelle. Befehls-Handler des
  `HidGamepadMgr`: `FUN_E0254`, 13 Befehle über Sprungtabelle `0xE02B4`.
- DS3 hat einen eigenen Treiber `ps3_game_pad` (um `0x288000`–`0x293000`).
- Syscall-Tabelle 4.84 CEX: `0x363BE0`; `sys_hid_manager` 500–514 bei `0xC3xxx`.

### Lösung P1 (getestet auf CECH-2004B, 4.84 Rebug)

- Lesepfade: Syscall 502 (`FUN_288D34`) liest einen Pad-Port; Typ 2 = Spiel,
  Typ `0xFF`/`0x82` = System. Pad-Klasse 1 (`vtable 0x357428`) verteilt über
  Port-Bit `0x40` an den `HidGamepadMgr`; Geräte-vtable DualSense `0x356EA8`.
  Spiel-Read `FUN_DF19C`, System-Read `FUN_DEEB0`, beide mappen mit
  `FUN_DEB9C` über eine Tabelle `{HID-Quelle, Zielcode}`.
- Zuordnung VID/PID → Tabelle: Liste ab `0x356FB0` (`{u32 vidpid, u64 tabelle}`),
  Ende `ffffffff` → Default-Tabelle `0x2D9EF8`. `0CE6`/`05C4`/`09CC` stehen
  nicht drin. Quelle `0x14` = HID-Taste 13; Zielcode `0x62` = PS-Taste, die
  Default-Tabelle hat keinen `0x62`-Eintrag.
- `0x62` setzt nur Gerät `+0x2F4`; `FUN_DEEB0` macht daraus Bit `0x100` und
  Press/Release-Events (`FUN_DE3E0`). `src/native.c` spiegelt Zustands-Bit 12
  nach `+0x2F4` (nur Sony-PIDs, nur bei passender vtable/Map-Signatur).
- `MODE = NATIVE`: kein LDD-Pad, keine Pad-Hooks, kein USB-Takeover. Ergebnis:
  ein Controller auf Port 1, keine doppelten Eingaben, PS zeigt Port-Symbol
  (Akku „–“ → P5), Spiele sehen genau einen Pad.

Jeder Schritt wird auf der Konsole getestet, bevor der nächste beginnt. Jeder
Kernel-Eingriff bekommt einen Schalter in `ds45pad.txt` und wird beim Start nur
angewendet, wenn die Firmware-Signatur des Codes exakt passt.

### P2/P3: Kernel-Payload `ds5k` (src/kernel)

Vom Plugin im Modus `NATIVE` einmal per Cobra `sc8 0x6CE1` geladen (`NATIVE_EXT = 1`),
nur wenn die vtable `0x356EA8` noch die 4.84-Originale enthält. Ersetzt die Slots
`+0x68` (Report-Eingang), `+0x50` (ioctl), `+0x38` (Spiel-Read).

- Output über BT: `FUN_D06D4` → Backend-SetReport liefert für Output-Reports ENOSYS
  („BT SetReport OutputReport is not supported“); `FUN_D08EC` → `FUN_F325C` max. 64
  Datenbytes. Lösung: direkt `FUN_1113EC(bdaddr, 0, 2, buf, len)` mit `A2 31 …`
  (79 Bytes, CRC32 über `A2`+74 Bytes). BD-Adresse über HID-Liste `**0x34B998` →
  Transport `+0xC0` → Backend `+0x40` → `FUN_FA52C` → Link `+8`.
- Empfang: `FUN_F34DC` liest in einen 0x41-Byte-Puffer (`0x40B6C8`), Report `0x31`
  (78 Bytes) wurde verworfen. Payload biegt TOC `0x34C718`/`0x34C728` auf eigenen
  Puffer um und setzt die drei `li …,0x41` auf `0x50` (nur bei exakt passenden Bytes).
- `0x31` → Kurzreport `0x01` für den Kernel; Sensorwerte, L2/R2, Akku-Byte gespeichert.
  `+0xD1` wird pro Report gesetzt (sonst kommen reine Bewegungsänderungen nicht an).
- Fähigkeiten: ioctl 2 (`FUN_DD75C`) liest `+0x6B` (Bits 0x10/0x20) und `+0x70`
  (1 Druck, 2 Sensor, 8 Motor) → setzt `+0x2F0`/`+0x2F3` (Datenlänge 0x28/0x30).
- Vibration: ioctl `0xB` (`FUN_DDC58`) legt Motoren in `+0x357/+0x358`, Flag `+0x310`;
  Payload sendet sie. Kernel-eigener Sender `FUN_DCBD4` bleibt aus (`+0x312 = 0`).
- Sensoren wie RPCS3: X = 512 − accX/72, Y = 512 − accY/72, Z = 512 + accZ/72,
  G = 512 − gyroY/12 (Messung: flach Y ≈ 400).
- Port: Pad-Manager `**0x34B708 + 0x38`, ein Byte pro Port (`0x40 | HID-Index`).

## P4: Befunde (USB-Kopplung, Kabel-Übergabe)

- Kopplung: Der Pairing-Manager des Kernels schreibt per SET 0x0A (0x17 Bytes)
  Host-Adresse und Link-Key; `ds5p` registriert danach Name, HID-Record und das
  Weck-Flag `0x4008`. VSH stellt nach einem Neustart nur den Link-Key wieder her,
  daher hält das Plugin die gekoppelten Adressen in `ds5_paired.bin` und `ds5p`
  trägt Name/Record beim Laden wieder ein.
- Port beim Einstecken: VSH bindet den Port an die Registrierung des Pads
  (Handle + HGM-Index, `FUN_D4E9C`), nicht an die BT-Adresse. Der DS3-Treiber
  des Kernels gibt beim Einstecken dem USB-Pad den Handle des BT-Pads
  (`FUN_28BA00`). `ds5p` macht dasselbe im HID-Gamepad-Treiber: Es ersetzt den
  Aufruf in `FUN_DBF34`, tauscht USB-Pad und BT-Zwilling im Index, übernimmt
  Handle und Öffnen-Zähler (`FUN_D8ED4` startet die Reports) und trennt die
  BT-Verbindung. Ergebnis: Port bleibt, Eingabe läuft direkt per USB.

## P5: Befunde (PS-Menü)

- Zwei Lesepfade: `+0x38` (`FUN_DF19C`, Spiele) und `+0x40` (`FUN_DEEB0`,
  System/VSH, z. B. Bildschirmtastatur). Beide bauen die DS3-Daten mit
  derselben Tabelle (`FUN_DEB9C`); Druck und Bewegung füllt `ds5k` in beide
  (v3.1.6, vorher nur `+0x38`: L2/R2 gingen in der Bildschirmtastatur nicht).
- VSH fragt den Akku mit HGM-ioctl 4 (1 Byte) ab; der Kernel beantwortet ihn
  nur für Move-artige Pads. `ds5k` antwortet für den DualSense im DS3-Format
  (1..5, `0xEE` lädt, `0xEF` voll) aus dem Statusbyte des Controllers.
- „Controller ausschalten“ und „Controller-Einstellungen“ zeigt VSH nur bei
  Flag `0x800` in den Fähigkeiten von ioctl 2 (der Move bekommt `0x1c06`).
  Ausschalten selbst ist ioctl 6 und trennt die BT-Verbindung.

## P4/P5: Ausschalten und Laden am Kabel (wie DS3)

- Ein DS3 am Kabel lädt nur, bis die PS-Taste gedrückt wird. `ds5p` meldet
  einen USB-DualSense ohne BT-Zwilling deshalb nicht bei VSH an (`+0x54 = 1`,
  Zähler zurück), öffnet ihn aber selbst, damit die Reports weiterlaufen.
- „Controller ausschalten“ per Kabel (ioctl 6, vom Kernel nur für BT
  umgesetzt): `ds5k` meldet das Pad ab (`FUN_D4E28`) und hält es offen.
- Im Lade-Zustand pulsiert die Lichtleiste orange (von `ds5k` gesendet). Die
  PS-Taste ruft per Timer `ds5p_wake` → `FUN_DBF34` auf und meldet das Pad an.
- Wichtig: Reports müssen auch im Lade-Zustand durch `FUN_DA7BC` laufen, sonst
  stellt der Kernel keinen neuen Lesevorgang ein.
- `ds5p` besitzt jetzt den Attach-Hook (LDD-Vtable `+0x60`), die Handover-Logik
  und das Aufwecken; sein Kontext liegt hinter dem Template (`DS5P_CTX_OFF`).

## P7: PS2-Emulator (`ps2_netemu`)

- PS2-Spiele laufen in einer eigenen LPAR (`ps2_netemu`) mit einer Kopie des
  LV2-HID/BT-Stacks, ohne VSH und ohne Plugin. Der Emulator wird deshalb als
  Datei gepatcht und neu signiert: `ps2_netemu/make_ps2_netemu.py` holt ihn per
  FTP, sichert ihn, prüft die SHA-1 des Originals, patcht (`netemu_patch.py`),
  signiert mit scetool, prüft per Entschlüsseln und spielt ihn zurück.
- Der Emulator kennt nur die Pads aus `/tmp/game/ps2bootparam.dat` (VSH) und
  nimmt nur DS3, Move, Navigation und ein Hori-Pad an. Der Patch meldet den
  DualSense mit seinem BT-HID-Datensatz an und hängt die per Kabel
  gekoppelten Pads aus `/dev_hdd0/tmp/ds5pads.bin` an.
- Den Link-Key liefert `ds5p` bei jeder USB-Kopplung; das Plugin speichert ihn
  in `ds5_keys.bin` und schreibt `ds5pads.bin`. Seit v3.1.0 sofort nach der
  Kopplung (vorher erst nach einigen Sekunden: ein Neustart in diesem Fenster
  hinterließ einen veralteten Schlüssel, BT im PS2-Spiel ging dann nicht).
- PS-Taste: Wrapper um den Report-Eintrag (`FUN_10D45C`) setzt `dev+0x2DC`
  wie der DS3-Treiber des Emulators.
- v3.1.5: `nex` (`src/kernel/nex.c`, eigener GPL-Code) läuft im Emulator und
  macht dort, was `ds5k`/`ds5p` in der XMB machen. Liegt in freiem Platz der
  Textsektion: Code `0x4800..0x7E00` (Cave `0x4800`, OPDs `0x4940`, BT-Datensatz
  `0x49B0`, Pfad `0x4C20`, Pad-Typ-Tabelle `0x4C40`, `nex` ab `0x4D20`).
  Ab v3.2.0: Pad-Typ-Tabelle `0x4800`, OPDs `0x4940`, BT-Datensatz `0x49B0`,
  Pfad `0x4C20`, Patches A/B/E `0x4C40`, DS4-Datensatz `0x4E00`; `nex` in
  `0x2D0000..0x2E0000` (Null-Bereich am Ende der Textsektion, eigene 64 KiB,
  kein Kettenglied).
  Protokoll: `/dev_hdd0/tmp/ds5ne.log` (nie löschen, der Emulator kann die
  Datei nicht anlegen), lesen mit `tools/ds5ne_log.py <IP>`.
- Die Device-Vtable des Emulators (`0x939190`) hat dieselbe Slot-Reihenfolge
  wie die LV2-Vtable `0x356EA8`: Report `+0x68`, ioctl `+0x50`, Lesen
  `+0x38/+0x40` (Druck und Bewegung wie `ds5k`).
- **Die Timer des Emulators sind Platzhalter** (`FUN_B8D90..B8DC8`: `li r3,0;
  blr`): ein Timer feuert nie. Die Timer-Logik von `ds5p` (Attach-Aufschub,
  Wecken per PS-Taste) läuft daher aus dem Report-Pfad: Anmeldung über die
  eigene `FUN_10E9BC` des Emulators (Hook am `bl 0xCCF88` bei `0x10EAEC`).
- Kabel-Übergabe: USB-Pad übernimmt Slot und Port des BT-Zwillings, BT wird
  über `FUN_A66E4` getrennt (Ausweich: `FUN_93FC0(mac, 1)`). Ohne Zwilling:
  Nur-Laden, Lichtleiste pulsiert orange nach 1,5 s; PS-Taste meldet an.
- Akku: Das Controller-Menü des Emulators fragt ioctl 4 nur für Pads aus
  seiner Pad-Typ-Tabelle ab (TOC `-0x5B80`, `FUN_BC168`), sonst „Aufladen
  beendet“ (`0xEF`). Der Patch legt eine Kopie mit DualSense und Edge (Flags
  des DS3) an und biegt den TOC-Eintrag darauf um.
  Die Struktur hat ein festes Layout: hinter den Einträgen liegen die
  DS3-LED-Muster je Port (+0xB4) und die Port-Reihenfolgen (+0xD0), fest
  adressiert. Zusätzliche Einträge überschrieben sie (DualSense im Spiel
  verbunden landete auf Player 2); seit v3.2.0 liegen beide Blöcke hinter den
  Einträgen (+0xE4/+0x100) und die fünf Lesebefehle zeigen dorthin.
- Kein PS2-Spiel mit Vibration zur Hand: getestet mit einer temporären
  Tastenkombination über denselben Ausgabeweg (BT und Kabel), danach entfernt.

## Aufwecken per PS-Taste (v3.1.7)

- Fehlerbild bis v3.1.6: Die PS3 wacht auf, der Controller ist verbunden,
  keine Taste geht. Nebenwirkung: Jedes Aufwecken gab dem Controller einen
  neuen Link-Key, den das Plugin nicht sah. BT im PS2-Spiel ging danach erst
  nach einer Kabelkopplung wieder.
- Ursache (Beobachtungs-Build, 50 ms): Der Controller verbindet sich etwa 1 s
  nach dem Laden von `ds5p`, bevor VSH den Schlüssel und `ds5p` den Datensatz
  einträgt. Ohne Schlüssel koppelt der Kernel ihn per BT neu, ohne
  SDP-Datensatz (`FUN_F1A6C`) entsteht kein HID-Gamepad.
- Lösung:
  - `ds5p_import` trägt Schlüssel (alle aus `ds5_keys.bin`, auch die aus dem
    PS2-Emulator) und Datensatz ein, sobald die BT-Datenbank steht (Abfrage
    alle 50 ms). Nach 2 s noch einmal, über das, was VSH wiederhergestellt hat.
  - Ein Pad, das schon verbunden ist (Flag `0x1000` in der Schlüsseltabelle),
    behält seinen Schlüssel.
  - Danach wird `keyed[]` geleert. Es bedeutet wieder „in diesem Boot per
    Kabel gekoppelt“ (`ds5p_need_key`), wie `nex_need_key` im Emulator. Das
    erste Einstecken nach einem Neustart koppelt also neu und heilt einen
    veralteten Schlüssel.
  - Das Plugin (`key_sync`) übernimmt den Schlüssel eines verbundenen Pads
    aus der Kernel-Tabelle in `ds5_keys.bin` und `ds5pads.bin`, falls der
    Kernel doch einmal selbst neu koppelt.
- Kernel-Schlüsseltabelle: `*(TOC 0x34D3E8)`, 32 × `{addr, flags, key[16]}`,
  `0x8000` Schlüssel, `0x4000` Wecken, `0x1000` verbunden. Vorgeschichte und
  gescheiterte Versuche: `docs/PITFALLS.md` (3.1).

## Offen (geplant)

### Akku-Meldung „fast leer“ beim Verbinden (behoben)

Nach dem Verbinden ist der Akkustand im Slot 0, bis der erste lange Report
(USB `0x01`, BT `0x31`) das Statusbyte liefert. Fragt VSH oder der Emulator
vorher per ioctl 4, antworteten ds5k/nex mit Stufe 1 („fast leer“); daher nur
manchmal. Fix: bis zum ersten Statusbyte keine Antwort (`-1`, wie der Kernel
ohne ds5k), in `ds5k.c` und `nex.c` gleich.

### Controller geht beim Start/Beenden des PS2-Emulators aus

Der DualSense geht beim Wechsel schlagartig aus (beim Beenden sofort mit
„Beenden“, nicht erst beim XMB). Gemessen (Beobachtungs-Builds, 2026-12-23,
Haken an `FUN_8E924` HCI-Befehle, `FUN_860B0` L2CAP-Signale, `FUN_1123B8`
Beenden; geprüft im entschlüsselten Build):
- Der Emulator sendet beim Start kein HCI Reset, beim Beenden weder HCI
  Disconnect (0x406) noch L2CAP Disconnect (Code 6/7), solange protokolliert
  werden kann.
- Die Protokollierung endet direkt nach dem Eintritt in `FUN_1123B8`; eine
  Marke vor dem Schließen des Speichers (`bl FUN_1373E0` bei `0x11244C`) kommt
  nicht mehr an. Der Rest des Abbaus ist nicht beobachtbar.
- LV2 sendet Disconnect nur mit Grund 0x13 (normale Trennwege), kein 0x15 und
  kein HCI Reset über `FUN_10D0DC`.
Offen: wer das Trennsignal auslöst (vermutlich das Freigeben des BT-Chips beim
LPAR-Wechsel) und ob der DualSense nach einem stillen Abriss selbst neu
verbinden würde. Ohne das ist keine nahtlose Übergabe baubar.

### „Steckplätze zuordnen“ im PS-Menü des PS2-Emulators

> Seit 2026-12-24 eigenes Projekt PS3-PS2NetEMU-MCSlots (`E:\PS3-PS2NetEMU-MCSlots`),
> ohne Funktionsänderung herausgelöst; Patch M und `ds5vmc.bin` sind hier entfernt.
> Der Abschnitt bleibt als Befund-Archiv.

Die Texte sind im Emulator vorhanden (String-ID 20 „Assign Slots“, 22–26,
60; Tabelle bei Dateioffset `0x722106`, 61 Einträge × 12 Sprachen), der
Eintrag wird im Menü nicht angezeigt. Noch offen: wo die Menüliste gebaut wird
(Zeichenfunktionen `FUN_26E99C`, `FUN_270C24`) und warum der Eintrag fehlt;
Befund (2026-12-23): weder abgeschaltet noch versteckt. Kein Code des
Emulators verwendet die String-IDs 20, 22–26 oder 60 (weder als Konstante an
den Text-Getter `FUN_27E538` noch über die Item-Tabelle `0x94F914` oder die
Tabellen ab `0x31EC30+0x1E8`); es gibt also weder Menüeintrag noch Auswahl-
dialog. Die Texte sind Reste der gemeinsamen Texttabelle (PS1-Emulator). Cobras
Zusatzcode liegt bei `0x3800..0x47D0` und betrifft das nicht. Umsetzung wäre
eine neue Funktion: Menüeintrag + Dialog im Menü-Framework des Emulators,
VMC-Dateien auflisten (`/savedata/vmc/`, `%s%s.VM2`), Karte zur Laufzeit
tauschen inkl. Karten-Wechsel-Signal an das emulierte PS2 (sonst Gefahr für
Spielstände), und Platz: in der nex-Cave sind nur noch 248 Bytes frei.

Analyse auf Branch `feature/ps2-assign-slots` (2026-12-23):
- Speicherkarten: zwei Slots à `0x840140` Bytes ab `*(TOC-0x7020)`: 8 MB
  Kartenbild im RAM, Pfad bei `+0x840000`, Flags `+0x84013C` (Bit 0 eingelegt,
  `0x10` geändert, `0x20` Schreiben läuft, `0x4` gesperrt, `0x80` nur lesen),
  Zeit des letzten Schreibens `+0x840130`. Name je Slot in
  `*(TOC-0x7008)+0x22E0+slot*0x100`.
- `FUN_12A528(slot, 0, pfad, 0)`: Karte laden. `FUN_12A3E8(slot, 0)`: auswerfen.
  `FUN_12ABC4(slot, name)`: auswerfen + `/savedata/vmc/<name>.VM2` laden,
  `name = 0` nur auswerfen; nie aufgerufen (toter Code, fertige Tauschfunktion).
- Zurückschreiben verzögert: `FUN_128CD0` schreibt eine geänderte Karte ganz
  zurück, frühestens 1 s (79 800 000 Ticks) nach dem letzten Schreiben.
  Auswerfen schreibt **nicht** zurück: vor jedem Tausch erst sichern, sonst
  Datenverlust.
- PS-Menü: Seiten-Vtable `0x948A40` (Zeichnen `FUN_270C24`); Einträge im
  Modell `*(state+0x50)`: Anzahl `+8`, Item-IDs ab `+0xC`, Item → Text über
  `0x94F914`; die letzten zwei sind Debug-Einträge (0x13 „Debug Information“,
  0x14 „Configuration“, nur mit Flag `+0xE6`).
- Menü-Modell = Objekt `0x30700D0` (Vtable `0x949CB8`), Liste gebaut in
  `FUN_27BD94`: 2 Spiel beenden, [4 Disc wechseln], 6 Controller-Einstellungen,
  [7 Weitere Einstellungen], 8 Handbuch, 10/13 Zurücksetzen, 14 System aus,
  16 Controller aus, 0x13, 0x14 (Debug). Platz bis `+0x5F` (21 Einträge), danach
  Tastenmasken `+0x60`.
- **Item-ID = Seiten-ID.** Kreuz im Hauptmenü (Seite 1, `FUN_278C1C`) ruft
  `FUN_275E28(state, items[cursor])`, das auf diese Seite wechselt. Seiten-
  Tabelle im Manager `0x306FA80+0x40+id*0x10` (Controller, Ansicht); 21 Seiten
  (0..20), `0x15` = keine. Controller-Vtable: `+0x10` öffnen, `+0x28` PS,
  `+0x30` Kreuz, `+0x38` Kreis, `+0x40/+0x48/+0x50/+0x58` hoch/runter/links/rechts
  (Dispatcher `FUN_2795B8`); Ansicht `+0x20` zeichnen. Alle 21 Seiten-IDs sind
  belegt: eine neue Seite braucht eine wiederverwendete ID oder einen Umbau des
  Wächters `0x15`.
- Seite 16 = „Controller ausschalten“ (öffnen `FUN_27816C`), relevant für das
  Ausschalten beim Beenden.
- Platz: in der nex-Cave sind 248 Bytes frei. Kandidat: Nullbereich am Ende
  des Textsegments `0x2900AC..0x2FF940` (~450 KB, Segment RWX laut ELF). Kein
  Code- oder TOC-Verweis darauf; gemessen (Beobachtungs-nex, 2026-12-23,
  16 volle Durchläufe während eines Spiels): blieb komplett Null.

Stufe 1 umgesetzt, getestet und in v3.1.8 veröffentlicht (2026-12-23):
nex-Abschnitt `.vtext` bei `0x290100` (`nexvmc.bin`, Patch M in
`netemu_patch.py`). Hooks: Seite-1-Vtable `+0x10` öffnen, `+0x30` Kreuz,
`+0x38` Kreis, Text-Aufruf `0x270CE4`. Eintrag „Steckplätze zuordnen“ vor
„Controller-Einstellungen“ (nur bei `.VM2`-Karten, nicht bei PS2 Classics mit
`.VME`), Liste Steckplatz 1/2 (mit Kartenname) → Karten + „Entfernen“ →
`FUN_12ABC4`. Kartennamen schreibt das Plugin nach `/dev_hdd0/tmp/ds5vmc.bin`
(der Emulator kann keine Ordner lesen). Optik: normale Menüliste.

Ziel laut Nutzer: Optik 1:1 wie der PS1-Emulator. Befund `ps1_netemu` 4.84
(gleiche Texttabelle, aber anderes Menü-Framework):
- Ordner-Scan-Thread `FUN_1261F8`: `/dev_hdd0/savedata/vmc`, Dateien (Typ 2),
  Name ohne führendes `_`, Endung `VM1`, bis 0x800 Karten, Datensätze à
  0x128 Bytes (`*(TOC-0x7148)`): Typ, Größe in KB (`FUN_143020`: 120 bzw.
  8000), Markierung Steckplatz (`+8`: 0/1, 2 = keiner; Vergleich mit den
  Pfaden `*(TOC-0x7254)`/`-0x7250`), Zeitstempel `+0x10`, Anzeigename `+0x18`
  (mit „...“ auf Breite gekürzt), Name `+0x99`, Icon-Farben `+0x11A..+0x121`.
  Sortiert nach Zeitstempel, neueste zuerst (Indexliste `*(TOC-0x7144)`).
- Kartenbibliothek `FUN_143020`/`FUN_1437BC`/`FUN_14354C`…: liest PS1- und
  PS2-Kartendateisysteme (freier Platz, Icon-Daten).
- Eigener Sprite-Renderer (`FUN_1367A8(x, y, w, h, Ebene, Sprite)`,
  `FUN_1368B0`, Texturatlas), Kartenliste mit 6 sichtbaren Zeilen und
  Scrollen (Zustand 7 in `FUN_134088`), Zeile: Icon (eingefärbt), Name,
  „x KB / 120 KB“ bzw. „---“ (`FUN_12B490`).
- Tausch `FUN_122AC8(slot, name)` (hängt `.VM1` an, `FUN_EC5D0`).
Nichts davon existiert im PS2-Emulator: Renderer, Atlas, Kartenbibliothek und
Scan müssten für Optik 1:1 neu gebaut werden.

Übernahme ins XMB (Tausch im Emulator → XMB-Zuordnung): versucht und auf
Wunsch des Nutzers verworfen (2026-12-23). Weg wie der PS1-Emulator
(`cellSysutilGameDataAssignVmc` → VSH → game_plugin `+0x188` → Worker
`0x21B28` in basic_plugins, setzt `Vmc:Vmc.port`/`Vmc.slot` in der Medien-DB).
game_plugin ist im XMB nicht geladen; Direktaufruf des Eintrags lief (Ergebnis
0, DB geändert, beim nächsten PS2-Start kamen die neuen Karten an), aber die
XMB-Anzeige zeigte den alten Stand. Details: `docs/PITFALLS.md` Abschnitt 7.
