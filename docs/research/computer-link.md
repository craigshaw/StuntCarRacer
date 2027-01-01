# Computer Link on the Amiga

**Two machines drive two cars.** Each executes its own human physics and
exchanges a compact description of its car with the other. Each then computes
contact, damage, timing and a view from its own perspective. One machine
(role `0x80`) controls the shared menus, supplies the late start countdown
and sends the final race result. The other (`0x40`) takes the opposite
perspective. A roster of 2–8 people can rotate through these seats.

- [Connection, menu control, serial and block formats](computer-link-setup.md)
- [Competition, rotating drivers, scores and records](computer-link-competition.md)
- [Native linked simulation, split-screen and LAN plan](../components/computer-link.md)

This guide describes the disk and its comparison with the headless native
simulation. The Windows player uses this simulation for Split Screen and
reserves Computer Link under Multiplayer for LAN play.
The [paired original-code test](../../tests/oracle/computer_link_oracle.cpp)
executes selected paths in two independent MC68000 contexts with a simulated
cable. The [coverage table](#reproduce-the-original-code-checks) distinguishes
these observations from inspection of the disk instructions.

## The unit of synchronisation

A **race exchange** is one pass through the linked frame code, including
placement frames. The number of exchanges can differ from the number of times
a driver has processed controls. In a paired run on track 0, 460 exchanges
included 456 ordinary loop entries for the driver who fell off and 458 for
the other driver. Each had two initial placement frames. Only the first had
another two at recovery. Advancing two complete local race steps and then
swapping positions would miss those interactions.

| Boundary, loaded address | Behaviour |
| --- | --- |
| Entry `0x5d326` | Wait and drain the link, clear menu input sharing and phase, load the local car, clear **both** drivers' race totals, load local damage and initialize the opponent. Role `0x40` sets the high bit of track side at `0x5d3fa`. |
| Placement `0x5d402` | Position the driver and initialize wheels and debris. Run frame, timing and swap. Run physics, frame, timing, speedometer and swap. Both frame calls exchange car state. |
| Driving `0x5d47e` | Sample local controls, run physics and engine pitch, then call the frame routine `0x64e4c`. |
| First part `0x64f4a` | After local track progress, call `0x571ce` instead of the normal opponent update. Send the whole local packet. Read the other car's first three bytes. In competition, check the segment and compute the point 255 progress units behind the opponent (`0x5a40c`). |
| Second part `0x6509e` | After near road line work, `0x57440` consumes the rest. For an accepted competitive frame, convert wheels to footprint, calculate distance, process contact and rebuild opponent geometry, in that order. Horizon, visibility and far drawing follow. |
| End of frame `0x5d49c` | After ground effects and wheels, animate Draw Bridge, update speedometer and damage, run timing, display distance and evaluate transitions. The new road shape feeds subsequent driving. |

There are two important exceptions. Off-grid lookup failure sets `0xc0`
in `0x1bb9c` and still exchanges at `0x64ea0`. In competition this branch
also calls `0x63996` and `0x5a186` before restoring previous progress fields.
The AI decisions at `0x5bd28` are gated off, but the enclosing routine has
other operations. In Practice the sign bit of `0x1ca22` is clear. Link
communication still occurs, while competitive placement of the other car,
contact and opponent timing are gated off.

## Race packet

Offsets are decimal and zero-based. All words are big-endian. The sender
at `0x571ce` makes 12 byte and 8 word sends, **28 bytes per direction**
before retries. These are separate from the nine-byte control frames and
variable-length blocks. No steering or throttle mask is needed by this packet.

| Offset | Payload from local state | Receiver effect |
| --- | --- | --- |
| 0 | Segment `0x1bb1c` | Opponent segment `0x1bb1d` |
| 1–2 | Progress `0x1bb0a` | Opponent progress `0x1bb0c` |
| 3–4 | Marker `0x8765` | Checked before decoding the rest |
| 5–10 | Three derived height words | Wheel positions at `0x1bd66/68/6a` |
| 11–12 | Local forward velocity `0x1bd30` | Opponent speed `0x1bbee` |
| 13–14 | Road position `0x1bc5e`, reflected around `0x180` when `0x1bc32` is negative | Scaled offset word at `0x1bbec`, low byte is lateral position |
| 15–16 | Pause and quit owner bytes `0x1bba5/0x1bb64` | Merge each with local requests |
| 17–18 | Blink countdown and wreck owner `0x1bb6c/0x1bbe2` | Reconcile countdown and merge owner |
| 19 | Start timer `0x1bbdf` | Conditional adoption by `0x40` |
| 20 | Damage position, bit 7 if timer nonzero, bit 6 if negative track side | Full byte to `0x1bbe0`, low nibble to `0x57c61` for exit |
| 21–23 | Buffered BCD minutes, seconds, hundredths at `0x57c6b–0x57c6d` | Opponent time slot 1 |
| 24 | Local lap display duration `0x1bbcc` | Remote duration `0x1bb76` |
| 25 | Frame counter `0x1bbc9` | Compare with local frame modulo 256 |
| 26–27 | Sum of each of bytes 0–25 plus one per byte, modulo 65536 | Compare with sum saved before reading the check word |

**Height conversion.** The sender uses the surface samples at
`0x1bc94/98/9c`, vertical motion and average wheel velocity. For a port,
preserve the instruction widths below. `W` wraps to a 16-bit word, `ASR`
is an arithmetic right shift at the specified width and `positive` maps a
negative signed word to zero. Labels L, R and C denote the three adjusted
surface heights.

```text
offset = positive(ASR16(W(ASR16(word[0x1bcec], 1) + word[0x1bd38]), 3))
L, R, C = positive(W(ASR32(sample, 3) + offset)) for each sample
half = ASR16(W(R - L), 1)
send W(C - half), W(C + half), logical_shift_right(W(L + R), 1)
```

The receiver performs a signed word multiply of the transmitted road position
by `0x5555`, shifts the long product left once and takes its high word
(`0x574d6–0x574e0`). Preserve that rounding. At `0x576d4` it builds the
four footprint heights (`0x641b6`) before distance (`0x6076c`), positioning
(`0x636c0`) and geometry (`0x5a186`). The high byte at `0x1bbec` must be
zero for linked contact. AI lateral changes are suppressed at `0x63914`.

Each receiver produces forces from its own state and the received car.
A controlled overlap with velocities `0x0c00` and `0x0a00` gave forward
impulses −259 and +259, plus local damage on both sides. The suspension
routine `0x63e2e` consumes the pending forces and clears them. Do not apply
a second mirrored impulse on top. Other states can be asymmetric, including
height, collision latches and recovery.

## Reconciliation and failure paths

- `0x571aa` accepts owner bytes `0x40` or `0x80`. An empty local byte takes
  the incoming owner. Conflicting nonzero owners resolve to `0x80`. Incoming
  zero leaves the local request in place. This applies to pause, quit and wreck.
- For blink at `0x57522`, ignore zero, take a negative incoming byte or
  replace a zero local timer, otherwise take the smaller unsigned value.
- At `0x57568`, only `0x40` can adopt the peer's start timer. This requires
  the initial start still pending and **both** timers below `0xe4`. Each
  side has already run its own RNG at `0x5b3b0` when leaving the roll phase.
  The test supplies `0xa3` and `0xaf` and observes both taking `0xa3` at the
  initial start. During recovery they retain their own values.
- On acceptance the receiver drains surplus input, commits the fields and
  subtracts local from received frame as a wrapping byte (`0x57698`).
  Zero proceeds. A negative result delays and resends before receiving again.
  A positive result sets `0x57c6e` to suppress the **next read**, after the
  next send. The paired test exercises the 255-to-0 boundary.
- A bad segment, marker, sum or suppressed read reaches `0x576ee`. If more
  bytes are queued, try a control frame (`0x5773a`) and drain. Restore the
  saved opponent segment and progress, decrement a nonzero remote display
  duration, set `0x57c3a = 0x80` and write `0xffff` to `0x1bc12`. This
  suppresses remote timing for the exchange. Some scratch and drawing state
  has already changed by then. An invalid packet is not a whole-frame rollback.
- Control fallback can relay pause, completion, quit or wreck. In the accepted
  completion branch at `0x57782`, invert the two outcome bits, set the buffer
  gate, set completion to 5 and clear wreck, quit and pause requests.
  `0x57964` builds outgoing phase flags with completion bit 5 plus outcome,
  quit bit 4 and locally owned wreck bit 3.

## Recovery, moving road and results

**Recovery.** At `0x5d5ac` the usual off-track, wheel, height, countdown
and blink gates decide whether to jump back to placement with the last valid
segment. The other machine keeps processing its own frames. At countdown
values at least `0xe6`, `0x58758` can toggle the local side if the initial
start is complete, the peer is being placed, segments match and sides agree.
The first start releases when the countdown loses its high bit. After a fall,
the timer can hold at 1 until fire is pressed (`0x5b446`). Linked debris
uses four particle slots instead of sixteen (`0x60cb6`), affecting RNG use.

**Draw Bridge.** The disk computes the road separately on each computer.
At `0x5a7a4` either car on segments `0x33–0x37` holds the bridge. When it
is already active, only the **opponent** on `0x30–0x32` extends the hold.
A synthetic test starts both at phase 5, active 12, throttle clear, with
cars at `0x31` and `0x38`. The first driver's bridge advances to 6 and
the second stays at 5. This proves an asymmetry in the routine. Its frequency
in normal play remains unknown. A single canonical bridge would change this
case. Keep both perspectives available for comparison.

**Timing.** `0x5db34` increments the frame counter and applies the ordinary
throttle. Competitive timing visits the opponent first. On a missing packet
it skips the remote clock and crossing. Otherwise a nonzero remote display
duration skips the `0x13` BCD increment and progress correction but still
checks the line. The local clock advances and is copied to the send buffer
at `0x5865a`. A completed local lap refreshes that buffer after correction
and before clearing the running slot. The first crossing starts timing, the
fourth finishes three laps. See [records and awards](computer-link-competition.md#per-driver-state-and-results).

**Finish.** `0x5de1c` checks both counters. Leader selection at `0x607d0`
uses lap difference, relative segment measured from the lap line, then
signed distance difference. An exact tie loads the role byte. Its sign
means `0x80` wins (`0x5e0c4`). This is distinct from a fastest-lap tie,
where strict time comparison retains the existing holder. The end gate
at `0x5d4ba` also waits for the peer's lap display duration to clear.

**Pause and retirement.** Pause arms on one pass and enters the wait on
the next (`0x5d9dc`). The [control exchange](computer-link-setup.md) resumes
both. Wreck initiation (`0x5e848`) preserves an existing owner or takes
the local role. Before completion, a locally owned wreck or accepted quit
gives `0xc0` locally and zero on the peer. Quit still respects the original
off-track and wheel gates. A completed race keeps its result. Competitive
exit at `0x5d698` stores both drivers' damage and clears incomplete race totals.

## Reproduce the original-code checks

The [native integration test](../../tests/integration/native_linked_race_tests.cpp)
uses the verified local asset pack and also runs on the alternate pack when
available. It checks the full seat memory after each exchange in both
evaluation orders, with and without a scene observer. It opens no window.

```powershell
cmake --preset windows-release
cmake --build --preset windows-release --target native_linked_race_tests --parallel 1 -- /nr:false
ctest --preset windows-release -R '^native_linked_race_tests$' --output-on-failure
```

For the [paired test](../../tests/oracle/computer_link_oracle.cpp), use the
[oracle prerequisites](../development.md#original-code-and-replay-prerequisites).
CTest verifies the Quartex payload hash. Missing private inputs produce skips.
Musashi is linked only by the oracle build.

```powershell
cmake --preset windows-oracle
cmake --build --preset windows-oracle --target computer_link_oracle --parallel 1 -- /nr:false
ctest --preset windows-oracle -R '^computer_link_oracle$' --output-on-failure
```

### Paired execution

Two original contexts start at `0x5d326` after native asset, game and track
preparation and original matchup selection. The native pair starts from
the same fresh game and its own fixture preparation. Both receive the same
driver inputs. No original state is copied into the evolving native pair.
The [authored inputs](../../tests/replays/link/README.md) contain only
exchange numbers and masks.

| Full comparisons | Exchanges | What the test requires |
| --- | ---: | --- |
| Eight tracks × two leagues | 2,480 | 155 per grid, forward versus reverse, two placement frames and release |
| Little Ramp, either driver recovering | 922 | Two runs of 460 plus retirement. Reversed roles for the inputs, independent seeds and reduced damage allowances in the second run |
| Pause | 6 | Arm, freeze, complete the original control handshakes and resume driving |
| Little Ramp finish | 1,614 | Both cars driven, three completed laps by driver 11, fastest lap by driver 10, final points 2–1 |
| Little Ramp wreck | 788 | 38 exchanges with a collision active on at least one side, role `0x40` wrecked |
| Draw Bridge | 444 | Independent lift for `0x80`, wreck for `0x40`, mutable bridge data on each machine |
| **Total** | **6,254** | Two original perspectives compared with two native perspectives |

Each send is checked against all 28 bytes, using a test-only encoder for
the native fields. The test compares progress and near-road inputs at
`0x64f80`, applied fields at `0x576ca`, contact forces, latches and geometry
at `0x576ec`, then RNG, road, damage, time banks, crossings and outcomes
after timing. The next loop, placement or pause entry checks transitions,
including placement waits. At exit it checks both damage positions, saved
seeds and incomplete totals, then executes the original result block transfer
and scoring against the native result. The comparison covers selected
gameplay fields. Scratch space and graphics output can differ.

Two controlled countdown exchanges bring the cable counter to 6,256.
Additional routine tests cover a forced grid miss on both sides, remote
display and missing-packet timing gates, simultaneous finish and equal
lap times, an overlap through force consumption, and both bridge approach
orders with and without a lift timer. The bridge test establishes that
the hold can differ between machines. It does not measure the frequency
of visible differences in play.

Stage 1 also checks staggered pairing, shared menu input, roster blocks,
F1, two pairing periods at every roster size, a bad check word, frame wrap
and retry, and all four scoring combinations on the original code. These
legacy serial and menu paths are outside the synchronous native exhibition.
The setup and competition guides identify the remaining static evidence.

The harness moves bytes between serial rings at chosen boundaries,
completes timer and frame waits, models joystick reads, treats the blitter
as idle and ignores device writes. It skips the end-of-race wait for fire.
It does not emulate interrupt timing, audio playback or physical displays.
No continuous menu-to-championship run, two physical Amigas or tolerance of
packet loss is claimed.

## Source and evidence map

Use the [verified load mapping](reverse-engineering.md#verified-disk-and-memory-mapping)
and [disk identities](../../setup/adf-sources.json). The Quartex ADF SHA-256
is `548fd106cd62f2d80159d48ddd5293d8b22b6b17f80c17a84a61d75f5c8a9e06`.
The 408,540-byte payload starts at disk offset `0xdc00`, loads at `0xe700`
and hashes to `508646f12af15115de73b06940c79e579f920bf47ce55f7cd8920eca60b7921c`.
Subtract `0xb00` from a loaded address to obtain the disk offset. For example,
`0x571ce` is at `0x566ce`, and `0x57440` at `0x56940`. The registered
Woodpecker payload differs at 49 bytes overall. The two extracted ranges
`[0x5700c,0x58886)` match byte for byte. Execution coverage here is Quartex only.

The local `analysis/rea/computer-link-race-evidence.json` and
`analysis/rea/computer-link-stage1-evidence.json` contain REA Ghidra 12.1.4
assembly records from the WSL m68k provider. Use the following unique ID
prefixes or query the addresses directly. The two companion guides index
their own records. Capstone MC68000 decoding checks the exchange, call sites
and key branches where Ghidra splits a fall-through or delay loop. The
enhanced disassembly supplies provisional names only.

| Loaded addresses | REA evidence IDs in order |
| --- | --- |
| `0x5d47e`, `0x64e4c`, `0x571ce`, `0x57440` | `ev_0cd4eb695a7a`, `ev_e821ec28d2e9`, `ev_dcaf33e012b2`, `ev_3e6d0f53f23c` |
| `0x571aa`, `0x5773a`, `0x5b32e`, `0x58758` | `ev_cf40a7f258a8`, `ev_80a91e4c8884`, `ev_b7821ebd0101`, `ev_919caa57f294` |
| `0x636c0`, `0x63ce4`, `0x63e2e`, `0x5a794` | `ev_ccc3a49a95ed`, `ev_6c047bcfe19d`, `ev_2052eb55498d`, `ev_6b2148009ae8` |
| `0x5db34`, `0x5dcc8`, `0x5de1c`, `0x607d0` | `ev_1b34aa002416`, `ev_418b2b31354d`, `ev_17c64ae1847e`, `ev_7fdbc3598cd4` |
