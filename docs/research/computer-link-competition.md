# Computer Link competition

Computer Link puts **two human drivers on track at once**. Up to eight
drivers can share the two computers across a championship. With two drivers
the same pair meets once on each of the division's two tracks. Larger
rosters rotate between the machines and earn additional track bonuses.

Addresses refer to the loaded [Quartex payload](computer-link.md).
The [paired test](computer-link.md#reproduce-the-original-code-checks)
executes the fixture selector, F1 gate, result transfer and scoring with
controlled inputs. Championship flow and save paths are static findings.

## Drivers and fixtures

During [link setup](computer-link-setup.md) the `0x80` side enters
names and the `0x40` side receives the roster (`0x57e3e–0x57f4a`). The byte
at `0x5eb76` is the **additional** driver count, 1–7. The first name has ID
11 and subsequent names descend to ID 4 (`0x5b6aa`). The link role belongs
to the machine. A particular driver can change machines between fixtures.

At `0x5ab56` a linked fixture branches to `0x580d8`. For N drivers, index
both byte tables by N−1. Use the offset at `0x58146` to find the list at
`0x58156 + offset`. Reduce the running word at `0x57c72` modulo the period
at `0x5814e` by repeated subtraction. Read the two bytes at twice that
index and subtract each from 11. Role `0x80` takes the first ID and
`0x40` swaps them. Each machine stores its own ID in `0x1ca27` and
`0x5eb79`, the other in `0x1ca28`, then `0x1ca29` for racing.

| Drivers | List address | Pairing period | Fixtures per track | Drives per person per track |
| ---: | --- | ---: | ---: | ---: |
| 2 | `0x58158` | 1 | 1 | 1 |
| 3 | `0x5815a` | 3 | 3 | 2 |
| 4 | `0x58160` | 6 | 4 | 2 |
| 5 | `0x5816c` | 10 | 5 | 2 |
| 6 | `0x58180` | 15 | 6 | 2 |
| 7 | `0x5819e` | 21 | 7 | 2 |
| 8 | `0x581c8` | 28 | 8 | 2 |

Every unordered pair appears once per period. The period can cross a track
or championship boundary. For example, with four drivers the second track
starts at pair index 4, continues to 5, then wraps to 0 and 1. Preserve the
disk order and orientation when assigning controllers and reporting results.

To reproduce the counts from the repository root after verifying the payload
hash, run this Python check against the local fixture.

```python
from collections import Counter
from itertools import combinations
from pathlib import Path

data = Path("analysis/reference/vesuri/offline-extracted-payload.bin").read_bytes()
for n in range(2, 9):
    i = 0x58146 - 0xe700 + n - 1
    start = 0x58156 - 0xe700 + data[i]
    period = data[i + 8]
    pairs = [tuple(data[j:j+2]) for j in range(start, start + 2*period, 2)]
    assert sorted(tuple(sorted(p)) for p in pairs) == list(combinations(range(n), 2))
    size = 1 if n == 2 else n
    for k in range(0, 8*size, size):
        seats = Counter(d for j in range(k, k+size) for d in pairs[j % period])
        assert seats == {d: 2*size // n for d in range(n)}
```

## Championship loop

1. Practice follows `0x5cfd8` directly through preview and driving back to
   the menu. The competitive path at `0x5d014` runs the usual car setup
   (`0x5ee68`, including its RNG calls), sets the track selector to 1 and
   replaces a linked fixture count of two with one. The track loop resets
   the 24 time slots and both holder IDs at `0x5d038`. The matchup selects
   `2 × division + ((selector XOR 1) AND 1)` at `0x64674`. The track lookup
   at `0x5bcf0` uses `0x648c2`. Super flips the low bit for the configuration
   lookup only.
2. At `0x58580` two drivers bypass the F1 forfeit. With three or more,
   role `0x80` supplies the choice through command `0xf4`. A skip sets
   `0x1bb5b` and `0x1bbb4` to `0xc0` at `0x5d000` and processes the
   remaining fixtures on that track. Both participation counts advance,
   but `0x5aca6` suppresses the fixture awards. Existing track holders
   can still receive bonuses.
3. Each completed or skipped fixture increments series progress, track
   fixture number and total fixture number at `0x5d18c`. Track end clears
   only the track fixture number of these three. After the reports, clear
   the skip flag and decrement the selector. After the second track,
   increment `0x57c67` and return to the menu. On the fourth championship,
   `0x5aa38` resets the series and total counters, score tables and damage
   allowances to their initial values. The single-player promotion path
   is bypassed (`0x5d1b4–0x5d208`).

## Per-driver state and results

The pre-race call at `0x5d0e0` saves both drivers' prior race totals
(`ID + 12`) into six bytes at `0x58880`. Initialization clears both totals
at `0x5d78a`. On linked competitive exit (`0x5d6ac`), the local damage
position and the remote low nibble cached at `0x57666` go into
`0x1ca36 + ID`. A driver whose lap counter is not 4 loses the unfinished
total. At `0x587f0` a prior total with nonzero **minutes** can replace
a zero-minute result or compete against a nonzero-minute result via time
slot 3 and the strict comparison at `0x5dc38`. Test that byte-specific
condition explicitly, including a sub-minute total.

For an opponent crossing after the initial line, `0x58074` temporarily
substitutes the opponent ID and lap counter and calls the same record
update as for the local driver (`0x5f16c`). It restores both fields.
The time source remains the crossing driver's slot. Each driver has a
best lap at `ID` and a packed-decimal total at `ID + 12`. Slots 12/13
track the best lap/race for this track, 14/15 the loaded record targets.
Only a strict improvement changes the holder. The matchup loads the
record pair at `0x58ec2`. The return path writes it back at `0x5d12a`.

**Role `0x80` supplies the post-race result.** After the prior-total check,
`0x5d116` calls `0x5867a`. The successful transfer has a 100-byte body.

| Decimal offset | Contents |
| --- | --- |
| 0–71 | 24 minutes, 24 seconds, 24 subseconds copied from `0x1c908` |
| 72 | Outcome `0x1bbb4`. Role `0x40` XORs it with `0xc0` on receipt |
| 73–75 | Display flags, fastest lap holder ID, fastest race holder ID |
| 76–99 | Two 12-byte record names from `0x5ec48` and `0x5ec55` |

The transfer excludes damage and standings. Each side saves control choices,
exchanges five control indices (`0x5faf2`, `0x583e8`), writes the record pair
and scores locally. At `0x5d136–0x5d18c` the end picture precedes an optional
record report (state 1), race result (2), then standings and multiplayer
times (3). The next fixture starts only after these reports.

## Scoring and persistence

At `0x5aa84` the game rolls twelve skill values and then scores the selected
division. `0x5abd4` takes one more random draw, increments participation
and replaces the provisional result with the outcome XOR `0xc0` for the
local first ID. In the **received or local outcome before this scoring XOR**,
bit 7 set awards the win to the opponent and bit 6 set awards the fastest
lap to the opponent. Clear bits favour the local driver. The result exchange
therefore lets both machines credit the same IDs. For example, `0x40` as an
outcome on the sending side becomes `0x80` on the receiver. The sender's
driver wins and the receiver's driver earns fastest lap.

At `0x5acfe`, points equal twice the win credits plus fastest-lap credits.
Ties favour more wins, then higher driver ID. The report
path itself changes state. `0x5ef42` omits the extra track-end reports for
two linked drivers. For larger rosters `0x5e958` gates the call to `0x5ef8e`
on **both** report flags. Nonzero best race and lap holders get one extra
win and one extra lap credit respectively. Commit each award once even
when revisiting a report.

The original save menu distinguishes `MP` and `HALL` at `0x5f4b6`.
The positive mode 1 path at `0x5f8a8` copies eight name slots, 60 standings
bytes, the additional driver count and 12 damage bytes. Those copies do
not include the series or total fixture counters. Mode `0x40` merges
the lap and race tables by strictly better time (`0x5f374`). Neither
establishes a mid-race resume contract. Keep any native linked save separate
from the [existing local championship](../components/multiplayer-checkpoints.md).

## Evidence boundaries

Use the [parent research guide](computer-link.md) for the payload identity
and evidence location. Representative REA Ghidra assembly IDs are abbreviated.

| Query addresses | Evidence ID prefixes in order |
| --- | --- |
| `0x5d014`, `0x580d8`, `0x58580` | `ev_b966cacbab91`, `ev_9e19a0ad2dc7`, `ev_d685419ef3d7` |
| `0x58074`, `0x5879e`, `0x5867a` | `ev_4878b56f74fa`, `ev_ac648942c236`, `ev_1716d9b742b5` |
| `0x5abd4`, `0x5acfe`, `0x5ef42`, `0x5ef8e` | `ev_d048b59b254f`, `ev_a577425bed77`, `ev_66a0e87d96f7`, `ev_027732d99df8` |
| `0x5f374`, `0x5f8ac` (entry `0x5f8a8`) | `ev_83ed3e7205c9`, `ev_361eddda48c0` |

Capstone in MC68000 mode independently decoded the branches and operands.
Full linked championship execution, interrupted result transfers and
save/load continuity across two machines still need verification.
