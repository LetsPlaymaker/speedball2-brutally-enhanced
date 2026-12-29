# Speedball 2 – Brutally Enhanced

> **Fan project. Not affiliated with or endorsed by Rebellion, The Bitmap Brothers or ImageWorks.
> Speedball is a trademark of its owner. Requires your own copy of the game.**

Play the Amiga original of **Speedball 2: Brutal Deluxe** (1990) natively on a Windows PC –
unchanged, with modern extras around it: save states at any time, rewind, goal replays with slow
motion, a match report, a wider and a 16:9 camera, team colours down to the armour, sharper or
smoothed graphics, game speed, stereo width, gamepads and help texts in German and English.

The game's 68000 code is statically recompiled into native code. The game is built from **your**
disk image on **your** computer: nothing from the game is part of this repository or of the
package, and nothing from your disk leaves your computer.

## Two modes

- **CLASSIC** – the 1990 original, game mechanics untouched. All picture, sound and comfort
  extras work here.
- **ENHANCED** – the same, plus options that change the game, with its own saves and leagues. In
  1.0: the **difficulty** (the computer players' values −20 % … +20 %).

## Getting started

1. Download `Speedball2-Brutally-Enhanced-v1.0-windows-x64.zip` from
   [Releases](https://github.com/LetsPlaymaker/speedball2-brutally-enhanced/releases) and unpack
   it into a folder you can write to (e.g. Documents, not Program Files).
2. Put your disk image of *Speedball 2 – Brutal Deluxe* (Amiga, `.adf`) into the folder `disks`, or drop
   it onto the launcher's window.
3. Start `speedball2.exe`. The launcher checks the disk and builds the game (1–3 minutes, once,
   with the compiler in the package). Then press **START**.

The guide: [docs/GUIDE.md](docs/GUIDE.md) (English, in the package as `README.md`) ·
[docs/PLAYER.md](docs/PLAYER.md) (Deutsch, im Paket als `LIESMICH.md`).

## Requirements

Windows 10 or 11, 64-bit. About 600 MB free (the compiler and the build). No internet needed.
Any graphics card from the last ten years.

The package is about 100 MB: almost all of it is the compiler (zig, MIT licence) that builds the
game on your computer. The program itself is under 3 MB; nothing of the game is included.

## Portable

Everything stays in the folder: the compiler is in `toolchain\`; settings, saves, the save disk,
logs and the built game (with the compiler's caches and temporary files) are in `data\` next to
`speedball2.exe`. Nothing goes into AppData, the registry or the system's temporary folder. Delete
the folder to remove everything.

## Reporting a problem

Each session writes `data\speedball2.log` (the previous one is kept as `speedball2.prev.log`);
after a crash there is a `data\crash-<date>.txt` and `.dmp`. Please open an
[issue](https://github.com/LetsPlaymaker/speedball2-brutally-enhanced/issues) with a short
description and these files attached.

## Building from source

Windows with the Visual Studio 2022 Build Tools (C++), CMake 3.20+ and Ninja.

- SDL3: unpack `SDL3-devel-*-VC.zip` to `third_party/SDL3-*`.
- zig, unpacked to `third_party/zigdl/zig-*` (from ziglang.org): it goes into the package's
  `toolchain` folder, and the launcher compiles the game with it (`-DSB2_BUNDLE_ZIG=OFF` leaves it
  out; then zig on the PATH is used, else the game runs in the interpreter).

```
build.cmd                                     :: speedball2.exe (launcher + runtime) and tools
cmake --install build --prefix dist           :: the player package (no game data)
```

Developer shortcut without the launcher:

```
build\sb2extract.exe <disk.adf> gamedata\ref
build\sb2recomp.exe gamedata\ref\memory.bin gamedata\gen config\seed_functions.txt
build.cmd                                     :: now also builds build\sb2game.dll
```

How it works, in short: `src/core` reads the ADF, unpacks and normalises the game; `src/recomp`
translates the 68000 code to C++; `src/runtime` emulates the Amiga's chipset (Copper, Blitter,
Paula, CIA) around the native code; `src/frontend` is the launcher, the window, input, sound and
the extras. Development notes (German): [docs/PLAN.md](docs/PLAN.md).

## Licence

MIT, see [LICENSE](LICENSE), [NOTICE.md](NOTICE.md) and
[THIRD-PARTY-NOTICES.md](THIRD-PARTY-NOTICES.md). The licence covers this project only, not the
game.
