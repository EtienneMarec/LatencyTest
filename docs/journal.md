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
