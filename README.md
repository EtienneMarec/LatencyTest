# LatencyTest

**How do you keep a 2-player action game smooth and fair with a 150 ms round
trip and 5% packet loss?**

This project answers by building the same tiny game (top-down, two circles:
move, shoot, dodge) with four ways of handling latency, and measuring them
under identical conditions. C++20, a deterministic simulation, a simulated
network and real UDP; no netcode library.

[![Blue's screen under the four methods](docs/media/step8-methods.gif)](docs/media/step8-methods.mp4)

*Blue's screen under each method at 150 ms and 5% loss, with bots that aim:
naive and prediction on top, rollback and adaptive below
([30 s video](docs/media/step8-methods.mp4)). Hollow circles are where the
players really are.*

**In short**

- **Prediction** makes the player's own circle instant and the opponent smooth,
  but shows the opponent 245 ms in the past.
- **Rollback** shows the opponent three times sooner, for about 300 visible
  jumps a match.
- **No hit registration rule is fair to everyone** when pings differ: each one
  picks who pays, the shooter or the target.
- **Bursts, stalls and route changes** hurt far more than the same loss spread
  evenly.

**Contents:** [Methods](#the-four-methods) ·
[Results](#results-at-150-ms-and-5-loss) ·
[Hit registration](#hit-registration) ·
[Peeker's advantage](#the-peekers-advantage) ·
[Bursts and stalls](#bursts-and-stalls) ·
[Adaptive](#the-adaptive-method) ·
[Route changes](#when-the-round-trip-changes) ·
[Bandwidth](#bandwidth) ·
[Heavier game](#a-heavier-game) ·
[Real UDP](#over-real-udp) ·
[Code](#how-the-code-is-organised) ·
[Limits](#limits) ·
[Build and run](#build-and-run)

## The four methods

1. **Naive**: the server simulates, the client displays what it receives.
2. **Prediction**: the client plays its own keys at once and corrects itself
   when the server answers; the opponent is shown a few ticks in the past, from
   the states received.
3. **Rollback**: no server; each player guesses the other's keys, then goes
   back and plays again when the guess was wrong.
4. **Adaptive**: rollback whose input delay follows the measured ping, and whose
   screen can glide the opponent after a correction.

```mermaid
flowchart LR
    subgraph P2P["Rollback and adaptive"]
        direction LR
        PA["Blue: plays the whole game,<br/>guesses Red's keys"] <-- keys --> PB["Red: plays the whole game,<br/>guesses Blue's keys"]
    end
    subgraph CS["Naive and prediction"]
        direction LR
        A["Blue"] -- keys --> S["Server:<br/>plays the game"]
        B["Red"] -- keys --> S
        S -- states --> A
        S -- states --> B
    end
```

## Results at 150 ms and 5% loss

Random bots, means of 8 matches (`python scripts/showcase_table.py`):

| Method | Your keys on your screen | The opponent's keys on your screen | Opponent jumps per match (mean size) | Corrections or rollbacks per match | Work per tick |
|---|---|---|---|---|---|
| naive | 199 ms | 199 ms | 76 (12 px) | none | 0.7 µs |
| prediction | 0 ms | 245 ms | 0 (0 px) | 4 | 1.6 µs |
| rollback (input delay 2) | 33 ms | 84 ms | 294 (18 px) | 361 | 1.1 µs |
| adaptive (input delay 0, smoothing 3) | 1 ms | 84 ms | 566 (13 px) | 362 | not timed |

![Delay between a key press and the screen, at 5% loss](docs/media/step7-delay-target.png)

Naive is late on everything. Prediction and rollback trade the same thing: an
opponent who is smooth but old, or recent but who jumps when a guess of their
keys was wrong. Adaptive spreads each jump over 3 frames; with these bots,
which turn sharply, one jump becomes up to three smaller ones, while in duels
it removes most of them
([why](docs/journal.md#2026-12-21-why-smoothing-adds-jumps-with-random-bots-and-removes-them-in-duels)).

![Opponent jumps and corrections per match, by round trip and loss](docs/media/step7-jumps.png)

Losses barely move the mean delays (1 to 2 ms from 0% to 10% loss), as each
message repeats the last 8 ticks of keys. They show in naive's jumps, 35 to
130 a match: with nothing to guess from, a lost update is a jump. The charts
come from 960 matches ([delay at every loss](docs/media/step7-delay.png),
[work per tick](docs/media/step7-compute.png),
[cost of a rollback](docs/media/step7-rollback-cost.png)).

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
the target pays: hit after reaching cover on their own screen.

[![One disputed shot under two rules](docs/media/step12-disputed.gif)](docs/media/step12-disputed.mp4)

*One disputed shot, slowed 4 times; Blue's screen on the left, Red's on the
right. Top, `present`: Red, at 200 ms, sees a hit that the server refuses.
Bottom, `rewind`: the hit counts, and Blue is hit 216 ms after reaching cover.*

The same shot under `rewind`, packet by packet:

<img src="docs/media/step15-rewind.png" width="640" alt="Space-time diagram of the disputed shot under rewind">

How far back the server may look decides who is compensated: the depth needed
is the round trip plus what the game adds, here about 83 ms, so a 200 ms limit
never covers a 200 ms player ([chart](docs/media/step10-rewind.png)). The
whole table is in [steps](docs/steps.md#hit-registration), the games' and
papers' claims set against these measures in the
[reading notes](docs/research/hit-registration.md#what-the-measures-showed).

## The peeker's advantage

The player who comes round a corner sees the one who holds it first. By how
much?

![How long the peeker sees the holder before the holder sees them](docs/media/step13-peek.png)

With prediction, 116 ms when both play at 30 ms and 250 ms at 150 ms: the two
one-way trips, plus the server's buffer and the interpolation, which alone
make 83 ms on a perfect network. With rollback, both see each other at the
same time when their pings are equal. Measured over 704 duels.

## Bursts and stalls

Real networks lose packets in runs, and stop for a moment. The same 5% loss in
bursts of 8 freezes the opponent for half a second.

![Longest freeze by burst and stall length](docs/media/step14-spikes.png)

A stall freezes the opponent for about its own length under naive and
prediction. Under rollback it lasts longer (781 ms for a 500 ms stall) and
freezes the player's own circle too: a peer cannot guess forever.

[![A stall under prediction and rollback](docs/media/step14-spike.gif)](docs/media/step14-spike.mp4)

*One 500 ms stall, slowed 4 times: prediction on the left, rollback on the
right.*

## The adaptive method

Rollback's input delay hides mispredictions but delays the player's own keys.
Adaptive sets it from the measured one-way trip, minus the number of ticks a
player accepts to guess.

![What each tick of input delay buys and costs](docs/media/step16-adaptive.png)

The delay is what matters, not how it is chosen: adaptive lands on rollback's
own curve. In duels at 150 ms, each tick costs refused shots (none at delay 0,
14% at 2, 47% at 5), so its defaults keep delay 0 up to 150 ms and glide the
opponent over 3 ticks instead: 54 jumps per player and match, not 308.

## When the round trip changes

A route change in the middle of a match, from 50 to 200 ms or back, breaks a
method that sets its pace once.

![Prediction through a route change, with a pace set once or following](docs/media/step20-pace.png)

Prediction's server keeps the pace of the first keys: after a rise, every key
arrives too late and the players stop answering. With `--pace follow`, the
server and the screen wait for what is late and give back what is spare: no
key goes missing, for about 10 ms more delay on the opponent when nothing
changes.

![Rollback and adaptive through a route change](docs/media/step18-routes.png)

Rollback follows by itself. Adaptive can too (`--adapt follow`): 11 times fewer
frozen frames than a delay chosen once, for 17 ms of own key delay.

## Bandwidth

![What each player sends and receives, and what a packet is made of](docs/media/step17-bandwidth.png)

Every method sends 60 packets a second each way. At 150 ms, a naive player
sends 5.9 kB/s and receives 7.9, a rollback peer 5.5 each way. Of the 8 ticks
of keys each message repeats, 4 are enough with the server's 2-tick buffer:
the same matches, for 31% fewer bytes. Rollback, which also sends again what
the other has not acknowledged, plays the same matches with 1.

## A heavier game

A frame that goes back d ticks plays d + 1 of them, which costs nothing with
two circles (0.4 µs for 8 ticks). With a crowd bumping into each other beside
the game, in the benchmarks only:

![The deepest rollback that fits in a frame, and the frames that run over](docs/media/step19-crowd.png)

Frames start to run over 16.7 ms once a tick costs about 2 ms at 250 ms, 3 ms
at 150 ms. More input delay brings them back under budget for its own key
delay alone; a lower rollback limit freezes the game instead, 45% of frames at
250 ms.

## Over real UDP

![Two windows playing rollback over UDP, in sync at the end](docs/media/udp-windows.png)

Rollback and adaptive also run as two processes over real UDP, with the target
conditions added: the same hash on both sides for every one of the 3,600 ticks,
in 6 matches out of 6 for rollback, even with one clock running 1% fast
([script](scripts/udp_proof.ps1)).

## How the code is organised

| Folder | Role |
|---|---|
| `src/sim` | The game: `step(state, inputs)`, integers only, no clock, no I/O |
| `src/net` | Moves bytes: the simulated network and UDP behind one interface |
| `src/protocol` | The messages, and how a state is encoded |
| `src/methods` | The four methods, the server, and what each player sees, measured the same way |
| `src/online` | Rollback between two processes |
| `src/app` | The window (raylib) |
| `src/bots`, `src/replay`, `src/bench`, `src/cli` | Bots, recorded matches, the crowd, the options |
| `src/tools` | Command-line tools behind every number above |
| `tests` | 229 tests (doctest) |
| `scripts` | The charts and the tables |

Every match is reproducible: the same seed gives the same match, tick for
tick, with MSVC and clang-cl, in Debug and Release. The CSV files in
`docs/data`, times aside, come out the same bytes at every run.

## Limits

- **One machine.** Real UDP runs between two processes on one PC; no match
  crossed a real internet path. Naive and prediction were only played on the
  simulated network.
- **Bots, not people.** Random, aiming and duelling bots play every match; how
  the methods feel by hand is not measured.
- **A tiny game.** Two circles cost about 1 µs a tick. The heavier game is a
  crowd timed on one PC, whose frames are computed from the tiny game's
  matches; a real game's cost varies from tick to tick.
- **A simulated network.** Losses, jitter, bursts and stalls follow a model; a
  real network differs.

## Next steps

- **Matches by hand:** two people on two machines, with how each method
  feels set against the numbers.
- **UDP across the internet:** the same matches between two machines on
  different networks.

## Build and run

Requires Windows, CMake 3.25+ and Visual Studio 2022. raylib and doctest are
downloaded at configure time, pinned by checksum.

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
side; `--aim` lets bots play. `measure.py` remakes the measures and the charts
(Python with matplotlib).

## Documentation

- [Usage](docs/usage.md): every option and every tool.
- [Steps](docs/steps.md): the 20 steps of the project, each with its proof.
- [Journal](docs/journal.md): what was tried, measured and abandoned.
- [Reading notes](docs/research/hit-registration.md): how published games
  register hits.
- [Plans](docs/plans): what was planned before each part.
