# Usage

How to play, build, and remake every measure. Commands run from the
repository root. The [README](../README.md) presents the project.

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

## Build and run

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

`--rtt-change <ms>@<s>` changes the round trip during the match, as a new
route would: from second `<s>` on, packets take the new round trip; those on
their way keep their arrival, so when it drops, later packets overtake them.
With `latency_peer`, the seconds count from when each peer opens its socket,
not from the start of the match, so the two directions change a little apart:

```
build/msvc/src/app/Release/latency_app.exe --method rollback --rtt-change 50@20
```

With slow bullets, adaptive chooses its input delay once, after a second;
`--adapt follow` looks again every second, raises the delay at once and
lowers it one tick at a time, changing only when two looks in a row agree
(with instant shots it chooses at every round start either way):

```
build/msvc/src/app/Release/latency_app.exe --method adaptive --adapt follow --rtt 50 --rtt-change 200@20
```

The server of naive and prediction keeps the pace set by each player's first
keys; `--pace follow` lets it follow: when a player's keys are all late, it
waits a tick instead of replacing them, and when they stay well ahead, it
skips a key that repeats the one before. Prediction's screen follows the same
way: the opponent waits a tick when the states come late, and steps over one
when they stay well ahead (step 20):

```
build/msvc/src/app/Release/latency_app.exe --method prediction --pace follow --rtt 50 --rtt-change 200@20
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
([step8-methods.mp4](media/step8-methods.mp4)) is two such runs:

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

Count what each player sends and receives, per method, round trip and loss
(`--bandwidth`, step 17), or play every method with key histories of 1, 2, 4
and 8 ticks (`--histories`). `--history <ticks>` sets how many ticks of keys
each key message carries, 1 to 8, for any match or the window:

```
build/msvc/src/tools/Release/latency_delay_tool.exe --bandwidth > docs/data/step17-bandwidth.csv
python scripts/bandwidth_table.py
build/msvc/src/tools/Release/latency_delay_tool.exe --histories > docs/data/step17-history.csv
python scripts/history_table.py
build/msvc/src/tools/Release/latency_delay_tool.exe --method prediction --history 4
```

Play prediction, rollback and adaptive (`once` and `follow`) through two
route changes at 20 s, 50 to 200 ms and 200 to 50 ms, by 5 s of match
(`--routes`, step 18), or one match of each by second (`--route-trace`):

```
build/msvc/src/tools/Release/latency_delay_tool.exe --routes > docs/data/step18-routes.csv
build/msvc/src/tools/Release/latency_delay_tool.exe --route-trace > docs/data/step18-trace.csv
python scripts/route_table.py
```

Play naive and prediction with `--pace once` and `follow` through the same
two changes and at a fixed 50, 150 and 200 ms, by 5 s of match (`--paces`,
step 20), or one match of prediction through each change by second
(`--pace-trace`):

```
build/msvc/src/tools/Release/latency_delay_tool.exe --paces > docs/data/step20-routes.csv
build/msvc/src/tools/Release/latency_delay_tool.exe --pace-trace > docs/data/step20-trace.csv
python scripts/pace_table.py
```

Measure a heavier game (step 19): `--crowd` times a tick and a rollback of each
depth with 0 to 4,096 bodies beside the game, bumping into each other (about
30 s; the times change at every run). The script crosses those costs with the
ticks each frame of the step 7 grid's rollback matches played again, and prints
how many frames would run over 16.7 ms (`--loss 0|1|5|10`, 5 by default):

```
build/msvc/src/tools/Release/latency_bench.exe --crowd > docs/data/step19-cost.csv
python scripts/crowd_table.py
```

What to do when frames run over: `--budget` plays rollback at 100, 150 and
250 ms (5% loss) with the grid's input delay and limit (2 and 8), lower limits
(6 to 2) or more delay (3 to 6), and counts the frames that went back 1 to 8
ticks. The script prints, for each setting, the key delays, the frozen frames,
the match's length and the frames above 16.7 ms with 2,560, 3,072 and 4,096
bodies (`--bots random|aim`):

```
build/msvc/src/tools/Release/latency_delay_tool.exe --budget > docs/data/step19-budget.csv
python scripts/budget_table.py
```

Remake every measure and chart from step 7 on, except step 9's (builds in
Release first; about 6 minutes; needs Python with matplotlib; `--plots-only`
draws the charts from the CSV files already there). `latency_bench` alone prints the cost of a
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

Play rollback over real UDP, one process per player, or adaptive with
`--method adaptive` (in the window too). On one machine, player N listens on
127.0.0.1:700N; `--local` and `--remote` give other addresses. The network
options are added on top of the real network (the target conditions by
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
