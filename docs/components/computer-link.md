# Simultaneous multiplayer implementation plan

**Stages 1–3.5** cover the original protocol, the native two-driver simulation,
[local split-screen](../playing.md#split-screen) and a common multiplayer
entry point. **Stages 4.1–4.5** verify two-process racing and exercise
delay, failure and recovery in a diagnostic player. **[Stage 4.6](#stage-46--player-integration)**
brings [LAN Single Race](../playing.md#computer-link---lan), results and
rematches into the installed game on the feature branch. Championships for
both simultaneous modes remain in Stage 5.

Read the [race findings and original-code tests](../research/computer-link.md),
[setup protocol](../research/computer-link-setup.md) and
[competition rules](../research/computer-link-competition.md) before changing
these boundaries.

## What Stage 1 changed

| Observation | Design consequence |
| --- | --- |
| An original machine drives one human and reconstructs the other from a 28-byte update. | Give each driver a full player context. Reuse the opponent's geometry and contact code. Keep the linked update separate from the LAN protocol. |
| Placement and recovery exchange two frames without reading two ordinary driving inputs. | Synchronise at the original exchange points. Track when each seat actually consumes controls. |
| A bridge hold can depend on which car is local. | Keep two mutable track states for the reference implementation. Test a shared-road policy separately if needed. |
| Role `0x80` owns the late initial countdown, an exact tie and post-race results. | Assign stable roles before placement. Record them in replays. Keep the original outcome authoritative even when Enhanced clocks are visible. |
| Two drivers occupy the cars and 2–8 people can share the seats. | Separate roster IDs from machine roles and input devices. Start with two drivers. Preserve the existing turn-based championship. |

## Stage 2 — Two human drivers, headless

[LinkedRace](../../app/race/linked_race.h) runs one competitive exhibition
from a fresh `startNativeGame` image and a [fixture](../../app/session/linked_fixture.h).
No menu, device, network, account or save is involved. Supply an original
track ID (0–7), league, both presets, remaining damage positions (0–10)
and optional saved RNG words. The default seeds come from game startup.
Seat 0 is role `0x80` / driver 11 and seat 1 is role `0x40` / driver 10.
Both start with fresh time banks. No prior totals or career records carry in.

```cpp
auto game = scr::runtime::startNativeGame(pack);
scr::runtime::LinkedRace race(*game.memory, {});
race.step({}); // First placement exchange.
race.step({}); // Second placement exchange.
race.step({{{1}, {2}}}); // Independent accelerator and reverse inputs.
```

### Exchange contract

- Call `step` once per exchange. Check each seat's `phase` for the next
  operation. Placement has two exchanges at startup and at each lift.
  One driver can keep driving while the other is placed. Each seat owns a
  [native simulation](../../src/state/native_race.h), mutable road and caches,
  controls, audio and particle events, interrupt state and frame history.
- Each input carries the five drive bits, pause and quit. Pending actions
  survive placement until that seat reads controls. Modern gas follows the
  held input. A driving update advances 120 ms and six separate 50 Hz wheel
  and engine updates. Placement and fade waits are counted separately.
  The initial pair of swaps accounts for six wait periods in total, with
  another six pending at the fade. These are counts at the original
  boundaries. Split Screen completes both placements before showing the grid.
- [Both cars](../../src/race/linked_exchange.h) are captured before either
  receive. The [adapter](../../src/state/linked_exchange_adapter.h) imports
  segment and progress first. Off-grid lookup has its own opponent update.
  After the remaining fields arrive, each perspective computes footprint,
  distance, contact and geometry. Suspension consumes the resulting forces
  once. The native exchange uses typed fields with synchronous delivery.
  Serial framing, retries and corrupt packets stay in the original-code test.
- The optional read-only observer sees `nearRoad`, `received`, `scene` and
  `timed` for each seat. Capture a viewport at `scene`, using the saved
  early progress and opponent position in `frame` for near-road lines.
  Capture mutable bridge geometry there too. Effects and bridge animation
  run afterwards. The observer can be omitted entirely.
- Pause arms for one pass. Once paused, `step` returns false until `resume`.
  Send retirement through the input so the original wheel and off-road
  gates apply. The exhibition uses role `0x80` as the exit authority.
  `result()` publishes a single reconciled result, including both perspectives'
  outcome bits, points, damage, times and record fields. The seat images
  retain their individual exit states before result transfer. Further steps
  return false. Construct a new race from the unchanged game for a rematch.
  No points or records are persisted.

### Verification

[Native-only tests](../../tests/integration/native_linked_race_tests.cpp)
compare both seat orders with and without an observer, exercise input
latches and run a three-lap finish and a Draw Bridge lift and wreck.
The [paired original comparison](../research/computer-link.md#reproduce-the-original-code-checks)
also covers both leagues on all eight circuits, two independent recovery
scripts, pause, collision forces, scoring and controlled boundary cases.
The player still offers the existing local routes only.

## Stage 3 — Local split-screen

[SplitScreenSession](../../app/session/split_screen_session.cpp) handles local
seats and builds a private exhibition from the validated payload on every
start. The multiplayer menu owns the track, league and control presets.
`SplitSeries` keeps the devices and points for Player 1 and Player 2 until
leaving Single Race. Neither the saved championship nor career memory supplies
racing state. Both simultaneous modes share score rows, **Race Again** and
**End Session**. The result reads the original outcome and points. There is
no record submission, championship scoring or ghost capture.

- [Windows input](../../app/platform/windows/drive_input.cpp) polls all four
  XInput indices. Each fresh A or Enter press takes the highlighted vacant
  seat, falling back to the remaining one.
  Two keyboard joins use disjoint fixed layouts. Other assignments use the
  bindings for each seat's preset. A rematch starts after track selection
  and release of held controls. A disconnect during results or setup frees
  only the affected seat, even if a new controller takes the same index.
  During a race, device loss freezes the pair until a replacement joins.
  The host Game menu and focus suspension stop the clock for both seats and
  clear pending input. Resume advances immediately and masks each held
  action until its release, independently of the other driver. Back/View
  goes through the linked retirement gates.
- [SplitScreenRace](../../app/race/split_screen_race.cpp) completes both
  placement exchanges, then samples both input latches and advances a single
  120 ms clock. Each [RaceScene](../../app/race/race_scene.cpp) owns its own
  cockpit memory, near-road geometry, previous and current frames and drawing
  buffers. The scene observer snapshots the camera, car and mutable bridge
  before effects. After the exchange, the HUD, wheel timeline, particles and
  audio commands complete each frame. Rendering never advances the clock.
- Auto resolves each viewport separately. A 16:9 client stacks two 32:9
  views. Clients at least 8:3 use adjacent views, giving two 16:9 views on
  a 32:9 display. Explicit views retain the original aspect and scale rules.
  The overlay covers both views. Two independent audio players mix at 3/8
  gain each. Muting still advances both players.

### Verification

[native_split_screen_tests](../../tests/integration/native_split_screen_tests.cpp)
replays the Little Ramp finish with no drawing, each camera alone and both
draw orders. It checks both complete gameplay memories, controls, scheduling,
selected engine and wheel state and the result against a separate headless
pair after every exchange. The contact and Draw Bridge fixtures exercise
visibility and recovery. The menu route covers synthetic keyboard and pad
states, release, reassignment, retirement and rematches. The audio test
compares the output sample by sample with two standalone players across mute.

The test output includes BMPs of the menus, single views and composed Windows
views, plus offscreen draw and scaling timings. Live checks still need two
physical controllers, Alt+Tab, a disconnect during play, monitoring both
engines and measuring frame delivery on a real display. The paired original
comparison covers the simulation. It does not compare host pixels or latency.

## Stage 3.5 — Shared multiplayer menus and race setup

The player presents Single Player and Multiplayer at the opening. It keeps the
original unselectable third row in the underlying opening model so the recovered
input bounds and the RAM used as the checkpoint baseline are unchanged.

| Route under Multiplayer | Behaviour |
| --- | --- |
| Turn Based | Continue, New Game and Browse Saved Games according to availability. An open game retains its championship, Practice and saved-game actions. |
| Split Screen → Single Race | Choose track, league and both presets. Assign local seats once. Race Again returns to track selection. |
| Computer Link - LAN | Host or join, then use the shared gameplay and setup screens. Both drivers review and confirm. |
| Championship under simultaneous modes | Disabled until Stage 5. Use the same championship rules and save format for local and LAN sessions. |

[MultiplayerMenu](../../app/menus/multiplayer_menu.cpp) owns the mode chooser,
gameplay choices and editable [LinkedFixture](../../app/session/linked_fixture.h).
The [session controller](../../app/session/native_multiplayer_session.cpp)
passes a copy of the confirmed fixture to the selected session. Device IDs,
key bindings, connection details, draw settings and audio stay local. Back
unwinds one menu at a time. Held input must be released across transitions.

Turn Based keeps its version-1 checkpoint, folder selection, recovery files,
writer and departure checks. Neither exhibition has access to that writer.
Switching modes must preserve a suspended matchup or report, including RNG,
damage, driver order and unacknowledged results. Explicitly loading a named
game still updates its normal last-played metadata.

**Verification.** The saved-session tests perform a split-screen detour under
both navigation policies, compare the multiplayer file tree and settings and
resume the same championship. For cross-build checks, preserve the previous
build's `native_multiplayer_saved_session_tests/matrix` directory outside the
CTest output before rebuilding. Run the new test executable with the asset
pack, a new output directory and the preserved matrix as its third argument.
It copies the 32 fixtures, checks restored memory at home and at the matchup,
and compares the encoded checkpoints after close. The source saves stay
untouched. See [development checks](../development.md#choose-verification-by-change).

## Stage 4 — LAN through Computer Link

The player route is **Multiplayer → Computer Link - LAN → Host Game or Join Game**. After pairing,
the host controls the shared gameplay menu and Single Race setup. The guest
sees the same selections. Both players confirm their own controls and readiness.
Each PC uses its own verified assets, cockpit and audio. Treat the original serial routines as the rules
reference. A native connection has explicit versions, length limits, deadlines
and disconnection handling.

1. **Complete.** Verify deterministic replay in two separate processes before adding sockets.
2. **Complete.** Implement Host and Join by address, compatibility checks and session identity.
3. **Complete.** Connect the common gameplay menu and confirm the same fixture on both peers.
4. **Complete.** Run races with local presentation, shared results and a rematch handshake.
5. **Complete on the feature branch.** Exercise delay, pause, loss, divergence
   and discovery. Check playability on two Windows PCs and correct the
   host's presentation pacing.
6. **Integrated on the feature branch.** Connect the installed game's menus,
   settings, devices, display and audio to the verified session. Repeat
   [physical play checks](#verify-stage-46) on this build before release.

### Stage 4.1 — Two-process replay

The [test controller](../../scripts/check_linked_sync.py) launches two
[native processes](../../tests/integration/native_linked_peer.cpp) with
separate locked data folders. Each starts the game from a verified local
import and reads only its own numbered controls. Both run `LinkedRace` for
both seats. [PresentedLinkedRace](../../app/race/presented_linked_race.cpp)
captures both cockpits in Split Screen and only the local one here. P1 draws
every exchange in 4:3 with no smoothing. P2 skips one draw in three and
alternates smoothed 16:9 and 32:9 views with a translucent roll cage.

At startup and after every exchange, compare the [five checksums](../../app/race/linked_sync.cpp)
in fixed seat order. The first covers the fixture, exchange count and complete
result. Each seat contributes its gameplay memory and a separate checksum
of the driver state, including input latches, placement, exported car, wheel
and engine state and pending effects. Fields outside RAM use explicit
little-endian encoding. Device clocks and camera buffers stay local.
Only after agreement does the controller relay the other driver's numbered
mask over a pipe. There is no transfer of race state or correction on drift.

The Quartex and Woodpecker payloads differ in 49 bytes. Ten at `0x1c09d`
are reset at startup and compared normally. In the checksum copy only,
zero the remaining 39 bytes of loader and preview data at `0xe716` (2),
`0xe71b` (1), `0x5c966` (8), `0x5ce94` (5) and `0x64383` (23).
Fail if any differ from that process's fresh startup image. The original
memory stays untouched. Both RNGs and the two mutable roads remain covered.

| Fixture | Exchanges | Required outcome |
| --- | ---: | --- |
| Little Ramp | 1,614 | Three laps, 1,612 driving updates each. P1 wins, P2 takes fastest lap, points 2–1. |
| Contact and wreck | 788 | 38 exchanges with contact, 786 driving updates each. |
| Draw Bridge | 444 | P1 needs another placement while P2 drives. Updates 440 and 442, then a wreck. |

The test also flips one forwarded accelerator bit in two separate runs.
It must detect P2's latched input after the first placement and P1's memory
after exchange 166. An unexpected exit or a later mismatch fails the test.

### Reproduce Stage 4.1

Run from the repository root with the local packs used by the
[native tests](../development.md#choose-verification-by-change).
CTest uses the selected build for both peers and reuses the primary pack
if the alternate is missing. The final command requires both imports and
different build configurations.

```powershell
. .\scripts\env.ps1
cmake --build --preset windows-release --target native_linked_peer --parallel 1 -- /nr:false
ctest --preset windows-release -R '^native_linked_sync_tests$' --output-on-failure
cmake --build --preset windows-debug --target native_linked_peer --parallel 1 -- /nr:false
& $AmigaPython scripts/check_linked_sync.py --guest build/windows/Debug/native_linked_peer.exe --require-cross
```

The last command writes `build/windows/test-output/linked-sync/report.json`
with executable, pack, script and input hashes, process IDs, checkpoint
trace hashes, results and fault detections. The temporary data roots are
discarded. This accelerated offscreen replay checks agreement on one PC.
It does not measure input latency, real-time scheduling or network behavior.

### Stage 4.2 — Host and Join by address

[LanHost and LanSession](../../app/session/lan_session.cpp) connect exactly
two peers using [Windows TCP sockets](../../app/platform/windows/lan_socket.cpp).
Host binds one explicit IPv4 address and closes the listener after pairing.
Join uses the host's address and port. Run the blocking session operations on
a worker. The host waits up to 120 seconds for a guest. Connect, the entire
handshake and each subsequent exchange each have a five-second deadline.
Partial reads and writes share the operation's original deadline.

1. The guest (P2) sends Hello with session zero. Both introductions specify
   the seat, rules revision, normalized fresh game checksum and local preset.
   Each process loads its own verified pack. Quartex and Woodpecker use the
   same normalization as Stage 4.1. No files, RAM or bindings cross the link.
2. The host (P1) checks the guest, generates a nonzero 64-bit session ID and
   sends an Offer with its own introduction and a compatibility check.
   Both peers build a temporary Little Ramp grid with the two chosen presets.
   They compare all five checksums before placement and after the 155
   forward/reverse exchanges used in the [original grid test](../../tests/oracle/computer_link_oracle.cpp).
3. The guest verifies the Offer and returns its own check in Confirm. The
   host compares the response and sends Accepted. Discard both test grids.
   A refusal carries a reason code. A disconnect or timeout ends the attempt.
   Each new pairing gets a new ID.

Protocol 5 uses a 24-byte little-endian header with `SCRL`, protocol version,
message type, body length (four bytes each) and session ID (eight bytes).
Each phase has an exact body size, at most 120 bytes. Bump the protocol
for incompatible framing or message order, and the rules revision for
simulation or scoring changes. The ID identifies a session. There is no
authentication or encryption. Use Computer Link on a trusted LAN.

### Try Host and Join

Build `native_lan` on each development PC. Each command reads that PC's
own asset pack. Replace the sample address in both commands with the host's
IPv4 address, or use `127.0.0.1` in two terminals on one PC.

```powershell
cmake --build --preset windows-release --target native_lan --parallel 1 -- /nr:false

# On the host
.\build\windows\Release\native_lan.exe host 192.168.1.20 28600 analysis/assets/stunt-car-racer.scr-assets original

# On the guest, after the host reports listening
.\build\windows\Release\native_lan.exe join 192.168.1.20 28600 analysis/assets/stunt-car-racer.scr-assets modern
```

Check for the same session ID and ordered presets, with P1 and P2 on
opposite machines. The lobby exchanges heartbeats until someone presses
Enter. Append `--check` to both commands to verify one heartbeat and exit.
Host port `0` asks Windows to choose a port. Join needs the printed number.
Add [shared setup](#try-shared-setup) to continue past the lobby.
This tool is excluded from the player installation.

### Verify Stage 4.2

```powershell
. .\scripts\env.ps1
cmake --build --preset windows-release --target native_lan native_linked_peer --parallel 1 -- /nr:false
ctest --preset windows-release -R '^native_lan_(session|sync)_tests$' --output-on-failure
cmake --build --preset windows-debug --target native_linked_peer --parallel 1 -- /nr:false
& $AmigaPython scripts/check_linked_sync.py --lan --guest build/windows/Debug/native_linked_peer.exe --require-cross
```

The [session test](../../tests/integration/lan_session.py) pairs native tools,
then changes individual fields during the handshake. Both peers must refuse
incompatible settings, data, simulation or framing. It also checks early
disconnect and a stalled partial header.

The three Stage 4.1 replays use direct TCP loopback with both input pipes
closed. The host selects each track through the shared setup menu. The guest
learns the track over TCP. Both processes drive the confirmed race and
a full rematch on the same connection. The observer checks every state
and result against the other process and the first race. The mixed-build run writes
`build/windows/test-output/lan-sync/report.json`. Its `trace_sha256` values
can be compared directly with the pipe run. These are accelerated scripted
races with scripted choices. They do not measure two-PC latency.

### Stage 4.3 — Shared setup and readiness

The [setup controller](../../app/session/lan_setup.cpp) uses the same
[MultiplayerMenu](../../app/menus/multiplayer_menu.cpp) as Split Screen.
Both peers start on the gameplay screen. The host navigates Single Race
and selects the circuit and league. Each seat controls only its own preset.
Championship stays disabled. The [development window](../../tools/replay/lan_setup_window.cpp)
draws the last agreed menu while a worker handles TCP. Only a fresh key press
can confirm. A press queued against an older revision is discarded.

1. Exchange seat, display name and the fresh saved seed at `0x636b8`. Keep
   the original exhibition defaults, including ten damage positions per
   driver. Names label the players in setup. No saves or device bindings
   enter this session.
2. Each round carries the session ID, round, revision, seat and a menu
   command. Both peers validate authority, apply the same commands and
   compare their complete menu state. Returning to edit or changing settings
   clears both Ready votes, even when an edit and a vote arrive together.
3. On review, each peer constructs its own selected `LinkedRace` before
   placement. The 120-byte comparison includes page, cursor, review and
   readiness flags, driver names, track, league, presets, damage, seeds and
   all five starting checksums. A difference ends setup.
4. With both votes on the same revision, the host sends Start with the
   revision and a checksum of the agreed state. The guest validates it and
   acknowledges the same values. Only then can the session expose
   `confirmedFixture()` or accept numbered race inputs. Both peers must
   support protocol 5, including link pauses and cumulative result receipts.

### Try shared setup

After [building the tool](#try-host-and-join), run these commands in two
terminals. For two PCs replace both loopback addresses with the host's LAN
IPv4 address. Use a local pack and a driver name of 1–12 letters, digits,
spaces or hyphens on each PC.

```powershell
.\build\windows\Release\native_lan.exe host 127.0.0.1 28600 analysis/assets/stunt-car-racer.scr-assets original --setup Alpha
.\build\windows\Release\native_lan.exe join 127.0.0.1 28600 analysis/assets/stunt-car-racer.scr-assets modern --setup Bravo
```

| Key | Action |
| --- | --- |
| Host Enter | Choose Single Race, then open review. This leaves both players unready. |
| Host arrows | Move between Track and League with up/down. Change the selection with left/right. |
| Left or Right on review | Change your own controls. C also works in setup and review. |
| Enter on review | Mark yourself ready or withdraw your vote. |
| Host Backspace | Return to editing or the previous page. |
| Esc | Leave the connection. |

Both windows go straight into the [race](#play-a-lan-race) when both
players are ready. For an unattended check, append `--check` after both
names. Each driver retires in turn across a race and rematch.

### Verify Stage 4.3

```powershell
cmake --build --preset windows-release --target native_lan native_lan_setup_tests native_linked_peer --parallel 1 -- /nr:false
ctest --preset windows-release -R '^native_lan_(session|setup|sync)_tests$' --output-on-failure
```

The [setup test](../../tests/integration/native_lan_setup_tests.cpp) checks
all circuits, league changes, both presets, readiness withdrawal, simultaneous
edits, premature input and the handoff to the first race exchange. Its CTest
output contains both players' menu images. The session test also changes
individual fields in transit, including the grid and final Start message.
The [mixed-build replay](#verify-stage-42) exercises setup before each race.

### Stage 4.4 — Live LAN races

Each [race controller](../../app/session/lan_race.cpp) runs both cars from
the agreed fixture. Only the local cockpit and audio are presented. A worker
runs two placement exchanges and then one exchange every 120 ms. Socket
waits leave the last confirmed image on screen. A late step resets the
deadline to avoid a burst of catch-up physics.

1. The guest submits its five-bit mask, retirement and pause flags. The
   host returns both seats in order. The guest checks its own echoed input.
   The [session](../../app/session/lan_session.cpp) checks the session ID,
   fixture revision, exchange and poll number. A pause freezes both cars
   but still advances the poll number so old packets cannot resume play.
2. Both peers apply the ordered inputs and compare all five Stage 4.1
   checksums and the finish flag after **every exchange**. The next input
   and the new cockpit frame wait for agreement. A mismatch ends the session.
3. The host sends a 56-byte result with revision, exchange count, match
   checksum, exit, outcome, winner, fastest driver, points, damage and
   the two updated 32-bit totals. Both peers compute the totals independently.
   The guest checks it against its own result and echoes it. The host
   confirms once and waits for the guest's matching receipt before showing
   results. A dropped connection never counts as a retirement.
4. Both peers compare numbered votes. Two votes or a host edit reopen track
   selection on a new revision. Both clear the old grid, inputs, results and
   Ready flags. A fresh review and two Ready votes are required before Start.
   Totals carry through edits and reset on leaving Single Race.

### Play a LAN race

For the **diagnostic tool** use [Host and Join with `--setup`](#try-shared-setup) on two PCs for
independent controls. Loopback works for testing, but switching windows
during a race pauses the one losing focus.

| Control | Action |
| --- | --- |
| W/S and A/D or arrows, Space | Accelerate/brake, steer and boost. |
| XInput | Steer with the left stick or D-pad. Use up/down for Original or RT/LT for Modern. Boost with A or RB. |
| P or Start | Toggle your pause. Both cars wait until both players release their pauses. Focus or controller loss sets your pause. |
| R or controller Back | Request retirement under the normal race rules. |
| F or M | Toggle local smoothing or mute local audio. The title shows the current smoothing setting. |
| Up/Down, then Enter on results | Choose Race Again, withdraw a vote or end the session. |
| Host Backspace on results | Return both players to track and league selection. |
| Esc | Leave the session. An unfinished race gets no score. |

### Verify Stage 4.4

Run the [LAN tests](#verify-stage-43) and [mixed-build replay](#verify-stage-42).
The same controller runs the interactive and scripted races. The TCP report
records both revisions and `rematch_verified` for each fixture. Compare its
traces with the [pipe baseline](#reproduce-stage-41). The three-lap Little
Ramp race and rematch must each agree at all 1,615 checkpoints including
the grid and finish. Contact and Draw Bridge exercise wrecks and unequal
placement schedules. The setup test also covers shared pauses, deliberately
divergent car state, retirement and both results images. The session test
alters controls, checkpoints, scores and votes in transit and replays old
input across a rematch.

### Stage 4.5 — Network playability

The clock keeps the current input on the same 120 ms step. A late step
completes once and the clock starts a new interval. There is no catch-up
burst or extra tick of input buffering. After two ticks (240 ms) the
window shows **Waiting for connection**, keeps the last confirmed view
and stops audio. The next ordered poll carries a stall flag from either
peer. Both discard queued driving commands, hold the cars and ask for a
fresh **P** or **Start** from each driver. Neither can resume play alone.

One five-second deadline covers the entire exchange, including all fragments,
checksums and any result handshake. Esc can cancel a blocked read. Transport
loss, orderly departure and disagreement have distinct end screens. Rejoin
with a new connection. A disagreement logs the revision, exchange and first
differing checksum on the detecting PC. No state repair, AI substitution,
championship scoring or save writes occur. A loss during the last receipt
can leave one PC with a confirmed exhibition result and the other without
confirmation. Neither can start a rematch on the broken connection.

#### Optional discovery

Append `--advertise` to the host command while waiting for a guest. On the
other PC run `native_lan.exe find LOCAL_IP` with that PC's own IPv4 address.
The listener reports candidate addresses and TCP ports for two seconds.
Join explicitly as usual. Discovery never bypasses compatibility checks.
The ten-byte advertisement contains only the magic, version and TCP port.
It uses UDP 239.255.111.83 port 28601 on the chosen interface with TTL 1.
Loopback trials use local unicast. Direct IP needs no discovery traffic.

#### Verify Stage 4.5

Run the [race checks](#verify-stage-44) and then the following from the
repository root on a Windows desktop.

```powershell
. .\scripts\env.ps1
& $AmigaPython tests/integration/lan_play.py --exe build/windows/Release/native_lan.exe --pack analysis/assets/stunt-car-racer.scr-assets --alternate analysis/assets/stunt-car-racer-woodpecker.scr-assets --output build/windows/test-output/Release/lan-play.json
```

Omit `--alternate` to use one import. The relay drives two hidden windows
on loopback and requests paints at nominal 60 Hz. It covers focus loss and
overlapping pauses, 3–17 ms of jitter per message, a 155 ms late input,
a partial header held until both peers wait, cancellation, a silent timeout,
a dropped result commit and a divergent P1 memory checksum. It checks
that a single resume cannot move the cars. The relay simulates delayed
delivery and stream loss above TCP. It cannot measure physical packet loss,
actual monitor latency or multicast across a router.

#### Two-PC trial

Build the same Release tool for both drivers, then run
`./scripts/stage_lan_trial.ps1` to create `build/windows/lan-trial.zip`.
Extract on each PC inside its portable game directory, or put that PC's own
`stunt-car-racer.scr-assets` beside the trial executable. On a trusted LAN
run `host.cmd` and then `join.cmd`, entering the host's IPv4 address on both.
The trial uses TCP 28600. Keep both windows focused.

1. Complete three laps, compare results, vote for a rematch, then swap
   hosts. Try smoothing on and off. Note steering feel and the network type.
2. Pause both drivers, release one, then the other. Briefly interrupt the
   link if possible. Check both drivers must confirm recovery after a stall.
   Disconnect during another race and check for an unscored exit.
3. Keep `host.log` and `join.log` before running the launchers again. Compare
   session IDs and result lines. Each timing line gives the revision,
   driving steps, missed 120 ms intervals, link pauses, exchange mean/max
   in ms and two sets of sample count/mean/max in ms. `paint_ms` starts at
   the local poll. `input_ms` starts at the first control change consumed
   by that poll. Both end at the first completed window paint using the
   confirmed frame pair. Smoothing can add a tick before the full effect
   is visible. The two PCs do not need synchronized clocks.

The trial uses the player's offscreen buffer and targets 60 Hz independently
of network updates. `refresh_ms` gives the count, mean and maximum interval
between local presentation ticks. `over_25ms` counts intervals longer than
25 ms. These measure window scheduling, not physical monitor refresh. Leaving
or disconnecting during play logs `partial` timing data without a result.

#### Release criteria

| Phase | Contract |
| --- | --- |
| Join | Check protocol and rule versions, compatible physics and track data, roles, both presets, initial state identity and session ID. Refuse incompatible peers before starting. Never transfer disk images, packs, arbitrary memory or save files. |
| Ready | Exchange names, agreed seeds and fixture data. Both reconstruct the start and confirm the same initial gameplay digest. Exclude local bindings, display settings and device clocks. |
| Racing | Identify each input by session, fixture, exchange and seat. Reject stale, duplicate, out-of-range or wrong-seat input. Preserve held and latched semantics. Compare periodic digests of explicitly serialized gameplay fields, including pending effects and both RNG states. |
| Waiting | Continue presenting the last complete state while waiting for required input. Never guess a finish or substitute AI. Pause both on a sustained stall, focus loss or device loss. Offer resume by agreement or abandon without a scored result after connection loss. |
| Finish | Confirm the host result and fixture identity once. Treat deliberate retirement separately from transport loss. Rematches start a fresh fixture and discard old input. |

**Trial outcome.** Keep same-step lockstep for the player. On two Windows
PCs the diagnostic host recorded a confirmed Little Ramp finish after 1,562
exchanges (0–3). The 1,560 driving steps averaged 6 ms per exchange, peaked
at 22 ms and had no missed steps or stalls. After buffering cockpit paints,
the host driver reported the shimmer gone. A separate partial run of 807
steps had no misses or stalls, with 5,818 presentation intervals averaging
16 ms and peaking at 21 ms. These are host measurements from the trial
tool. They do not establish guest latency or whole-race timing in the
installed player. Retain the fault relay and two-process checks for changes
to transport, pacing, simulation or scoring.

### Stage 4.6 — Player integration

[LanPlayer](../../app/session/lan_player.cpp) runs inside the native
[multiplayer session](../../app/session/native_multiplayer_session.cpp).
The player needs no trial executable, command line, or separate asset copy.
The original opening's serial path stays unused. See the
[player instructions](../playing.md#computer-link---lan) for controls.

- Enumerate active local IPv4 addresses. Prefer an interface with a gateway
  and allow explicit selection, including loopback. **Start Hosting** binds
  the chosen address on TCP 28600 and advertises by default while listening.
  Turning advertising off, or failing to start it, leaves direct IP available.
  **Join Game** searches the selected network for two seconds. The guest
  explicitly chooses a candidate or types a host IP. Discovery never joins
  on its own. Back cancels a search, connection attempt or wait.
- A worker owns the socket, protocol 5 session, private simulation and
  120 ms clock. It publishes agreed setup revisions, the local cockpit,
  confirmed audio and results. The window keeps rendering from completed
  frames. Each driver uses the bindings for the agreed preset and their own
  view, smoothing, cage and audio settings. No binding data crosses the link.
- The Game menu, focus loss and controller loss suspend driving while the
  worker exchanges holds. After a sustained stall each PC must resume.
  Disagreement or loss stops the session. Leave Race abandons the match.
  A deliberate retirement follows the original scoring rules. Both votes
  or a host edit reopen track selection. Returning to the
  lobby or mode chooser leaves local careers, saved games and records alone.
- The player sends Player 1 for the host and Player 2 for the guest in the
  existing protocol's name fields. The development tool still accepts test
  names. Only Turn Based offers saved career names when creating a roster.

#### Verify Stage 4.6

Run the [Stage 4.5 checks](#verify-stage-45) and the following from the
repository root. The player test needs loopback TCP 28600 and UDP 28601
free. Run it separately from other LAN trials.

```powershell
cmake --build --preset windows-release --target native_game native_lan_player_tests native_split_screen_tests native_multiplayer_saved_session_tests --parallel 1 -- /nr:false
ctest --preset windows-release -R '^native_(lan_player|split_screen|multiplayer_saved_session)_tests$' --output-on-failure
cmake --install build/windows --config Release
. .\scripts\env.ps1
& $AmigaPython tests/integration/lan_player.py --exe "dist/Stunt Car Racer.exe" --pack analysis/assets/stunt-car-racer.scr-assets --alternate analysis/assets/stunt-car-racer-woodpecker.scr-assets
```

The [integration test](../../tests/integration/native_lan_player_tests.cpp)
drives two complete game sessions through the opening menu, cancellation,
discovery, direct IP, player labels, preset selection, readiness and withdrawal,
pause, resume, scored retirements, a rematch, setup changes and unscored
departure. It captures screens in the preset's `native_lan_player_tests`
output. The [full replay checks](#verify-stage-44) cover natural finishes
and matching simulation digests through a rematch.

The [installed player check](../../tests/integration/lan_player.py) starts
two hidden copies in temporary data folders. Omit `--alternate` to reuse
one pack. It drives the Windows menus, pause, Race Again and End Session. It then
rejoins by IP through a loopback relay, holds a partial message, checks
that both drivers must resume and drops the link while the host is paused.
It uses 127.0.0.1 and 127.0.0.2 on TCP 28600.

**Before release**, repeat the two-PC test with the installed player on both
machines. Complete a race and rematch, swap host and guest, try direct IP
and discovery, interrupt a controller, pause via focus loss and disconnect
during driving. Compare results and check both cockpits and steering feel.
Use the diagnostic trial for detailed timing logs. The installed game does
not create trial logs.

## Stage 5 — Championships and additional displays

Enable **Championship** alongside **Single Race** in both simultaneous modes.
Use one competition controller for Continue, New Championship, Browse Saved
Games and progression. A host should be able to resume the same competition
on this PC in Split Screen or over LAN. Reassign seats when changing modes.

Port the ordered pair schedule, driver changes, two-track series, bonuses,
four-championship reset and post-race reporting. Cover all roster sizes, F1,
name and binding ownership, and the minutes-based prior-total rule. Use a
separate versioned checkpoint with the roster, series and fixture counters,
pending matchup, damage, RNG and exactly-once results. The local machine or
LAN host owns saves. Exclude device slots and network session identity.
Never reinterpret the existing [local multiplayer checkpoints](multiplayer-checkpoints.md).
Decide competitive record eligibility before enabling writes. Add dual-monitor
presentation using the local two-view path and test unplugging one screen.

## Stage 6 — Internet play, subject to LAN results

Add Internet under Multiplayer only after testing. Reuse the gameplay choices,
race setup and championship controller after connecting.

Measure wide-area latency and jitter before selecting prediction, rollback or
host corrections. Account for irreversible audio, reports and saves on replay.
Discovery services, matchmaking, relays and original-hardware interoperability
are independent projects. None is required to play locally or on a LAN.
