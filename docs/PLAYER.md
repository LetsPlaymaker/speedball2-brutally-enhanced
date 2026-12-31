# Speedball 2 – Brutally Enhanced  v1.0

> Fanprojekt. Nicht verbunden mit oder unterstützt von Rebellion, The Bitmap Brothers
> oder ImageWorks. Benötigt eine eigene Kopie des Spiels.

Amiga-ReComp von Speedball 2: Brutal Deluxe – das Original von 1990, nativ auf
Windows 10/11, mit ein paar modernen Extras drumherum.

Dieses Paket enthält **kein** Spiel. Es baut aus deinem eigenen Diskettenabbild
des Amiga-Originals (Speedball 2 – Brutal Deluxe, `.adf`) ein natives PC-Spiel.

## Start

1. `speedball2.exe` starten. Das Fenster öffnet sich bildschirmfüllend (als
   Fenster; F11 schaltet auf Vollbild). Sprache: Flagge oben rechts anklicken
   oder Taste L (Deutsch/Englisch, gilt auch für die Hilfen im Spiel).
2. Diskette: Du brauchst das Amiga-Original „Speedball 2 - Brutal Deluxe“
   (ImageWorks, 1990) als `.adf`-Datei. Am einfachsten legst du sie in den Ordner
   `disks` (oder neben `speedball2.exe`) – der Launcher erkennt sie selbst und
   zeigt den Knopf SPIEL DARAUS BAUEN. Alternativ die Datei auf das Fenster ziehen.
3. Der Launcher prüft die Diskette, übersetzt den 68000-Code nach C++ und
   kompiliert ihn mit dem mitgelieferten Compiler (zig, Ordner `toolchain`).
   Das dauert einmalig 1–3 Minuten; Internet ist nicht nötig.
4. Der Launcher zeigt zwei Kacheln (im Hintergrund das Jubelbild aus dem Spiel,
   gelesen von deiner Diskette): **CLASSIC** – START (oder ENTER / Gamepad
   START) startet das Original. **ENHANCED** – START startet das Spiel mit
   den spielverändernden Optionen (z. B. Schwierigkeit) und eigenen
   Spielständen/Ligen (Ordner `data\enhanced`), getrennt von Classic.
   **ERWEITERT** (Taste A, am Pad Steuerkreuz auf ERWEITERT und A) öffnet die
   Einstellungen; Bild-, Ton- und Komfort-Extras gelten für beide Modi. Dort wählst du mit
   hoch/runter die Zeile und änderst mit links/rechts (oder den Pfeilen) vor und
   zurück; rechts zeigt eine Vorschau zwei Spieler in deiner Teamfarbe mit den
   gewählten Rüstungsteilen. START (ENTER, Pad START) spielt von jeder Seite
   aus, die Sprache (L / L1) ist überall oben rechts. Die Einstellungen:
   - **Intro überspringen** (Taste I): das Spiel startet direkt im Hauptmenü.
   - **Grafik** (Taste G, im Spiel F4): Original-Pixel; **scharf** – jedes
     Amiga-Pixel exakt gleich groß, nur die Kanten zwischen zwei Pixeln weich
     (bei krummen Vergrößerungen wie 6,9× sonst ungleich dicke Zeilen); oder
     **geglättet** – runde Pixelkanten (zweimal Scale2x, dann weich skaliert).
   - **Teamfarben** (Taste F, im Spiel Umschalt+F4): wähle die Farbe deines
     Teams aus 24 Farben (u. a. Blau, Marineblau, Himmelblau, Petrol, Türkis,
     Mint, Grün, Dunkelgrün, Limette, Oliv, Gelb, Gold, Beige, Orange, Braun,
     Rot, Bordeaux, Pink, Magenta, Lila, Flieder, Weiß, Silber, Schwarz). Jeder Computer-Gegner bekommt eine eigene Farbe – nie deine
     und keine zu ähnliche; ein menschlicher Spieler 2 nimmt `team_p2`, ein
     fester Gegner `team_opp` in `settings.ini`. Nur das Bild ändert sich (Helme,
     Markierungen, Energiebalken); das Spiel bleibt das Original.
     **Rüstung einfärben** (Taste R, im Spiel Strg+F4): welche Teile die
     Teamfarbe tragen – nur Helmstreifen (Original), Helm, Helm + Handschuhe,
     Helm + Platten
     (Schultern, Ellbogen, Knie; Standard), nur Platten, ganze Rüstung, Rüstung +
     Handschuhe. Die Schattierung des Metalls bleibt erhalten. Eigene
     Kombinationen über `armor_parts` (Summe aus 1 Helm, 2 Platten, 4 Anzug,
     8 Handschuhe).
   - **Stereo**: Der Amiga spielt seine Tonkanäle hart links/rechts – mit
     Kopfhörer sind manche Geräusche (z. B. das Klicken) nur auf einem Ohr.
     Standard 50 % Breite; Original (100 %), 75, 25 % oder Mono wählbar
     (`stereo=` in `settings.ini`).
   - **Schwierigkeit** (nur ENHANCED): die Werte der Computer-Spieler (Tempo,
     Kraft, Reaktion …) sehr leicht −20 %, leichter −10 %, Original, schwerer
     +10 %, sehr schwer +20 % (`difficulty=` −2..2). Gilt ab dem nächsten
     Spiel; die Teamdaten im Spielstand bleiben unverändert. CLASSIC spielt
     immer das Original.
   - **Kamera** (Taste K, im Spiel F12): Original-Ausschnitt, weiter raus
     (1,5×) oder ganz weit raus (2× – die ganze Spielfeldbreite), jeweils auch
     in **16:9** (füllt Breitbild-Monitore ohne schwarze Balken).
   - **Spieltempo** (Taste T, im Spiel F2): 80, 90, 100, 110 oder 120 %. Der
     ganze Amiga läuft schneller oder langsamer, Musik und Klänge entsprechend
     höher oder tiefer; 100 % = Original (49,92 Bilder/s).

`speedball2.exe --classic` startet direkt ohne Launcher, `--setup` öffnet den
Launcher (z. B. für eine andere Diskette, Taste O).

Ohne Compiler (Ordner `toolchain` fehlt) läuft das Spiel im
Kompatibilitätsmodus (Interpreter) – gleiches Spiel, nur nicht als nativer Code.

## Das Spiel

Das Amiga-Original, unverändert: Spielmechanik, Modi (Knockout, Liga, Pokal,
Training, 2 Spieler, Demo, Tor-Wiederholungen), Manager, Transfermarkt und
Trainingsraum genau wie 1990. Modern ist nur das Drumherum: Fenster und Vollbild,
Skalierung, Klang, Gamepads, Tastenbelegung, Spielstände jederzeit und Hilfen.

Kamera weiter raus: Im Match zeigt das Bild auf Wunsch 1,5× oder 2× so viel
vom Spielfeld (2× = die ganze Breite). Gezeichnet wird es vom Spiel selbst – mit
seinen eigenen Grafikroutinen, nur für weitere Ausschnitte drumherum; das Match
läuft dabei Bild für Bild exakt wie im Original. Tor-Wiederholungen zeigt es im
Original-Ausschnitt. Die 16:9-Varianten zeigen links und rechts mehr Spielfeld,
die Statusleiste bleibt unverzerrt in der Mitte.

Zurückspulen: Rücktaste (Gamepad: linke Schultertaste) gedrückt halten – das
Spiel läuft rückwärts, bis zu 20 Sekunden. Loslassen, und es geht von dort
weiter. Wie ein Spielstand: das Spiel selbst bleibt das Original
(`rewind=` in `settings.ini`, 0 = aus).

Spielbericht: Nach dem Abpfiff öffnet sich ein Bericht über das Spiel, im Look
des Spiels (seine eigene Schrift und Farben) – Punkte, Tore, Torschüsse,
Paraden, Tacklings, Ballbesitz in Prozent, Zeit in der gegnerischen Hälfte,
Bonuspunkte, Verletzte, Spieler des Spiels, der Spielverlauf mit allen Toren und
Verletzungen und je Team eine Seite mit den Werten jedes Spielers
(Auswechselspieler eigens gezählt). Tab (Gamepad: Y bzw. Dreieck) blättert und holt ihn
später wieder, Esc/Feuer schließt. Alles wird nur aus dem Speicher des Spiels
gelesen (`match_report=0`: öffnet sich nicht mehr von selbst).

Tor-Wiederholung: Nach jedem Tor (auch der Computer-Tore) läuft die Szene noch einmal in
normalem Tempo mit der weiteren Kamera (1,5×); danach zeigt das Spiel seine
eigene Wiederholung, jetzt in halber Geschwindigkeit und ganz nah
(Original-Kamera; bei 16:9 bleibt das Bild so groß wie im Spiel, damit die
Anzeige oben links nicht wächst). Feuer oder Esc überspringt. Das Match geht
danach exakt dort weiter, wo es war. `replay=` in `settings.ini`: 0 aus,
1 nur eigene Tore, 2 alle Tore (Standard).

Clips sichern: Umschalt+F12 (Gamepad: rechte Schultertaste) sichert die letzten
8 Sekunden als animiertes GIF im Ordner `data\highlights` (etwa 2 MB) – während
der Wiederholung steht der Hinweis unten links. `auto_clips=1` sichert jedes
wiederholte Tor von selbst.

Gamepad oder Tastatur: Launcher und Hinweise im Spiel zeigen automatisch die
Knöpfe des Geräts, mit dem du gerade spielst (Xbox: A/B/LB/RB, PlayStation:
Kreuz/Kreis/L1/R1). Im Launcher wählt das Steuerkreuz die Optionen, die untere
Taste ändert sie, L1/LB wechselt die Sprache.

Trainingsraum: Im Original verschwindet nach der Taste T („ganzes Team
trainieren") der rosa Cursor auf dem Tastenfeld – ein Fehler im Original-Code,
der das Bild einfriert. Hier behoben (nur die Anzeige; das Training selbst ist
unverändert).

Menü-Hilfe: Im Manager, auf dem Transfermarkt und im Trainingsraum erklärt eine
Zeile unten rechts die Taste unter dem Cursor (z. B. „ESC: Manager verlassen –
weiter zum nächsten Spiel“, „ALL: kauft sofort eine Stufe für ALLE Werte“).
F3 schaltet sie ab und an.

Liga und Pokal speicherst du wie im Original im Manager (SAV, nur an manchen
Spieltagen) und lädst sie im Liga-/Pokalmenü (LOAD GAME); die „Speicherdiskette“
liegt als Datei im Datenordner.

## Steuerung

| Funktion | Spieler 1 | Spieler 2 |
|---|---|---|
| Bewegen | Pfeiltasten / Gamepad 1 | W A S D / Gamepad 2 |
| Feuer | Leertaste, rechte Strg / A, B | linke Umschalttaste / A, B |

Im Match hält P (Gamepad: Start) das Spiel an, danach
bricht Esc (Gamepad: Back) es ab.

| Taste | Funktion |
|---|---|
| F1 | Übersicht aller Tasten mit deiner Belegung; das Spiel hält solange an |
| F2 | Spieltempo 80–120 % (100 % = Original) |
| F3 | Menü-Hilfe an/aus (Manager, Transfermarkt, Trainingsraum) |
| F4 | Grafik: Original-Pixel, scharf, geglättet |
| Umschalt+F4 | Eigene Teamfarbe wechseln (nur das Bild) |
| Strg+F4 | Rüstungsteile in Teamfarbe wechseln |
| F12 | Match-Kamera: Original, 1,5×, 2× – und dieselben in 16:9 |
| Umschalt+F12 | Letzte 8 Sekunden als GIF sichern (`data\highlights`; Gamepad: rechte Schulter) |
| Feuer / Esc | Tor-Wiederholung überspringen |
| Rücktaste (halten) | Zurückspulen, bis 20 s |
| Tab | Spielbericht des letzten Matches (blättern) |
| F5 / F8 | Spielstand sichern / laden – jederzeit, auch mitten im Match |
| F6 | Speicherplatz 1–4 für F5/F8 wählen (Anzeige: belegt/leer) |
| F7 | Scanlines wie auf einem Röhrenmonitor (aus, leicht, kräftig) |
| F9 | Klang: authentische Amiga-500-Filter, nur Grundfilter, ungefiltert |
| F10 | Bild: Seitenverhältnis, ganzzahlig, gestreckt |
| F11, Alt+Enter | Vollbild |
| Esc im Hauptmenü (Gamepad: Zurück), Strg+Q (zweimal), Alt+F4 | Spiel beenden (zurück zu Windows; im Hauptmenü mit Ja/Nein-Abfrage) |

Alle Einstellungen werden in `settings.ini` gespeichert.

Spielstände (F5/F8) lassen Liga- und Pokalfortschritt auf der Speicherdiskette
unberührt.

Bild: Das Spiel läuft immer mit der Amiga-Geschwindigkeit (49,92 Bilder/s) und
ohne Tearing (VSync). Bietet der Monitor einen Modus mit 50, 100, 150 oder 200 Hz
an (viele 144-Hz-Monitore haben 100 Hz), nutzt das Vollbild ihn – dann steht jedes
Amiga-Bild gleich lang auf dem Schirm (am flüssigsten). Bei 60/144 Hz bleibt ein
leichtes, unvermeidbares Takt-Ruckeln. Abschaltbar in `settings.ini`: `vsync=0`,
`fullscreen_50hz=0`.

Tasten ändern: `settings.ini` im Datenordner (SDL-Tastennamen, mehrere Tasten
mit `|` getrennt, z. B. `p1_fire=Right Ctrl|Space`). Gamepad: `pad_fire`,
`pad_pause`, `pad_escape` (SDL-Namen wie a, b, x, y, back, start,
leftshoulder; mehrere mit `|`).

## Daten

Alles bleibt im Ordner des Spiels: Compiler (`toolchain`), Diskettenkopie, Spielmodul, Bau-Dateien,
Einstellungen, Spielstände und die Speicherdiskette (Liga, Pokal, Replays) liegen
im Unterordner `data\` neben `speedball2.exe`; nichts wird installiert oder
woanders abgelegt – kein AppData, keine Registry, keine temporären Dateien
außerhalb (auch Zwischenspeicher und temporäre Dateien des Compilers landen in
`data\build`). Deine Original-ADF wird nie verändert. Zum Entfernen einfach den
Ordner löschen.

Nur was Windows und der Grafiktreiber bei jedem Programm von sich aus tun, liegt
außerhalb seiner Hand (z. B. der Shader-Zwischenspeicher des Treibers, die Liste
zuletzt gestarteter Programme).

Erkannt werden die verbreiteten `.adf`-Abbilder des Amiga-Originals in ihren
verschiedenen Fassungen; sie werden automatisch auf das Originalspiel
angeglichen und ergeben alle dasselbe Spiel.

## Fehler melden

Jede Sitzung schreibt ein Protokoll nach `data\speedball2.log`; das der
vorigen Sitzung bleibt als `data\speedball2.prev.log` erhalten. Stürzt das
Programm ab, legt es einen Bericht `data\crash-<Datum>.txt` (plus `.dmp`) an
und sagt Bescheid. Fehler bitte auf GitHub melden –
https://github.com/LetsPlaymaker/speedball2-brutally-enhanced/issues – mit
kurzer Beschreibung, was du gemacht hast, und diesen Dateien als Anhang (sie
enthalten keine persönlichen Daten außer Ordnerpfaden).
