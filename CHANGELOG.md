# Changelog

## 1.0.2 – fixes from feedback

- Goal sound: the air horn and the speech after a goal were lost with the goal replay switched on
  (the game starts them together with its own action replay, and the slow motion of that replay
  was silent); parts of them could come late, after the replay. Now they play at the goal, at
  normal speed over the slow motion, exactly as in the original, and the live sound carries on
  seamlessly afterwards. Both modes.
- Quit to Windows from the game: in the main menu Esc (gamepad: Back) asks "Quit the game?
  Yes / No" in the game's own fonts (default No; the game holds meanwhile). Anywhere: Ctrl+Q
  twice, or Alt+F4 (which no longer also switches the picture mode). Listed in the F1 overview.

## 1.0.1 – hotfix

- Keyboard: a match no longer pauses on every key. The keys that stand in for the joystick
  (default: arrow keys, Space and Right Ctrl for player 1; W A S D and Left Shift for player 2)
  toggled the pause on every press, and a stray Shift or Ctrl paused the game in the middle of a
  move. Now only P pauses (gamepad: Start); Esc then ends the match. Both modes.
- The launcher shows the full version, e.g. "v1.0.1".

## 1.0 – first release

- The Amiga original of *Speedball 2: Brutal Deluxe*, statically recompiled to native code, built
  by the launcher from the player's own disk image (the common `.adf` releases are recognised and
  aligned to the original).
- Two modes: **CLASSIC** (the original, untouched) and **ENHANCED** (own saves and leagues, plus
  the **difficulty**: the computer players' values −20 % … +20 %).
- Launcher in German and English with all settings and a live armour preview; gamepad, mouse and
  keyboard; the game's victory picture as background, read from the disk.
- Picture: original pixels, sharp or smoothed; scanlines; a wider camera (1.5×, 2×) and 16:9,
  drawn by the game's own routines; 50/100 Hz full-screen modes for smooth motion.
- Team colours (24, with an automatic distinct colour for every opponent) down to the armour
  (helmet, plates, suit, gloves).
- Save states (4 slots), rewind up to 20 s, goal replays with slow motion, a match report, GIF
  clips of the last 8 seconds.
- Game speed 80–120 %, stereo width (the Amiga's hard left/right panning made softer), authentic
  Amiga 500 sound filters.
- Menu help in manager, transfer market and gym; a fix for the gym's vanishing cursor.
- Portable: everything stays in the program's folder. A log per session (the previous one kept)
  and crash reports for bug reports.
