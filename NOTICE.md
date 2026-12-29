# Notices

> **Fan project. Not affiliated with or endorsed by Rebellion, The Bitmap Brothers or ImageWorks.
> Speedball is a trademark of its owner. Requires your own copy of the game.**

**Speedball 2 – Brutally Enhanced** is free software under the MIT licence (`LICENSE`). It comes
with no warranty.

The licence covers this project's own code and documentation only. It grants no rights to
Speedball 2 or any other game: the game's code, graphics, sound, music and text are not part of
this project and remain the property of their owners.

## Who made what

- **Speedball 2 – Brutally Enhanced**, Copyright (C) 2026 LetsPlaymaker: the recompiler, the
  Amiga runtime, the launcher and all extras – all written for this project.
- `THIRD-PARTY-NOTICES.md` lists the third-party software in the package: SDL3 and the zig
  compiler.

## The game

*Speedball 2: Brutal Deluxe* (1990) is a game by The Bitmap Brothers, published by ImageWorks.
Its name is only used to say which game this program plays. The game – its code, graphics,
sound, music and text – is not contained in this repository or in the package: everything is
built from the player's own disk image on the player's computer, and nothing of it is passed on.

The program contains, as is usual for patches, a few short sequences of the game's own bytes: to
recognise the different disk images, to align them to the original release, to run without the
original floppy's protection track (which a disk image cannot hold) and to fix one display bug.
The launcher shows the game's victory picture as its background, read from the player's disk.

## Thanks

- Simon Frankau's reverse engineering of the Amiga and Mega Drive versions
  (github.com/simon-frankau/speedball2-re-amiga) made the game's routines and data structures
  understandable; this project uses its findings (addresses and names), not its files.
- The SingleStepTests 680x0 test suite (github.com/SingleStepTests/680x0) was used to test the
  68000 CPU; it is not part of the package.
