# Computer Link setup and serial exchange

**Role `0x80` enters the roster and controls shared menus. Role `0x40`
follows.** Both drive their own cars. Addresses refer to the loaded
[Quartex payload](computer-link.md). The [paired test](computer-link.md#reproduce-the-original-code-checks)
exercises staggered pairing, one shared menu poll, a roster block, the F1
gate and pause/resume. Other paths below come from disk inspection.

## From the mode chooser to the main menu

1. The third row at `0x5e8ac` calls `0x57c78` via `0x5e930`. The game resets the
   serial queues, drains input, waits and inspects the receive queue. If an
   `0x80` is already available, it stores `0x40` at `0x57c3c` and sends `0x40` six times.
   Any other first byte takes the failure path.
2. An empty queue selects `0x80`. This side sends `0x80` repeatedly, waiting
   for `0x40`. Empty polls do not consume the reply budget. It inspects up to
   five replies, abandoning on a sixth available reply or Escape. Failure
   clears the role and returns to the chooser after confirmation. Two
   simultaneous initiators can therefore fail to pair.
3. Successful pairing at `0x57d3c` enables synchronised input (`0x57c5b = 0x80`)
   before the release/press confirmation at `0x6488a`. Role `0x40` displays a
   wait screen. Both enter `0x57e3e`.
4. Role `0x80` uses the name editor at `0x5b648` and the Add Player loop at
   `0x57eb6`. The roster has **2–8 drivers**. The additional-driver count
   (`0x5eb76`) runs from 1 to 7 on a completed roster. Driver slots descend
   from 11. Role `0x40` receives the roster in one block.
5. The initial transfers below use the block format described later. Both
   computers then return through `0x5e924`, show standings via `0x648b2` and save
   their own RNG state via `0x6368c`. The `0xf3` exchange at `0x5cfaa` precedes the
   main menu. This sequence does not establish equal RNG state on both ends.

| Order | Direction | Payload | Evidence |
| --- | --- | --- | --- |
| 1 | `0x80 → 0x40` | 193 bytes, count followed by twelve 16-byte slots from `0x1ecaa` | `0x57ef8–0x57f2e`, `0x57e62–0x57e9c` |
| 2 | `0x80 → 0x40` | 512 bytes, both original record banks using kind `0x40` | `0x57f32`, `0x57ea0` |
| 3 | `0x40 → 0x80` | 512 bytes, record banks after the first merge | `0x57eac`, `0x57f3e` |

The record path at `0x5f374` compares three time bytes at offsets 12–14 of
each 16-byte entry. Only a strictly better incoming time replaces the
whole entry. Equal times can leave different names on the two computers.
These are legacy records. The native [Hall of Fame](../components/shared-hall-of-fame.md)
has a different model and must not ingest a peer's old records as fresh laps.

## Serial transport

| Area | Observed behaviour |
| --- | --- |
| `0xf232`, `0x570ee` | Clear four queue indices. Write `0x8174` to `0xdff032`, configure bit 6 of the CIA port and drain pending input. |
| `0xf28e`, `0xf148` | Enqueue into `0xec56` with byte indices `0xf256/0xf257`. Wait if full. The transmitter toggles bit 8 from one for each set data bit, sets bit 9 and writes `0xdff030`. This produces odd parity across bits 0–8. |
| `0xefc4`, `0xf1e0`, `0xf26a` | Read `0xdff018`, check odd parity, drop invalid bytes or bytes arriving at a full queue. Receive buffer `0xeb56` uses indices `0xf254/0xf255`. Both rings leave one of 256 slots empty. |
| `0x5700c`, `0x57028`, `0x5705a`, `0x5707c` | Words travel high byte first. Add each unsigned byte plus one to a wrapping 16-bit sum. Separate send and receive sums live at `0x57c3e/0x57c40`. |
| `0x57040`, `0x570a0`, `0x57172` | Ordinary reads wait for a byte or return zero if raw key `0x54` is down while empty. Short reads poll three times with timer waits, then report failure in carry. An interrupt clears the timer wait flag at `0xf01c`. |

The key test at `0x57c1c` uses **F5** (raw `0x54`) despite the provisional
reference label suggesting Space. Compare `0x612be` and the [native key
mapping](../../app/input/native_keyboard_input.cpp). F5 breaks specific
waits. Its caller decides whether to retry, return or change screen.
The original code has blocking paths. A native connection needs its own
timeout and cancellation policy.

## Control frames and block transfers

**Control frames** carry nine bytes (`0x577fa` sends, `0x5786c` receives).
The first three bytes are hex `12 56 34`. The final byte is the low byte of
the sum over the preceding eight, including the marker.

| Byte offset | Send → receive | Meaning |
| --- | --- | --- |
| 3 | `0x57c63 → 0x57c5d` | Phase or race outcome flags |
| 4 | `0x57c62 → 0x57c5c` | Screen or race state |
| 5 | `0x57c66 → 0x57c60` | Input mask or command-specific argument |
| 6 | `0x57c64 → 0x57c5e` | Command |
| 7 | `0x57c65 → 0x57c5f` | Selection, transfer kind or status |

The main loop (`0x5cf64–0x5d176`) writes `0x40` for opening, `0x10` for
the menu, `0x11` for matchup, `0x12` for preview, zero for racing and
`1–3` for the post-race reports. During driving, the fallback receiver
at `0x5773a` handles a peer still in the race differently from one already
on a report screen. It ignores nonzero screen codes with bit 4 set.

The receiver uses short reads for the first eight bytes and an ordinary
read for the check byte. It can scan again if more data is queued.
The handshake at `0x579b0` drains input, then both sides repeat control
frames. Role `0x40` waits for a matching command, switches to `0xaa`, and
waits for a quiet interval after replies cease. Role `0x80` waits for `0xaa`.
For its `0xe3` poll it also accepts a different command with bit 7 set.
During a `0xc1` exchange either side treats a peer's `0x88` as failure.

**Block transfers** (`0x57f4c`, `0x57f9e`) begin with hex `16 d9 a8`. Both callers
already know the payload length (`D7 + 1`). A big-endian check word covers
only the payload. The receiver advertises `0x33` for success or `0x99` for
failure in byte 7 of the `0xc1` exchange. The sender returns the peer's status
or `0x80` on handshake failure. Callers retry on a negative result. While
searching for the block header the receiver sends `0x88` when its count of
consumed bytes reaches at least ten, then resets that count.

## Input ownership and other exchanges

| Command | Call sites and effect |
| --- | --- |
| `0xe3` | At `0x60c4c` the local five-bit input passes to `0x57ac0` when linked and Escape is up. With `0x57c5b` bit 7 set, role `0x80` also scans keys 1–4 (`0x60c8d`), sending the lowest pressed index or `0x80`. After a successful poll, role `0x40` adopts the mask and index. The menu checks the index against its final row at `0x57b5c`. |
| `0xf3` | Synchronisation after opening standings at `0x5cfaa`. |
| `0xb2` | The save menu branches at `0x5bb2e`. Role `0x80` chooses the operation while `0x40` waits at `0x582f4`. Argument `0x20` returns, `0x80` resets the game and `0xc0` goes back to opening. A transfer request sets bit 4, with bit 3 for cancellation and bit 0 for write. On a read with both bits 3 and 0 clear the follower receives a block. |
| `0xf4` | Matchup check at `0x58580`. A two-driver roster always proceeds. For a larger roster role `0x80` supplies the F1 decision and role `0x40` copies it. |
| `0xf1`, `0xf2` | Pause wait at `0x57b86` announces phase 1 and exchanges `0xf1`. Local O (raw `0x18`) or peer `0xf2` starts the `0xf2` resume handshake. Exit clears phase and pause request. |

Race entry clears the input synchronisation flag at `0x5d348`. Normal driving
keeps the local controls. The pause path temporarily enables synchronisation
at `0x5da18` and clears it at `0x5da9c`. Race exit enables it again at `0x5d71a`.

The general setup helpers (`0x58292`, `0x5837e`) select a three-byte block
at `0x1c9ce` for kind zero (division, damage, league), 512 bytes for kind
`0x40`, or 256 bytes for other nonzero kinds. The legacy multiplayer transfer
at `0x5f8a8` includes driver slots, competition tables, damage and count.
The separate post-race key transfer at `0x5faf2` / `0x583e8` exchanges five
key indices in each direction, role `0x80` sending first. Each side maps
the peer's indices through `0x58500` into that driver's slot at `0x5fb3a`.
These are bindings for rotating players, separate from live controls.

## Evidence and next trace

The [research index](computer-link.md) identifies the payload and evidence.
Selected REA evidence IDs are given as prefixes. Ghidra stopped at `0x57ca8`
in the link routine and omitted some delay continuations. Capstone in
MC68000 mode decoded the full ranges below from the pinned disk payload.
Ends are exclusive.

| RAM range | REA IDs for representative entries |
| --- | --- |
| `0xf148–0xf254`, `0xf25c–0xf2c8` | `ev_0b0ad05121be`, `ev_86e4d0dadee2`, `ev_ef96c0278910`, `ev_af130aa0b9e4` |
| `0x5700c–0x571a8`, `0x5773a–0x57c38` | `ev_e0da3bd85f9b`, `ev_6903ac81b734`, `ev_3bd38badc8ca`, `ev_2862110e4aa8`, `ev_15078eb9bf7b` |
| `0x57c78–0x57e00`, `0x57e3e–0x58074` | `ev_f30aede54536`, `ev_676f1d3206c4`, `ev_a18783abcf20`, `ev_e5aa8552f0a8` |
| `0x58200–0x5849a`, `0x584a0–0x58500`, `0x58580–0x58600` | `ev_e81bf1fe9c7e`, `ev_04ad53df258e`, `ev_442424142a41`, `ev_d685419ef3d7` |

For a two-endpoint trace, stagger entry into the third menu row, then repeat
with the order reversed. Log `0x57c3c` at `0x57d3c`, outgoing byte values at
`0xf28e`, received bytes after `0xf26a`, and `0x57c5b–0x57c66` at each handshake.
Confirm a two-driver roster, compare the three setup blocks, then change
which driver uses a controller. Confirm menu selection follows role
`0x80` and both cars accept local input after `0x5d348`. Repeat with three
names and F1, then interrupt a transfer. Pairing races, cable timing, the
effect of cancellation on later screens and actual retry counts remain
open for physical hardware.
