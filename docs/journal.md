# Journal

What was tried, measured and abandoned. Failures stay.

## 2026-12-17: step 0, skeleton

**Proof.** MSVC 14.44, x64, clean build:

| Configuration | Test | Window (`latency_app --smoke`) |
|---|---|---|
| Debug | 1/1 passed | opened, 60 ticks, exit 0 |
| Release | 1/1 passed | opened, 60 ticks, exit 0 |

The test was first run against a `step` that did nothing, and failed as expected
(`41 == 42`).

**Bug found: the saved image was one frame late.** The program stopped at tick 60
but the picture said 59, because it was read after the buffer swap. It is now
read before. Worth remembering when measuring key-to-screen delay: one frame is
easy to gain or lose in the measurement itself.

**Abandoned for now: building with clang-cl.** The compiler is installed, but not
the Visual Studio component that lets CMake use it (error MSB8020, ClangCL
toolset not found). A second compiler matters for step 1: identical hashes in
Debug and Release of a single compiler are weak evidence of determinism.

**Decisions**
- 150 ms is the round trip of every link. With a server, the opponent's actions
  therefore cross two links, against one with rollback. This bias must be stated
  next to the results.
- All three methods will receive the same recorded inputs and resend lost inputs
  the same way, so that only the method differs.
- Measurements start at step 3 and grow with each method, instead of waiting for
  step 7.
- The window shows placeholder circles: the simulation only counts ticks so far.

## 2026-12-17: step 1, deterministic simulation

**Proof.** A 10,000-tick game played by seeded bots (seed 2026, score 6-6),
recorded by each build and verified by each build:

| | MSVC 19.44 | clang-cl 19.1.5 |
|---|---|---|
| Debug | `5d0eeb11ccb7a154` | `5d0eeb11ccb7a154` |
| Release | `5d0eeb11ccb7a154` | `5d0eeb11ccb7a154` |

- 16 of 16 record/verify pairs agree at every tick, not only at the end. The
  four recordings are the same file, byte for byte.
- Control: changing one input at tick 5000 is reported as a divergence at tick
  5000.
- The expected hash is written in a test, so a future change that breaks
  determinism or alters the rules by accident fails.
- Cost: 1,000,000 ticks with bots and hashing took 0.40 s in Release, about
  0.4 microseconds per tick (one run, i7-13650HX). Resimulating 8 ticks will be
  negligible in this game.

**Limits of the proof.** One operating system, one processor family. Linux and
ARM are untested.

**Failed: first version of the "neither seat has an advantage" test.** It
exchanged the two players and expected the same game. Wrong: after a hit, `step`
puts player 0 back on the left. The correct symmetry also mirrors the arena. The
rules were right, the test was not.

**Fixed: clang-cl.** Installed the Visual Studio component
`Microsoft.VisualStudio.Component.VC.Llvm.ClangToolset`.

**Decisions**
- No random generator in the state, unlike the initial plan: no rule needs one.
  Randomness stays in the bots, outside the simulation.
- The display shows the latest tick without smoothing between two ticks. Smoothing
  would add up to one tick of delay, and delay is what this project measures.
  Motion may look slightly uneven on screens that are not a multiple of 60 Hz.
- `step` keeps running after 60 seconds; the caller decides when to stop.

## 2026-12-17: step 2, simulated network and split screen

**Proof.** 10,000 packets, one per tick, target conditions (75 ms each way,
+/-10 ms jitter, 5% loss, 1% duplicates, 1% held back 50 ms), seed 42. The fate
and arrival time of every packet, written as CSV by `latency_network_tool`, is
the same file byte for byte in all four builds (MSVC and clang-cl, Debug and
Release).

| | Asked | Got |
|---|---|---|
| Lost | 5% | 504 (5.0%) |
| Duplicated | 1% of the rest | 90 (0.9%) |
| Held back | 1% of the rest | 83 (0.9%) |
| One-way delay | 65 to 85 ms, plus 50 if held back | 66 to 135 ms, mean 75.8 |

- Control: seed 43 loses 484 packets, only 36 of them in common with seed 42.
- The lost packets of one short run are written in a test.
- 170 packets (1.8% of those received) were overtaken by a newer one, about
  twice the number held back: 10 ms of jitter is enough to swap neighbours sent
  16.7 ms apart.
- The split-screen picture after 240 bot ticks is identical in all four builds.
- The step 1 recording still verifies.

**Caught: a test that passed for the wrong reason.** "Changing the latency does
not change which packets are lost" was green before the network existed, because
both runs lost everything. It now also checks that some packets, but not all,
are lost.

**Decisions**
- Every packet uses five random draws, needed or not. Otherwise one more
  duplicate would shift the luck of all later packets, and two settings could not
  be compared on the same bad luck.
- Raising the loss rate keeps the packets already lost and adds others.
- Each direction and each player has its own random generator.
- The server sends whole states, 32 to 288 bytes, not differences from the last
  one. Simpler, and a lost packet is repaired by the next one. Bandwidth is not
  what this project measures.

**Limits**
- Losses are independent. Real ones often come in bursts, which is harder. To
  reconsider at the measurements.
- The inputs still reach the server instantly, without the network, so the delay
  on screen is one way only (about 5 ticks). Step 3 sends them through it too.

## 2026-12-18: step 3, naive version with a server

Each client sends the keys it holds at every tick. The server plays one tick
with the newest keys it has from each player and sends the whole state to both.
Each screen shows the newest state it received, as it is.

**Measure.** For every change of keys, the number of ticks until the player's
screen shows a state the server computed with those keys or newer ones. The
server writes in each state the tick of the newest input it used from each
player, so the client knows when its change is on screen. A test checks that
this is the tick at which the character starts moving on screen.

**Proof.** `latency_delay_tool --sweep` plays the same bot match (same keys at
the same times, 361 key changes) at every round trip from 0 to 300 ms. The CSV is
identical in all four builds.

Without jitter or loss, the delay is exactly the expected one at every round
trip: each one-way trip rounded up to whole ticks of 16.7 ms (150 ms gives
2 x 5 ticks = 166.7 ms). With the target jitter and loss:

| Round trip | Expected | Median | Mean | 95% | Max |
|---|---|---|---|---|---|
| 0 ms | 0 | 16.7 | 18.5 | 33.3 | 83.3 |
| 50 ms | 66.7 | 66.7 | 68.5 | 83.3 | 116.7 |
| 100 ms | 100.0 | 116.7 | 119.2 | 133.3 | 166.7 |
| 150 ms | 166.7 | 166.7 | 167.9 | 183.3 | 200.0 |
| 200 ms | 200.0 | 216.7 | 218.5 | 233.3 | 250.0 |
| 300 ms | 300.0 | 316.7 | 318.6 | 333.3 | 366.7 |

The median is the expected value or one tick more at every round trip. At 150 ms,
seeds 1 to 8 give a mean of 167.9 to 169.7 ms and a maximum of 200 or 216.7 ms.
This is the number to beat: about 170 ms between a key and the screen.

- 50 tests pass in all four builds, with no warning in our code. The smoke
  picture is identical in all four builds.

**Found: the server misses about one input in five.** At 150 ms, 1,378 of the
7,200 server ticks (both players) are played with an old input because none
arrived in time, and as many inputs are never played. Jitter (+/-10 ms) is
large next to a tick (16.7 ms): inputs sent one tick apart often land in the
same server tick, then none in the next one. Losses add to it. The count
depends on where the latency falls within a tick: 1,378 at 150 ms, 2,043 at 0,
100, 200 and 300 ms, where the one-way trip is a whole number of ticks and
inputs land right on the tick boundary. A key held for one tick can be ignored
entirely. The bots hold keys 8 to 30 ticks, so the delays above barely show it.
A small buffer on the server would fix it at the cost of a little delay: to
decide with step 4, not done here.

**Failed: two of my own test expectations.**
- I expected at least 9 ticks of delay at the target conditions. Wrong: each
  way can take 65 ms, which is 4 ticks, so 8 is possible. Corrected before
  running the code; the measured minimum is indeed 8 ticks (133.3 ms).
- Against the empty first version of the code, one test crashed instead of
  failing (sorting an empty list). It now first checks the list is not empty.

**Decisions**
- Inputs are sent at every tick, changed or not. A lost packet is made up for by
  the next one; no acknowledgement, no resend.
- The server keeps no input buffer: newest input wins.
- A recording now holds the keys the players pressed and the states of the same
  game without a network, so `latency_replay_tool verify` still checks it.
  Replaying presses the same keys at the same times, through the network.
- A key change superseded by another before reaching the server is counted as
  seen when the newer one is. Rare with the bots.

## 2026-12-18: step 4, prediction, reconciliation, interpolation

**What was built.** The game now runs in a `methods::Session`: two clients, a
server and the two simulated networks, with the measures common to every
method. Only the client changes between methods:

- `NaiveClient` shows the newest state received, as before.
- `PredictionClient` plays its own keys at once on a copy of the game
  (prediction). When a newer state arrives, it starts again from it and plays
  again the keys the server has not played yet (reconciliation). The opponent's
  keys are guessed: the last ones the server played. The opponent is shown
  `--interp` ticks behind the newest state received, so that a lost or late
  state can be filled in between its neighbours (interpolation, never across a
  new round).

Each screen therefore mixes two moments: my circle in the present, the
opponent in the past. Bullets can follow either; both are measured
(`--bullets own`: mine in the present, the opponent's in the past with them;
`--bullets all`: all in the present).

**Server input buffer (shared by both methods).** Every packet now carries the
last 8 inputs, and the server keeps a queue per player: it plays each input once,
in order, `--buffer` ticks after the first input received would have let it.
When an input is still missing, it plays a copy of the previous one.
At 150 ms and 5% loss, seeds 1 to 8, inputs missed per match (both players):

| Buffer | 0 | 1 | 2 | 3 |
|---|---|---|---|---|
| Missed inputs | 1,651 | 161 | 8.9 | 0.4 |
| Naive key to screen, mean | 191.1 ms | 182.5 ms | 199.0 ms | 215.5 ms |

The default is 2 ticks. **The naive reference is re-measured with it: 199 ms
mean** (seeds 1 to 8), instead of 168 ms without buffer at step 3. The step 3
measure also counted inputs the server never played (see below).

**Measures.** For every change of keys: the ticks until the player's own screen
shows it, and until the opponent's screen does. On each screen: jumps (a circle
moving more than twice its speed in one tick, a new round aside), corrections
of the player's own circle, ticks where the opponent waits for a late state
(holds), and two bullet measures: when I am hit, the distance on my screen
from my circle to the nearest opponent bullet the tick before (hit gap); when
an opponent bullet appears, its distance to the opponent's circle (spawn gap).

**Proof.** `latency_delay_tool` at 150 ms, 10 ms jitter, 5% loss, 1% duplicates,
1% reordered, seeds 1 to 8, same bot keys; means per match, both players
together. Full results: [docs/data/step4-sweep.csv](data/step4-sweep.csv).

| Method (buffer 2) | My keys on my screen | My keys on the opponent's | Opponent jumps | Own jumps | Corrections |
|---|---|---|---|---|---|
| Naive | 199.0 ms | 199.1 ms | 76.5 | 74.2 | 0 |
| Prediction, interp 2 | **0 ms** | 228.3 ms | **0.4** | 2.9 | 4.2 |

The interpolation delay trades smoothness for delay on the opponent:

| Interp (ticks) | 0 | 1 | 2 | 3 | 4 |
|---|---|---|---|---|---|
| Opponent on my screen, mean | 200.2 ms | 212.1 ms | 228.3 ms | 244.9 ms | 261.5 ms |
| Holds per match | 2,333 | 279 | 14.0 | 0.6 | 0 |
| Opponent jumps per match | 44.1 | 8.9 | 0.4 | 0 | 0 |

With interp 2, seeds 4, 5 and 7 show one opponent jump each over a whole match;
with interp 3, none of the 8 seeds does.

With prediction, the server buffer no longer delays my own keys, only what the
opponent sees of me, and corrections: 318 per match with no buffer (each
missed input moves my circle), 9.9 with 1, 4.2 with 2, 4.0 with 3.

The two bullet views, with bots that aim at the opponent they see (below):

| | Hit gap, median | Spawn gap, median |
|---|---|---|
| Naive | 27.9 px | 0 px |
| Prediction, opponent's bullets in the past | **135.2 px** | 0 px |
| Prediction, all bullets in the present | 28.0 px | **55.5 px** |

In the past, I am hit by a bullet that is still 135 px away on my screen. In the
present, bullets touch me when they hit, but appear out of nowhere about 55 px in
front of the opponent who fired them. There is no free choice: it is the price of
showing my circle and the opponent's at two different moments.

**Video.** [docs/media/compare.mp4](media/compare.mp4), 10 s: Blue's screen with
the naive method on the left, with prediction on the right, same keys and same
network luck. Hollow circles are the server's positions: on the left Blue
follows its own, on the right it leads it. Made with:

```
latency_app --compare --frames <dir>
ffmpeg -framerate 60 -i <dir>/frame_%05d.png -c:v libx264 -crf 28 -pix_fmt yuv420p compare.mp4
```

- 69 tests pass in all four builds. The smoke check passes.

**Found**
- *Mispredicted hits are the big corrections.* Corrections of 250 to 290 px:
  my prediction plays a hit on the opponent the server never played (the
  opponent dodged). The round restarts on my screen, my circle jumps to its
  start, then back when the server's state arrives. With aiming bots: 28
  corrections per match, 179 px on average, 7.5 own jumps.
- *First-packet luck, twice.* The server sets its pace on the first input it
  receives, and the client sets the opponent's pace on the first state. When
  that packet was early, everything after it is one tick tighter: seed 1 misses
  56 inputs with buffer 2, other seeds 0 to 4; one player sees the opponent 1
  tick later than in naive instead of 2. An adaptive buffer would fix it;
  deferred to step 6, where real clocks also drift.
- *The random bots never hit each other.* Zero hits over a whole match, so the
  hit gap could not be measured. `bots::Aimer` walks towards the opponent it
  sees on its own screen and fires. Its keys depend on the screen, so they
  differ between methods: it scores 35 hits per match in naive and 65 with
  prediction. That is a property of this bot, not a result about the methods.

**Failed**
- *My delay measure counted inputs the server never played.* A key change was
  "seen" once the server reported an input tick at or after it, even when the
  server had played a copy of the previous input instead. Seed 1 without buffer
  showed a mean of 152 ms with 6,621 inputs missed; the truth is 337 ms, with
  a maximum of 1.2 s. A change now counts as seen only if the input played is
  the one pressed.
- *Jumps at a new round.* I first excused moves that land exactly on the start
  position. When the state of the hit is lost, the circle reappears at its
  start plus one tick of movement, and counted as a jump (2 to 15 per match with
  aiming bots). Each circle on screen now carries the rounds played in the state
  it comes from; a move is excused only when that number goes up. A round taken
  back (a hit guessed wrong) still counts: the player sees it.
- *Holds after the end.* The first count showed 240 holds on a perfect network:
  the 120 ticks after the match, when no newer state will ever come. Not
  counted any more.
- *Three test expectations.* With the buffer, the naive median became 12 ticks
  instead of 11, and two seeds no longer gave two different games (the buffer
  absorbs the network's luck): tests rewritten to check the network stats
  instead. With prediction, I expected the opponent exactly 2 ticks later than
  in naive; first-packet luck gives 1 or 2.
- *The app printed "4294967290 behind".* With prediction my circle is ahead of
  the server; the unsigned difference wrapped. The window now shows both
  signed: "you +6, opponent -7".

**Decisions**
- One server, with an input queue, for both methods; buffer 2 ticks by default.
- Prediction is the default method of the app and the tools.
- The opponent's keys are guessed as the last ones played.
- Defaults chosen after the measures: the opponent is shown **3 ticks** behind
  the newest state (the smallest delay with no opponent jump, for 17 ms more
  than 2 ticks), and **all bullets in the present** (a bullet touches the
  player it hits; appearing ahead of the shooter was judged the lesser evil).
  With these defaults, seeds 1 to 8: no opponent jump in any of the 8 random
  and 8 aimed matches; opponent shown 244.5 ms late with aiming bots, spawn
  gap median 59 px, hit gap median 28 px. A test checks the jumps on seeds 1
  to 4. The video was made again with them.
- Hits are predicted like everything else, so a wrong guess still undoes a
  round on screen (6.4 own jumps per match with aiming bots). Not predicting
  them would show hits late; left to rollback (step 5).
- Interpolation is in integers, between two states received; never across a new
  round; the bullet slots are matched by velocity.
- The score shown is the server's newest, never predicted.
