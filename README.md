# LatencyTest

**How do you keep a 2-player action game smooth and fair with a 150 ms round
trip and 5% packet loss?**

This project answers by building the same tiny game (top-down, two circles:
move, shoot, dodge) three times, each with a different way of handling latency,
and measuring them under identical conditions:

1. **Naive**: the server simulates, the client displays what it receives.
2. **Prediction**: the client plays its own inputs at once and corrects itself
   when the server answers.
3. **Rollback**: no server; each player guesses the other's inputs, then rewinds
   and resimulates when the guess was wrong.

A fourth, **adaptive**, is rollback whose input delay follows the measured ping
and whose screen can glide the opponent after a correction (step 16).

## Done when

At 150 ms round trip and 5% loss:

- [x] my character reacts on the very next frame (prediction: 0 ticks between a
      key and the screen);
- [x] the opponent moves without visible teleporting: no displayed move larger
      than twice the maximum speed in one frame (prediction with the default
      settings: none in 16 bot matches);
- [x] both machines end in exactly the same state, compared at the last
      confirmed tick once every message has arrived (rollback: 96 matches
      with no desync in step 5, then 6 matches over real UDP in step 6);
- [x] a single command produces the charts comparing the three methods
      (`python scripts/measure.py`, step 7).

## Status

| Step | Content | Proof |
|---|---|---|
| 0 | Skeleton: CMake, raylib, one automated test | done, see the [journal](docs/journal.md) |
| 1 | Deterministic simulation, input recording and replay | 10,000 ticks, same hash with two compilers, Debug and Release |
| 2 | Simulated network, split screen | same seed, same fate for each of 10,000 packets, with two compilers, Debug and Release |
| 3 | Naive version with a server | delay between a key and the screen follows the round trip: 167.9 ms on average at 150 ms and 5% loss (199 ms with the server buffer added in step 4) |
| 4 | Prediction, reconciliation, interpolation | own keys on screen at once instead of 199 ms; opponent jumps per match down from 76 to 0, for 46 ms more delay on the opponent; [video](docs/media/compare.mp4) |
| 5 | Rollback with desync detection | both machines end every match on the same state (96 matches, no desync); opponent's keys seen after 84 ms instead of 245 ms, peer to peer with the same conditions per link, at the cost of about 290 opponent jumps per match with random bots (median 16 px); own keys 33 ms late (2 ticks of input delay); [video](docs/media/compare-rollback.mp4) |
| 6 | Real UDP | two processes over UDP on one PC, target conditions added: same hash for every one of the 3600 ticks in 6 matches out of 6, including with one clock running 1% fast; [script](scripts/udp_proof.ps1), [windows](docs/media/udp-windows.png) |
| 7 | Automated measurements | `python scripts/measure.py` remakes the 960 matches of the grid (3 methods, 5 round trips, 4 losses, 8 seeds, 2 kinds of bots) byte for byte, and the charts: [delay](docs/media/step7-delay.png), [jumps](docs/media/step7-jumps.png), [work per tick](docs/media/step7-compute.png), [rollback cost](docs/media/step7-rollback-cost.png) (8 ticks: about 0.4 µs) |
| 8 | Showcase | |
| 9 | Hit registration: instant shot, walls, one network per player, rule `present` | 1,296 bot duels remade byte for byte by four builds; at 30/200 ms, naive refuses all but 2 of the 200 ms player's 943 on-screen hits; prediction never hits a running target (97% refused at 30/30) and gives the peeker all 1,700 rounds; rollback stays even; [table](docs/journal.md#2026-12-19-step-9-hit-registration-with-the-rule-present) |
| 10 | Rule `rewind`: the server tests a shot against what the shooter saw, within a limit | 960 duels remade byte for byte; the depth needed is the round trip plus 83 ms (300 ms for a 200 ms player), so a 200 ms limit never covers them; at 1,000 ms nothing seen is refused and the crossing duels split evenly, but every one of the 411 hits on the runner lands behind cover on their own screen; [chart](docs/media/step10-rewind.png) |
| 11 | Rules `claim` (with a trade window), `threshold`, `per_shot`, compared in one table | 1,200 duels remade byte for byte; no rule removes both errors at 30/200 ms, each picks who pays: `present` the shooter (100% of the 200 ms player's seen hits refused on the crossing), `rewind` and `claim` the target (every hit on the runner behind cover), `threshold` and `per_shot` the 200 ms player only; `per_shot` also refuses shots whose shooter is not yet in sight; the trade window decides whose trades count (8 for the 200 ms player at 75 ms, 170 at 300 ms, in `peek`); [table](docs/journal.md#2026-12-20-step-11-the-rules-claim-threshold-and-per_shot-compared) |
| 12 | Write-up: the disputed hits, the window plays duels, a video, the reading notes against the measures | `latency_hit_tool --hits` lists one match's shots and hits by tick, and the window's images show each at that tick; [video](docs/media/step12-disputed.mp4); [section below](#hit-registration); [notes against the measures](docs/research/hit-registration.md#what-the-measures-showed) |
| 13 | The peeker's advantage in ms: how much later the holder's screen shows the peeker than the peeker's screen shows the holder | 704 bot duels in `peek` (23,582 rounds), remade byte for byte by four builds; prediction: 116 ms at 30/30, 250 ms at 150/150, the peeker's one way + server buffer + the holder's one way + interpolation to within a tick, 83 ms on a perfect network; 30/200 and 200/30 both 216 ms; rollback 0 ms at equal pings, 33 ms against the low-ping peer that time sync makes wait; [chart](docs/media/step13-peek.png) |
| 14 | Losses in bursts and lag spikes in the simulated network; the longest time a screen goes without news of the opponent | 336 bot matches and 672 duels remade byte for byte; found and fixed a rollback hang: more than 7 lost messages in a row lost inputs for good, so messages now carry an acknowledgement and resend what is missing; a stall freezes the opponent for its length under naive and prediction, longer under rollback (781 ms for 500 ms), which also freezes the player's own circle; bursts of 8 at the same 5% freeze 513 ms on average; [chart](docs/media/step14-spikes.png), [video](docs/media/step14-spike.mp4) |
| 15 | A space-time diagram of one shot: every packet, when it was sent and read, lost or copied | `latency_hit_tool --trace` records one match's packets and screens (packets are numbered while tracing, so two with the same bytes are told apart; the match is unchanged); `scripts/timeline.py` draws the step 12 shot under `present`, `rewind` and rollback; its ticks match `--hits` and the step 12 video; [diagram](docs/media/step15-rewind.png), [section below](#hit-registration) |
| 16 | A fourth method, adaptive: rollback whose input delay is the measured one-way trip minus a guess budget, changed only during round-start freezes, with optional smoothing of corrections; rollback itself unchanged | 1,280 bot matches and 2,520 duels remade byte for byte, no desync; same hashes over UDP (12 matches); the delay decides, not how it is chosen: adaptive lands on rollback's curve; in duels each tick of delay costs refused shots (150/150: 0% at delay 0, 14% at 2, 47% at 5), so up to 150/150 delay 0 with smoothing over 3 ticks does best (at most 1.5% refused, no hit behind cover; at 150/150 opponent jumps go from 308 to 54 a match); its defaults: budget 5 and smoothing 3, delay 0 up to 150 ms and, beyond, the delay that keeps the game from freezing at the rollback limit (5 s a match at 200 ms with delay 0, 0.4 s with 1); [chart](docs/media/step16-adaptive.png) |

## Hit registration

**With instant shots, the shooter, the target and the server each see a
different moment. Whom should the server believe?**

Steps 9 to 11 built the rules real games use, read from their developers'
notes ([reading notes](docs/research/hit-registration.md)), and played them in
bot duels. The clearest case is a 30 ms player against a 200 ms player, in an
arena where one player runs from wall to wall while the other holds:

| Rule (prediction) | Seen hits refused: 30 / 200 ms shooter | Hits on the runner behind cover on their own screen | Rounds played |
|---|---|---|---|
| `present`: the server's present | 99% / 100% | 7 of 7 | 7 |
| `rewind` 200 ms: what the shooter saw, up to 200 ms back | 0% / 100% | 8 of 8 | 8 |
| `rewind` 1,000 ms | 0% / 0% | 411 of 411 | 411 |
| `claim`: the shooter's screen, checked (Hunt: Showdown) | 0% / 0% | 411 of 411 | 411 |
| `threshold`: rewind only below 140 ms of ping (Rainbow Six Siege) | 0% / 100% | 8 of 8 | 8 |
| `per_shot`: rewind unless the target was in cover (Lee and Chang) | 33% / 100% | 8 of 8 | 8 |
| Rollback, for reference: no server | 27% / 27% | 0 of 450 | 450 |
| Adaptive (step 16): rollback with the input delay set from the ping, here 0, and smoothing | 1% / 2% | 0 of 610 | 610 |

16 matches per row (8 seeds, both seat orders), 5% loss. A round ends on a
hit: while the holder's shots are refused, the runner keeps running, so under
`present` the 16 matches play 7 rounds in all. The adaptive row is from
`docs/data/step16-duels.csv` (budget 6, which plays these duels like the
default 5), where rollback gives the same 27%.

**No rule removes both errors; each picks who pays.** Judged on the present,
the shooter pays: what they see is the past, and a moving target is gone. Judged
on what the shooter saw, the target pays: every hit on the runner lands after
they reached cover on their own screen. The rules between them give the
shooter's side to the low ping only. The video shows one shot under both rules:
top `present` (Red, at 200 ms, sees a hit; refused), bottom `rewind` (Blue, at
30 ms, is hit 216 ms after reaching cover), slowed 4 times:
[step12-disputed.mp4](docs/media/step12-disputed.mp4).

The same shot under `rewind`, packet by packet: Red presses at tick 141, the
packet sent then is lost, the next one reaches the server at 148, the server
plays the shot at 149, and the first state after it reaches Blue at 151 and
Red at 156. Blue's screen has shown them in cover since tick 138.

![Space-time diagram of the shot under rewind](docs/media/step15-rewind.png)

Under `present` ([diagram](docs/media/step15-present.png)) the packets are the
same and the shot misses; under rollback
([diagram](docs/media/step15-rollback.png)) there is no server: Red's own screen
shows its hit 2 ticks after the press (the input delay), and Blue's 6 ticks
after it, when Red's key arrives.

Also measured: a rewind limit in ms covers a different ping in each game, since
the depth needed is the round trip plus what the game adds (here about 83 ms);
a fixed trade window favors one connection or the other; with prediction, the
player who peeks a corner sees the holder 116 ms before the holder sees them
at 30/30 ms (250 ms at 150/150, 83 ms on a perfect network: the server's
buffer and the interpolation), and wins every round
([chart](docs/media/step13-peek.png), `python scripts/peek_table.py`).
Each claim from the games and papers is set against these measures in
[What the measures showed](docs/research/hit-registration.md#what-the-measures-showed).
Every rule in every arena is in the
[step 11 table](docs/journal.md#2026-12-20-step-11-the-rules-claim-threshold-and-per_shot-compared);
`python scripts/hit_table.py` and `python scripts/rule_table.py` print the
current tables from `docs/data`. The journal entries of steps
[9](docs/journal.md#2026-12-19-step-9-hit-registration-with-the-rule-present)
and [10](docs/journal.md#2026-12-19-step-10-the-rule-rewind) tell how they were
built; some of their numbers predate the two corrections logged right after
them.

## Rules

Two players in a closed arena, 60 ticks per second, 60-second matches. Move in
8 directions, fire in the last direction moved. Bullets are slow enough to be
dodged. A hit scores a point and puts both players back at their start.

Since step 9, `--weapon hitscan` replaces bullets with an instant shot along a
free aim (Blue aims with the mouse), and `--arena walls|peek|crossing` adds
walls. In `peek` and `crossing` one player moves and the other holds, and they
swap roles every round. With instant shots, each round starts with both
players frozen for a third of a second, then free to move but not to fire for
another third.

| | Move | Fire |
|---|---|---|
| Blue | W A S D (Z Q S D on AZERTY) | Space |
| Red | Arrows | Enter |

## Build

Requires CMake 3.25+ and Visual Studio 2022. raylib and doctest are downloaded
at configure time, pinned by checksum.

```
cmake --preset msvc
cmake --build --preset msvc-release
ctest --preset msvc-release
build/msvc/src/app/Release/latency_app.exe
```

The window shows both players' screens side by side, and for each player the
delay between a key and the screen. Hollow circles mark where the players really
are: on the server, or with rollback, in the game played with every key so far.
Network conditions and the method (`naive`, `prediction`, `rollback` or `adaptive`) are
options, the defaults being the target conditions and prediction (`--help` lists
them all):

```
build/msvc/src/app/Release/latency_app.exe --rtt 300 --jitter 20 --loss 10 --seed 7
build/msvc/src/app/Release/latency_app.exe --method naive --buffer 3
build/msvc/src/app/Release/latency_app.exe --method rollback --delay 1
```

Compare two methods on one screen: Blue's screen with the `--left` method
(naive by default) on the left, with `--method` on the right, same keys and same
network seed. Blue plays with the keyboard, Red is a bot. `--frames <dir>` plays
10 seconds with bots and saves one image per tick, for a video:

```
build/msvc/src/app/Release/latency_app.exe --compare
build/msvc/src/app/Release/latency_app.exe --compare --left prediction --frames frames --method rollback
```

With `--aim`, both players are the aiming bots of `latency_delay_tool --aim`,
and each game has its own: each screen plays the match `latency_delay_tool
--aim` measures with the same options, and the keys differ from one method to
the other, as a human's would. The step 8 video
([step8-methods.mp4](docs/media/step8-methods.mp4)) is two such runs:

```
build/msvc/src/app/Release/latency_app.exe --compare --aim --left naive --frames top --ticks 1800 --method prediction
build/msvc/src/app/Release/latency_app.exe --compare --aim --left rollback --frames bottom --ticks 1800 --method adaptive
```

Watch a duel of the hit registration measures: with `--duel`, both players are
the duelist bots of `latency_hit_tool`, with instant shots, so the window plays
the same match as `latency_hit_tool` with the same options. Each screen is
labelled with its player's round trip and the hit rule. `--from` and `--ticks`
choose which ticks `--frames` saves; images are named by tick, as
`latency_hit_tool --hits` numbers its events. The window's own options come
before the network options:

```
build/msvc/src/app/Release/latency_app.exe --duel --arena crossing --rtt 30,200 --hit-rule rewind --rewind-limit 1000
build/msvc/src/app/Release/latency_app.exe --duel --frames frames --from 140 --ticks 20 --arena crossing --rtt 30,200 --hit-rule rewind --rewind-limit 1000
```

Record a match, play the same keys again, then check the recording tick by tick.
A recording holds the keys pressed and the states of the same game without a
network; replaying sends the same keys at the same times through the network:

```
build/msvc/src/app/Release/latency_app.exe --record match.ltrp
build/msvc/src/app/Release/latency_app.exe --replay match.ltrp
build/msvc/src/tools/Release/latency_replay_tool.exe verify match.ltrp
```

Measure what each player sees in a bot match, as CSV: the delay between a key
and their own screen and the opponent's, jumps, corrections, rollbacks, and where
bullets are when they hit and when they appear. At the given options, or (with
`--sweep`) at every round trip from 0 to 300 ms; `--aim` uses bots that walk
towards the opponent they see and fire:

```
build/msvc/src/tools/Release/latency_delay_tool.exe --sweep
build/msvc/src/tools/Release/latency_delay_tool.exe --aim --method prediction --bullets all
```

Remake every measure and chart of steps 7 and 10 (builds in Release first, about a minute;
needs Python with matplotlib). `latency_bench` alone prints the cost of a
rollback by depth:

```
python scripts/measure.py
build/msvc/src/tools/Release/latency_bench.exe
```

Measure who is right about a hit, as CSV, one line per player: the shots their
screen showed on target and the real game refused, and the hits they took
behind a wall on their own screen. Always with the instant shot; each player
can have their own round trip. `--grid` plays the 1,296 duels of step 9 (about
30 s in Release), and the script prints the step 9 table from them. With
`--hit-rule rewind --rewind-limit <ms>`, prediction's server tests each shot
against what the shooter saw; `--sweep` plays the 960 duels of step 10. With
`--hit-rule claim`, the shooter's screen says hit or miss and the server checks
a hit against its past (`--claim-tolerance <px>`); a player who just died
still scores a hit claimed within `--trade-window <ms>` of their death. With
`--hit-rule threshold`, a player is compensated as under `rewind` while the
round trip the server measures is at most `--rewind-threshold <ms>`. With
`--hit-rule per_shot`, a shot is rewound unless its target was already behind
cover on their own screen, as the server can rebuild it. `--rules` plays every
method and rule side by side (960 duels) and `--trades` plays `claim` by trade
window (240 duels); the script prints the step 11 tables from them. `--hits`
lists one match's shots and hits taken, one line each, to find a disputed shot:

```
build/msvc/src/tools/Release/latency_hit_tool.exe --method prediction --arena crossing --rtt 30,200
build/msvc/src/tools/Release/latency_hit_tool.exe --grid > docs/data/step9-hits.csv
python scripts/hit_table.py
build/msvc/src/tools/Release/latency_hit_tool.exe --rules > docs/data/step11-rules.csv
build/msvc/src/tools/Release/latency_hit_tool.exe --trades > docs/data/step11-trades.csv
python scripts/rule_table.py --pair 30,200
```

Play rollback over real UDP, one process per player. On one machine, player N
listens on 127.0.0.1:700N; `--local` and `--remote` give other addresses. The
network options are added on top of the real network (the target conditions by
default). In a window, with the keyboard or a bot:

```
build/msvc/src/app/Release/latency_app.exe --udp --player 0
build/msvc/src/app/Release/latency_app.exe --udp --player 1 --bot
```

Without a window, with bots: each player writes the hash of every confirmed
tick, then `--compare` gives the first tick where they differ. The script plays
six such matches and gathers what each player measured:

```
build/msvc/src/tools/Release/latency_peer.exe --player 0 --hashes a.csv
build/msvc/src/tools/Release/latency_peer.exe --player 1 --hashes b.csv
build/msvc/src/tools/Release/latency_peer.exe --compare a.csv b.csv
powershell -ExecutionPolicy Bypass -File scripts/udp_proof.ps1
```
