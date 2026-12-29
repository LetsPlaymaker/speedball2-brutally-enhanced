# Speedball 2 – Brutally Enhanced – Fahrplan

Grundsatz: Das Projekt enthält **keine Spielinhalte**. Alles (Code, Grafik, Sound)
wird beim Bauen bzw. zur Laufzeit aus der vom Spieler mitgebrachten Amiga-ADF erzeugt.
Referenzfassung: `Speedball 2 - Brutal Deluxe (1990)(ImageWorks)[cr CLS - RZR]`
(CRC32 `57be444c`, Loader-Prüfsumme `0xfbef`).

## Architektur

```
ADF ──sb2extract──> Startabbild (512 KB, Kopierschutz statisch aufgelöst)
                         │
                         └─sb2recomp──> C++ (ein Funktionsblock je Basisblock + Tabelle)
                                              │
            src/m68k (Decoder + gemeinsame Semantik) ──┤
            src/runtime (Amiga-Hardware, Dispatcher) ──┼──> speedball2.exe (SDL3)
                                                       └──> sb2run.exe (headless Tests)
```

- **Gemeinsame Semantik:** Übersetzter Code und Interpreter rufen dieselben Funktionen
  in `src/m68k/ops.h` auf. Der Interpreter springt nur ein, wenn für eine Adresse kein
  gültiger Block existiert. Jeder Block prüft vor dem Start, ob im Speicher noch genau
  sein Originalcode steht; das deckt Overlays und selbstmodifizierenden Code ab.
- **Hardware:**
  - Blitter sofort und vollständig (Area-Modus inkl. Fill).
  - Copper und Bitplanes pro Rasterzeile.
  - Paula zyklusgenau mit Audio-Interrupts.
  - CIA-Timer und Tastatur.
  - Joystick an beiden Ports.
- **Disk:** Die Routine `loader` (0x15FE4) wird nativ ersetzt.
  - Lesen geschieht aus der ADF.
  - Schreiben (Liga, Pokal, Replays) geht auf eine separate Speicherdiskette
    im Benutzerverzeichnis.
  - ✅ Fehler behoben (2026-12-28): Speichern im Manager (SAV) endete immer mit
    DISK ERROR. `write_data` (0x15F68) liest vorher das Overlay-Verzeichnis
    (Sektor 622) und verweigert, wenn es die Spieldiskette („CA1990“) sieht; da
    unbeschriebene Sektoren auf die ADF zurückfallen, sah es immer die
    Spieldiskette. Jetzt liest genau dieser Aufruf (Rücksprung 0x15F78 hinter
    read_overlay_index) von der Speicherdiskette. Getestet: Liga speichern,
    neuer Start, LOAD GAME → Spielplan des gespeicherten Stands.
  - Enhanced: save_league/save_cup/load_league/load_cup werden an ihren
    Aufrufstellen erkannt (Zähler in Machine); Speichern legt einen
    Karriere-Schnappschuss an (`savedisk_league_career`/`_cup_career`), Laden
    spielt ihn zurück – Karrieredaten springen mit dem Spielstand der Diskette.
  - Testwerkzeuge: sb2run SB2_SAVEDISK=<basis> hält die Speicherdiskette über
    Läufe; SB2_AUTOEXIT setzt den Manager-Cursor jedes Bild auf EXIT (für
    Tastenfeld-Tests weglassen); Testtasten im Spiel bleiben 12 Takte gedrückt.
  - Prüflauf aller Original-Modi (2026-12-28, sb2run mit stderr): Knockout, Liga,
    Pokal, Training, 2 Spieler (bis Gym), Demo, Replay Goals – 0 Interpreter-
    Einsprünge, keine Hardware-Warnung außer dem Lese-Strobe auf COPJMP1 beim
    Copper-Start (jetzt ausdrücklich behandelt, Copper startet je Bild ab COP1LC).
  - 2 Spieler komplett: Gym beider Spieler, Match bis MATCH OVER (sb2run-Skript kennt
    jetzt Spieler-2-Eingaben: fire2, up2, pulse2 …), keine Warnung, 0 Interpreter.

## Meilensteine

1. **Extraktion** ✅ – ADF lesen, entpacken, Kopierschutz statisch auflösen.
2. **Recompiler** ✅ – 5.689 Blöcke / 18.617 Befehle. Bisher keine einzige
   Interpreter-Rückfallstelle in Intro, Menü, Match und Manager-Modus.
3. **Laufzeit** ✅ (erste Fassung)
   - Intro, Menü, Match und Manager-Bildschirm laufen.
   - Musik und Effekte über Paula.
4. **SDL3-Frontend** ✅
   - Fenster/Vollbild (F11), Letterbox-Skalierung.
   - Tastatur und bis zu zwei Gamepads, Ton, Speicherdiskette.
5. **Launcher** ✅ (in speedball2.exe eingebaut, Kommandozeile: sb2build)
   - ADF ziehen/wählen → prüfen → nach Datenordner kopieren → recompilieren →
     Spielmodul (sb2game.dll) mit gefundenem Compiler bauen: mitgeliefertes zig
     (toolchain/), Visual C++ (vswhere) oder zig/g++/clang++ im PATH.
   - Die EXE enthält keinen Spielcode; ohne Compiler läuft das Spiel im
     Interpreter (rund 15-fache Echtzeit, voll spielbar).
   - Paket: cmake --install build --prefix <ordner> (ohne Spieldaten).
6. **Genauigkeit**
   - ✅ 68000-Semantik und Taktzeiten gegen SingleStepTests 68000 geprüft
     (`sb2cputest`, `tools/cputest_conv.py`): 821.970 von 821.973 Tests
     bestehen inklusive exakter Zyklenzahl; die zwei ASL.b-Abweichungen sind
     defekte Testdatensätze. Address-Error-Fälle (178.090) werden übersprungen,
     der Kern modelliert sie nicht.
   - ✅ Blitter-Laufzeit: Zyklen pro Wort nach Kanälen (2, +1 mit B, +1 mit C+D),
     Bitplane-/Refresh-/Audio-/Sprite-Slots gehen vor; BBUSY und Blitter-Interrupt
     erst am Ende. Match bleibt bei 25 Spieltakten/s, rund ein Drittel der
     CPU-Zeit liegt in den Warteschleifen (SB2_PROFILE in sb2run).
   - ✅ Paula: Ausgabe pro Sample über die Periode gemittelt, A500-RC-Tiefpass
     (4,4 kHz) und LED-Filter (Butterworth 3,3 kHz, CIA-A PRA Bit 1); F9 schaltet.
   - Offen: CPU-Verlangsamung durch Blitter-Buszugriffe, Taktzählung je Befehl
     statt je Block, Abgleich gegen FS-UAE.
   - Spielgeschwindigkeit im Match Frame für Frame vergleichen.
7. **Lücken in der Hardware** (bisher nicht benötigt, protokolliert bei Nutzung)
   - Blitter-Line-Mode.
   - Hardware-Sprites (vom Spiel nicht benutzt; Warnung falls doch).
   - Hires.
   - Copper-Änderungen mitten in der Zeile.
8. **Komfort**
   - ✅ Save States (F5/F8, ohne Speicherdiskette), Einblendungen, settings.ini
     (Vollbild, Skalierung, Klangfilter).
   - ✅ Tastenbelegung in settings.ini.
   - ✅ Windows-10/11-Robustheit: Startfenster = größtes ganzzahliges Vielfaches,
     das in die Arbeitsfläche passt; Pause bei minimiertem Fenster; MSVC-Bauskript
     mit `chcp 65001` (Umlaut-Pfade); `SB2_BUILD_JOBS` begrenzt parallele Compiles.
   - ✅ Umlaut-/Leerzeichenpfade (z. B. C:\Users\Jürgen): Argumente als UTF-8 über
     CommandLineToArgvW (src/core/utf8_args.h), Dateien nur über fs::path öffnen
     (ADF, Speicherdiskette, Spielstände waren vorher bei Umlautpfaden still
     gescheitert). Getestet: Paket in „Prüf Paket ü“, Daten in „Spieldaten
     Jürgen“, Bau mit zig und MSVC, Spielstart, Spielstand schreiben.
     `SB2_ARGS_DUMP=<datei>` protokolliert die empfangenen Argumente.
   - ✅ Bildtakt: VSync an, Emulation auf 49,92-Hz-Uhr (Akkumulator, max. 3 Bilder
     pro Durchlauf, kein Nachholen nach Hängern); bei 49,4–50,6 Hz Anzeige fest ein
     Bild pro Refresh, Audio per SDL_SetAudioStreamFrequencyRatio angeglichen;
     Vollbild wählt einen 50-Hz-Modus in Desktopauflösung, falls vorhanden.
     Gemessen (144-Hz-Monitor): 49,93 Bilder/s mit und ohne VSync. 50-Hz-Pfad
     ungetestet (Testrechner ohne Umschaltung, Tests laufen unsichtbar).
     Erweitert auf Vielfache (50/100/150/200 Hz, höchster gewinnt, n Refreshes pro
     Bild); Modusliste im Log. Testmonitor bietet 144/120/99,95/84,98/59,95 Hz →
     Vollbild wählt 99,95 Hz (2 Refreshes pro Bild, Spiel +0,1 % schneller).
   - ✅ Spielerentwicklung (Enhanced, player_development=1): Alter je Spieler
     (career_squad.txt, Start 20–29 aus dem Namen), am Saisonende Zehnerschritte
     nach Alter (≤20: 60 % +10, 21–23: 40 %, 24–27: 10 %; 28–29: 10 % −10,
     30–32: 30 %, 33–34: 55 %), mit 35 Karriereende → Nachwuchs „NAME II“ (17–18,
     70 % auf Zehner abgerundet, min. 80). Zehnerschritte, weil das Original in
     Zehnern rechnet: substitute_player (0xbacc) schreibt nach Verletzungen die
     Spielwerte zurück und rundet sie ab (round_player_stats 0xbb5a). Wertblöcke
     gehören zum Kaderplatz, copy_player verschiebt Name + Werte. Neue Karriere
     (alle 100, 0 Spiele) setzt die Altersliste zurück. Verifiziert: 20 Saisons
     simuliert (sb2career --develop), echte Saison mit SB2_SQUADWATCH – Werte
     überstehen Rotationen, nur Verletzte verlieren wie im Original.
   - ✅ Budget (Enhanced, budget=1): Gehälter nach jedem gewerteten Ligaspiel =
     Kaderwert/25 (player_value wie get_player_value 0xb2c6, Preise aus
     upgrades_table 0x3b4e), Prämie am Saisonende nach Platz (Div 1 1200−120·(P−1),
     Div 2 600−60·(P−1)), Kasse 0..60000. Geld wird im Original nur bei 0xc60a
     gutgeschrieben, Gym/Markt ziehen direkt ab – keine Schattenkopie. Verifiziert
     mit SB2_BUDGET + Pokes: Abzüge und Prämie bleiben erhalten.
   - ✅ Karrierepokal (Enhanced, career_cup=1): apply_career_cup legt eine
     384-Byte-68000-Routine in die ungenutzte Chip-RAM-Lücke 0x5ec00 (zwischen
     geladenen Daten und screen_status_bar 0x5ee8a; in 18 Abbildern aller Phasen
     stets 0) und ersetzt die 3 NOPs des Endlos-Patches (0x9428) durch jsr. Routine:
     match_kind=2, cup_teams ← division_1+2, shuffle_league je Hälfte, BD an Index 0,
     clear_match_stats, dann die relozierte Rundenschleife von game_cup
     (0x9cb6..0x9dae, bsr→jsr; ohne cmpi/bls/lsl cash_p1 = keine Geldverdopplung),
     win_cup, match_kind=1, Quit → jmp 0x9464. Erzeugt von tools/gen/cupgen.py (Ausgabe in
     src/career/career_cup_code.inc). clear_match_stats vor dem Pokal löst den
     SeasonWatcher aus (Liga archiviert, Entwicklung/Prämie vor dem Pokal).
     Verifiziert: Ausscheiden in Runde 1 → Saison 2 läuft; mit SB2_FORCE_WIN
     (Testschalter) Aufstieg + Pokalrunden 1–3 durchlaufen.
   - ✅ Spielerhistorie pro Saison (career_seasons.txt, season_rows = Karrieresummen
     minus frühere Saisons; history_page mit Saisonrekorden und letzten 5 Saisons je
     Kaderspieler). Verifiziert über 2 Saisons headless (Summen stimmen).
   - ✅ Verträge (Enhanced, contracts=1, nur mit budget): Restlaufzeit je Spieler in
     career_squad.txt (4. Feld; Start 2–4 aus dem Namen, Neuzugang/Nachwuchs 3), am
     Saisonende −1; bei 0 Verlängerung um 3 gegen Handgeld 100 + Wert/4, sonst
     Abgang → Nachwuchs (youth_takes_over, wie Karriereende). Simuliert mit
     sb2career --develop N <kasse> <einnahme>.
   - ✅ Karriereablauf zentral in src/career/career_flow.cpp (on_season_end: Archiv →
     Historie → Entwicklung → Prämie → Verträge → Ligaentwicklung; on_match: Statistik +
     Gehälter; load/save_career für alle career_*.txt). Spiel und sb2run nutzen
     denselben Code; sb2run speichert mit SB2_CAREER_DIR. Integrationstest: 2 Saisons
     mit Pokal, allen Optionen, Dateien geschrieben.
   - ✅ Gamepad-Belegung (pad_fire/pad_pause/pad_escape/pad_info; Start → Amiga P, im
     Spiel pausiert jede Taste, Esc beendet dann; Y = Karriere-Info in Enhanced) und
     Scanlines (F7, crt=0/1/2, in Ausgabepixeln, ab 2 Pixeln pro Amiga-Zeile).
   - ✅ Enhanced-Spielstände: F5 kopiert die career_*.txt nach <mode>/state1_career,
     F8 stellt sie wieder her (fehlende Dateien werden entfernt) und setzt Season-/
     MatchWatcher zurück – kein doppeltes Archiv/Altern nach Zurückladen. Getestet
     im Spiel (Datei nach F5 geändert, F8 stellt den alten Inhalt her).
   - ✅ Launcher-Optionsseite für Enhanced (S / Gamepad Y): sechs Schalter mit
     Erklärung, abhängige Optionen ausgegraut ("braucht: …"), beim Verlassen in
     settings.ini gespeichert. Test-Hook SB2_LAUNCHER_KEYS="<tick>:<Taste>,…".
     Fenster-/DPI-Zeile im Log ("window WxH, pixels, display scale").
   - ✅ Markt-Erneuerung (Enhanced, market_renewal=1, mit Endlos-Liga): Der Kauf
     (keypad_transfer_fn_buy 0xb326) setzt change_time des Marktplatzes auf -1 (nie
     wieder angeboten) und überschreibt Name/Werte des ersetzten Kaderspielers; der
     Markt wird nur in league_new_game/init_cup neu gemischt, nie im Saisonwechsel.
     renew_market: Namenstabelle str_jams 0x5dca hat genau 30 Namen (18 Markt + 12 BD),
     jeder Kauf macht genau einen frei → freier Name auf den gekauften Platz, Werte
     ±10/20 (140–250), change_time = Runden + 1..8, is_buyable 0. Speicherformat der
     Diskette unverändert (Namen als Versatz zu str_jams). Test: sb2career <ram>
     --renew-market <saison> auf simuliertem Kauf.
   - ✅ Saisonbilanz (Enhanced, season_summary=1): on_season_end liefert res.summary
     (Archivzeile, Geld, Kader, Verträge, Markt, Ligawachstum); das Spiel öffnet sie
     als erste Seite der Karriere-Info (bei mehr als 34 Zeilen über mehrere Seiten).
     Im Spiel getestet: Spielstand kurz vor Saisonende aus sb2run (SB2_SAVE_AT), mit
     F8 geladen, Feuer gedrückt → Saison archiviert, Bilanzseite 1/11 offen.
   - ✅ Markt-Seite mit Wert und Angebotsstatus (change_time gegen
     num_management_rounds 0x3886: jetzt / nächste Runde / in N Runden / verkauft).
   - ✅ Taktmessung im Protokoll zählt geplante Bilder statt m.frame (nach F8 war der
     Wert unsinnig).
   - sb2run: SB2_SAVE_AT=<bild>:<datei> (Spielstand fürs Spiel), SB2_UNBUFFERED=1,
     SB2_REVIEW=1 (Bilanz ausgeben), SB2_NO_MARKET=1.
   - Langläufe 2026-12-28: normal 1,6 Mio. Bilder (3 Saisons, Div 2, Verträge,
     Entwicklung, Kasse steigt) ohne Fehler; der erste Siegerlauf brach ab, als die
     Platte D: voll lief (Ausgabe-Pipe), Wiederholung läuft.
   - ✅ Befund Langlauf (SB2_SQUADWATCH/SB2_SPRITEWATCH): Entwicklungswerte gingen bei
     vielen Spielern verloren. Ursache im Original: Im Spiel sinken die Spielerwerte
     (Sprite +0x48..0x4f, bei Anpfiff aus dem Wertblock geladen) durch Treffer Richtung
     100, Werte unter 100 hebt die Spiellogik auf 100; bei Verletzung schreibt
     substitute_player diese Werte zurück und rundet auf Zehner (Verletzungsstrafe,
     trifft im Original auch Gym-Käufe). Spieler, die nie verletzt werden, behalten
     ihre Werte. Folge: Entwicklung jetzt 100..250 (kMinStat 100, Nachwuchs ≥ 100),
     unter 100 hätte keine Wirkung und würde durch Verletzung „geheilt“.
   - Siegerlauf (SB2_FORCE_WIN, Testschalter): Saison 3 blieb im durchgehenden Lauf
     nach der Hinrunde stehen (Ergebnis-/Spielplananzeige, wait_fire_pressed aus
     display_next_fixture). Ab Spielstand kurz davor (SB2_LOAD_STATE, neu) mit
     gleicher Feuer-Phase, mit/ohne 50:0 und allen Karriere-Optionen nicht
     reproduzierbar – das Spiel zählt weiter Spiele. Einstufung: wahrscheinlich
     Testartefakt (Autopilot + 50:0-Poke); beobachten, falls es im echten Spiel auftritt.
   - sb2run: SB2_LOAD_STATE=<datei> startet von einem Spielstand, SB2_SPRITEWATCH=1
     protokolliert die Spielwerte der 9 Feldspieler.
   - Linux-Cross-Compile (zig, x86_64-linux-gnu) aller Quellen inkl. career, Frontend:
     fehlerfrei und ohne Warnung (-Wall -Wextra), wiederholt nach Taktik/F1/Maus/Diskettenkorrektur; sb2run und sb2career linken.
   - Linux-Build: alle Quellen übersetzen per zig-Cross-Compile für
     x86_64-linux-gnu, sb2run/sb2build linken; auf echtem Linux noch ungetestet.
9. **Phase A2 (Karriere)** – Hooks in den übersetzten Code, erweiterte Datenstrukturen.
   - ✅ Zwei Fassungen im Launcher: Classic (keinerlei Eingriff in Mechanik/Modi;
     Tab geht an den Amiga, keine Wächter/Dateien) und Enhanced (alle A2-Funktionen,
     eigene Speicherdiskette/Spielstände unter <data>/enhanced). Alles Neue aus A2
     gehört ausschließlich nach Enhanced.
   - ✅ Datenkarte (src/career): 16 Teams à 0x40 Byte ab 0x7b50 (Name, Kurzname,
     Sp/S/U/N, Tore, Punkte, Platz, Stärke je Mannschaftsteil), 18 Transferspieler
     à 0x12 Byte ab 0x5c32, Kader-Zeigertabellen 0x5a64/0x5b3c (12 Spieler, Werte
     AGR ATT DEF SPD THR POW STA INT ab Byte 3), Credits 0x1e2/0x1e4.
     Spielschrift: '[' '\' ']' … = Ziffern 0 1 2 ….
   - ✅ `sb2career <memory.bin|state.sav>` gibt Tabelle, Kader, Markt aus;
     `SB2_RAM_OUT=<datei>` in sb2run schreibt den RAM am Ende.
   - ✅ Tab im Spiel: Karriere-Info (Tabelle, Kader, Markt mit exakten Werten),
     Spiel pausiert, liest nur.
   - ✅ Ligafelder live bestätigt (Skript: 1 Player → League → New Game):
     Ligapunkte = 10 Sieg / 5 Unentschieden + Matchscore/10 (Tabelle FOR/AGN ebenfalls /10, update_match_stats 0xcae4); Platzfeld global
     (Div 1 = 1–8, Div 2 = 9–16), wird erst nach dem Spieltag sortiert;
     Mannschaftswerte = Mittel der 8 Bytes (wie Fixture-Bildschirm).
   - ✅ Saisonablauf (game_league 0x9330): 2 Halbserien à 7 Spieltage
     (round_num 0x3882, initial_playing_direction 0x179 = Halbserie), danach
     nur bei Brutal Deluxe in Div 2: Relegation (7. Div 1 gegen 2. Div 2) und
     Auf-/Abstieg 8./9. Original endet sonst (Div 1 nach einer Saison, Div 2
     ohne Aufstieg).
   - ✅ Endlos-Liga (settings.ini `endless_league=1`, Standard aus): 38-Byte-Patch
     an 0x9408 ruft immer Relegation, Auf-/Abstieg, bei Titel `win_league`, dann
     „NEW SEASON“ – nur Originalroutinen. Gepatchter Block läuft im Interpreter.
     Getestet: neue Saison startet, Aufsteiger/Absteiger korrekt getauscht.
   - ✅ Saisonarchiv: Wächter merkt sich die Tabelle nach jedem vollständigen
     Spieltag, beim Saisonwechsel Zeile in `career_history.txt`; Seite in Tab.
   - Testhilfen sb2run: `SB2_CAREER=1`, `SB2_AUTOEXIT=1` (Tastenfeld-Cursor
     immer auf EXIT), `pulse@a-b` (Feuer alle 4 s), `SB2_POKE=f:addr:wert`,
     `SB2_SHOT_EVERY/FROM`, `SB2_SEASON_MIN`.
   - ✅ Spielerstatistik: Matchwerte je Sprite (0x6bda/0x6bfe, +0x5c -> Werteblock;
     +0x3e Ballbesitz, +0x3f Tore, +0x40 Tackles, +0x41 Paraden beim Torwart,
     +0x42 Wechsel; Schüsse = Tore + gegnerische Paraden), gegen den
     STATISTICS-Bildschirm geprüft; nach jedem BD-Spiel in career_players.txt
     summiert (Tab-Seite). Spielstand-Laden kann ein Spiel doppelt zählen.
   - ✅ Ligaentwicklung (`season_evolution=1`, nur mit Endlos-Liga): Teamgruppen
     0x18–0x37 sind je 8 Attributwerte, die populate_opposition_player_stats
     (0xa49e) vor dem Match auf die 3 Spieler der Gruppe kopiert. Pro neuer
     Saison +0..6 je Wert (+1 in Div 2), max. 250, full_team folgt; seed =
     Saisonnummer (deterministisch). Brutal Deluxe bleibt unverändert (Gym).
   - ✅ Taktik (F2, Enhanced): Feldspieler-Sprites tragen KI-Zonen (+0x36 x_min,
     +0x38 x_max, +0x3a y_min, +0x3c y_max); das Original nutzt drei feste Bänder
     (Abwehr 0x300–0x450, Mittelfeld 0x180–0x300, Angriff 0x30–0x180, gespiegelt
     0x480−y für das nach unten spielende Team) und tauscht sie bei change_ends
     (0x13876) zwischen den Teams. apply_tactic setzt jedes Bild beide Teams auf
     Original-Bänder und Brutal Deluxe (nur 1 Spieler, misc_flags Bit 1) auf die
     Taktik. Messung sb2run SB2_TACTIC (3 Spiele, Abstand zur eigenen Torlinie
     Abwehr/Mitte/Angriff): Original 125/393/632, Offensiv 193/455/631,
     Defensiv 123/341/553.
   - ✅ Alter/Entwicklung, Gehälter/Budget/Verträge und Pokal für die Karriere umgesetzt (siehe oben);
     zurückgestellt: Tagesform.

## Fassungen
- CLS-RZR (+ [a], [a2]): Speicherabbild identisch → Referenz.
- DC, [cr]: weichen nur im Kopierschutz-Bereich und in einem Audio-Sample ab.
- CSL-Familie: zusätzlich `jsr 0x7f800` in `init_screen_status_bar` (0xcc74) und geänderte
  Intro-Credits. Wird normalisiert (siehe unten).
- Alle 12 bekannten Abbilder werden in build_game_data auf das Referenzabbild
  (Prüfsumme fbef, CRC 2dd3731c) normalisiert: CSL-Cracker-Sprung nach $7f800
  bei 0xcc74 (Code fehlt im Abbild -> Absturz nach dem Intro), Cracker-Code bei
  0x7fd6, Intro-Schriftzug 0x49bd0, Daten 0x3f09a/0x174fe, verschlüsselter
  Schutzcode 0x1549c. Ergebnis bit-identisch, gleiches Spielmodul für alle.

## Lokale Ordner (nicht versioniert)
- `gamedata/` – entpackte Disks, Startabbilder, erzeugter Code (`gamedata/gen`), Testläufe.
- `reference/speedball2-re-amiga` – RE-Projekt von Simon Frankau (ohne Lizenz, nur zum Nachschlagen).
- `third_party/SDL3-*` – SDL3-Entwicklerpaket (zlib-Lizenz).

## v1.0 (2026-12-29): Classic + Enhanced, Karriere zurückgestellt

v1.0 erscheint ohne die Karriere, bis deren Design fertig ist. Der Code bleibt;
die CMake-Option `SB2_ENHANCED` (Standard OFF) schaltet nur die Karriere
(Karriere-Bildschirm, Tab-Info, Taktik, Endlos-Liga, Budget). Der Enhanced-Modus
selbst (eigene Spielstände in `data\enhanced`, spielverändernde Optionen wie die
Schwierigkeit) ist immer da. v1.0 = Classic und Enhanced plus Extras, alles
portabel in `data\`.

## Kamera weiter raus (v1.0, beide Modi)

`src/runtime/wideview.*`: Nach jedem gezeichneten Match-Bild (Einsprung in
`draw_game` 0x11e0c, per Runtime-Watch) wird der Maschinenzustand gesichert
(CPU, Chip-RAM, Custom-Register), die Kamera (`x_origin` 0x18e / `y_origin`
0x190) auf 2x2 Nachbar-Ausschnitte gestellt, jeweils `redraw_pitch` (alle
Blöcke dirty) und `draw_game` aufgerufen (`Runtime::call`), `screen_back` über
`screen_line_table` ausgelesen und zusammengesetzt; der Monitor (Tor, Verletzung,
Texte) per `add_monitor_overlay` in den Ausschnitt oben links. Danach wird der
Zustand komplett zurückgesetzt: RAM am Ende identisch mit/ohne (geprüft, 6000
Bilder). Farbnummern statt RGB, damit Überblendungen ohne Neuzeichnen stimmen.
Match-Bildschirm = Copperliste mit Statusleiste (0x16d38/0x16fd0/0x17268), so
bleibt die Ansicht auch in der Pause; bei `replay_frame` (0x12302) Original-
Ausschnitt. Kosten ~2 ms je Bild (25/s).

## Classic-Extras 2 (2026-12-29)

Alles nur Drumherum, die Spielmechanik bleibt unverändert:
- Zurückspulen (Rücktaste / linke Schultertaste halten): alle 10 Bilder ein
  `save_state` in einen Ring (`rewind=20` s, ~40 MB); beim Halten 2 Punkte je
  1/10 s zurück, jeder Punkt wird durch ein stummes Bild sichtbar gemacht;
  Loslassen lädt den gezeigten Punkt exakt und verwirft alles danach.
- 16:9-Kamera: `camera` 3–5 = 0–2 in 16:9. Bildhöhe 200·Zoom, Breite 16/9 davon
  (356 / 534 / 640, bei 2× dann 360 hoch), Statusleiste im Zoom zentriert,
  logische Größe 356×200 solange das 16:9-Bild steht.
- Spielbericht `src/career/match_report.*` (nur lesend): Uhr 0x176/Halbzeit
  0x178 – der Abpfiff setzt Halbzeit 2 und die Uhr zurück auf 90, dann wird der
  Match-Bildschirm verlassen; Punkte 0x52a0/2, Bonus 0x52a4/6, gegn. Hälfte
  0x52ac/e, Ballführer 0x1ba, Verletzter 0x1be, Teams 0x1c2/0x1c6. Sprite-Zähler
  (+0x3f Tore, +0x40 Tacklings, +0x41 Paraden) werden beim Auswechseln genullt,
  der Werteblock bleibt am Sprite – Spieler = Block + Name des Kader-Eintrags,
  gezählt in Deltas (das Original verliert dabei die Werte des Ausgewechselten).
  `sb2run SB2_REPORT=1` druckt den Bericht.
- Tor-Clips `src/frontend/highlights.*`: 8 s Ring (25 Bilder/s, 12-Bit-Farben),
  eigener GIF-Encoder (LZW, eine 256er-Palette je Clip), Schreiben im
  Hintergrund-Thread nach `data/highlights`.

## Rückmeldung testen.txt (2026-12-29)

- Tor-Wiederholung (`replay=1`): Das Original zeigt nach jedem Tor seine eigene
  Action-Replay (`run_replay`, aus `handle_score_goal`; zeichnet nur jedes 2.–4.
  Bild, Watch-Bit 2). Beginnt sie, wird der Zustand gesichert, ab einem
  `save_state` (alle 10 Bilder, 5 s) mit den aufgezeichneten Eingaben bis zum
  Bild davor neu emuliert – 1,5×-Kamera, normales Tempo – und der Zustand wieder
  geladen; die Replay des Spiels läuft danach mit 1/3 der Bilder (Zeitlupe,
  stumm, Original-Kamera). Eine RAM-Prüfsumme (64 KB) je Bild bestätigt, dass die
  Wiederholung dem Original exakt folgt (Log: „in step“). Schütze: Ballhöhe vor
  der Replay (< 0x20 = Team 1, wie `handle_score_goal`). Fallback ohne
  Spiel-Replay: eigene beiden Durchgänge. Clips nur noch auf Knopfdruck
  (`auto_clips=0`, `pad_clip` = RB).
- Spielbericht im Look des Spiels (`src/frontend/report_screen.*`): 320×200,
  Schriften des Spiels aus dem Speicher (Block 0x44364–0x47b7c: orange 0x44364,
  Menü 16×16 0x44b5c, grün 0x4703c, weiß 0x475dc; je 5 Bitplanes, A–Z 0–9),
  Paletten 0x16994 (Menü) / 0x132 (Manager). Im Match ist der Block
  überschrieben – er wird einmal in einem Menü kopiert; ohne ihn das alte
  Text-Overlay.
- Trainingsraum, Taste T: `keypad_fn_gym_team` (0xaec6) überspringt mit
  `cmpi.w #2,selected_buy_mode_idx; beq` (0xaecc) das Umkopieren und den
  Bildtausch – im Team-Modus friert das Bild ein, der Cursor verschwindet.
  Fehler im Original; der Frontend-Fix ersetzt die 4 Bytes durch zwei NOP
  (nur Anzeige).
- Gerätewahl: letzte Eingabe (Pad-Knopf/Achse vs. Taste/Maus) bestimmt die
  Hinweise in Launcher, Bericht, OSD und Replay (Xbox- bzw. PlayStation-Namen).
- Grafik `smooth=2` „scharf“: ganzzahlig hart vergrößert bis ≥ Ausgabegröße,
  dann weich verkleinert – gleich große Pixel bei krummen Faktoren.
- Tempo-Messung in 10-s-Fenstern, Minimiert/Pause zählt nicht mit.
- Teamfarben (`team_colors`, Launcher F, Umschalt+F4): Die Spieler-Sprites sind
  4-Bit; für Spieler 1 ersetzt die Blitter-Routine Bitplane 1 durch
  `team_sprite_mask` – die Teams unterscheiden sich nur in den Paletteneinträgen
  13 ($27C blau) und 15 ($C53 rot), auch in der Statusleiste. Nach jedem Bild
  werden im Match diese beiden RGB-Werte in Framebuffer und `line_palette`
  ersetzt (auch für die weite Kamera); Spielspeicher unberührt.
- Runde 3 (testen.txt): Teamfarben flexibel (`team_own`, Gegner je Team aus
  Adresse 0x1c6 gehasht, ähnliche Farben ausgeschlossen, Spieler 2 menschlich =
  misc_flags 0x172 Bit 1 aus → `team_p2`). Weite Kamera: der Monitor (96×64,
  5 Planes, Stride 0x300; Bild/Verletzung/Text) wird nicht mehr ins Weitbild
  gezeichnet, sondern in Originalgröße an x 16, y 8 darüber. Replay-Schütze:
  `change_ends` tauscht ->score_team_up/down (0x196/0x19a) – vorher in der
  2. Halbzeit falsches Team (eigenes Tor ohne 1,5×-Durchgang). Trainingsraum: T
  im Team-Modus und G/I im eigenen Modus sind im Original gewollt (nichts bzw.
  nächste Reihe/nächster Spieler) – nur die Menü-Hilfe erklärt es jetzt.
- Rüstung einfärben (`armor_parts`, Launcher R, Strg+F4; src/frontend/armor.*):
  Die 130 Spieler-Frames (32×32, 4 Planes, Zeiger in sprite_player_* +0) nutzen
  eine Palette: Platten 2/3/8/10, Anzug 9/11/12/14, Handschuhe 6/7, Umriss und
  Schatten 1/4, Helmstreifen 13/15. Helm = Platten-/Anzugpixel im Radius 6,5 um
  den Schwerpunkt des Streifens. Runtime hat dafür einen Code-Hook (`hook_pc`/
  `on_hook`, auch in `call()`): an sprite_fn_32x32_masked (0x12662) werden für
  die 18 Spielerobjekte Frame (D0), Position (D1 ab 16er-gerundetem x-Origin,
  D2 ab y-Origin) und Team (+0x22 Bit 3) mitgeschrieben. Ein Durchgang endet,
  wenn ein Spieler erneut gezeichnet wird; die letzten 4 Durchgänge bleiben,
  gemalt wird der, dessen Pixel das Bild am besten zeigt (Buffer-Tausch). Nur
  Pixel, die noch die Sprite-Farbe zeigen, werden umgefärbt (vorne zuerst,
  Verdecktes bleibt). Färbung: Helligkeit bleibt, Farbton/Sättigung vom Team.
  Weite Kamera zeichnet separat mit (`recording_wide`).
- Runde 4 (testen.txt): Launcher neu – Hintergrund = Siegerbild (Overlay 12 der
  Diskette, IFF ILBM, Verzeichnis Sektor 622 „CA1990“, Eintrag 0x10+4n =
  Startsektor/Anzahl; im Launcher selbst dekodiert), Kachel CLASSIC (START) und
  ENHANCED (ERWEITERT → Einstellungsseite, links/rechts vor/zurück, Vorschau der
  Rüstung: Overlay 18 = sprites_game_misc ab 0x3a2d6 in das Startabbild kopiert,
  Palette palette_game 0xf2). Replay: Standard alle Tore (`settings_rev=2`
  hebt alte `replay=1` an), Zeitlupe 1/2, kein Banner oben; bei 16:9-Kameras
  bleibt die logische Breite 356 auch in der Nahaufnahme (Bild mittig), so
  wächst der Monitor nicht. Rüstung im Action-Replay: replay_frame zeichnet alle
  Spieler über 0x631e/0x6720 (Rücksprung 0x123c8; 0x123b6 = 5-Bit-Launcher etc.,
  ignoriert) → Durchgang pro Frame, und alle Durchgänge mit gleichem Puffer und
  Ursprung werden gemalt.
- Runde 5 (testen.txt): Launcher-Hintergrund über die ganze Fensterbreite
  (logische Darstellung kurz aus), Flaggen/L1 auf allen Seiten, START von jeder
  Seite (Knopf, ENTER, Pad START; Leertaste ändert), Rüstung „Helm + Handschuhe“
  (9), 24 Teamfarben (Indizes nur angehängt, Reihenfolge nach Farbton über
  `step_team_color`), Ähnlichkeit per Lab-Abstand < 46 (+ Blau/Türkis).
  Stereo-Breite (`stereo`, Standard 50 %) im Paula-Mixer nach den Filtern –
  Ton nur, Spiel unverändert. Schwierigkeitsgrad: keiner im Spiel; die KI-Tabellen
  (reaction_time_table 0x1fa, position_lookahead 0x20a, sustain 0x22a) hängen am
  Spielerwert +0x4f – eine Stufe wäre Spieländerung, also nur Enhanced.
- Enhanced als eigener Modus in v1.0: `SB2_ENHANCED` schaltet nur noch die
  Karriere (`kCareerAvailable`/`g_career`); `g_enhanced` = Enhanced-Modus mit
  eigenen Spielständen (data\enhanced) und spielverändernden Optionen. Launcher:
  ENHANCED-Kachel mit START + ERWEITERT, Pad-Fokus 0/1/2 (Classic START,
  Enhanced START, ERWEITERT). Schwierigkeit (`difficulty` -2..2, 10 %-Schritte):
  Hook direkt nach populate_opposition_player_stats (0x9302 Liga/Pokal, 0xa178
  Knockout) skaliert die 8 Attribute (+3..+10) der 12 Datensätze in
  player_2_player_stats_table 0x597e; Teamdaten/Saves bleiben unverändert.
  Runtime: bis zu 4 `hook_pc`, `on_hook(pc)`. Getestet: +20 % → 130→156, Match läuft.
