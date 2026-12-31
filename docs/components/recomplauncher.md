# RecompLauncher support

[Player setup and moving progress](../playing.md#recomplauncher) cover normal
use. The [format 1 manifest](../../recomplauncher.json) ships alongside the
Windows EXE. RecompLauncher expands `{data}` to `recompdata/` in the game
folder. Both modes use the existing [portable layout](portable-player-data.md)
and acquire the same per-root ownership lock as standalone play.

## Storage selection

[Startup](../../app/launcher/native_launch_options.cpp) resolves one complete
layout, independently of the requested window or launch mode. In priority order:

1. `--data-dir <directory>` overrides all other locations.
2. A nonempty `RECOMPLAUNCHER_DATA` selects the supplied directory, even
   before import. Both this and the command-line path support Easy Setup.
3. For ordinary direct launches, probe `recompdata/` beside the executable.
   [The pack loader](../../app/assets/local_asset_pack.cpp) must accept the
   complete pack, including source and payload hashes. Neither a directory
   nor a settings file establishes a valid installation.
4. Otherwise use the standalone `data/` beside the executable.

The probe is read-only. The host locks the selected root before setup,
preference reads or session startup and checks the pack again under that
lock. A busy or unwritable selected root never redirects play to another
folder. No files are copied or merged. Explicit setup and Play modes require
a supplied root, so they never guess where to import or repair assets.

| Invocation | Behaviour |
| --- | --- |
| No arguments | Show the native launcher using the selected layout, even after Easy Setup. |
| `--prepare --adf={input:game} --data-dir {data}` | Check the supplied disk, import the pack and set up preferences without a window. |
| `--prepare --data-dir {data}` | Revalidate the retained pack on an update when the original disk is unavailable. |
| `--play --data-dir {data}` | Use the native Play handler to open the original game directly. Show setup on a missing or damaged pack, unsupported settings or startup failure. |

## Easy Setup

RecompLauncher accepts a single Amiga ADF. The full-file CRC32 values for
the optional verified badge were computed from 901,120-byte files matching
the [source registry](../../setup/adf-sources.json). Quartex (QTX) is
`4f3ce298` and Woodpecker is `2623ffa6`. [Native import](assets.md) enforces
the disk and payload SHA-256 checks even if a previous pack is valid.
Invalid user input emits `wrong-input game` with the reason. Setup reports
errors through the launcher's pipe and exits nonzero, including for busy
or unwritable roots.

The [preparation contract](https://github.com/elripalda/RecompLauncher/blob/v0.95.0-beta.3/docs/DEVELOPERS.md#prepare-your-own-setup-step)
uses `prepare.done` to identify the pack and `folders.game` to locate
`assets/`. With `keeps_copy`, the launcher can omit the entire
`--adf=…` argument. Only the usual imported pack and provenance are retained.
The game requires no source disk for Play.

## Settings and progress

Both launch routes into shared storage use managed preferences, including
the native launcher's Play button and in-game Apply. The
[preference writer](../../app/launcher/native_display_settings.cpp)
uses `SCR display 13` with default bindings and `SCR display 14` with custom
bindings. Both expose all aspect ratios and `translucent-roll-cage` for
in-place edits. Use the native Controls tab or F10 to edit the four mapping
lines. Managed version 12 files also accept the new key
appended before the first launch after an update. Earlier settings default
to translucency on. Before first launch, the launcher can write
just the edited keys. The reader completes these from native defaults and
validates them in native order. Unknown, duplicate or invalid first-run keys
fail validation. Damaged versioned documents retain the interactive recovery
path. Standalone keeps the older compatible header where possible.

Keep the three [save locations](https://github.com/elripalda/RecompLauncher/blob/v0.95.0-beta.3/docs/DEVELOPERS.md#saves)
in order. Restores map them by position.

1. `careers/` includes private bests, ghosts and recovery copies.
2. `multiplayer/` includes each named championship and its recoveries.
3. `hall-of-fame/` includes both timing categories, indexes and ghost objects.

The launcher handles backup, optional cloud sync and conflict prompts. The
game never migrates standalone saves. Settings (including last-used folders),
assets and development recordings stay out of the save list.

## Verification

Use the [Release presets](../development.md#build-test-and-stage).
`player_data_layout_tests`, `player_data_ownership_tests`,
`native_launcher_tests` and `native_display_tests` cover priority, missing and
damaged imports, coexisting roots, settings and startup. `recomplauncher_setup_tests`
runs the actual EXE with manifest arguments, the environment override and
a private ADF. `release_policy_tests` checks the
manifest contract and clean distribution. Validate the shipped JSON against
the [launcher schema](https://recomplauncher.com/schema/recomplauncher.json).

For a local check, use **Settings → Bring Your Games → Pick a Folder** on
a separate clean install. An unlisted build can be added without updates.
Confirm Full Support, Easy Setup, direct Play and settings in both directions.
Use generated progress for a single upload, download and conflict prompt.
Do not ship player folders or the original disk.
