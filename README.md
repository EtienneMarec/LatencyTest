# LatencyTest

**How do you keep a 2-player action game smooth and fair with a 150 ms round
trip and 5% packet loss?**

This project answers by building the same tiny game (top-down, two circles:
move, shoot, dodge) with different ways of handling latency, and measuring them
under identical conditions:

1. **Naive**: the server simulates, the client displays what it receives.
2. **Prediction**: the client plays its own inputs at once and corrects itself
   when the server answers.
3. **Rollback**: no server; each player guesses the other's inputs, then rewinds
   and resimulates when the guess was wrong.
4. **Adaptive**: rollback whose input delay follows the measured ping, and whose
   screen can glide the opponent after a correction.

[![Blue's screen under the four methods](docs/media/step8-methods.png)](docs/media/step8-methods.mp4)

Blue's screen under each method at 150 ms and 5% loss, with bots that aim:
naive and prediction on top, rollback and adaptive below
([30 s video](docs/media/step8-methods.mp4)). Hollow circles are where the
players really are: naive's Blue trails its own, prediction's leads it,
rollback's is 2 ticks behind it, adaptive's is on it.

## Results

At 150 ms and 5% loss, random bots, means of 8 matches
(`python scripts/showcase_table.py`):

| Method | Your keys on your screen | The opponent's keys on your screen | Opponent jumps per match (mean size) | Corrections or rollbacks per match | Work per tick |
|---|---|---|---|---|---|
| naive | 199 ms | 199 ms | 76 (12 px) | none | 0.7 µs |
| prediction | 0 ms | 245 ms | 0 (0 px) | 4 | 1.6 µs |
| rollback (input delay 2) | 33 ms | 84 ms | 294 (18 px) | 361 | 1.1 µs |
| adaptive (input delay 0, smoothing 3) | 1 ms | 84 ms | 566 (13 px) | 362 | not timed |

Prediction makes your own circle instant and the opponent smooth, and shows
the opponent 245 ms in the past. Rollback shows the opponent three times
sooner, at the price of about 300 visible jumps a match, when a guess of
their keys was wrong; adaptive spreads those jumps over 3 frames (with these
bots, which turn sharply, one jump becomes up to three smaller ones; in duels
it removes most of them, [why](docs/journal.md#2026-12-21-why-smoothing-adds-jumps-with-random-bots-and-removes-them-in-duels))
and drops the input delay to 0 when the ping allows it. Naive is late on
everything.

![Delay between a key press and the screen, at 5% loss](docs/media/step7-delay-target.png)

Losses barely move these means: from 0% to 10% loss at 150 ms, 1 to 2 ms,
as each message repeats the last 8 ticks of keys and the next one, 17 ms
later, covers a lost one. They show in the slowest key of a match (108 to
125 ms under rollback, 256 to 290 ms under prediction) and in naive's jumps
(35 to 130 a match): with nothing to guess from, a lost update is a jump.

[Every loss](docs/media/step7-delay.png), and the
[jumps](docs/media/step7-jumps.png) and [work per tick](docs/media/step7-compute.png)
behind them, come from 960 matches that `python scripts/measure.py` remakes
byte for byte. A rollback of 8 ticks costs about 0.4 µs here.

Every method sends 60 packets a second each way: at 150 ms, 5.9 kB/s up and
7.9 down for a naive player on the wire, 5.5 each way for a rollback peer
([chart](docs/media/step17-bandwidth.png)). Of the 8 ticks of keys each
message repeats, 4 are enough with the server's 2-tick buffer (the same
matches for 31% fewer bytes), and rollback, which also sends again what the
other has not acknowledged, plays the same matches with 1
([step 17](docs/journal.md#2026-12-21-step-17-task-173-what-the-repeated-keys-cost-and-buy)).

When the round trip changes during a match, prediction's server keeps the
pace of the first keys: from 50 to 200 ms, every key after the change
arrives too late and the players stop answering. With `--pace follow`, no
key goes missing, for about 10 ms more delay on the opponent when nothing
changes ([chart](docs/media/step20-pace.png),
[step 20](docs/journal.md#2026-12-21-step-20-task-203-what-following-costs-and-buys)). Rollback follows by
itself, and adaptive can follow too (`--adapt follow`): 11 times fewer
frozen frames than a delay chosen once, for 17 ms of own key delay
([chart](docs/media/step18-routes.png),
[step 18](docs/journal.md#2026-12-21-step-18-task-183-does-following-the-round-trip-pay)).

A heavier game costs more per tick, and a frame that goes back d ticks plays
d + 1 of them. With bodies bumping into each other beside the game (in the
benchmarks only), frames start to run over 16.7 ms once a tick costs about
2 ms at 250 ms, 3 ms at 150 ms ([chart](docs/media/step19-crowd.png)). More
input delay brings them back under budget for its own key delay alone; a
lower rollback limit freezes the game instead, 45% of frames at 250 ms
([step 19](docs/journal.md#2026-12-21-step-19-task-193-over-budget-wait-or-delay)).

## Hit registration

**With instant shots, the shooter, the target and the server each see a
different moment. Whom should the server believe?** The rules real games use,
read from their developers' notes, played in bot duels: a 30 ms player against
a 200 ms player, one running from wall to wall while the other holds.

| Rule (prediction) | Seen hits refused: 30 / 200 ms shooter | Hits on the runner behind cover on their own screen |
|---|---|---|
| `present`: the server's present | 99% / 100% | 7 of 7 |
| `rewind` 1,000 ms: what the shooter saw | 0% / 0% | 411 of 411 |
| `claim`: the shooter's screen, checked (Hunt: Showdown) | 0% / 0% | 411 of 411 |
| `threshold`: rewind only below 140 ms of ping (Rainbow Six Siege) | 0% / 100% | 8 of 8 |
| Rollback: no server | 27% / 27% | 0 of 450 |
| Adaptive: input delay 0, smoothing | 1% / 2% | 0 of 610 |

**No rule removes both errors; each picks who pays.** Judged on the present,
the shooter pays: what they see is the past. Judged on what the shooter saw,
the target pays: hit after reaching cover on their own screen. One disputed
shot, [on video](docs/media/step12-disputed.mp4) and
[packet by packet](docs/media/step15-rewind.png); the whole table, the
peeker's advantage and the reading notes against the measures are in
[steps](docs/steps.md#hit-registration).

## Limits

- **One machine.** Real UDP runs between two processes on one PC (same state
  on both, tick for tick); no match crossed a real internet path.
- **Bots, not people.** Random, aiming and duelling bots play every match; how
  the methods feel by hand is not measured.
- **A tiny game.** Two circles cost about 1 µs a tick. The heavier game of
  step 19 is a crowd beside it in the benchmarks, timed on one PC, whose
  frames are computed from the tiny game's matches; a real game's cost
  varies from tick to tick.
- **A simulated network.** Losses, jitter, bursts and stalls follow the model
  of the simulated network; a real one differs.

## Next steps

- **Matches by hand:** two people on two machines, with how each method
  feels set against the numbers.
- **UDP across the internet:** the same matches between two machines on
  different networks.

## Build and run

Requires CMake 3.25+ and Visual Studio 2022. raylib and doctest are downloaded
at configure time, pinned by checksum.

```
cmake --preset msvc
cmake --build --preset msvc-release
ctest --preset msvc-release
build/msvc/src/app/Release/latency_app.exe
build/msvc/src/app/Release/latency_app.exe --compare --aim --method rollback
python scripts/measure.py
```

The window shows both players' screens; Blue plays W A S D and Space, Red the
arrows and Enter. `--compare` shows Blue's screen with two methods side by
side; `--aim` lets bots play. Every option and tool is in
[usage](docs/usage.md), every step and its proof in [steps](docs/steps.md),
and what was tried, measured and abandoned in the [journal](docs/journal.md).
