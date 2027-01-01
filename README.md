# Stunt Car Racer

A port of the original **Stunt Car Racer** for Windows. Bring your own Amiga
disk image. No emulator required.

**[Download v0.7.0 for Windows x64][download]** · [SHA-256][checksum] · [How to play](#play)

[![Stunt Car Racer running in 16:9](docs/screenshots/hero.png)](docs/screenshots/hero.png)

## Features

- **Original racing.** All eight tracks, including Draw Bridge, both leagues,
  Practice and championships, retaining the original physics, AI and race rules.
- **Single Race.** From your career, pick any circuit, league and opponent
  for a three-lap race without advancing the season.
- **[Careers](#careers) and [records](#hall-of-fame).** Multiple single-player
  careers, autosave, Resume Season and an installation-wide top-20 Hall of Fame,
  with track/league filters and ghost availability.
- **[Lap ghosts](#lap-ghosts).** Chase your career best or a selected Hall of Fame rival in
  Practice, with an optional translucent ghost. Practice, Single Race and season races save best laps.
- **[Enhanced timing](#enhanced-timing).** Millisecond clocks and separate records,
  with Original timing selectable in Settings and the Hall of Fame.
- **[Multiplayer](docs/playing.md#multiplayer).** Choose Turn Based for saved
  championships with 2–8 drivers or Split Screen → Single Race for two people
  racing at once with two controllers, a controller and keyboard, or a shared
  keyboard. This branch also adds [Computer Link - LAN](docs/playing.md#computer-link---lan)
  for head-to-head races on two PCs. Both players need the updated build.
- **Widescreen and ultrawide.** Original and Extended 4:3, 16:9, 21:9, 32:9
  and Auto (Native) views keep the original car artwork at the same scale.
  The Display tab previews each aspect ratio and lets you switch between a
  solid and translucent roll cage in widescreen.
- **Display options.** Optional 60 FPS smoothing, fullscreen, integer scaling
  and nearest-neighbour or bilinear filtering.
- **Keyboard and controller.** XInput support, Original and Modern driving
  presets, remappable driving controls, responsive menus and in-game Settings.
- **Original sights and sounds.** Cockpit instruments, animated wheels, engine
  audio and sound effects.

Championships for Split Screen and Computer Link are planned.

### Enhanced timing

Enhanced timing measures elapsed driving time more accurately by estimating when
you cross the line between game updates. Lap and race times are shown to the
millisecond, with separate personal bests and Hall of Fame records. It is on by
default, and Original timing is available in Settings.

### Widescreen

For edge-to-edge racing, choose **Auto (Native)** under Aspect ratio and **Fit**
under Image sizing in the launcher or in-game Settings.
This matches the window or fullscreen display from 4:3 to 32:9, including 16:10
and ultrawide panels such as 3440×1440. The default remains **4:3 (Original)**.

For a solid roll cage in widescreen, switch **Translucent roll cage** to **Off**
in the launcher or in-game Settings (F10). Both 4:3 views always use a solid cage.

The same frame in Original 4:3, 16:9 and 32:9. The car keeps its original scale.

<p align="center">
  <a href="docs/screenshots/original.png"><img src="docs/screenshots/original.png" width="37.5%" alt="Original 4:3 view of the same frame"></a><br>
  <em>Original (4:3)</em>
</p>

<p align="center">
  <a href="docs/screenshots/widescreen.png"><img src="docs/screenshots/widescreen.png" width="50%" alt="16:9 view of the same frame, revealing more scenery"></a><br>
  <em>16:9</em>
</p>

<p align="center">
  <a href="docs/screenshots/ultrawide.png"><img src="docs/screenshots/ultrawide.png" width="100%" alt="32:9 ultrawide view of the same frame"></a><br>
  <em>32:9</em>
</p>

### Careers

Switch between autosaved single-player careers and pick up a season where you
left off.

<p align="center">
  <a href="docs/screenshots/careers.png"><img src="docs/screenshots/careers.png" width="100%" alt="Browse Careers menu with three saved drivers and the selected driver's division, league and last-played date"></a><br>
  <em>Browse saved careers</em>
</p>

### Hall of Fame

Browse the top 20 laps or three-lap races for each track and league. Select a
lap marked Ready to race its ghost.

<p align="center">
  <a href="docs/screenshots/hall-of-fame.png"><img src="docs/screenshots/hall-of-fame.png" width="100%" alt="Hall of Fame lap leaderboard with track, league and record filters and a ghost ready to race"></a><br>
  <em>Choose a rival from the Hall of Fame</em>
</p>

### Lap ghosts

Chase your career best or a Hall of Fame rival in Practice. The ghost car
follows the recorded lap.

<p align="center">
  <a href="docs/screenshots/lap-ghost.png"><img src="docs/screenshots/lap-ghost.png" width="100%" alt="Widescreen cockpit view chasing a translucent Hall of Fame ghost on the track"></a><br>
  <em>Chase a Hall of Fame ghost on Little Ramp</em>
</p>

## Play

1. [Download the Windows x64 ZIP][download] and extract it to a writable folder.
2. Open **Stunt Car Racer.exe** and choose your own Amiga ADF. The game
   supports the Quartex (QTX) and Woodpecker versions. It imports the disk
   once and leaves the original file unchanged.
3. Choose your settings, press **Play**, then open a career under Single Player
   League or start a local multiplayer championship.

**Compatible with [RecompLauncher](https://recomplauncher.com/game/stuntcarracer).** Select
your Amiga ADF in Easy Setup, configure your preferences and play. Optional
cloud saves keep your careers, multiplayer championships, records and ghosts
in sync across devices.

You can also launch `Stunt Car Racer.exe` directly from your RecompLauncher
installation using the same settings and saves.

### Controls

Choose **Controls** in the launcher or press **F10** in the game to change
these driving defaults. Each preset remembers up to two keys and two gamepad
inputs per action. Menu controls and shortcuts stay fixed.

| Action | Keyboard | Xbox / XInput |
| --- | --- | --- |
| Navigate / confirm | Arrows, Enter or Space | Stick or D-pad, A |
| Back in Responsive menus | Esc | B |
| Steer | Left / Right or A / D | Stick or D-pad |
| Accelerate / brake | Up / Down or W / S | Original uses up / down, Modern uses RT / LT |
| Boost | Space | A or RB |
| Game menu | Esc while racing, P outside text entry | Start |
| Settings | F10 | Game menu → Settings |

Original controls keep the accelerator engaged after you release it. With
Modern controls, hold the accelerator to keep applying power. Use the keyboard
to enter names.

### Saves and upgrades

Standalone play keeps everything in `data/` beside the executable. After Easy
Setup, both launch methods use `recompdata/` in that installation. If both
folders contain game files, a valid import in `recompdata/` takes priority.
Your other saves stay in `data/`. The game never copies or merges them.

To upgrade from v0.6.x, close the game, back up the folder and extract the new
ZIP over the old files. Keep both data folders if present. To move the game to
another PC, copy the whole folder with the game closed.

Wait for **Saved** before quitting. If you see **Not saved**, check that
the folder is writable and retry. The game automatically tries the latest
valid recovery copy if a save is missing or damaged. Use **Browse** to find
saved careers or championships if your last selection is missing.

## Build

Requires **Windows x64**, **Git**, **CMake 4.2+** and **Visual Studio 2026 C++ Build
Tools** with the C++ workload and Windows SDK. Python is optional for extra checks.

```powershell
git clone https://github.com/craigshaw/StuntCarRacer.git
cd StuntCarRacer
cmake --preset windows-release
cmake --build --preset windows-release
ctest --preset windows-release
cmake --install build/windows --config Release
```

Run `dist/Stunt Car Racer.exe` and choose your ADF. Tests that require private
files are skipped when those inputs are absent.

## Contribute

Keep presentation changes independent of original gameplay. Run the relevant
tests before submitting and keep game assets and generated outputs out of Git.

For bug reports, include the build revision, settings and steps to reproduce.

## Credits and licence

Original game by **Geoff Crammond / MicroStyle (1989)**. Research used
[Vesuri's disassembly](https://github.com/Vesuri/stuntcarracer).
Optional original-code tests use [Musashi](https://github.com/kstenerud/Musashi).

Original contributions use the MIT License. The ZIP includes `LICENSE` and
`THIRD_PARTY_NOTICES.md`. Game and third-party rights remain with their respective holders.
This is an unofficial project, unaffiliated with the original game's rights holders.
Game artwork in the screenshots belongs to its respective rights holders.

[download]: https://github.com/craigshaw/StuntCarRacer/releases/download/v0.7.0/StuntCarRacer-v0.7.0-windows-x64.zip
[checksum]: https://github.com/craigshaw/StuntCarRacer/releases/download/v0.7.0/StuntCarRacer-v0.7.0-windows-x64.zip.sha256
