# Simultaneous multiplayer implementation plan

**Stage 1 is complete for the documented evidence scope.** Computer Link
remains disabled in the player. Stages 2–6 are proposals. The first playable
goal is a three-lap Little Ramp race with two local drivers, separate cockpits,
boost, damage, contact, recovery, results and a rematch. The same race should
then work across two PCs on a LAN.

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

Build a separate linked race driver under `app/race/`. Keep typed calculations
in `src/race/` and recovered-layout adapters in `src/state/`. A session under
`app/session/` supplies the race configuration. Limit transport and device code
to the host. Preserve the ordinary local route, including its RNG and timing.

1. **Define the initial conditions.** Fix the track, league, roles, driver IDs,
   damage, original time banks, both RNG states and control presets. Give
   each seat its own memory, mutable track and caches, clock state, pending
   effects, controls and presentation history. Share immutable assets.
   Add a linked entry beside [local startup](../../app/race/native_race_initialization.cpp).
   Preserve local validation and the disabled menu until a playable path exists.
2. **Recover the exchange as typed operations.** Extract the local progress
   boundary in [NativeReplay](../../src/state/native_race.h). Separate
   construction, early progress import, later field merge, footprint, contact
   and geometry. For both cars, capture the outgoing fields before applying
   either receive. Preserve word wrapping, signed shifts, different off-grid
   paths and the intermediate near-road inputs. Never feed a peer's raw RAM
   or graphics buffers into the game.
3. **Schedule placement and ordinary steps.** Each seat records its next
   phase. At a common exchange, one seat can be in recovery while the other
   is driving. Consume each seat's pending five-bit mask only when it reads
   controls. Preserve Modern accelerator release per seat. Model the
   initial two placement frames, ordinary driving, recovery placement,
   pause and completion explicitly. Keep 120 ms ordinary gameplay steps,
   six 50 Hz interrupt periods per ordinary step and independent 60 Hz
   presentation. Measure placement and fade waits separately before deciding
   host pacing. Never enlarge the physics timestep to catch up.
4. **Complete the native race rules.** Use the original receive gates, side
   choice, four-particle limit, damage strip, countdown and collision latches.
   Apply each seat's forces once at its next suspension step. Retain per-seat
   bridge geometry at frame capture, then update that seat's road only at
   the original bridge stage. Investigate visible divergence with both
   approach orders and during a lift. Any optional common-road adjustment
   needs its own rule version and tests.
5. **Resolve one result.** Port remote clock and crossing rules alongside
   [local timing](../../src/race/race_timing.cpp). Cover exact ties, equal
   fastest laps, wreck, retirement, and both damage allowances. Reconcile
   from the `0x80` perspective, then score once per fixture. Keep scoring
   and career, PB, ghost and Hall delivery disconnected for the first exhibition.

**Exit checks.** Extend [computer_link_oracle](../../tests/oracle/computer_link_oracle.cpp)
to compare native and original pairs from the same identified seeds and inputs.
Evolve both independently. Compare sent fields, applied state, forces, RNG,
track geometry, timer banks, transitions and result by exchange. Include the
460-exchange recovery case, reversed controls, starts in both leagues on every
circuit and a driven three-lap finish. Log the first differing seat, phase and
field. Prove repeatability with both seat evaluation orders and with rendering
disabled. Rerun baseline opponent, timing, restart, bridge and local multiplayer
comparisons. Keep all 68000 execution test-only.

## Stage 3 — Local split-screen

- Add a simultaneous race choice under Multi Player. Retain existing Continue,
  New Game, Browse and turn-based saves. Use the same standalone race setup
  for both screens, independent of a career. Assign controllers before Ready.
- Extend [Windows input](../../app/platform/windows/drive_input.cpp) to reserve
  two distinct XInput slots, or one slot and keyboard. Keep separate bindings,
  presets and latches. A missing device pauses both seats. Require explicit
  reassignment and release held inputs before resuming.
- Capture two independent [race frames](../../app/race/race_scene.cpp) and
  render each viewport with its own camera, cockpit, HUD, wheels, particles,
  opponent and history. Resolve Auto from each rectangle. Start with stacked
  32:9 views on 16:9 and adjacent 16:9 views on 32:9. Fit other displays with
  the existing aspect limits. Preserve car scale and both 4:3 modes.
- Mix the two engines and effects using independent playback state with
  headroom. Use one pause overlay and one result screen. Require both seats
  ready for the start and rematch.

**Exit checks.** Play Little Ramp through a finish, lift, quit and rematch.
Test two pads and keyboard plus pad, controller loss, focus loss, resize,
smoothing and muted audio. Compare gameplay traces with one view, both
views in either order and neither. Inspect drawn contact, occlusion and bridge
frames. Measure two-view frame time against the 60 Hz target on real hardware.

## Stage 4 — LAN through Computer Link

Start with Host and Join by address, then optional local discovery. The host
chooses track, league and seats. Each PC uses its own verified assets and
renders its own cockpit. Treat the original serial routines as the rules
reference. A native connection has explicit versions, length limits, deadlines
and disconnection handling.

**First prototype.** Run the same two-seat simulation on both PCs. Exchange
numbered inputs for the seats due to drive, with the host confirming their
order, shared commands and final result. The two peers must agree on the same
ordered pair of states. The two seats within one peer can legitimately differ.
Start with a reliable ordered connection on LAN. Keep socket work off the
render and audio paths.

| Phase | Contract |
| --- | --- |
| Join | Check protocol and rule versions, compatible physics and track data, roles, both presets, initial state identity and session ID. Refuse incompatible peers before starting. Never transfer disk images, packs, arbitrary memory or save files. |
| Ready | Exchange names, agreed seeds and fixture data. Both reconstruct the start and confirm the same initial gameplay digest. Exclude local bindings, display settings and device clocks. |
| Racing | Identify each input by session, fixture, exchange and seat. Reject stale, duplicate, out-of-range or wrong-seat input. Preserve held and latched semantics. Compare periodic digests of explicitly serialized gameplay fields, including pending effects and both RNG states. |
| Waiting | Continue presenting the last complete state while waiting for required input. Never guess a finish or substitute AI. Pause both on a sustained stall, focus loss or device loss. Offer resume by agreement or abandon without a scored result after connection loss. |
| Finish | Confirm the host result and fixture identity once. Treat deliberate retirement separately from transport loss. Rematches start a fresh fixture and discard old input. |

**Decision gate.** First replay identical paired inputs in two separate processes
using isolated data roots. Compare every exchange across Release and Debug,
both supported imports and different presentation settings. Measure input to
display delay, missed steps and stalls on loopback and two real PCs. Smoothing
already adds a gameplay tick. Try same-step input deadlines before introducing
a fixed extra tick. Test delayed traffic, loss, disconnect, mismatched versions,
divergent state and duplicate result delivery. If the copies cannot stay in
agreement or stalls make steering poor, evaluate a host simulation sending
authoritative seat snapshots against the same recordings and latency measures.
Do not expose LAN until the selected approach passes.

## Stage 5 — Championships and additional displays

Port the ordered pair schedule, driver changes, two-track series, bonuses,
four-championship reset and post-race reporting. Cover all roster sizes, F1,
name and binding ownership, and the minutes-based prior-total rule. Use a
separate versioned checkpoint with the roster, series and fixture counters,
pending matchup, damage, RNG and exactly-once results. The host owns saves.
Never reinterpret the existing [local multiplayer checkpoints](multiplayer-checkpoints.md).
Decide competitive record eligibility before enabling writes. Add dual-monitor
presentation using the local two-view path and test unplugging one screen.

## Stage 6 — Internet play, subject to LAN results

Measure wide-area latency and jitter before selecting prediction, rollback or
host corrections. Account for irreversible audio, reports and saves on replay.
Discovery services, matchmaking, relays and original-hardware interoperability
are independent projects. None is required to play locally or on a LAN.
