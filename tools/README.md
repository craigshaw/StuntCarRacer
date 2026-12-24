# Development tools

`SCR_BUILD_DEV_TOOLS` builds the Windows viewer and headless native replay runner
from `replay/`. They share production code and are not installed with the player.
Normal player controls are in [playing](../docs/playing.md).

## Viewers

Run these from the repository root:

| Mode | Launch | Inputs |
| --- | --- | --- |
| Fresh Practice | `.\scripts\start-native-race.ps1 -Track 0` | Local asset pack; no capture |
| Recorded replay | `.\scripts\start-native-replay.ps1` | Retained capture and authored controls |

For repeat Practice sessions, add `-QuickLaunch` to use the existing Release
viewer and asset pack without building or running development checks. It works
with `-TrackDraft`. Omit it to rebuild or import an ADF. `-SkipBuild` still
runs the checks.

The direct viewer starts paused. Drive with arrows/WASD, Space for boost, or
XInput stick/D-pad, triggers and A/RB. Acceleration is latched until braking.
Focus loss or controller disconnection pauses and requires explicit resume.

The viewer targets 60 Hz. The top right shows FPS rounded to the nearest
whole frame and the average and longest gap between scheduled redraws over
the last second. Amber flags a gap of 25 ms or more (the target is 16.7 ms).
Pause to see the peak gap and slow frame count for the drive. Timing
ends when the runner copies the frame to its window. It excludes monitor
scanout, paused time and extra window repaints. Physics runs every 120 ms.

On closing Practice, the latest drive's `frame_timing` summary includes
`max_at_update`, the physics update at the end of the longest gap. Look in
`analysis/native-startup/window-report.json` or, with `-TrackDraft`,
`analysis/little-ramp-prototype/window-report.json`.

| Action | Direct driving | Recorded replay |
| --- | --- | --- |
| Pause / resume | P, Escape, controller Start | Space |
| Reset / seek | R or controller Back/View: fresh race | Left/Right: tick; Home/End: start/end; timeline: scrub |
| Smoothing | I | I |
| Wireframe | F2 | W |
| Audio | M toggles mute | Silent playback |

`-Track` accepts 0–7. Replay supports `-Paused -StartTick 272` and `-ExactTicks`.
The replay shortcut is `replay/Watch Native Replay.cmd`; original-game emulation
tools live separately in [research/](research/README.md).

### Little Ramp prototype

Open stock Little Ramp with `.\scripts\start-native-race.ps1 -Track 0` to edit
it for the current session. To keep edits between launches, open a working copy
of the raised-crest draft. Run the copy command once from the repository root.

```powershell
New-Item -ItemType Directory -Force analysis/little-ramp-prototype | Out-Null
Copy-Item tools/replay/tracks/little-ramp-raised.txt analysis/little-ramp-prototype/my-little-ramp.txt
.\scripts\start-native-race.ps1 -TrackDraft .\analysis\little-ramp-prototype\my-little-ramp.txt
```

1. Click **Edit Draft** or press **E**. Click a piece on the
   16×16 map or use **PgUp / PgDn** to follow the course. The lower panel
   shows the selected piece’s grid cell, type and elevation profile.
2. Select a teal road piece. The graph follows the map from left
   to right. For vertical roads, **Top** is on the left and **Bottom** on the
   right. Both ends show the adjoining piece number and height. Drag the left
   end of **J16** (piece 18) and the right end of **I16** (piece 19) follows.
3. **Drag across the map** from **J16** to **F16**, or click the first piece
   and **Shift-click** the last. Pieces 18–22 share a single graph with 41
   points. Teal handles mark the joins. Drag a point to edit it
   or **Shift-drag** the middle up to make one long hill. The change tapers
   towards both ends. Shift-drag an end for a slope to the opposite end.
   The 3D preview updates as you drag. Click one map piece to edit it alone.
4. For a single slope, click **Apply Gradient** (**G**), type the start
   and end heights and choose **Constant** or **Smooth transition**.
   **Enter** accepts the preview and returns to the editor.
5. Choose **Test Drive** (**Enter**) to drive the complete draft from the grid.
   **Test Jump** (**J**) gives you a rolling start about four seconds before takeoff.
   Both tests save all edits to a supplied `-TrackDraft` file.
6. **Test Section** (**T** or controller **Start**) tries the selected road
   without saving. Press **R** to retry or **Esc** to return to the editor.
   **Back** leaves the editor and discards edits since the last Test Drive
   or Test Jump.

#### Test a section

Select a piece or stretch, or finish a gold preview in **Reshape road** or
**Draw road**. Press **T** before applying it. The car rolls towards the first
piece in lap order, whichever way you made the selection. The runner aims
two pieces back and uses the track's restart rules to find a safe approach.
Tight bends can mean starting farther back. The jump gap is read-only.

The header shows the starting square and your current position. Keep
driving past the section or press **R** to retry from the same rolling
start. **Esc**, **E** or controller **Y** returns to the same selection,
preview, control points and undo history. Testing a section never applies
the preview or writes to the draft.

#### Draw a section

In **Edit Draft**, choose **Draw road** (**D**). You can start without a
selection. Drag from a teal road square through the grid and finish on
another road square. On the original layout, try **P4 → M7 → M10 → P13**
in either direction.

- Watch the map and 3D preview as you drag. Gold shows the fitted road so
  far, green shows a suggested finish and grey shows the old road. Green
  dots mark possible joins. Release on one to finish.
- To compare endings, release on an empty square. Hover over green dots
  to preview each route, then click one to finish. You can also drag from
  the white square to continue. Drag back over your line to erase it.
  While drawing, **Backspace** or right-click removes one square. **C** clears the line.
- **Exact match** follows every painted square. **Rounded corners** stays
  within one square of your line. **Wider turns** allows up to two squares,
  including where you join a fixed bend. Small blue squares show your line
  when the fit changes it.
- Once the road reconnects, click the gold road between the two fixed
  squares to add a white control point. You can also drag directly from
  the gold road. Blue dots show available destinations while you hold the
  mouse down. The other points stay fixed as the map and 3D preview update.
- Release on a blue dot to keep the new shape. An invalid drop leaves the
  previous shape intact. Right-click a point to remove it without moving
  the road. **Step back** (**Backspace** or **Z**) undoes each refinement
  before removing squares from the original stroke.
- Press **Enter** to apply or **Esc** to cancel. The new section stays
  selected for elevation edits. **Z** undoes the edit and **Y** redoes it.
  **Test Drive** drives the new route and saves it to your open draft.

Keep both ends on the same side of the start line and jump. Leave room for
turns and avoid crossing other road. The rest of the circuit stays fixed.
The new road follows the old elevation profile stretched to fit. New bends
bank automatically. **Test Jump** uses the underlying corner layout.

Draw road, Reshape and Lay pieces raise the outside edge and lower the
inside edge by up to 19 height units each, matching Little Ramp. The road
rolls into and out of a bend by at most two units per sample. Short approaches
and quick changes of direction can give a gentler bank. **Flatten** changes
the centre height profile and keeps the bank.

#### Reshape a stretch

1. Select a stretch. On the original layout, try **P4** to **P13**.
   Choose **Reshape road** (**V**) or drag **P9** straight out to **M9**.
2. Click anywhere between the gold squares to add a white control point,
   or drag directly from the gold road. Blue dots show possible destinations.
   Drag **O7** to **M7** after the first move. **M9** and both ends stay put.
   The map and 3D preview update together. Grey shows the original route.
3. Right-click a point to release it without changing the road. **Step back**
   (**Z** or **Backspace**) undoes one change. Dropping on red leaves the
   last shape intact. **Esc** cancels the entire reshape.
4. **Apply shape** (**Enter**) keeps all changes as one edit. The white
   points disappear and the stretch stays selected. **Z** undoes the
   whole reshape and **Y** redoes it. **Test Drive** saves and drives it.

You can also click a point and then a blue dot. The road may swing past
a point to line up with the next turn. The grid, jump, partly selected
banked bends and drops, and all road outside the selection stay fixed.
Try including a whole bend or releasing a nearby point for more room.
The grade stretches between controls and new bends bank automatically.
**Test Jump** still uses the underlying corner layout.

To slide an entire section instead, choose **Move stretch** inside **Reshape
road** before previewing a shape. This allows the surrounding road to move to
reconnect the section, including the grid when sliding a whole side.

#### Move a corner

Drag a **gold handle** outside a bend to a gold outline. The map and 3D
preview show the new road before you release. Try these moves from the
original layout.

- Drag the bottom left from **A16** to **B15** or **C14** to raise the bottom straight.
- Drag the top right from **P1** to **O2** or **N3** to bring the right straight in.
- Drag the bottom right from **P16** to **O15** to move both sides at once.
  This handle can reach all six layouts.

The bends reconnect automatically. The two sides can move in by at most
two squares in total, keeping the jump fixed. Only movable handles appear.
Road cells still select elevations. **Esc**, right-click or dropping outside
the outlines cancels a drag. **Z** undoes the entire move and **Y** redoes it.
**Test Drive** and **Test Jump** save the layout with the draft.

**Move straight ↑** (**M** or left stick) still moves **K16** to **K15**.
This leaves out P11, D16 and C12. The draft keeps the original piece numbers
and all edits on omitted pieces. Each new join takes the next piece's entry
height. Use **Restore layout** (**M** or left stick) to bring back the
original circuit with your edits.

#### Build road

Press **B** or choose **Lay pieces** in **Reshape road** before previewing
a move. Choose **To jump** to rebuild the road from
the start line to E10, or **To grid** to rebuild from the landing ramp's
exit back to the grid. **Tab** switches runs and discards the preview.
The grid and the jump stay fixed.

1. Click a gold piece to cut from there, **Remove last** (Backspace) to
   remove one piece, or **Clear stretch** (**C**) to start at the first cell.
   For a quick example on the original layout, choose **To jump** and click
   **F16**. The suggested shortcut leaves out four pieces.
2. The white square shows the next cell. Add a **Straight** (**↑** or **S**)
   or turn **45°** (**← / →**). On diagonal headings the straight button
   becomes **Diagonal**. Square-on approaches also allow **90°** bends
   (**Shift + ← / →**). Both halves of a bend move together.
3. Teal shows a suggested way to reconnect. Click a teal piece to accept
   through it, or **Join road** (**J**) for the whole suggestion. Try another
   turn if the builder cannot find a route. The circuit must fit the 16×16
   grid and 100-piece limit, avoid overlaps and meet the exit heading.
4. **Apply road** (**Enter**) accepts the complete preview, including any
   teal suggestion. **Esc** cancels. The new stretch starts with a constant
   gradient between the ends and automatically banked bends. Use the elevation tools to
   shape it. **Undo** (**Z**) restores the previous run and its heights.

Use **Test Drive** for the new circuit. **Test Jump** saves the whole draft
but uses the underlying corner layout for its recorded drive. Its steering
only fits those layouts. Custom roads show piece numbers in lap order.
**Restore layout** brings back the original pieces, stored height edits
and draggable corner handles.

#### Select a stretch

On the original layout, click **J5** after the landing and **Shift-click F9**
before takeoff. All 41 road pieces share one graph with 366 points.
The same selection on row 15 spans 38 road pieces and 339 points.
Selections follow the road around the jump. Try **L3** to **P6** to include
the top bend and the join between **P3** (piece 44) and **P4** (piece 1).
Moving either end of that join moves the other. **Apply Gradient** keeps
the start and end in driving order if you select the pieces in reverse.

For the two lower bends, click **P10** and **Shift-click E10**. Pieces 7–32
share 227 points on one graph. Follow the descent through the **bottom-right
bend** at P15 and O16, the start straight and the bottom-left bend. The
graph shows the road centre. Both edges move together to keep the banking.
On the original track the centre drops from 234 at P10 to 40 at K16.
Press **G** to replace the entire profile with one slope.

To edit just the **bottom-left bend**, click **D16** and **Shift-click C12**.
The graph spans 67 points on pieces 24–30, including both banked approaches.
The first piece sets the graph direction for the whole selection. Start at
**J16**, extend to **D16**, then **B13** and the arrow keeps pointing left.
Start a new selection at **B13** and it points right. The **white dot** on
the map marks the selected point or ramp lip. Hover over the graph to trace
the road without changing your selection. Dragging keeps the dot on the
point you're moving.
Try **Shift-dragging** a point on **A15** (piece 27), then **Smooth** and
**Test Drive**.

#### Apply Gradient

Try selecting **K16** through **E10** and pressing **G**. Set **Start** to
43, press **Tab** and set **End** to 70. These are road centre heights in
driving order, so K16 stays the start even if you selected E10 first.
Each box sits at its end of the graph. The white map dot follows the active
box. Type a height or use **↑ / ↓** for one unit and **Ctrl + ↑ / ↓** for
1/32 of a unit. The preview rounds to the nearest 1/32.

- **Constant (C)** spreads the change evenly across the whole selection.
- **Smooth transition (S)** starts and finishes level, with the steepest
  slope in the middle. Both options replace interior pins and joins.

Check the graph and 3D preview. The editor flags any adjustments needed
to keep the bank within its limits. **Esc** cancels. **Apply Gradient**
(**Enter**) accepts the whole change as one undo step. Test Drive or Test
Jump saves it to a supplied draft file.

On a controller, click the right stick to open Apply Gradient. Use D-pad
left/right to switch ends, up/down for height, **X** to switch slope,
**A** to apply and **B** to cancel.

#### Shaping the road by hand

Each join has one shared point. Moving only the centre gives a rounded hill
or dip. Drag past the graph to expand its scale. Both edges must stay between
ground level (16) and the car's height limit (1,000). On the bank, both edges
move together and the editor shows the available centre height range. At A15
this is 35–981. The limits also apply to automatic points and can restrict
very low or high grades. Spread steep climbs over several pieces to ease them.

Orange points are pinned. Select one and click **Unpin** to let it follow
the slope again. **Unpin all** (**U**) releases all
orange points in the selection in one step, keeping the teal joins intact.
Right-click or **Delete** clears a single point, including a shared join.

Select one teal piece or a stretch and use the buttons below the preview.

- **Smooth (S)** draws a curve through the orange pins and both ends.
  It recalculates the internal joins without overshooting the pins. With
  no orange pins it curves through the existing joins, keeping hills built
  from joins alone. Try setting a crest on piece 20, selecting pieces 18–22
  and pressing **S**.
- **Flatten (F)** removes interior pins and sets a uniform grade between
  the two ends. Equal ends give a level road.

Both keep the end heights fixed and undo in one step. Generated points
stay unpinned. Editing a point by hand restores ordinary interpolation to
the nearest pins or joins on either side. Press **S** again to refit the curve.
Edited slopes use 1/32-unit heights. To remove the whole-unit steps in an
older climb, select the same stretch and press **F** for a straight grade
or **S** to keep its hills. Check the shape before saving with Test Drive.

**Shift + PgUp / PgDn** extends or shrinks the selection. Use **[** and **]**
to move along the graph, **− / +** or **← / →** to adjust by five units, or
**Ctrl + ← / →** for single units or **Ctrl + Shift + ← / →** for 1/32 of a unit.
**R** resets the selected piece or stretch, including its shared ends.
**Undo** (**Z**) and **Redo** (**Y**) cover one step or a whole drag, even
after a test. **↑ / ↓** select **Takeoff** (G8) and **Landing** (I6), which
still use steps 0 through 4. The road at F9 and J5 blends into the ramps
without moving the lips. The gap at H7 stays read-only.

On a controller, **Y** opens the editor and **LB / RB** cycle through pieces.
Hold **Y** while pressing **LB / RB** to extend or shrink the selection.
D-pad up/down selects points on teal pieces or the ramps elsewhere. Left/right
adjusts height. **X** tests the jump, **A** starts a full drive, **Start**
tests the section and **B** goes back. In the cockpit, **P** pauses.
**R** retries a section from its in-memory copy. For other drives it
reloads the draft file if one was supplied.

Test Jump follows the current layout with the original heights from the grid
through the join into E10 so the recorded steering reaches the handoff. Later edits, including
points inside E10 and the jump, remain active. The lap clock and recording
include the approach.

Ramp-only drafts keep `little-ramp-v1`. Centre-only edits of up to four
five-unit steps keep `little-ramp-v2` (for example, `straight 20 3` raises
the centre by 15). Larger or freeform edits use `little-ramp-v3`.
Each row such as `point 20 4 13` gives
the displayed piece and point numbers, both starting at 1 in driving order,
then the signed offset from stock. A join between editable pieces saves once as
the next entry. When a shape needs extra heights, `little-ramp-v4` adds
`auto` rows with the same numbering and units for unpinned interior samples.
`little-ramp-v5` allows the banked section (pieces 25–29). Fractional
points and new shapes with `auto` rows use `little-ramp-v6` with exact
decimal offsets, for example `point 27 1 18.1875`. Edits stored on pieces
9–16 use `little-ramp-v7`. Each offset is relative to the original centre
height at that point on the descent. Edits on pieces 1–6, 33, 37 and 40–44
use `little-ramp-v8`. The 44 / 1 join saves as the entry to piece 1. Existing
exit records at E10 and L3 keep their old numbering for compatibility.
The one-square bottom move uses `little-ramp-v9` with `bottom-row 15` after
the two ramp settings. Other moved layouts use `little-ramp-v10` with
`bottom-row` (14–16) and `right-column` (N–P). Restoring the original layout
saves the earliest format that supports the remaining edits. The runner reads
v1–v13 and restores the rounded samples behind old `auto` rows.
Custom roads from `little-ramp-v11` onwards use `to-jump` and `to-grid` directions.
`S` and `D` advance a straight or diagonal, `l` and `r` turn 45° and `L`
and `R` turn 90°. Internal height keys keep the original 44 pieces separate
from new road. These keys can differ from the displayed lap numbers.
From `little-ramp-v12`, the `road-details` flags identify the reshaped runs
and retained banked turns and drop. Drafts with generated banks use
`little-ramp-v13`. Each `bank` row stores a piece key and the signed offset
of the left edge from the centre at each sample in lap order. Old drafts
keep their original geometry, including flat bends outside a local edit.
With `-TrackDraft`, drive recordings go under `analysis/little-ramp-prototype/drives/`.
Practice runner drives cannot submit player records.

Each square moved shortens both repeated straights and removes one flat
diagonal from the private Little Ramp record. The native parser rebuilds
the grid, distances and geometry for 44, 41 or 38 pieces. Draft keys use
the original 44 piece identities across all layouts. Test Jump trims eight
straight-ahead inputs per square before steering into the first bend.

The draft adjusts the compact height profiles used by both road edges of
the ramps (profiles `0x29` and `0x2a`, runtime addresses `0x1f557`
and `0x1f563` for the supported pack). The native track builder constructs
the road from that private copy, including the geometry for the preview.
For elevation edits, the runner packs the active lap's profiles into the
private native height table before race initialization. Once the track has
been decoded, extra edge profiles can use the packed track records in that
private copy, stopping before the difficulty tables. If either edge
spans more than 127 units or has fractional differences between samples,
both use the native 16-bit height format. The editor keeps the original
sample count. On fractional strips, wheel contact interpolates the same
five fractional bits used by the renderer and rounds once to 1/256 of a
unit. Stock races retain the original wheel interpolation. At either
ramp, the shared change tapers to zero at the lip. Both
edges move equally to preserve banking. The distant mesh retains pins and
shaped profiles so shallow hills and dips survive simplification. A long
grade can use more than the original 29 distant sections. Drafts with
edits use larger drawing buffers in the same cockpit view. The distant road
can leave the screen and come back into view on a later bend. Where distant
panels overlap, the nearer road or wall hides the farther one. The driver
and interpolated camera both check the adjoining road when a bend runs
through the corner of a cell occupied by a different part of the lap.

Build `native_replay_viewer` and `little_ramp_draft_tests` with the Windows
Release preset and run `ctest --preset windows-release -R little_ramp -V`.
The native test covers J5–F9 gradients, wheel contact, long climb visibility,
the 44 / 1 join, the jump, timed laps and crane recovery across all six layouts, with previews,
cockpit images and traces under `build/windows/test-output/Release/little_ramp_draft_tests/`.
The Python UI test uses a disposable draft in a hidden viewer. It checks
single pieces and stretches, shared joins, terrain tools, corner drags, drawing,
reshaping, road building, undo/redo, reset, saved edits, the recorded jump
approach, temporary section drives, retries and returning to the same preview.

## Crossing estimation proof

`scripts/check_native_timing.py` builds `native_timing_proof` and runs its CTest
alongside asset-free `crossing_estimation_tests`. It compares progress and full
fixed-point world-plane intersections, validates native timing-cell geometry in
all tracks/leagues, audits recovery timestamps and checks observer isolation.
The wrapper requires the retained authored three-lap capture and controls; CTest
can run the asset-only portion when the capture is absent. Captures remain
development inputs, with no effect on normal native startup.

Results, raw CSVs, the method decision and identified receipts live under
`analysis/timing-estimation/`. `--configuration Debug` writes a separate Debug
receipt; `--skip-build` requires matching identities. This is stage 1 of the
[Enhanced timing plan](../docs/components/enhanced-timing.md). Its chosen arithmetic
is shared with live capture, separate Enhanced records/targets and the player UI.

`scripts/check_native_lap_timing.py` verifies stage-2 capture through unit and
native integration CTests. It covers dual timing metadata without a ghost
recorder, explicit recovery accounting, buffer overflow, confidence and unchanged
native state/records/RNG. Receipts live under `analysis/lap-timing/` with a
separate Debug directory selected by `--configuration Debug`. It requires the
retained authored replay; the native CTest can run fresh asset-only cases when
the replay is unavailable.

## Shared Hall storage proofs

`scripts/check_native_hall.py` builds focused model/codec/storage CTests and
`native_hall_storage_proof`, using disposable data under ignored `analysis/`.
The proof launches two hidden writers, checks retry deduplication and lost
updates, and verifies OS lock release after terminating its own lock-holder
child. No real Hall, career, settings or asset files are read or written.

The generated `run-as-second-user.cmd` must additionally be run while logged
into another Windows account for a real cross-account check. Then run
`scripts/check_native_hall.py --collect-account-proof` from the original account.
Reports check distinct user SIDs and matching executable/source identities and
remain explicitly pending until that step passes. No accounts are created and
no credentials are collected. Full durable storage and player integration are
outside this first proof; see the [component contract](../docs/components/shared-hall-of-fame.md).

`scripts/check_native_hall_store.py` checks the durable shared store and its
owner-neutral ghost codec, along with private PB codec/recording regressions.
`native_hall_store_proof` runs two real merge workers starting with stale empty
observations, then terminates owned child writers at seven transaction stages.
It checks recovery, retry deduplication and usable referenced ghosts. Reports,
logs and disposable data stay under `analysis/hall-of-fame/durable-store/`.
This proof covers process interruption, not power loss or another Windows login;
the foundation account proof remains separate. Player completion delivery is
checked by `scripts/check_native_laps.py --verify-original`; the Enhanced Hall
filter and timing presentation are covered by the Enhanced UI checks below.

`scripts/check_native_enhanced_store.py` verifies separate Enhanced PB/Hall
models, codecs and storage, with Original regressions. It builds
`native_enhanced_store_proof` and reruns the Original process proof. Each uses
two hidden owned writers and seven process-termination boundaries, checking
recovery, duplicate retries and usable ghost references in disposable namespaces.
It also checks private PB recovery, category isolation, millisecond ties and
time-only results. Source/fixture/executable receipts, logs and data live under
`analysis/enhanced-records/`, with a separate Debug directory selected by
`--configuration Debug`. Real player data, power loss and a real second Windows
account are outside this proof.

`scripts/check_native_enhanced_sessions.py` checks stage-4 dual delivery,
independent private PBs, category-specific playback and pinned Enhanced Hall
challenges. It covers fresh track/league contexts, complete authored fixture laps,
time-only restore, four independent write-failure routes and safe continuation.
Receipts live under `analysis/enhanced-sessions/`, with separate Debug output via
`--configuration Debug`. See the [timing plan](../docs/components/enhanced-timing.md#session-delivery-and-ghost-targets)
for capture and continuation scope.

`scripts/check_native_enhanced_ui.py` covers stage-5 timing settings/migration,
immutable presentation clocks, explicit Hall categories and saved-finish metadata.
It retains Release/Debug receipts and PNG previews under `analysis/enhanced-ui/`.
Fresh native recovery and three authored crossings verify presentation alignment;
the approximation preview is a constructed display case. Player/original-code
regressions remain in `check_native_laps.py --verify-original`.

## Static ghost rendering proof

After loading `scripts/env.ps1`, run `& $AmigaPython scripts/check_native_ghost.py`.
It builds `native_ghost_proof`, runs focused CTest checks and writes identified
results, comparison images and animated previews under `analysis/ghost-proof/`.
`--skip-build` requires matching source/executable identities. Pillow is needed
only for QA conversion; the replay wrapper's bundled image runtime is reused.

The default inputs are the retained race-entry capture/payload, authored
`tests/replays/laps/authored-lap-506.csv` and identified retained original trace.
These are private development fixtures; the player still needs no capture.
CTest skips this proof if its private inputs are missing. The tool records the
native trajectory and samples that same path twelve updates ahead of the camera
to make the ghost visible; it is not a saved personal-best feature.

World-space car rendering, foreground composition, all four views, interpolation
and simulation/RNG isolation are exercised. Original colour spans and painter
order are retained; optional depth metadata follows the same clipped fills.
Every retained update and quarter-update in all apertures must have complete
painted-track depth coverage. `proportions.png` compares the calibrated exterior
with the recovered procedural opponent at matched footprints and distances;
the 3D model does not claim exact original silhouettes at every view angle.
`tyres.png` isolates the shared native tyre polygons; 48 glyph comparisons check
their width/height against the opposition at matched supports and distances.
`preview-corner.gif` exercises the suspension allowance and banked-turn mask;
`preview-jump-side.gif` shows the recorded airborne pitch from a private observer.
Each named regression queries exact/half updates in all four apertures.
Static boundary checks do not establish whole-feature production acceptance.
These renderer proofs are separate from saved player acceptance below.
See the [design and proof gates](../docs/components/personal-best-ghosts.md).

## Draw Bridge ghost proof

After loading `scripts/env.ps1`, run
`& $AmigaPython scripts/check_native_ghost_bridge.py`. The local native asset pack
is the only private input. The wrapper builds `native_ghost_bridge_proof`, runs
six focused CTest checks and retains source/asset/executable identities, synthetic
seeds, controls and native traces under `analysis/ghost-bridge-proof/`.
`--skip-build` requires matching source/executable identities. CTest skips the
headless proof when its asset pack is absent.

`matching.gif`, `mismatch.gif`, `same-shape.gif` and `comparison.png` show a native
league trajectory against compatible and incompatible live geometry. An observer
camera makes the coincident ghost visible without moving its recorded position.
Captions show local suppression and opacity; their conditions indicator is QA UI.
The real AI opponent affects recorded bridge holds, and live occupancy/release
continues normally. All four views, exact/half updates, landing, reverse/pause,
painted-depth coverage and full simulation/RNG isolation are checked.

The initial approach, opponent position and phase are authored through native
initializers/adapters before driving. Subsequent motion and bridge updates use
normal native simulation. This is a finite crossing proof, not an earned lap or
an original CPU comparison. Saved player acceptance is checked separately.
See the [bridge proof contract](../docs/components/personal-best-ghosts.md#draw-bridge-proof).

## Recordings and comparisons

`scripts/check_native_laps.py --verify-original` checks the career personal-best
recorder, Practice playback timeline, recovery timing and session isolation.
Its results and source/fixture/executable identities stay in
`analysis/lap-recording/`; `--skip-build` requires a matching receipt. It uses the
local asset pack and retained complete-race capture/controls/original trace.
It also checks saved league-to-Practice targets, actual player rendering, toggle,
feedback, clear, codec/storage recovery and write failure. `practice.gif` and UI
captures accompany the report. The development CSVs below are not player ghost
files; those use the bounded `.scr-ghost` codec.

The direct viewer writes controls/traces under ignored `analysis/live-driving/`.
Player recordings require `--recordings-dir`. The CSV uses contiguous zero-based
ticks and control bits 1 gas, 2 brake, 4 left, 8 right, 16 boost; optional
`quit,hold_acceleration` columns retain host actions and throttle policy.

Interactive recordings omit their exact race-entry seed. Original-code comparisons
require that seed and reject Modern held throttle; see
[verification prerequisites](../docs/development.md#original-code-and-replay-prerequisites).
Use `scripts/check_driving_replay.py --native-only-verify` for the retained
Original-control fixtures. Headless runners accept `chipram.bin inputs.csv trace.csv`.

[Everyday scripts](../scripts/README.md) and [development](../docs/development.md)
cover builds, checks and fixture setup.
