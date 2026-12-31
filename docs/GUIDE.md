# Speedball 2 – Brutally Enhanced  v1.0

> Fan project. Not affiliated with or endorsed by Rebellion, The Bitmap Brothers or
> ImageWorks. Requires your own copy of the game.

A recomp of *Speedball 2: Brutal Deluxe* (Amiga, 1990): the 1990 original, running natively on
Windows 10/11, with a few modern extras around it.

This package contains **no** game. It builds a native PC game from your own disk image of the
Amiga original (*Speedball 2 – Brutal Deluxe*, `.adf`). (Deutsche Anleitung: `LIESMICH.md`.)

## Getting started

1. Start `speedball2.exe`. The window fills the screen (as a window; F11 switches to full
   screen). Language: click a flag top right or press L / L1 (German or English, also for the
   help texts in the game).
2. The disk: you need the Amiga original *Speedball 2 – Brutal Deluxe* (ImageWorks, 1990) as an
   `.adf` file. The easiest way is to put it into the folder `disks` (or next to
   `speedball2.exe`): the launcher finds it and shows the button BUILD THE GAME FROM IT. Or drop
   the file onto the window.
3. The launcher checks the disk, translates its 68000 code to C++ and compiles it with the
   compiler that comes with the package (zig, folder `toolchain`). This takes 1–3 minutes, once;
   no internet needed.
4. The launcher shows two cards (behind them the victory picture from the game, read from your
   disk):
   - **CLASSIC** – START (or ENTER / gamepad START) plays the original.
   - **ENHANCED** – START plays the game with the options that change it (such as the
     difficulty), with its own saves and leagues (folder `data\enhanced`), apart from Classic.
   - **SETTINGS** (key A; gamepad: d-pad to SETTINGS, then A) opens the settings. The picture,
     sound and comfort extras apply to both modes. Up/down chooses a row, left/right (or the
     arrows) changes it forwards and backwards; on the right a preview shows two players in your
     team colour with the chosen armour parts. START (ENTER, pad START) plays from every page;
     the language (L / L1) is top right everywhere.

   The settings:
   - **Skip intro** (key I): the game starts in its main menu.
   - **Graphics** (key G, in the game F4): original pixels; **sharp** – every Amiga pixel exactly
     the same size, only the edges between two pixels soft (at uneven scales like 6.9× the rows
     would otherwise differ in thickness); or **smoothed** – rounded pixel edges (Scale2x twice,
     then scaled softly).
   - **Camera** (key K, in the game F12): the original view, wider (1.5×) or widest (2× – the
     whole width of the pitch), each also in **16:9** (fills a widescreen monitor without black
     bars).
   - **Game speed** (key T, in the game F2): 80, 90, 100, 110 or 120 %. The whole Amiga runs
     faster or slower, music and sounds higher or lower; 100 % = the original (49.92 frames/s).
   - **Team colour** (key F, in the game Shift+F4): your team's colour out of 24 (blue, navy, sky
     blue, petrol, turquoise, mint, green, dark green, lime, olive, yellow, gold, beige, orange,
     brown, red, bordeaux, pink, magenta, purple, lilac, white, silver, black). Every computer
     opponent gets a colour of its own – never yours and none too close to it; a human player 2
     uses `team_p2`, a fixed opponent `team_opp` in `settings.ini`. Only the picture changes
     (helmets, markers, energy bars); the game stays the original.
   - **Armour** (key R, in the game Ctrl+F4): which parts wear the team colour – helmet stripe
     only (original), helmet, helmet + gloves, helmet + plates (shoulders, elbows, knees;
     default), plates only, the whole armour, armour + gloves. The metal's shading stays. Your
     own combination with `armor_parts` (sum of 1 helmet, 2 plates, 4 suit, 8 gloves).
   - **Stereo**: the Amiga plays its sound channels hard left and right – with headphones some
     sounds (such as the click) are on one ear only. Default 50 % width; original (100 %), 75,
     25 % or mono (`stereo=` in `settings.ini`).
   - **Difficulty** (ENHANCED only): the computer players' values (speed, power, reactions …)
     very easy −20 %, easier −10 %, original, harder +10 %, very hard +20 % (`difficulty=`
     −2..2). Applies from the next match; the team data in your saves stays unchanged. CLASSIC
     always plays the original.

`speedball2.exe --classic` (or `--enhanced`) starts directly without the launcher; `--setup`
opens the launcher (e.g. for another disk, key O).

Without the compiler (the folder `toolchain` missing) the game runs in compatibility mode (an
interpreter) – the same game, only not as native code.

## The game

The Amiga original, unchanged: game mechanics, modes (knockout, league, cup, practice, two
players, demo, goal replays), manager, transfer market and gym exactly as in 1990. Modern is only
what is around it: window and full screen, scaling, sound, gamepads, key mapping, save states at
any time and help texts.

**Wider camera:** in a match the picture shows 1.5× or 2× as much of the pitch if you like (2× =
the whole width). The game draws it itself – with its own graphics routines, only for the wider
view around; the match runs frame by frame exactly as in the original. The 16:9 variants show more
pitch left and right; the status bar stays undistorted in the middle.

**Rewind:** hold Backspace (gamepad: left shoulder button) – the game runs backwards, up to 20
seconds. Let go, and it carries on from there. Like a save state: the game itself stays the
original (`rewind=` in `settings.ini`, 0 = off).

**Match report:** after the final whistle a report on the match opens, in the game's look (its own
font and colours) – points, goals, shots, saves, tackles, possession in per cent, time in the
opponent's half, bonus points, injuries, player of the match, the course of the match with all
goals and injuries, and per team a page with every player's numbers (substitutes counted
separately). Tab (gamepad: Y or triangle) pages through it and brings it back later, Esc/fire
closes it. Everything is only read from the game's memory (`match_report=0`: it no longer opens
by itself).

**Goal replay:** after every goal (the computer's too) the scene runs again at normal speed with
the wider camera (1.5×); then the game shows its own replay, now at half speed and close up (the
original camera; in 16:9 the picture stays as large as in the game). Fire or Esc skips it. The
match then carries on exactly where it was. `replay=` in `settings.ini`: 0 off, 1 own goals only,
2 all goals (default).

**Saving clips:** Shift+F12 (gamepad: right shoulder button) saves the last 8 seconds as an
animated GIF in the folder `data\highlights` (about 2 MB). `auto_clips=1` saves every replayed
goal by itself.

**Gamepad or keyboard:** the launcher and the hints in the game show the buttons of the device
you are playing with (Xbox: A/B/LB/RB, PlayStation: cross/circle/L1/R1). In the launcher the
d-pad chooses, the bottom button changes, L1/LB switches the language.

**Gym:** in the original, after the key T ("train the whole team") the pink cursor on the keypad
disappears – a bug in the original code that freezes the picture. Fixed here (only the display;
the training itself is unchanged).

**Menu help:** in the manager, on the transfer market and in the gym a line bottom right explains
the key under the cursor (e.g. "ESC: leave the manager – on to the next match"). F3 turns it off
and on.

League and cup are saved as in the original in the manager (SAV, only on some match days) and
loaded in the league/cup menu (LOAD GAME); the "save disk" is a file in the data folder.

## Controls

| Action | Player 1 | Player 2 |
|---|---|---|
| Move | arrow keys / gamepad 1 | W A S D / gamepad 2 |
| Fire | Space, right Ctrl / A, B | left Shift / A, B |

In a match, P (gamepad: Start) pauses the game, then Esc (gamepad: Back)
quits it.

| Key | Action |
|---|---|
| F1 | All keys with your mapping; the game pauses meanwhile |
| F2 | Game speed 80–120 % (100 % = original) |
| F3 | Menu help on/off (manager, transfer market, gym) |
| F4 | Graphics: original pixels, sharp, smoothed |
| Shift+F4 | Change your team colour (picture only) |
| Ctrl+F4 | Change the armour parts in team colour |
| F12 | Match camera: original, 1.5×, 2× – and the same in 16:9 |
| Shift+F12 | Save the last 8 seconds as GIF (`data\highlights`; gamepad: right shoulder) |
| Fire / Esc | Skip the goal replay |
| Backspace (hold) | Rewind, up to 20 s |
| Tab | Match report of the last match (pages) |
| F5 / F8 | Save / load a save state – at any time, also in the middle of a match |
| F6 | Choose slot 1–4 for F5/F8 (shows used/empty) |
| F7 | Scanlines like on a CRT monitor (off, light, strong) |
| F9 | Sound: authentic Amiga 500 filters, basic filter only, unfiltered |
| F10 | Picture: aspect ratio, whole multiples, stretched |
| F11, Alt+Enter | Full screen |
| Esc in the main menu (gamepad: Back), Ctrl+Q (twice), Alt+F4 | Quit to Windows (in the main menu with a yes/no question) |

All settings are kept in `settings.ini`. Save states (F5/F8) leave league and cup progress on the
save disk untouched.

**Picture:** the game always runs at the Amiga's speed (49.92 frames/s) and without tearing
(VSync). If the monitor offers a mode with 50, 100, 150 or 200 Hz (many 144 Hz monitors have
100 Hz), full screen uses it – then every Amiga frame stays on screen equally long (smoothest). At
60/144 Hz a slight, unavoidable judder remains. Can be turned off in `settings.ini`: `vsync=0`,
`fullscreen_50hz=0`.

**Changing keys:** `settings.ini` in the data folder (SDL key names, several keys separated by
`|`, e.g. `p1_fire=Right Ctrl|Space`). Gamepad: `pad_fire`, `pad_pause`, `pad_escape` (SDL names
like a, b, x, y, back, start, leftshoulder; several with `|`).

## Your data

Everything stays in the game's folder: the compiler (`toolchain`), the copy of your disk, the game module, the build files,
settings, save states and the save disk (league, cup, replays) are in the subfolder `data\` next
to `speedball2.exe`; nothing is installed or put anywhere else – no AppData, no registry, no
temporary files outside (the compiler's caches and temporary files go into `data\build` too). Your
original ADF is never changed. To remove everything, delete the folder.

Only what Windows and the graphics driver do by themselves for every program is beyond the
program's reach (e.g. the driver's shader cache, Windows' list of recently started programs).

The common `.adf` images of the Amiga original in their different releases are recognised; they
are aligned to the original game automatically and all give the same game.

## Reporting a problem

Every session writes a log to `data\speedball2.log`; the previous session's log is kept as
`data\speedball2.prev.log`. If the program crashes, it saves a report `data\crash-<date>.txt`
(plus a `.dmp`) and tells you so. Please report problems on GitHub –
https://github.com/LetsPlaymaker/speedball2-brutally-enhanced/issues – with a short description
of what you did, and these files attached (they hold no personal data apart from folder paths).
