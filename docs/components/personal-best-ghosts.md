# Personal-best lap ghosts

Status: implemented local player feature, following the static-track and Draw
Bridge proofs. Career recording, saved targets, Practice drawing, settings,
feedback and confirmed clear share the contracts below. Online records remain
future work; finite checks do not imply universal rendering equivalence.

This guide describes Original PBs. [Enhanced timing](enhanced-timing.md#session-delivery-and-ghost-targets)
adds independent PB storage and targets from the same raw capture, with world-plane
boundaries and time-only results after overflow. Both categories now save live;
the timing selector chooses the displayed timer, private target and clear action
without interrupting either capture. Original / Enhanced Hall rows remain separate.

## Player contract

- Retain one personal best, including its ghost, per career, circuit and
  Normal/Super league. Practice, Single Race and season races feed the same
  target. The fastest eligible human lap wins regardless of its source mode.
  Use career identity, not driver name. Original and Modern controls share the
  target; retain source mode and control preset as recording metadata. Local
  multiplayer recording is deferred: its roster slots do not own career targets.
- Use the original game's lap-start, completion and acceptance rules. Falls,
  recovery, damage and the fuel conditions actually encountered do not add new
  eligibility restrictions. Compare original completed-lap times; ties retain
  the existing best. Record the human player's car, not an AI opponent. Opponent
  contact is part of a league lap, not an added reason to reject it.
- Record improved laps automatically in both modes, including while ghost
  display is off. An incomplete attempt cannot replace a best; a later race loss
  or quit does not discard an already accepted completed improvement. Observe
  completion while racing rather than waiting for a successful race exit.
- Playback remains Practice-only. Ordinary Practice selects its target at
  each lap boundary and keep it fixed throughout that attempt. An improvement
  becomes the target on the following lap. Fade after the ghost's recorded
  finish; restart at the player's next lap boundary, without looping or waiting
  at the line. A faster league lap becomes the target for the next Practice lap.
- Pause freezes playback. Changing visibility does not reset playback: enabling
  it midway through a lap reveals the ghost at the corresponding elapsed time.
  A ghost has no collision, audio, gameplay effects or bridge occupancy.
- Draw Bridge bests may come from different bridge conditions. Preserve the
  recorded trajectory and live bridge behaviour; temporarily suppress the ghost
  around an incompatible crossing, as described below.

Ghost bests are independent of Hall of Fame ranking. Every eligible completed
human lap from Practice or a league race can now enter the shared archive even
when it is slower than the private PB. Local multiplayer has Hall capture without
career PB ownership. See [shared Hall completion delivery](shared-hall-of-fame.md#completion-delivery).
The Hall browser can also pin an exact rival for a whole isolated Practice
challenge; that target is independent of the private best and its lifecycle.
Recording must not invoke scoring, progression or legacy save encoding.

## Settings and feedback

Ghost display defaults to on in Practice, with a persistent toggle in the
existing host settings. The Practice pause menu shows the target and separate
career PB, with a confirmed Clear career PB action for the current circuit/league.
Clear removes both the best time and its recording, regardless of which mode
produced them. In ordinary Practice it removes the active PB ghost; a pinned Hall
rival remains. It suppresses that partial lap's PB eligibility until the next
normal boundary, while owner-neutral Hall capture continues.

Show the same brief new-personal-best notice after an improvement in Practice,
Single Race or a season race. Competitive races record laps without displaying a ghost. Keep
feedback in host presentation rather than changing original cockpit artwork.
A continuously displayed ahead/behind delta and mid-Practice target changes are
deferred. Hall rivals are chosen through the Hall browser. Recording remains automatic independently of display
visibility.

## Recording and playback

Use a compact movement recording rather than a second simulation or a dump of
`RaceFrame`. Capture position, orientation, lap-boundary information, recovery
cuts and the additional body/wheel information established by the rendering
proof. Retain neighbouring samples around a crossing so playback endpoints can
be aligned to the game's crossing information.

Movement timestamps follow the existing gameplay/presentation timeline, not
wall-clock time or displayed lap-clock digits. Keep the original completed-lap
time separately for ranking. Crossing corrections and the internal updates in
recovery sequences must be covered by the timing proof; sample count alone does
not establish the lap time. Cut at recovery discontinuities instead of blending
across the circuit. Evaluate smoothing against the same displayed timeline as
the player's view, including its existing one-update latency.

Recordings need format, track-content and gameplay-rules identities, league,
career ownership, completed time, source mode and control-preset metadata. Source
mode is provenance, not a separate target key. A presentation-only change should
not invalidate a recording solely because the executable changed.
Derive explicit duration and sample bounds from the game's timing and recovery
behaviour before fixing the codec. Full simulation memory, original assets and
the development control CSVs are not the player ghost format.

Store best time and recording as one durable replacement, independently of
season checkpoints and the Hall of Fame. Reuse the storage guarantees in
[sessions](sessions.md): bounded validation, immutable write jobs, recovery and
atomic replacement. Failed writes retain the latest in-memory best and the last
good file; do not report a completed save before the worker completes. Clearing
must drain or invalidate pending writes so an old job cannot restore the target.
Preserve unreadable or unsupported files rather than silently overwriting them.

### In-memory recording and timing integration

`app/race/lap_recording.*` owns compact movement samples, original completed
times, career/track/league keys and immutable best targets. `NativeGameSession`
owns the in-memory library and binds a recorder when an active career enters
Practice or a league race. Multiplayer cannot bind a private PB adapter. Switching modes or
careers keeps their separate targets. The library is not part of a checkpoint or
Hall bank; separate ghost files restore its targets on race entry.

The recorder observes existing native wheel/frame and timing events. The first
human line event starts a candidate; subsequent accepted events supply the
completed-time snapshot captured before the running clock was cleared. A recorder attached during
an existing lap waits for the next boundary rather than saving a partial lap.
Completed improvements enter the library immediately, independently of later
loss, quit or race-exit handling. Ties retain the existing recording.
The owner-neutral completion is also delivered to the Hall independently of this
filter. PB clearing leaves that capture running and suppresses only the current
partial lap's PB eligibility until the next boundary.

The supported game's clock adds 13 BCD hundredths per update while movement
advances in 120 ms steps. Its line correction adds 0–12 further hundredths when
applicable. Recovery executes two additional timing updates internally. These
rules remain unchanged: ranking uses the accepted packed-decimal time, not
sample count or movement duration. Recovery movement samples share the next
presentation boundary and carry a cut; their extra clock updates are retained
without inventing additional host presentation time.

Neighbouring observations bracket each line event. When consecutive forward
observations lie in adjacent segments, progression and segment length locate a
fractional movement boundary between their poses. Recovery, missing brackets or
other discontinuities use the observed boundary. This geometric interpolation
does not reinterpret the original decimal correction as simulation time. Keep
both the observed and aligned timestamps, progress, correction and recovery flag,
plus samples on both sides of the boundary.

Ordinary Practice selects a shared immutable target at each aligned boundary, after
committing any completed improvement. A short history retains the preceding
displayed attempt across smoothing's one-update latency. `lapGhostPlayback`
queries the same displayed timeline as the camera; repeated, paused and reverse
queries cannot advance it. Recovery poses cut, bridge geometry is deduplicated,
and the bridge guard/fades use recorded source regions and live frame snapshots.
After the recorded finish, opacity reaches zero over 240 ms without looping.
For a Hall challenge, every epoch aliases the same pinned owner-neutral recording
instead of consulting `PersonalBestLaps::best()`. Clearing a PB cannot clear its
epochs or bridge visibility history. No Hall recording is adapted into a private
`GhostLap`, imported as a PB or stored in a career checkpoint.
League recording creates no playback target. Practice rendering consumes this
query when the ghost setting is enabled; hiding it retains baseline world pixels.

Samples retain position, orientation and native contact information, rather
than `RaceFrame`, RAM or assets. Recording metadata includes source mode and a
control-preset bitmask, including a switch during a lap. Practice/league and
Original/Modern still share one ranking key.

The format/capture resource ceilings are 65,536 samples and 64 distinct bridge
shapes per candidate. Overflow abandons only that candidate, preserves a saved
best, shows a recording-limit notice and resumes at the next line event. These
are storage bounds, not changes to original lap eligibility. The original clock
holds its minute digit at nine, so ten minutes is not a validity limit. Movement
duration is bounded by sample capacity times 120 ms, with at most one neighbouring
update on either side. Duplicate timestamps retain internal recovery cuts.

### Saved files and player integration

`app/persistence/ghost_lap_codec.*` encodes version 1 movement/time records with
an explicit race-rules version and the immutable source track-geometry identity.
The content identity hashes payload geometry at recovered addresses
`0x1ef82..0x2f082`, not mutable bridge RAM or the executable. Rendering changes
alone do not invalidate a recording. Changes to movement units or gameplay rules
require an appropriate format/rules version change.

The codec validates owner, track, league, source mode, control metadata, BCD time,
duration, crossing brackets, monotone timestamps, gap bounds, flags and bridge
indices before restoring a target. It stores fixed-width pose bits and compact
shape tables, with no captured memory or original assets. Serialized records fit
inside the store's 4 MiB file bound. A checksum detects accidental corruption;
it does not establish authenticity for a future online leaderboard.

All player launches write Original PBs under
`careers/<label>/personal-bests/original/<track>-normal.scr-ghost` or
`<track>-super.scr-ghost`, beside the checkpoint and independent Enhanced category.
Copy/rename complete folders with the game closed. Matching internal IDs in copies
keep their PB bindings and are selected/written independently; no rekeying or copy
resolution is needed. See [portable data](portable-player-data.md). Storage/session fixtures exercise the same convention paths as the player.
Writes use the existing serial worker. Best time and poses
form one immutable job and one checksummed replacement, with two validated
recovery generations. Loading accepts a good recovery copy; replacement preserves
unreadable files under a damaged-copy name. Unsupported formats/rules/content or
foreign ownership remain intact and block automatic replacement. Failed writes
retain the RAM best and last good file. The existing Retry/unsaved-departure flow applies;
race entry also resubmits a retained improvement newer than disk. Saved status
depends on worker completion.

Confirmed clear drains the worker, removes that key's pending retry job and
deletes its head, backups, temporary and damaged copies. It then removes the
in-memory best and active ghost and cancels the current recording candidate.
The next completed crossing starts a fresh candidate; the discarded partial lap
cannot restore the cleared target. Removing a complete career folder externally removes its private ghosts too.

Display settings version 9 adds `practice-ghost`; versions 1–8 migrate with it on.
F10 Settings previews and applies/cancels the toggle using existing controls.
The Practice Game menu shows the best time and a clear confirmation defaulting
to Cancel. Toggle and menu queries do not restart the target or advance gameplay.
Host overlays show new personal bests in either recording mode, local bridge
suppression, recording-limit and save-failure feedback without changing original
cockpit artwork. The ghost remains silent and non-colliding.

Run `scripts/check_native_laps.py --verify-original` for focused CTest checks,
identified fixtures/results and fresh original-code timing/race comparisons.
Native integration covers all eight tracks in both leagues, internal recovery,
career Practice/league handoffs, multiplayer exclusion and full-memory/RNG
isolation. The retained complete-race fixture supplies three accepted human
laps. A separate authored competitive variant exercises a real native opponent;
its initial conditions are synthetic and it is not compared with the Practice
trace. Unit timing sequences cover replacement in both directions, ties,
partial entry, recovery cuts, bridge suppression, finish fading and overflow.
Results stay under ignored `analysis/lap-recording/`.
Player acceptance additionally reopens a saved league target in Practice, checks
visible pixels in all apertures with smoothing on/off, hides/reveals without a
timeline reset, clears during a lap and records a fresh improvement afterwards.
Its captured entry handoff is authored before driving, not injected midrace;
separate fresh native/session tests cover normal race preparation. Codec/store
tests cover bounds, corruption, recovery, future formats, failed writes, retries,
career isolation and pending-write deletion. UI captures and `practice.gif` stay
beside the identified report.

## Rendering proposal and proof gate

Render a small world-space polygon car in the original opponent's visual style.
Verify the model's dimensions, body origin, wheel placement and pitch/roll
conventions against existing presentation data; the recorded camera/car position
must not simply be assumed to be the centre of a complete exterior model.

The original opponent builder is a visual reference, not a ready-made ghost
renderer: it uses projected wheel footprints, height clamping and a single
opponent painter marker. It does not define a unique rigid 3D exterior. The ghost
shares only its pure tyre-polygon construction, projecting its own recorded axle
supports. It retains recorded jumps and orientation without borrowing live
opponent state, height clamping, admission guards or the recovered line budget.

Start with a cool tint, approximately 30–40 percent opacity, and additional
fading near or overlapping the player's car. Tune these values during the proof.
Resolve the ghost's visible surfaces into its own layer before blending, so
overlapping translucent faces do not accumulate opacity. Omit shadows, effects
and sound in the first version.

Keep the existing ordered world renderer. The proposed composition is world,
visible ghost pixels, then existing foreground effects/cockpit/HUD according to
their presentation ownership. Use the same angular projection, current camera,
clipping and view aperture as the track. Ghost rendering uses independent bounded
storage and cannot change original scene commands or allocation limits.

Capture depth alongside the original ordered road/side fills when a ghost query
requests it. The earlier auxiliary mesh mask left gaps because its projected
triangles did not cover the same clipped boundaries as the recovered painter.
Projected endpoints carry reciprocal forward depth through clipping and viewport
closure. Each fill additionally retains its unmerged source road/side strips in
camera coordinates. Within those strips, inverse angular projection and triangle
intersection give depth; linearly interpolating reciprocal depth across angular
screen coordinates caused false occlusion on banked corners. A merged fill can
span many non-coplanar strips, so fitting one plane to its boundary is insufficient.
The original scanline fill alone owns colour and coverage. Its straight boundaries
and viewport closure can extend beyond the angular strips; endpoint depth remains
there. Later painter commands replace both colour and depth, including when that
differs from a generic nearest-surface sort.
Rejected-line endpoints used for viewport closure retain attributes within the
source segment. A missing depth attribute remains unknown; no constant or nearby
edge fallback can make the complete-coverage test pass.

Distance-dependent drawing also omits road-height samples, including in the
later dense passes as well as the cached far panels. On a banked bend that
simplified surface can rise above the recorded car and falsely hide it. Fills
retain their source segment ownership through merging. A ghost depth query
decodes those segments' full height strips on private presentation state, using
the current frame's track data (including Draw Bridge). Angular intersections
use those strips within the existing painted spans; colour, coverage, painter
order and line allocation stay unchanged. Only ghost queries perform this work.
The ghost retains its recorded path, with no snapping to the simplified road.

Depth metadata is private presentation state and is not serialized by recovered
RAM adapters. Ordinary queries retain their colour path; the ghost consumes a
copied depth layer and its own resolved car layer. No extra painted road pixels,
original line allocation or simulation writes are required. A standalone mesh
depth path remains available only for renderer diagnostics.

### Static-track proof

Run `scripts/check_native_ghost.py` after loading the development environment.
It builds the optional `tools/replay/native_ghost_proof.cpp` entry point, runs
focused CTest checks and retains source/fixture/executable identities with results
and visual previews under `analysis/ghost-proof/`. See the
[tool instructions](../../tools/README.md#static-ghost-rendering-proof).

The proof derives a trajectory from the retained authored lap and exact captured
entry state, checking native updates against the identified retained original
trace. It executes no original CPU code. The same path is sampled twelve updates
ahead of the camera for an illustrative target, not as a distinct faster lap.
These development fixtures introduce no capture requirement for the player.

The exterior is native artwork calibrated against the recovered opponent. Its
low/thin wedge nose faces local +Z, with the tall end at the rear; artwork
orientation does not reverse the recorded heading or pitch convention. A
synthetic flat-support observation of `setupOpponentTrackGeometry` on private
typed state yields a reference footprint 5.0625 world units wide with rows 7.5625
units apart for the default fixture. These are visual calibration measurements,
not a recovered player collision volume or four physical wheel centres. The
body uses a sloping counterpart of the recovered procedural vertices 4..11,
within the middle half of the footprint; paired row supports drive the original
projected tyre polygons. Solid tyre boxes inflated their visible area at oblique
angles, even when the overall car bounds matched. The body stays rigid in world
space; tyre artwork follows the opponent's view-dependent construction, using
the recorded pitch/roll/yaw-transformed supports. Tyres and body resolve into the
same private depth/colour layer before a single blend. The
model contact offset follows flat recorded player driving. Above that calibration,
the retained average suspension-response word supplies a bounded exterior height
allowance; a fixed offset buried the small model when the physical datum dropped
under cornering load. Airborne zero response adds no allowance. This is a visual
adaptation, not reconstructed spring travel or independently articulated wheels.
Pitch and roll rotate in the projection's isotropic space (world Y divided by two),
then restore world Y. Otherwise the half-height projection visibly flattens those
angles. Recorded position/orientation and the durable format remain unchanged;
existing saved ghosts already contain the response word. No live road snap or
trajectory-derived pitch is applied. The model infers no extra cabin or nose from
player suspension lever arms.

`opponent-footprint.json`, `proportions/measurements.csv` and `proportions.png`
retain the observation and opaque comparisons against `buildOpponentCarFrame` at
matched support points, four distances and rear/30-degree/45-degree views. Width
and rear height have bounded pixel checks. Forty-eight separate tyre glyph
comparisons cover the same distances and angles, with a two-pixel width/height
bound; `tyres.png` isolates the wheels from body occlusion. CSV measurements
separate visible tyre pixels from tyre-only pixels. The original procedure changes shape
with view, so a rigid exterior cannot claim exact silhouette identity at every
angle; oblique body/height and suspension articulation remain approximations.
Grounded and airborne previews accompany comparisons with no ghost, an unmasked
ghost and the track-masked ghost.
Named regressions additionally query 80 exact/half-update positions through a
banked turn and 80 through ramp flight in all four apertures. A private observer
keeps the exterior in view; the corner gate requires at least 75 percent of its
silhouette to remain visible. These are fixture-specific visibility bounds,
not a promise that legitimate foreground geometry can never hide the ghost.
`preview-corner.gif` and `preview-jump-side.gif` show these queries; unit checks
verify projected pitch/roll magnitude, unchanged flat proportions, suspension
allowance, angular road depth and continued foreground-wall occlusion.
An additional 52 following-camera queries cover a target 24 updates ahead on
the first bend in all four apertures, requiring over 75 percent visibility.
This catches distance-thinned road falsely hiding the entire car. Unit checks
also place the ghost beyond either original horizontal boundary and require
it to remain visible in the wider apertures.

The proof sweeps every retained update and quarter-update presentation position
in all four apertures, requiring zero painted road/side pixels without depth.
The report separately counts gaps under the ghost and records the static boundary
gate. Depth follows interpolated original painter spans; it is not a claim of
exact physical visibility for all scenes or acceptance of Draw Bridge behaviour.

Checks include resolved single blending, clipping, partial/full road and sidewall
occlusion, ordered depth replacement, clipped-boundary depth coverage, overlap
fade, negative-height interpretation, all four views, zero opacity baseline
equality and repeated/reverse queries. Independently evolved
live scenes compare all 512 KiB of exit memory after further updates, including
RNG. Retained pose/command checks have their declared projection; they do not
claim exhaustive identity of every presentation field. Frame time is measured
for the sampled queries, not promised for all scenes or machines.

## Draw Bridge

The [simulation contract](simulation.md) fixes the update order: the driving
frame captures track geometry before the bridge update. Car occupancy holds
bridge geometry, so matching phase at lap start cannot ensure matching geometry
throughout two differently driven laps.

The live bridge responds only to its existing simulation inputs. Ghost position,
visibility and recorded bridge state never affect it. Do not alter playback
speed, attach the ghost to the live ramp or restore recorded geometry into the
live circuit.

Retain compact bridge-shape snapshots with the movement recording, captured at
the same presentation boundary as its car pose. Compare the actual local ramp
geometry with the live frame's retained bridge snapshot, rather than comparing
phase numbers alone. Distinct phases can share a shape; held geometry and update
history also matter. Compression, matching tolerance and sample representation
remain proof decisions.

| Ghost position and conditions | Presentation |
| --- | --- |
| Away from the affected bridge area | Display normally |
| Affected crossing, compatible geometry | Display normally |
| Affected crossing, incompatible geometry | Fade out locally |
| Clear of the affected approach/crossing/landing | Fade back in |

Playback continues at its recorded time while hidden. Use short fades and a
stable compatibility decision to avoid flicker; repeated render queries must not
advance fade or playback state. A small bridge-conditions-differ indicator
explains suppression. Determine the affected area and transition behaviour from
crossing/landing evidence, not a whole-lap phase mismatch.

### Draw Bridge proof

Run `scripts/check_native_ghost_bridge.py` with the native asset pack available.
The optional `tools/replay/native_ghost_bridge_proof.cpp` entry point constructs
a native league approach, records 512 updates, then exercises matching league
conditions, different Practice conditions and a different phase with equal
crossing geometry. The real opponent starts on the bridge and holds its shape
through the normal AI/occupancy path. Starting positions and initial phase are
synthetic fixture choices; there is no midrace state injection, captured input,
original CPU execution or claim of an earned completed lap.

At the same pre-bridge-update presentation boundary as the pose, the proof
retains the 72 mutable raw geometry bytes and the moving cached sections' flags,
segment identifiers and heights. It compares these values exactly, without using
phase or AI guidance as a compatibility key. Both the dense-near and cached-far
geometry matter. Strict equality is a conservative proof choice; production
matching tolerance and the durable recording format remain separate decisions.

The source trajectory enters its guard on approach segments 49–50 and crosses
moving segments 51–55. After crossing, it remains guarded until two consecutive
source updates report native suspension contact beyond those segments, with no
off-road-side flag. A recovery cut clears the previous region. Mesh clearance
is retained as a diagnostic, not used as a substitute for dense-surface contact.
An incompatible observation latches suppression until the guard clears, avoiding
flashes when shapes briefly match during the crossing or landing. Opacity changes
over 240 ms of the existing presentation timeline. Repeated, paused and reverse
queries evaluate retained transitions without advancing them. Recorded movement
continues unchanged while hidden.

All four apertures at exact and half updates exercise painted-depth coverage,
zero-opacity world equality and ordinary rendering after ghost queries. Paired
scenes finish with identical full 512 KiB simulation memory, including bridge
state and RNG. Reverse and repeated queries against retained snapshots reproduce
the live images. The separate bridge-driving integration and original-code bridge
oracle cover their existing declared contracts; this proof's independent native
trace is a native consistency check, not an original-code comparison.

Identified results, fixture seeds/controls/traces, three previews and
`comparison.png` are written under `analysis/ghost-bridge-proof/`. A private
observer camera follows behind and above the recorded trajectory in each live
world; it never moves either car. Preview captions include a development
bridge-conditions indicator. These camera/caption choices are not player UI.
See [tool instructions](../../tools/README.md#draw-bridge-ghost-proof).

## Implementation sequence and acceptance

1. Prove car placement and occlusion using a recorded trajectory on a static
   circuit. Cover grounded motion, jumps, pitch/roll, crests, sidewalls, recovery,
   camera overlap and near clipping. Select the rendering approach only after
   reviewing its relationship to the actual painted track.
2. Prove Draw Bridge matching, local suppression and reappearance. Include
   different phases with equal geometry, different shapes, occupancy holds,
   release, landing, retained-frame queries and pause. Include a league-sourced
   ghost whose recorded bridge conditions were affected by the real opponent.
   Use the live frame's geometry, never its later simulation state.
3. Integrate recording at Practice and league lap boundaries, Practice target
   selection and original completed-time ranking. Exercise first timed laps,
   crossing corrections, falls/recovery, opponent contact, loss, quit, ties,
   improvement and visibility changes. Prove replacement in both directions:
   league beats Practice and Practice beats league, without changing Hall rules.
   Confirm local multiplayer cannot replace any career's ghost.
4. Add durable storage, settings, feedback and clear behaviour. Exercise write
   failure, recovery, unsupported formats, career isolation, shared control
   presets and pending-write deletion.

At each rendering gate, inspect Original/Extended 4:3, 16:9 and 32:9 with
smoothing on and off. With identical controls, ghost on/off must leave simulation,
RNG, race outcomes and bridge evolution identical. Ghost-disabled rendering must
retain the baseline images. Repeated, reverse and alternate-view queries must
leave simulation, retained frames and future presentation history unchanged.

Use [development verification](../development.md#choose-verification-by-change)
for rendering/view isolation, recorded playback/input clocks, game flow/storage
and affected opponent paths. Production must not include test headers or link
oracle code. Keep proof fixtures and results under ignored `analysis/`, with
source, fixture and executable identities. A retained pass applies only to those
identities and the declared scope, not the whole planned feature.

Shared presentation belongs in `app/presentation/` and `src/render/`, race
orchestration in `app/race/`, persistence in `app/persistence/`, and recovered
observations in `src/state/` where needed. Development entry points belong in
`tools/replay/`; tests follow the existing `tests/` layout.

## Future online records and ghosts

The future goal is an online Hall of Fame and online ghosts shared across
players. This is distinct from the existing Hall shared across local careers.
Keep recordings self-contained with compatibility metadata, and keep target
selection separate from playback so an online source can be added later.

The first version has no upload/download, accounts, online leaderboard, public
record verification or networking. Local checksums establish file integrity,
not authenticity or eligibility for a future online ranking. Online identity,
verification and sharing policy require their own design. Computer Link remains
deferred.
