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
