# TwinNative

Turns Nintendo DS games you own into native ARM64 code on the handheld itself, and plays them on two
screens. Made for the AYN Thor; works on other ARM64 devices with Android 11 or later (one display shows both screens).

Add a `.nds` file, tap it, play. The first start compiles the game. No PC, no game list, and no keys, BIOS or
firmware files are needed.

**Status: early.** The compiler, the machine and the app's native code pass their tests on a PC with a homebrew
test program. No commercial game and no real handheld has been tried yet.

## Get the APK

- **Windows:** install Android Studio and open it once. Then right-click `build-apk.ps1` and choose Run with PowerShell. It writes `TwinNative.apk` here.
- **GitHub:** put the contents of this folder in a repository. Actions builds the app; open the repository's Releases page on the handheld and
  tap `TwinNative.apk`. Later builds install over it and keep the saves.
- **By hand:** open the `android` folder in Android Studio and run it. Studio offers to install NDK 28.2.

## How it differs from Peanuts Native

Switch games are 64-bit ARM code, so Peanuts can patch them and run most instructions as they are. DS games are
32-bit ARM code for two processors, and need every instruction translated:

1. `aot/rom.c` unpacks the two programs and all overlays from the ROM.
2. `aot/discover.c` finds the code by following calls, branches, jump tables and pointers.
3. `aot/a64.c` translates it straight to ARM64 machine code. There is no C compiler step, so it takes seconds.
4. `aot/pack.c` stores the result and loads it as executable memory.
5. `runtime/` is the DS: memory, 2D and 3D graphics, sound, timers, cartridge, saves, and the BIOS calls.

Code the search misses, or that a game changes or decrypts while it runs, is interpreted, so the game carries on.
Missed addresses are remembered and compiled at the next start.

## Controls

Buttons as labelled, the bottom screen by touch, the left stick as the D-pad. Hold R2 to fast forward. Back opens the menu:
swap screens, swap A/B and X/Y, show speed, quit. A long press on a game imports or exports its save (`.sav`, as
other DS emulators use) and exports a log.
A copy of the save is kept at each start when it changed (the last 15), under Earlier saves.

## On the AYN Thor

- The bottom screen goes only to the handheld's own second display, never to a TV or a screen recording.
- Android can keep a game on the small cores when it is not the top app. A busy game moves itself to the large ones, and Android 13's
  performance hints ask for higher clocks when frames take long.
- Closing the lid puts Android to sleep, which pauses the game and writes its save, as on a DS.
- After a crash the app offers the log, which names the block of game code it happened in. Every 10 seconds the log also notes
  speed and late frames. The log of the run before is kept.

## Known gaps

- 3D is drawn by the CPU at the DS's own resolution. No upscaling yet.
- No Wi-Fi or local multiplayer, microphone, or DSi-only games. No save states.
- Timing is approximate (one cycle an instruction).
- Copy-protection checks in retail games are untested.

## Tests

`make test` on Linux, with clang, lld, llvm and Pillow: random code compiled against interpreted, every generated instruction
against LLVM's assembler, overlays, save chips, damaged files, and a homebrew program on the whole machine. On a PC the ARM64 code
runs in a simulator (`tests/a64sim.c`); on an ARM64 machine it runs directly.

## Credits

`runtime/` and `tests/rom/` come from [dsnative](https://github.com/owenqyzhang/dsnative) (MIT, see LICENSE.dsnative) with changes:
the entry points for compiled code, longer overlay checks, and save chip detection. `rom.c` and `discover.c` follow its Python tools.
The rest is MIT too. No code from [Peanuts Native](https://github.com/igawa6/peanuts-native) (GPL-3.0) is used; how the Thor treats displays and
cores was learned from its notes. Not affiliated with Nintendo; bring your own dumps.
