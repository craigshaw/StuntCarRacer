# Stunt Car Racer


  A port of the original <strong>Stunt Car Racer</strong> for Windows. Bring your own Amiga disk image. No emulator required.

[![Stunt Car Racer running in 16:9](docs/screenshots/hero.png)](docs/screenshots/hero.png)

## Features

- **Original racing.** All eight tracks, including Draw Bridge, both leagues,
  Practice and championships, retaining the original physics, AI and race rules.
- **[Single Race](docs/playing.md#single-race).** From your career, pick any
  circuit, league and opponent for a three-lap race without advancing the season.
- **[Careers](#careers) and [records](#hall-of-fame).** Multiple single-player
  careers, autosave, Resume Season and an installation-wide top-20 Hall of Fame,
  with track/league filters and ghost availability.
- **[Lap ghosts](#lap-ghosts).** Chase your career best or a selected Hall of Fame rival in
  Practice, with an optional translucent ghost. Practice, Single Race and season races save best laps.
- **[Enhanced timing](#enhanced-timing).** Millisecond clocks and separate records,
  with Original timing selectable in Settings and the Hall of Fame.
- **Local multiplayer.** Named games for 2–8 drivers, with autosave and Resume
  Championship.
- **Widescreen and ultrawide.** Original and Extended 4:3, 16:9, 21:9, 32:9
  and Auto (Native) views keep the original car artwork at the same scale.
- **Display options.** Optional 60 FPS smoothing, fullscreen, integer scaling
  and nearest-neighbour or bilinear filtering.
- **Keyboard and controller.** XInput support, Original and Modern driving
  presets, responsive menus and in-game Settings.
- **Original sights and sounds.** Cockpit instruments, animated wheels, engine
  audio and sound effects.

Computer Link is not supported.

### Enhanced timing

Enhanced timing measures elapsed driving time more accurately by estimating when
you cross the line between game updates. Lap and race times are shown to the
millisecond, with separate personal bests and Hall of Fame records. It is on by
default, and Original timing is available in Settings.

### Widescreen

For edge-to-edge racing, choose **Auto (Native)** under Aspect ratio and **Fit**
under Image sizing in the launcher or [Settings](docs/playing.md#settings).
This matches the window or fullscreen display from 4:3 to 32:9, including 16:10
and ultrawide panels such as 3440×1440. The default remains **4:3 (Original)**.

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

1. Open **Stunt Car Racer.exe** (source builds: `dist/`).
2. Choose your own [supported Amiga ADF](docs/components/assets.md#import).
   It is imported once; the original file stays unchanged.
3. Choose your settings, press **Play**, then open a career under Single Player
   League or start a local multiplayer championship.

Drive with **arrows/WASD** and **Space** for boost, or an XInput controller.
Original controls latch acceleration; Modern uses held gas. **Esc / controller
Start** opens the Game menu while racing; **F10** opens Settings.

Standalone assets, settings, saves and records live in `data/` beside the executable.
Copy the game folder to take them with you.
See the [player guide](docs/playing.md) for full controls and save recovery.

### RecompLauncher

In [RecompLauncher](https://recomplauncher.com/), choose your Amiga ADF in
**Easy Setup**, adjust **Game Settings** and press **Play** to go straight
to the game. Optional cloud saves include careers, multiplayer championships,
records and ghosts. RecompLauncher uses its own `recompdata/` folder.
[Bring over your standalone progress](docs/playing.md#recomplauncher).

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

Run `dist/Stunt Car Racer.exe`. Game data is imported on first launch; tests
requiring private fixtures are skipped when those inputs are absent.
[Development](docs/development.md) covers Debug builds, fixtures and verification.

## Contribute

Read [architecture](docs/architecture.md), [contributor rules](AGENTS.md) and the
[maintainer references](docs/README.md#maintainer-references). Keep presentation
extensions independent of original gameplay. Run the
[relevant checks](docs/development.md#choose-verification-by-change) before
submitting; keep game assets and generated outputs out of Git.

For bug reports, include the build revision, settings and steps to reproduce.

## Credits and licence

Original game by **Geoff Crammond / MicroStyle (1989)**. Research used
[Vesuri's disassembly](https://github.com/Vesuri/stuntcarracer);
optional original-code tests use [Musashi](https://github.com/kstenerud/Musashi).

Original contributions use the [MIT License](LICENSE). Game and third-party
rights remain with their respective holders; see [third-party notices](THIRD_PARTY_NOTICES.md).
This is an unofficial project, unaffiliated with the original game's rights holders.
Game artwork in the screenshots belongs to its respective rights holders.
