# Simultaneous multiplayer implementation plan

**Stages 1 and 2 are complete for the documented evidence scope.** Computer Link
remains disabled in the player. Stages 3–6 are proposals. The first playable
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
  boundaries. Stage 3 must still choose the host's wall-clock fade pacing.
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
