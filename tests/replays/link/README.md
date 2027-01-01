# Computer Link driving inputs

These are authored control masks for a fresh Normal League Little Ramp
exhibition. Each row holds the zero-based exchange, role `0x80` mask and
role `0x40` mask. Controls use the Original preset. The first two exchanges
are placement. Both drivers start with ten damage positions and the saved
seeds from native game startup. The files contain no captured game data.

| File | Exchanges | Second driver | SHA-256 of LF text |
| --- | ---: | --- | --- |
| [little-ramp.csv](little-ramp.csv) | 1,614 | Neutral through exchange 164, then drives | `2ed0d35de160ac342ffdca6753bdbd71ac0e62b1f243b9435279f7f9bb4198cb` |
| [wreck.csv](wreck.csv) | 788 | Drives from the start | `e2b15559e170d970cede03844eb7f32f82cbe2ce9bcc77d205aaecc9334478fb` |

A local native feedback experiment chose accelerator below signed forward
speed 16,384 and brake otherwise. On even driving exchanges it tried straight,
left and right in that order, holding each direction for 24 speculative steps
on a copy of that driver's state. It minimized the sum of squared lateral
offset and squared heading delta divided by 256, adding 10,000,000 for each
off-track step. Each rollout used local controls, physics, engine pitch,
player progress, ground effects, wheels, damage and timing. Only the chosen
mask went into the live race. Neither speculative state nor original CPU
output was injected into the race.

The [paired oracle](../../../docs/research/computer-link.md#paired-execution)
replays these fixed inputs independently in native C++ and on both original
68000 contexts. The finish and wreck are consequences of those inputs.
