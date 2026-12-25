# TwinNative

Turns Nintendo DS games you own into native ARM64 code on the handheld itself, and plays them on two
screens. Made for the AYN Thor; works on other ARM64 devices with Android 11 or later (one display shows both screens).

Add a `.nds` file, tap it, play. The first start compiles the game. No PC, no game list, and no keys, BIOS or
firmware files are needed.

**Status: early.** It runs a homebrew test program correctly on a PC and on ARM64, and one large commercial game has been started on an AYN Thor.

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

## The library

Cards show box art, the last thing that was on a game's screen, or a picture you choose. Box art comes from [GameTDB](https://www.gametdb.com), asked for once a game by
the four-letter code in its header; nothing else is sent, and with another choice under **Settings > General > Game cards show** the app never goes online. The last game played is on top; the rest can be searched, sorted
(A–Z, recent, most played), marked as favourites and renamed. **Settings > Data** adds a whole folder of games and makes a backup of all saves,
states, cheats and settings. X (or a long press) on a game opens its options: its own settings, cheats, cover, and save files
(`.sav`, as other DS emulators use). A copy of the save is kept at each start when it changed (the last 15), under Earlier saves.

A launcher for games can start one with `dev.twinnative/.LibraryActivity`, the action `android.intent.action.VIEW` and the ROM's `content://` address.

### Where games are kept

Inside the app, or with **Settings > Data > Where games are kept** in a folder of your choice, on the device or an SD card. Each game has a folder there: `game.nds` (the copy),
`game.twp` (the compiled code), `game.sav`, `states`, `saves` (earlier ones), cheats and settings. Choosing one moves everything over; nothing is deleted before all of it is copied.
Android asks for "All files access" for this. Compiled code in such a folder is checked before it runs, and compiled again if anything else changed it.

## Playing

The D-pad or left stick moves through the menus, A chooses and B goes back.


Buttons as labelled, the bottom screen by touch, the left stick as the D-pad. All of them can be changed, for all games or one. Back opens the menu.

| Button | Does |
| --- | --- |
| R2 | fast forward, 2x to 6x or without a limit |
| L2 | rewind, up to 2 minutes (off until you turn it on) |
| R3 | swap the screens |
| L3 | blow into the microphone |
| any you like | quick save and load, close the lid, screenshot |

**Save states** (8 slots, one quick, one kept on leaving if you want) hold the whole console, including the game's save. They are tied to this
version of TwinNative, so the game's own save is the one to rely on. **Cheats** are Action Replay codes. The program of a game is compiled beforehand, so codes that
rewrite it, not its data, may do nothing.

**Graphics**: the screens can be enlarged at 4:3, by whole pixels or to fill the display; moved up or down on each display; and with one display laid out side by side,
one large, one above the other, or one at a time. Filters: sharp, smooth, LCD grid, scanlines, and the DS's paler colours.

**Console** is what games see of its owner: name, message, language, birthday, colour, and a clock that can run ahead or behind.

## Picture

**Settings > Graphics**, also in the menu while a game stands behind it:

- **3D resolution**, 1x to 8x. The 3D scene is drawn again from the game's own models, not stretched. 2D graphics (text, menus, sprites) stay at the DS's resolution.
- **Frame rate.** A DS game counts frames, so running it at more of them would speed it up. "Smooth" keeps its speed and draws moments between two
  of its 3D frames instead, up to 60 or 120 a second. The picture is then later by one of the game's 3D frames (about 1/30 s in a 30 fps game).
- **Lower it when needed** takes a smaller resolution while a scene would not run smoothly at the chosen one. Above 6x more is drawn than the Thor's screens can
  show; it still makes edges cleaner.
- **Textures**: the pictures on 3D shapes (ground, trees, walls) as they are, smooth, or smooth with crisp outlines. Needs the graphics chip and shows from 2x on.
- **Soften 2D graphics** rounds off their stairs (Scale2x).
- **Screen shader**: LCD panel, CRT television, glow, vivid, sharpen, old handheld, or your own shader, at 25 to 100% strength, on both screens or one. It covers
  2D and 3D alike, at the display's own resolution, and takes the filter's place. Needs the graphics chip.

- **3D is drawn by** the graphics chip (OpenGL ES 3 with shader framebuffer fetch, which Adreno chips have) or the processor. The chip's version (`runtime/hires_gl.c`) follows the
  processor's arithmetic: over random scenes with everything a DS polygon can be, about 0.03% of pixels differ. Without such a chip, or if anything goes wrong, the processor draws.

This runs beside the machine (`runtime/hires.c`) and changes nothing in it, so it cannot affect a game's logic or saves. Fast forward runs as many frames in each sixtieth of a second as the device can hold evenly, up to the chosen speed, and draws only the last of them. Its sound is
shortened without changing the pitch.

Games that show 3D on both
screens at once keep the DS's picture.

### Your own shader

**Settings > Data > Choose your own shader** takes a text file with one GLSL ES 3 function, then pick it under Screen shader. Either

```glsl
vec3 effect(vec2 uv) {              // uv: 0 to 1 across the screen
    return at(uv).rgb * (0.9 + 0.1 * sin(uv.y * from.y * 6.283));
}
```

with `at(uv)` for the picture, `from` for its size in pixels, `to` for the display's and `time` in seconds; or a Shadertoy-style `mainImage` that reads only
`iChannel0`. RetroArch's shaders (.slang, .glslp) are a different format and do not load. What is wrong with a shader shows under "Show speed: Everything", and the game goes on without it.

## On the AYN Thor

- The bottom screen goes only to the handheld's own second display, never to a TV or a screen recording.
- A round of the machine begins where games read the buttons and the touch screen (line 192, when the DS has shown a picture) and ends when the next picture is
  complete, so a press shows in the first picture it can change.
- The machine goes with the display's refresh: a DS makes 59.83 pictures a second, a display 60, and by itself the wait for the next refresh would go up and down
  every six seconds. Games then run 0.3% fast, which the sound and the game's clock make up for. Without a steady 60 (or 120) Hz it keeps the DS's own pace.
- Pictures go straight to each display, and a newer one replaces one still waiting (`direct.h`). In Android's usual queue every picture is shown in turn, and on the lower
  display, which refreshes no faster than the DS draws, what once waits keeps waiting. **Quick pictures** in the graphics settings turns this off. "Show speed: Everything" shows
  how old the buttons are when each display takes the picture made from them.
- Android can keep a game on the small cores when it is not the top app. A busy game moves itself to the large ones, and Android 13's
  performance hints ask for higher clocks when frames take long.
- Closing the lid puts Android to sleep, which pauses the game and writes its save, as on a DS.
- After a crash the app offers the log, which names the block of game code it happened in. Every 10 seconds the log also notes
  speed and late frames. The log of the run before is kept.

## Known gaps

- At 1x, and with the processor chosen, 3D is drawn by the CPU. High resolutions then cost battery and may be too much for busy scenes.
- No Wi-Fi or local multiplayer, no DSi-only games, and the microphone only knows blowing.
- No RetroAchievements, RetroArch shader presets, on-screen buttons, or import of cheat databases.
- Timing is approximate (one cycle an instruction).
- Copy-protection checks in retail games are untested.

## Tests

`make test` on Linux, with clang, lld, llvm and Pillow: random code compiled against interpreted, every generated instruction
against LLVM's assembler, overlays, save chips, save states and rewind, cheat codes, the enlarged picture against the DS's, the graphics chip's against the processor's (Mesa's software one will do), damaged files, and a homebrew program on the whole machine. On a PC the ARM64 code
runs in a simulator (`tests/a64sim.c`); on an ARM64 machine it runs directly.

## Credits

`runtime/` and `tests/rom/` come from [dsnative](https://github.com/owenqyzhang/dsnative) (MIT, see LICENSE.dsnative) with changes:
the entry points for compiled code, longer overlay checks, and save chip detection. `rom.c` and `discover.c` follow its Python tools.
The rest is MIT too. No code or artwork from [Peanuts Native](https://github.com/igawa6/peanuts-native) (GPL-3.0) or
[WatermelonDS](https://github.com/SapphireRhodonite/WatermelonDS) (GPL-3.0) is used: how the Thor treats displays and cores was learned from the first one's notes, and the second one's
settings and library were the model for the ones here. Not affiliated with Nintendo; bring your own dumps.
