# Development and verification

Read [architecture](architecture.md) for runtime ownership and fidelity limits,
then use the [component index](README.md) to select the relevant contract.
[AGENTS.md](../AGENTS.md) records contributor constraints. Commands below run
from the repository root in PowerShell.

## Environment

The player uses C++17 and Windows system libraries, including XInput. The checked-in
presets select x64 Visual Studio 2026 C++ Build Tools (`Visual Studio 18 2026`);
install its C++ workload and CMake 4.2 or newer for that generator. The project
and preset schema have a CMake 3.21 floor. Another generator can use an ignored
`CMakeUserPresets.json` or an explicit configure command.

Python is optional for checks/helpers and is not a compiler or runtime dependency.
The executable imports its own ADF and needs no ROM, emulator or capture. Release
builds statically link the Visual C++ runtime. Optional research dependencies are
pinned in `setup/requirements.txt`; see [local tools](../setup/README.md) for
discovery and ignored `setup/local-tools.json` overrides.

## Build, test and stage

```powershell
cmake --preset windows-release
cmake --build --preset windows-release
ctest --preset windows-release
cmake --install build/windows --config Release
& '.\dist\Stunt Car Racer.exe'
```

Configure defines targets, Build compiles them, CTest runs existing executables,
and Install stages the player. Running the staged executable does none of those
steps; its launcher accepts the player's supported ADF on first use.

| Preset | Build tree | Configuration / purpose |
| --- | --- | --- |
| `windows-release` | `build/windows/` | Native Release |
| `windows-debug` | `build/windows/` | Native Debug; 8 MiB stack for unoptimized state copies |
| `windows-oracle` | `build/windows-oracle/` | Release with test-only original-code comparisons |

Use the same preset for configure, build and CTest. An app-only build uses
`cmake --build --preset windows-release --target native_game`. Custom configuration
can omit tests/viewers with `-DBUILD_TESTING=OFF -DSCR_BUILD_DEV_TOOLS=OFF`.
`SCR_BUILD_ORACLE` defaults to OFF and requires testing.

Install updates `Stunt Car Racer.exe`, `recomplauncher.json`, `LICENSE` and
`THIRD_PARTY_NOTICES.md` under `dist/`, preserving existing `data/` and
`recompdata/`. Distribute a separate clean install
prefix; player data is never part of a release bundle.
The approved launcher logo is the sole embedded-artwork exception: a local
`logo.png` must match `setup/branding.json`. Unknown artwork fails configuration;
replacement requires provenance review and a pin update. Builds without it use
a text header; `-DSCR_EMBED_LAUNCHER_LOGO=OFF` selects that header explicitly.
Before distributing, install to a fresh, unused prefix and check that folder:

```powershell
cmake --install build/windows --config Release --prefix build/release-check
python scripts/check_release.py build/release-check
```

This checks a clean distribution's file list, notices, x64 executable and resources.
Use `--installed` to check a played-in folder with `data/` or `recompdata/`. That
check does not certify a distributable bundle. The game wrapper verifies a separate
clean CMake Install prefix before updating `dist/`.
Only version information, the Windows manifest and the exact approved logo are
accepted. The installed EXE must match the checked clean copy.

## Repository layout

| Path | Responsibility |
| --- | --- |
| `src/` | `physics/`, `race/`, `track/`, `audio/`, `render/`; recovered-layout adapters in `state/` |
| `app/` | Assets, input/audio, launcher, menus, persistence, presentation and race/session orchestration; Windows adapters in `platform/windows/` |
| `tests/` | `unit/`, `integration/`, test-only `oracle/` and `support/`, authored inputs in `replays/` |
| `scripts/`, `tools/` | Everyday checks/launchers; replay viewers and optional research recipes |
| `cmake/`, `CMakePresets.json` | Target definitions, test registration and shared build settings |
| `build/`, `dist/` | Disposable compiler/CTest output, staged player, manifest and notices |
| `analysis/` | Private media, recovered references and source/fixture/executable-identified evidence |
| `working/` | Checkout-local settings, saves and emulator working copies |

Generated/local directories are ignored. Preserve original media, captures,
reference provenance and identified verification reports; their locations are
indexed in [retained evidence](research/evidence.md). Production includes no test
headers and links no Musashi code.

## Development helpers and detailed receipts

```powershell
. .\scripts\env.ps1
git config core.hooksPath .githooks
& $AmigaPython scripts/check_native_game.py
& '.\dist\Stunt Car Racer.exe' --data-dir "$PWD\working\player-data"
```

Run the staged player directly for ordinary play. It opens the native launcher.
The example selects isolated playtest data.
The verifier accepts `--adf <path>` and imports the default root ADF if the
development pack is missing.

`--data-dir` overrides the complete layout including assets, `settings.ini`, careers,
named `multiplayer/` games and both `hall-of-fame/` categories.
[RecompLauncher](components/recomplauncher.md#storage-selection) passes it to
both `--prepare` and `--play`. Without it, `RECOMPLAUNCHER_DATA` takes
precedence over automatic discovery. Direct launches prefer an executable-local
`recompdata/` with a verified pack, then `data/`. The player no longer
accepts `--asset-pack`, `--settings-file` or `--save-file`; direct-race/replay tools
keep their separate interfaces. Pass `--recordings-dir <directory>` to the player
to record a development session.
All roots discover self-contained `careers/<label>/career.scr-career` and
`multiplayer/<label>/game.scr-multiplayer` folders by convention. Copy/rename
complete folders with the game closed; each copy loads independently, even when
internal IDs match. Last-used folder names share the resolved settings file
through coordinated writes. The launcher and game have no saved-data import,
conversion or file-management facilities. Isolated original/development sessions
retain their separate codec interfaces.
See [scripts](../scripts/README.md), [player data](playing.md#data-and-recovery)
and [asset import](components/assets.md).

`check_native_game.py` writes routine output under
`build/windows/test-output/native-game/`. Its `runs.json` names the folders for
the latest passing and failing runs. Open `check-results.json` in the passing
folder or `failure.txt` and the logs in the failing folder. Each attempt starts
in a fresh folder.
A later pass replaces the previous pass, and a later failure replaces the previous
failure. The shared `build-receipt.json` supports `--skip-build`, which checks
source and executable identities and still runs verification. Run without this
option after source changes or a clean build.

For a release sign-off, pass `--evidence-dir <directory>` to write the report,
logs, build receipt and generated fixtures directly into a new or empty directory.
With `--verify-portable`, the report also identifies the populated player for
hands-on checks. Use a fresh directory under `analysis/` for each sign-off.
The verifier checks the clean installation against the staged executable.
Run one wrapper at a time per shared build tree.

## Choose verification by change

Use `& $AmigaPython scripts/<command>` after loading `env.ps1`.

For everyday fixes, default to one incremental Release build of the player and
the affected test targets, then one focused CTest run. Select tests by the
changed behaviour and its immediate dependencies. Add the relevant original-code
comparison when an Original route or rule changes, and inspect rendered output
for presentation changes. Use Debug for the affected targets when diagnosing a
failure or checking a Debug-specific risk; do not repeat the whole suite in both
configurations by default.

For example, a post-race record-notice change uses:

```powershell
cmake --build --preset windows-release --target native_game native_enhanced_ui_tests native_autosave_tests --parallel 1 -- /nr:false
ctest --preset windows-release -R '^(native_enhanced_ui_tests|native_autosave_tests)$' --output-on-failure
cmake --install build/windows --config Release
```

The detailed wrappers below provide broader acceptance and identified receipts.
Reserve a full game regression or multiple configurations for release checks,
changes spanning several contracts, or unresolved failures. Once selected checks
pass, repeat only those invalidated by a relevant code, fixture or binary change;
documentation/evidence edits alone do not require another execution. Record the
actual scope and identities rather than rerunning a broad wrapper merely to
refresh its receipt. Install once after the selected checks pass.

| Changed area | Command | Receipt directory |
| --- | --- | --- |
| Game flow, Hall browser, settings, launcher, persistence | `check_native_game.py` | `build/windows/test-output/native-game/` |
| Same routes against original rules, screens and driving | `check_native_game.py --verify-original` | `build/windows/test-output/native-game/` |
| Final portable-save acceptance plus original comparisons | `check_native_game.py --verify-original --verify-portable --jobs 1 --evidence-dir <directory>` | Selected evidence directory |
| Fresh track/race state and steering | `check_native_startup.py --verify-original` | `analysis/native-startup/` |
| Opening, raw keyboard/name editor, startup pixels | `check_native_opening.py` | `analysis/native-opening/` |
| Cockpit events, wheel state, first/repeated races, three-lap fixture | `check_native_cockpit.py` | `analysis/native-cockpit/` |
| Opponent AI, contact and painter | `check_native_opponents.py` | `analysis/native-opponents/` |
| Headless linked races, native and paired original machines | [Run the native test and paired oracle](research/computer-link.md#reproduce-the-original-code-checks) | `native_linked_race_tests/` and `computer_link_oracle/` in the corresponding preset's test output |
| Two independent linked processes, control relay and divergence detection | [Build the peers, run CTest and compare Release with Debug](components/computer-link.md#reproduce-stage-41) | `native_linked_sync_tests/report.json` in the preset's test output and `build/windows/test-output/linked-sync/report.json` for the mixed pair |
| LAN Host and Join, compatibility and full TCP replays | [Try the lobby](components/computer-link.md#try-host-and-join) and [run the LAN checks](components/computer-link.md#verify-stage-42) | `native_lan_sync_tests/report.json` in the preset's test output and `build/windows/test-output/lan-sync/report.json` for the mixed pair |
| LAN setup, readiness and start agreement | [Try both setup windows](components/computer-link.md#try-shared-setup) and [test setup and refusals](components/computer-link.md#verify-stage-43) | `native_lan_setup_tests/` in the preset's test output includes both peers' menu images |
| LAN racing, results and rematches | [Drive a race](components/computer-link.md#play-a-lan-race) and [verify both peers](components/computer-link.md#verify-stage-44) | `native_lan_sync_tests/report.json` records both revisions and rematch agreement. `native_lan_setup_tests/` includes both results screens. |
| LAN delay, loss and divergent state | [Exercise the Windows fault relay](components/computer-link.md#verify-stage-45) and [stage the two-PC trial](components/computer-link.md#two-pc-trial) | `lan-play.json` in the Release test output, plus `host.log` and `join.log` from the trial |
| Installed Computer Link menus and game lifecycle | [Verify Stage 4.6](components/computer-link.md#verify-stage-46) | `native_lan_player_tests/` captures menus, both cockpits, pause, results and departure |
| Local split-screen, device assignment, audio, drawing isolation | Build `native_split_screen_tests`, `native_linked_race_tests` and `native_multiplayer_saved_session_tests`, then run those three CTests | `build/windows/test-output/Release/native_split_screen_tests/` includes menu and viewport images and offscreen timings |
| Rendering, view isolation, both leagues/all tracks | `check_native_render_audit.py` | `analysis/render-audit/` |
| Recorded replay, interpolation, input clock, offline audio | `check_native_rendering.py` | `analysis/native-render/` |
| Static-track ghost rendering proof and isolation | `check_native_ghost.py` | `analysis/ghost-proof/` |
| Draw Bridge ghost compatibility, suppression and isolation | `check_native_ghost_bridge.py` | `analysis/ghost-bridge-proof/` |
| Private ghosts, shared Hall completions, Practice controls, lap timing and isolation | `check_native_laps.py --verify-original` | `analysis/lap-recording/` |
| Enhanced timing stage 1: crossing geometry, estimator and timestamp proof | `check_native_timing.py` | `analysis/timing-estimation/` |
| Enhanced timing capture, confidence, recovery penalties and dual completions | `check_native_lap_timing.py` | `analysis/lap-timing/` |
| Separate Enhanced PB/Hall models, codecs, durable storage and Original compatibility | `check_native_enhanced_store.py` | `analysis/enhanced-records/` |
| Dual live delivery, independent PB/ghost targets, failure isolation and Enhanced challenges | `check_native_enhanced_sessions.py` | `analysis/enhanced-sessions/` |
| Enhanced settings/migration, presentation clocks, Hall filters and saved finishes | `check_native_enhanced_ui.py` | `analysis/enhanced-ui/` |
| Shared Hall model/codec and isolated storage foundations | `check_native_hall.py` | `analysis/hall-of-fame/foundations/` |
| Durable shared Hall, retained recordings, recovery and process interruptions | `check_native_hall_store.py` | `analysis/hall-of-fame/durable-store/` |
| Physics driver and supporting stages | `check_physics_update.py` | `analysis/physics-update/` |
| Track decoding and initialization | `check_native_track_initialization.py` | `analysis/native-track-init/` |

Choose checks for the changed contract. Gameplay changes require relevant
original-code comparisons. Presentation changes require simulation/RNG isolation
checks and visual inspection; interactive devices/windows also need manual checks.
Documentation-only edits need link, command-reference and source-policy checks.
The game wrapper and rendering audit accept `--jobs 1` if parallel MSBuild workers are unavailable.

The portable pass adds current convention-based save/Resume suites and launches
the real player from a populated copied/moved/renamed installation and a Windows
shortcut. It prepares an isolated player with generated test data for the
[hands-on acceptance](components/portable-player-data.md#hands-on-pass), recording
those results separately. It requires the private asset fixture; a skip is not a
pass. Windows denied-write/ownership checks must run without a filesystem sandbox
that bypasses the fixture's ACLs. Original slot-codec tests remain fidelity
regressions, not save-import or conversion requirements.

CTest skips tests with missing private inputs. `ctest --preset windows-release -L unit`
runs the asset-free native subset. Configure-time `SCR_TEST_ASSET_PACK`,
`SCR_TEST_ADF`, `SCR_TEST_PAYLOAD` and `SCR_TEST_CAPTURE` select local fixtures.
`SCR_TEST_ALTERNATE_ASSET_PACK` adds cross-ADF career checks when a second pack exists.
Python policy/replay/lap/release tests are registered when an interpreter exists.
Window and host-storage checks run serially; rapid atomic-replacement tests can
still expose intermittent Windows access-denied errors, which remain failures.

CTest logs live under the build's `Testing/`; per-suite artifacts use
`test-output/<configuration>/`. Each suite resets only its own output. Direct
Python runs default to `build/windows/test-output/python/`; `SCR_TEST_OUTPUT_ROOT`
overrides that base. CTest does not import assets or refresh detailed wrapper receipts.

A retained pass applies only to its recorded sources, fixtures and executable.
Source moves invalidate earlier receipts. Inspect comparison contents as well as
`status`: a later ordinary game check can replace the combined report without
original comparisons. Game/startup wrappers also retain `original-check-results.json`.
Build success or a report merely existing does not establish comparison coverage.

## Original-code and replay prerequisites

Original-code tests use the matching payload at
`analysis/reference/vesuri/offline-extracted-payload.bin` and locally downloaded
Musashi under `analysis/reference/musashi/`. Verify its pinned files with:

```powershell
& $AmigaPython scripts/prepare_wheel_oracle.py
# Explicit download, only when pinned files are missing:
& $AmigaPython scripts/prepare_wheel_oracle.py --download
```

The lock is `setup/musashi-source-lock.json`; checks do not normally download it.
After preparing prerequisites, configure/build/test with `windows-oracle`.
[Research setup](research/reverse-engineering.md) covers payload mapping, external
references and captures. Cockpit/replay wrappers also need their retained capture
fixture and authored-control provenance; none is required to play the native game.

An interactive drive cannot be compared against an unrelated captured Practice
seed. Differential replay needs the exact race-entry state and controls.
Interactive recordings contain controls/traces but do not export that seed;
session tests export their own seeds. See [recordings](../tools/README.md#recordings-and-comparisons).

## Repository hygiene

```powershell
& $AmigaPython scripts/check_repository_assets.py --worktree
& $AmigaPython -m unittest discover -s tests/unit -p 'test_*.py'
git diff --check
```

The asset checker reads indexed blobs, including forced additions; `--worktree`
also checks non-ignored source. The hook must be enabled per checkout. CI runs
source policy and synthetic Python tests on Linux. Windows CI uses the Release
presets to build the player/tools, run asset-free CTest checks and validate the
staged release without local artwork. Original-code checks use local fixtures.
Original media, packs, saves, extracted data, built binaries and RE databases
stay local. Only the pinned README screenshots may be tracked; the launcher
logo exception applies to the release EXE, not to tracking its PNG.
See [third-party notices](../THIRD_PARTY_NOTICES.md) for provenance and licence scope.
