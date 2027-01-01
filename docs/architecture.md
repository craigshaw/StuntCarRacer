# Native architecture

The player is compiled C++17 in a Windows event loop, with native input, audio
and software rendering. The disk-derived pack supplies data to native decoders.
Its retained original code bytes are never executed; 68000 execution belongs
only to separate verification executables.

## Runtime ownership

| Layer | Main sources | Responsibility |
| --- | --- | --- |
| `scr_simulation` | `src/physics/`, `race/`, `track/`, sample requests in `audio/` | Fixed-point physics, controls, collision, AI, race rules, restarts and bridge state |
| `scr_audio` | `src/audio/engine_audio.*`, `paula_mixer.*` | Engine interrupt state and four-channel mixing |
| `scr_render` | `src/render/` | Geometry, projection, planar decoding and rasterization |
| `scr_state` | `src/state/` | Recovered-layout adapters, race-stage order, checkpoint/replay I/O |
| `scr_records` | `app/records/`, Hall/Enhanced codecs in `app/persistence/`, `app/race/practice_ghost_target.*` | Original/Enhanced record models, timing values and formats, pinned Practice targets |
| `scr_hall_storage` | `app/persistence/*hall_store.*`, `hall_archive_engine.h`, `app/platform/windows/shared_hall_storage.*` | Separate category archives sharing file locking, recovery and background reads and writes |
| `scr_player_data` | `app/persistence/player_data_layout.*`, `player_preferences.*`, Windows `player_data_ownership.*` | Canonical layout, coordinated selection/display preferences and process-held root ownership |
| `scr_runtime` | `app/assets/`, `menus/`, `presentation/`, digital input and shared race drivers | Initialization, original menus/text/screens, competition helpers and headless linked exhibitions |
| `scr_lan` | `app/session/lan_session.*`, `lan_setup.*`, `app/platform/windows/lan_socket.*` | TCP Host and Join, compatibility, shared setup, ordered inputs, state checks, results and rematches for the player, development tool and replay tests. |
| `scr_game` | `app/session/`, `race/`, `persistence/`, `input/`, `audio/`, Hall browser in `menus/` and `presentation/` | Session handoff, career storage, gameplay orchestration, snapshots, lap recording and Hall completion delivery |
| `scr_host_ui` | `app/launcher/`, Windows launcher/display adapters | Setup, preferences, overlays, image scaling and fullscreen |
| Windows host | `app/main.cpp`, `app/platform/windows/` | Window/event loop, keyboard, XInput and audio device lifetime |

Application components use `scr::runtime`; core algorithms use typed values in
`scr`, and recovered-layout adapters use `scr::state`. Domain-qualified includes
identify ownership without forwarding headers. The compatibility layout preserves
original byte/word semantics but is constructed by native code. `tests/support/`
owns oracle ranges, comparison projections and historical test namespaces;
production neither includes those headers nor links Musashi.

`scr_game` owns career/multiplayer codecs, storage and folder discovery.
`SavedGameFolders` supplies mode-specific readers over shared convention-based
discovery. The chosen folder owns writes, including when copied internal IDs
match; no saved-data conversion, rekeying or folder transaction service is needed.
All player launches use [portable folders](components/portable-player-data.md).
Career and [multiplayer checkpoints](components/multiplayer-checkpoints.md) share
bounded memory-delta primitives while keeping mode-specific formats and validators.
`NativeMultiplayerStore` shares the career writer's serial queue, retries and
departure checks, so both modes' saves cannot race. Its named-game
controller uses the checkpoint adapter; terminal scoring is staged on private memory.

`RaceScene`, presentation poses and `SoftwareRenderer` are shared by live racing
and development replay tools. CMake defines production linkage; `cmake/DevTools.cmake`
and the Native/Oracle test modules define optional tools and isolated test targets.
The install includes the player, RecompLauncher manifest and licence notices. See [development](development.md)
for build trees, fixture requirements and staging.

## Startup and race lifetime

The host [selects one data root](components/recomplauncher.md#storage-selection)
and locks it before reading preferences or writing files. With no overrides, a
read-only check for a valid imported pack in executable-local `recompdata/`
precedes the standalone `data/` default. There is no Windows profile discovery
or saved-data import. Compatible saved-game folders are discovered when sessions start.
The launcher imports assets and saves pending preferences before constructing
`NativeGameSession`. [RecompLauncher](components/recomplauncher.md) uses the
same import and Play paths with an explicit root. Its setup step exits before
window creation. Only `--play` bypasses the native launcher. Interactive failures remain recoverable
in the native launcher. The session owns
menus, race preparation and return; `RaceScene` advances the race and captures
presentation frames. See [assets](components/assets.md) for initialization order
and [sessions](components/sessions.md) for progression and persistence boundaries.

## Independent clocks and views

| Clock | Rate / contract |
| --- | --- |
| Gameplay | Fixed 120 ms updates; never enlarged to catch up |
| Wheel/engine interrupt state | 50 Hz |
| Audio output | 48 kHz stereo on a separate Windows worker |
| Host presentation | Targets 60 frames per second |

Input is polled by the presentation loop and latched until gameplay consumes it.
Both driving presets use the same five digital bits; Modern clears the original
acceleration latch on gas release. Navigation policy is independent of driving.
Stalls use bounded fixed-step catch-up. Pause and overlays preserve the fractional
tick and require held input to be released before racing resumes.

Presentation consumes retained snapshots. Alternate views and interpolation use
private state and cannot affect later gameplay, RNG or saves. The
[presentation contract](components/presentation.md) covers history, views and audio;
[simulation](components/simulation.md) records the less obvious state dependencies.

[Enhanced timing capture](components/enhanced-timing.md#independent-timing-capture)
observes native crossings independently of ghost buffers. Its measurements do
not change the original clocks or race outcomes. Separate Enhanced PB/Hall models,
codecs, storage and live delivery are implemented. Category-specific PBs and pinned
Enhanced rivals use elapsed movement playback. The player defaults to Enhanced;
versioned preferences select Original or Enhanced clocks and Hall categories.
Immutable frame-local timing keys align clock presentation with the car without
affecting simulation; development/original-code paths retain Original defaults.

## Fidelity contract

Gameplay preserves arithmetic, operation order, wraparound, RNG consumption and
transition behaviour. Differential tests evolve original/native states independently;
original outputs never reseed native execution. Passing finite scenarios establishes
only their declared projections and harness boundaries, not exhaustive equivalence.

Original-code checks cover menu, preview and cockpit pixels plus many geometry,
visibility and ordered draw-command paths. The world rasterizer has native coverage
rules. Universal Amiga world-pixel identity, custom-chip DMA/blitter timing, analog
audio filtering and cycle-exact host input/display timing are not claimed. Busy
delays use measured PAL timing; rendering cost, bus contention and incidental idle
polling RNG advances are not reproduced.

The faithful baseline remains selectable. Future camera, aspect, filter and graphics
options belong to presentation. [Computer Link](research/computer-link.md)
has a [native race driver](components/computer-link.md) and a test-only paired
oracle. [MultiplayerMenu](../app/menus/multiplayer_menu.h) separates mode and
gameplay choices. Turn Based uses the named-game controller. Single Race passes
a copy of the shared linked fixture to the session for seat assignment.
Split Screen runs two local seats on one fixed clock. Each camera uses
its own completed frames, cockpit and drawing buffers. The host mixes two
audio streams and draws one shared pause overlay. Device assignments and
points follow each seat between races. The exhibition is separate
from the turn-based championship. [PresentedLinkedRace](../app/race/presented_linked_race.h)
also supports a single local cockpit while both seats advance. The
[two-process replay](components/computer-link.md#reproduce-stage-41) checks
both seats after every exchange with either a pipe relay or
[direct TCP](components/computer-link.md#verify-stage-42). Both LAN peers
use the shared menu and [confirm the selected grid](components/computer-link.md#verify-stage-43)
before any driving input. The [LAN race worker](../app/session/lan_race.cpp)
checks both cars after each step before publishing the local view. A rematch
reuses the connection and returns both players to track selection for a
fresh review. Confirmed points accumulate per seat until leaving Single Race.
The [network playability checks](components/computer-link.md#stage-45--network-playability)
cover delay, shared recovery pauses, aborted races and diagnostic checksums.
[LanPlayer](../app/session/lan_player.cpp) owns a private startup image for
the exhibition. Only Start Hosting opens a listener. Join Game searches
on the selected interface and requires an explicit choice before connecting.
The window consumes confirmed state, local sound and menus without waiting
for peer input. The worker continues pause polls while the Game menu is open.
No LAN session enters the career or turn-based save paths.
Use [verification by change](development.md#choose-verification-by-change) before
altering either boundary.
