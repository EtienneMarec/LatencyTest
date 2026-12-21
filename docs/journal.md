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

## 2026-12-18: step 5, rollback

**What was built.** A third method with no server. `methods::RollbackPeer`
plays the whole game on each machine and sends its keys straight to the other
one (`protocol::PeerMessage`, 20 to 27 bytes):

- *Input delay*: a key pressed now is played `--delay` ticks later, on both
  machines.
- *Guess*: when the opponent's keys for a tick have not arrived, the peer
  assumes the opponent still holds the last keys of the unbroken run received.
- *Rollback*: the peer keeps the state of its last 32 ticks. When keys arrive
  that differ from the guess, it goes back to the tick before the first wrong
  one and plays every tick again up to the present.
- *Limit*: a peer never plays more than `--limit` ticks (8) with guessed keys;
  past that it waits for the opponent's keys.
- *Losses*: each packet carries the last 8 inputs, as at step 4.
- *Desync detection*: a tick is confirmed once both players' keys are known up
  to it. Each peer logs the hash of every confirmed state and sends the newest
  one in each packet.
- *Staying level*: each packet carries the sender's advantage (its newest input
  tick minus the opponent's newest received). If one peer runs N ticks ahead,
  its advantage is 2N more than the other's, whatever the latency. Every second,
  a peer compares the two, averaged over that second, and waits half the
  difference.

Both circles are shown in the present, from the one state the peer plays: no
interpolation, no smoothing. A wrong guess moves the opponent at once.

`methods::Session` runs either a server and two clients, or two peers on one
simulated link. The measures are the same. Rollback screens give game ticks;
the session turns them back into the client tick each key was pressed at.
`Session::true_state()` is the server's state, or with rollback, the game played
with every key taken so far, without a network.

**Topology (user's choice).** The same conditions on every link: 150 ms round
trip, 5% loss. With a server, the opponent's keys travel two links; peer to peer,
one. Rollback's opponent delay below comes mostly from that, and is a real
advantage of peer to peer, not of rollback itself.

**Proof.** `latency_delay_tool` at 150 ms, 10 ms jitter, 5% loss, 1% duplicates,
1% reordered, seeds 1 to 8, random bots; means per match, both players
together. Full results, random and aiming bots:
[docs/data/step5-sweep.csv](data/step5-sweep.csv).

- Over all 96 matches (6 settings × 8 seeds × 2 kinds of bots), both peers end
  with the same confirmed hashes, equal to the true state; no desync is ever
  reported. A test checks it on seeds 1 to 8.
- No rollback goes deeper than 8 ticks.

| Method | My keys on my screen | My keys on the opponent's | Opponent jumps | Opponent jump, median | Rollbacks | Ticks played again |
|---|---|---|---|---|---|---|
| Naive | 199.0 ms | 199.1 ms | 76.5 | 12 px | – | – |
| Prediction, interp 3 | **0 ms** | 244.9 ms | **0** | – | – | – |
| Rollback, delay 0 | **0 ms** | **84.4 ms** | 300.0 | 24 px | 361 | 1,827 |
| Rollback, delay 1 | 16.7 ms | 84.4 ms | 299.9 | 20 px | 361 | 1,467 |
| Rollback, delay 2 | 33.3 ms | 84.4 ms | 294.0 | 16 px | 361 | 1,106 |
| Rollback, delay 3 | 50.0 ms | 84.4 ms | 233.4 | 12 px | 361 | 745 |

- The opponent sees my keys after one trip (5 ticks), whatever the delay up to
  5: the delay only hides part of the trip.
- Almost every key change of the opponent is a jump on my screen: the guess
  is wrong for the ticks of one trip minus the delay, and the circle moves
  that many ticks of movement at once (4 px per tick, twice that when
  turning back). The delay makes the jumps smaller, not rarer, until delay 3
  where some fall under the jump threshold (8 px).
- Bullets: one state, one moment. Hit gap median 28 px, like naive; spawn gap
  median 0 px, against 59 px with prediction (aiming bots).
- With aiming bots, a hit guessed wrong is taken back 0.8 times per match at
  delay 0, 0 from delay 1.
- Cost: at delay 0 each peer plays about 0.25 extra ticks per tick, at most 8
  in one frame. Time per frame is for step 7.

Round trip sweep, delay 2, seed 1 (`latency_delay_tool --sweep --method
rollback --delay 2`):

| Round trip | 0 | 50 | 100 | 150 | 200 | 250 | 300 ms |
|---|---|---|---|---|---|---|---|
| Opponent's keys | 33 | 36 | 60 | 84 | 110 | 134 | 162 ms |
| My keys | 33 | 33 | 33 | 33 | 33 | 34 | 39 ms |
| Mean rollback | 0 | 1.1 | 1.6 | 3.1 | 4.6 | 6.0 | 6.6 ticks |
| Waits at the limit | 0 | 0 | 0 | 0 | 4 | 94 | 845 |

Past about 200 ms, the limit of 8 is reached and players wait: their own keys
start to show late.

- 84 tests pass in all four builds. The smoke check passes with
  `--method rollback`.

**Found**
- *The limit already brings a late player level.* A peer that starts first
  plays its 8 allowed ticks, then waits for the other's first keys: a 3 or
  10 tick head start is down to 1 tick within half a second and gone within
  2 seconds, with or without the advantage exchange. That exchange matters only for a lead smaller than the limit minus
  the trip, or with a larger limit: with a limit of 20 and a 10 tick late
  start, the lead stays 10 ticks for good without it (the late player never
  rolls back, the early one does all of it), and drops to 0 within 3 seconds
  with it. Tested both ways. At step 6, real clocks drift: this is when it
  will matter.
- *A desync is noticed within 8 ticks by both peers* (test with a state
  changed on purpose on one machine). The hash in packets gives a tick at or
  after the first wrong one; comparing the two hash logs gives the exact tick.
  On two real machines, these logs are files to compare.

**Failed**
- *The first rollback test crashed.* Two measures still read the screen through
  the server clients, which do not exist with rollback. They now go through
  `Session::view`.
- *"Every rollback is one trip deep" was wrong once per match.* The last key
  change can be found out after the end of the match, when no new tick is
  played any more: fewer ticks to play again. The test allows it for the last
  one only.
- *Comparing advantages tick by tick made players wait for nothing.* Jitter
  and losses move the newest input received by one tick: with a 10 tick late
  start, each peer waited once without reason after they were level. The
  advantages are now averaged over the second before comparing.

**Decisions**
- Peer to peer with the same conditions per link as the server methods (user's
  choice); the journal and the README must say so.
- Limit 8 ticks, then wait (user's choice, as GGPO by default).
- No smoothing of the opponent's jumps (user's choice): it would hide what is
  measured, and is graphics polish.
- The guess is the last keys of the unbroken run received, as in GGPO; keys
  received past a gap are used, but do not change the guess.
- Each packet carries the last 8 inputs, not every input not yet acknowledged.
  An input is then lost for good only if 8 packets in a row are, about once in
  10^10 at 5% loss; the peers would then wait forever. Acknowledgements are
  left for step 6 if real losses come in bursts.
- Default input delay: **2 ticks** (user's choice, from the table above): own
  keys 33 ms late, opponent jumps of 16 px instead of 24, 40% fewer ticks
  played again than with no delay. A test checks seeds 1 to 4 with the
  defaults: same state on both peers, own keys always 2 ticks late.

**Video.** [docs/media/compare-rollback.mp4](media/compare-rollback.mp4), 10 s:
Blue's screen with prediction on the left, rollback with the defaults on the
right, same keys and same network seed (rollback has one link instead of two,
so its packet luck differs). Hollow circles are the true positions: with
prediction, Blue leads them and Red trails them; with rollback, both are 2
ticks behind them (the input delay), and Red jumps when a guess was wrong.
Made with:

```
latency_app --compare --left prediction --frames <dir> --method rollback
ffmpeg -framerate 60 -i <dir>/frame_%05d.png -c:v libx264 -crf 28 -pix_fmt yuv420p compare-rollback.mp4
```

## 2026-12-18: step 6, real UDP

**What was built.** Rollback only (user's choice): the two server methods stay
on the simulated network.

- `net::UdpTransport`: a non-blocking Winsock UDP socket behind the same
  `net::Transport` interface as the simulated network. It knows one remote
  address and drops packets from anyone else.
- `net::Impairment` and `net::ImpairedTransport`: the simulated network's
  latency, jitter, loss, duplicates and reordering, taken out of
  `SimulatedNetwork` so that they can sit in front of any transport (user's
  choice: the target conditions are added on top of the real network). Still
  5 random draws per packet. `SimulatedNetwork` is now two `Impairment`s; the
  step 5 sweep gives the same CSV rows as before, byte for byte (naive,
  prediction and rollback, seeds 1 and 5, random and aiming bots).
- `protocol::HelloMessage` (3 bytes: kind, protocol version, input delay). A
  peer sends one every 100 ms until it hears the other. Peers with another
  version or input delay refuse each other: with different delays, the same
  key would be played at different ticks and the games would split at once.
- `online::PeerLink`: one `RollbackPeer`, one UDP socket, the added conditions,
  and the hello. The caller gives the time, as everywhere in the network code.
- `latency_peer`: one player per process, played by a bot, no window. It runs
  on the real clock (`steady_clock`), writes the hash of every confirmed tick
  to a file, and prints what it measured as one CSV line. `--compare a b` gives
  the first tick where two hash files differ. `--clock-rate` makes this
  player's game clock run faster or slower than real time (the network's time
  stays real), as two machines' clocks would.
- `--sync off` turns off the time sync of step 5, to measure what it does.
- `scripts/udp_proof.ps1`: starts both processes for each run, compares their
  hash files, and gathers the CSV lines.
- `latency_app --udp --player N`: one window per player, keyboard or `--bot`.
  Each window only shows what its machine knows, so there are no hollow
  circles: no machine knows the true game before both keys arrive.
  The window's drawing moved to `src/app/view.cpp`; the smoke image before and
  after is the same file, byte for byte.

**Proof.** Six matches of 60 s (3600 ticks), two processes on this PC over
127.0.0.1, with the target conditions added (150 ms round trip, 10 ms jitter,
5% loss, 1% duplicates, 1% reordered), input delay 2, limit 8. Every run ends
with **the same hash for all 3600 confirmed ticks on both players**. One line
per player in
[docs/data/step6-udp.csv](data/step6-udp.csv):

| Run | Red's clock | Sync | Rollbacks (Blue/Red) | Deepest | Waits (Blue/Red) | Opponent jumps (Blue/Red) | Median jump (px) |
|---|---|---|---|---|---|---|---|
| seed 1 | 1.00 | on | 179 / 182 | 5 / 5 | 0 / 0 | 132 / 156 | 16 / 17 |
| seed 2 | 1.00 | on | 179 / 182 | 3 / 6 | 0 / 0 | 99 / 157 | 12 / 20 |
| seed 3 | 1.00 | on | 179 / 182 | 5 / 5 | 1 / 0 | 143 / 132 | 20 / 14 |
| seed 4 | 1.00 | on | 179 / 182 | 4 / 5 | 0 / 0 | 134 / 156 | 16 / 16 |
| fast, sync | 1.01 | on | 178 / 182 | 5 / 6 | 0 / 35 | 80 / 158 | 12 / 24 |
| fast, no sync | 1.01 | off | 88 / 182 | 4 / 8 | 0 / 33 | 35 / 158 | 12 / 28 |

Added losses: 158 to 207 packets of about 3700 per player and run (4.3% to
5.6%). Each match took 61.0 s: 60 s of play, then 1 s to send the last keys.

What the numbers say:
- *Same final state for seeds 1 to 4.* The bots' keys do not depend on the
  seed; the seed only changes the network's luck. Different packet luck,
  different rollbacks, same game: what the rollback is for. Seed 3's one wait
  does not change it: as I read the code, it came in the last 2 ticks, whose
  keys would be played after the end of the match. A wait anywhere else shifts
  every later bot key by one tick, which is why the two fast runs end on other
  states.
- *Rollbacks per player do not change with the seed* (179 and 182). One way is
  75 ms, 4.5 ticks, more than the 2 ticks of input delay: every time the
  opponent changes keys, the guess is wrong once. The count is the number of
  times the other bot changes keys.
- *Opponent jumps per player (99 to 158)* match step 5's simulated network
  (294 per match for both players together).
- *A clock 1% fast* plays 36 extra ticks in 60 s. With sync, Red waited 33
  times on the sync and 2 on the limit, 35 in all: the clock drift is caught.
  Without sync, the limit catches it instead (33 waits), but Red then runs up
  to 8 ticks ahead: its rollbacks go 8 ticks deep instead of 5 or 6, and its
  median opponent jump is 28 px (24 with sync, 14 to 20 with equal clocks).
  Blue, behind, gets Red's keys before it needs them half of the time: 88
  rollbacks instead of 179. Being behind is comfortable for the one behind and
  costly for the one ahead; the sync keeps the cost even.
- *Longest gap between two loops*: 7.7 to 16.9 ms in these runs, under one
  tick, with Windows' timer set to 1 ms (`timeBeginPeriod`): at the default
  15.6 ms, a 1 ms sleep can last a whole tick. The first match, run by hand
  before the script, had one gap of 121 ms on Blue and 86 ms on Red, cause not
  checked; that match still ended in sync.

Two windows with bots (`latency_app --udp --player N --bot --end-image`) both
ended on the same picture, confirmed to tick 3600, "in sync"; Red's window
waited 11 times to stay level with Blue's.
[docs/media/udp-windows.png](media/udp-windows.png).

A test (`tests/peer_link_test.cpp`) plays 600 ticks between two `PeerLink`s
over real sockets in one process, with time given by the test, and checks
equal hashes; another checks that a peer with another input delay is refused.
Ten runs in a row passed.

**Limits.** All of it on one PC, over 127.0.0.1: the real network adds almost
nothing, and the conditions are added in software. Two machines were not
tried. The sockets bind to 127.0.0.1 by default so that Windows does not ask
for a firewall rule; playing between two machines needs `--local` with the
machine's own address, and the firewall rule.

**Failed or surprising**
- *Windows reports a lost packet on the next receive.* Sending UDP to a port
  where nobody listens yet makes the next `recvfrom` fail with
  `WSAECONNRESET`, on a connectionless socket. It happens when one player starts
  before the other, or after the other has closed. The transport ignores it and
  counts it (`udp_errors`: 0 to 3 per run).

**Decisions**
- No acknowledgements. Each packet still carries the last 8 inputs, as in
  step 5. Over UDP with 5% loss, no input was lost for good in any run, and no
  match stalled.
- The game clock and the network clock are separate: `--clock-rate` changes
  only the first, as a slow or fast machine would.
- Different input delays are refused at hello rather than negotiated: two
  players can agree before starting, and the code stays simple.
- `--sync` and `--clock-rate` were added to measure the step 5 time sync with a
  real cause of drift, not to be used in play.

Made with:

```
powershell -ExecutionPolicy Bypass -File scripts/udp_proof.ps1 -Out docs/data/step6-udp.csv
latency_app --udp --player 0 --bot --end-image a.png   (and --player 1, at the same time)
ffmpeg -i a.png -i b.png -filter_complex "[0][1]hstack" udp-windows.png
```

## 2026-12-18: step 7, measurements

**What was built.**
- `latency_delay_tool --grid`: every method at round trips of 0, 50, 100, 150
  and 250 ms and losses of 0, 1, 5 and 10%, seeds 1 to 8, random and aiming
  bots: 960 matches on the simulated network, in about 17 s. Jitter (10 ms),
  duplicates (1%) and reordering (1%) stay at the target values everywhere
  (user's choice: the values are round trips, as everywhere in the project).
- `Session::time_work(clock)`: times each machine's own work at every tick:
  a client's sending, receiving and screen; the server's tick; a peer's two
  halves of a tick. The session reads no clock unless one is given, so the
  measures and the tests stay deterministic; a test checks that a timed and an
  untimed session give the same screens. `--timing <file>` writes the times to
  their own CSV (user's choice), since they change from run to run.
- `latency_bench`: the cost of a rollback by depth, from 1 to 16 ticks. Two
  peers play a whole match on a perfect network; at every tick, Blue goes back
  N ticks and plays them again, 20 times per depth, through
  `RollbackPeer::replay_for_benchmark`, the same code as a real rollback. The
  Windows clock counts in steps of 100 ns, so single calls cannot be timed.
- `python scripts/measure.py`: builds in Release, runs both tools, and draws
  four charts in `docs/media/`. `--plots-only` redraws from the CSV files.

**Proof.** The command was run twice: `docs/data/step7-grid.csv` came out the
same, byte for byte (SHA-256 starting 5a2618c4656203ec); 960 matches, no
desync. Times differ between runs, as expected: a rollback of 8 ticks measured
380, 381, and in a first trial 426 ns.

**At the target conditions** (150 ms, 5% loss, random bots, mean of 8 seeds,
both players): the same numbers as at steps 4 and 5.

| Method | Own keys | Opponent's keys | Opponent jumps | Corrections or rollbacks | Work per tick, mean / p99 |
|---|---|---|---|---|---|
| Naive | 199 ms | 199 ms | 76.5 | 0 | 0.85 / 1.6 µs |
| Prediction | 0 ms | 245 ms | 0 | 4.2 | 1.56 / 2.9 µs |
| Rollback | 33 ms | 84 ms | 294 | 361 | 1.32 / 2.7 µs |

Work per tick is the mean over all the grid's random-bot matches, of one
player's machine; the server works 1.8 µs per tick on average.

**What the charts say.**
- [Delay](media/step7-delay.png): loss hardly changes any delay, up to 10%:
  each packet carries the last 8 inputs, so one loss costs nothing, and
  prediction and naive show the newest state that arrived. Naive and
  prediction's opponent grow with the full round trip; rollback's opponent with
  one way only (one link instead of two), and not below the 2 ticks of input
  delay. At 250 ms, rollback's own keys come 1 to 2 ms later: the peers wait
  for the limit, 91 times per match at 5% loss.
- [Jumps](media/step7-jumps.png): rollbacks reach 361 per match from 100 ms
  on: past 2 ticks of one way, every key change of the opponent is guessed
  wrong once. Jumps follow more slowly, 0 at 0 ms, about 175 at 100 ms, then
  about 300: a jump is a move of more than twice a player's speed in one
  frame, and a short rollback can stay under it (from the rule, not measured
  separately). Prediction
  has none: the opponent is shown in the past, between two known states.
  Naive's grow with the loss (14 to 143 at 0 ms), each lost state being
  skipped.
- [Work](media/step7-compute.png): at most a few µs per tick for every method,
  against a tick of 16,667 µs: computing is not what limits any of them here.
  The lines cross and wobble from run to run; they are noise at this scale. The
  largest single ticks reached 2.9 to 8.7 ms, most likely the system pausing
  the process (not checked); the 99th percentile stays under 5 µs.
- [Rollback cost](media/step7-rollback-cost.png): a straight line, about
  48 ns per tick played again, plus 5 ns (least squares over 1 to 16 ticks).
  8 ticks: 382 ns in the committed CSV. A normal tick of
  a peer costs more (710 ns): it builds and reads messages, hashes the
  confirmed state and composes the screen. The replays run 20 times in a row,
  with the state in the cache; a real rollback can cost more.

**Not explained**
- *Naive's jumps at 0% loss go up and down with the round trip:* 14 at 0 ms,
  35 at 50, 13 at 100, 35 at 150, 36 at 250. The high ones are the round trips
  whose one way (25, 75, 125 ms) ends in the middle of a tick, which suggests
  how jitter moves arrivals across tick boundaries; I have not checked it, and
  a first reasoning gave the opposite. It does not change any conclusion: with
  loss, the losses' jumps dominate.

**Decisions**
- The grid runs on the simulated network, not UDP: it is reproducible, and
  step 6 showed rollback behaves the same over UDP.
- The charts use the random bots; the aiming bots' matches are in the CSV.
- Times are of one Release build on one PC; the README says so.

Made with:

```
python scripts/measure.py
```

## 2026-12-19: step 9, hit registration with the rule `present`

Design: [hit registration](plans/2026-12-18-hit-registration-design.md),
plan: [step 9](plans/2026-12-18-hit-registration-plan.md).

**What was built.**
- Rules chosen before the match and kept in the state: a weapon (slow bullets,
  or `kHitscan`, an instant shot along a free aim) and an arena (`open`,
  `walls`, `peek`, `crossing`). The defaults play the game of steps 1 to 7; the
  fixed replay hash changed once, because the state now hashes the rules.
- Aim in every input (-127 to 127 per axis), walls that stop players and slow
  bullets, spawns per arena. In `peek` and `crossing` one player moves and the
  other holds; roles swap on every round, and a round ends on a hit.
- `sim::ray_hits` and a hit context: `step()` can be told where each shot
  looks for its target. Today every server uses the target's present position
  (the rule `present`); steps 10 and 11 will fill the context differently.
- One network per player (`--rtt 30,200`). With a server, each player's
  conditions apply to their link both ways; on the rollback peer link, to the
  packets that player sends (the sum would have changed the step 7 grid).
- Prediction plays its own instant shots against the opponent where its
  screen shows them; it does not guess the opponent's shots.
- The window: `--weapon`, `--arena`, mouse aim for Blue, walls, tracers.
- `bots::Duelist`: fires on sight after a seeded reaction of 150 to 300 ms,
  with a seeded aim error; peeker and holder, runner and shooter (the runner
  never fires), or hunters walking the shortest way around the walls.
- Per-shot measures in `Session`: each shot of the real game is compared with
  the frame the shooter's screen showed when they pressed (seen on target and
  refused, seen off target and given); each hit taken, with whether the whole
  circle was behind a wall on the target's screen; rounds won by role.
- `latency_hit_tool --grid`: 3 methods, the arenas `peek`, `crossing` and
  `walls`, the round trip pairs 30/30, 30/100, 30/200, 100/200 and 30/300 ms,
  each also with the seats swapped, losses of 0 and 5%, seeds 1 to 8:
  1,296 matches, one CSV row per player, in about 30 s.
  `python scripts/hit_table.py` prints the table below from it.

**Proof.** The grid gives the same `docs/data/step9-hits.csv` in the four
builds, byte for byte (SHA-256 starting 400876bd38d74c63), with no compiler
warning; `ctest` passes in the four; `latency_delay_tool --grid` still gives
the committed `step7-grid.csv` byte for byte. On a perfect network no shot is
refused, none is given unseen and no hit is taken behind cover (test, 3
methods, 3 arenas). The UDP proof of step 6 was run again, since every
message now carries aims and the hello carries the rules: the same hash at
every one of the 3,600 ticks in 6 matches out of 6 (default rules: slow
bullets, open arena).

At 5% loss, 8 seeds and both seat orders summed; at 30/30 the two players
are pooled. "Seen hits refused": of the
shots the shooter's screen showed on target, the share the real game counted
as a miss. "Behind cover": of the hits a player took, the share where their
screen, on the frame before, showed their whole circle hidden from the
shooter. Rollback has no server: its real game is the one played with every
key.

| Method | Arena | Player | Seen hits refused | Hits taken behind cover |
|---|---|---|---|---|
| Naive | peek | 30/30 | 62% (901/1462) | 0% (0/561) |
| Naive | peek | 30 vs 200 | 57% (1052/1855) | 0% (0/5) |
| Naive | peek | 200 vs 30 | 100% (1050/1055) | 0% (0/803) |
| Prediction | peek | 30/30 | 3% (22/787) | 0% (2/765) |
| Prediction | peek | 30 vs 200 | 4% (27/705) | 0% (0/676) |
| Prediction | peek | 200 vs 30 | 0% (3/679) | 0% (0/678) |
| Prediction | crossing | 30/30 | 94% (183/194) | 36% (12/33) |
| Prediction | crossing | 30 vs 200 | 98% (47/48) | no hit taken |
| Prediction | crossing | 200 vs 30 | 100% (298/298) | 100% (7/7) |
| Rollback | peek | 30/30 | 22% (246/1131) | 0% (0/885) |
| Rollback | peek | 30 vs 200 | 20% (214/1067) | 0% (0/896) |
| Rollback | peek | 200 vs 30 | 19% (209/1105) | 0% (0/853) |
| Rollback | crossing | 30/30 | 27% (89/326) | 0% (0/281) |
| Rollback | crossing | 30 vs 200 | 21% (67/317) | 0% (0/300) |
| Rollback | crossing | 200 vs 30 | 25% (82/323) | 0% (0/298) |

Naive in `crossing` is left out: 12 to 21 seen hits per line, too few to
read. Loss 0% gives the same picture within 5 points (`--loss 0`).

**What the numbers say.**
- *Naive favors the low ping outright.* The 200 ms player's seen hits are all
  refused but 5; in `peek` they won 5 rounds of 807, in `walls` 95 of 787.
  Even at 30/30, 62% are refused: naive shows the shooter's own circle late
  too, and the target has moved on by the time the server plays the shot
  (reasoning, not measured separately).
- *Prediction gives the peeker every round, whatever the ping.* In `peek`, the
  holder won 3 rounds of 763 at 30/30 and none of 1,354 at 30/200. The holder
  stands still, so the peeker's screen shows them where they are; the holder
  sees the peeker late (one way, the buffer and 3 ticks of interpolation) and
  reacts too late (reasoning, not measured separately). Hits on a still
  target are given (0 to 4% refused).
- *Prediction cannot hit a moving target under `present`.* In `crossing`,
  94% of the seen hits are refused at 30/30 and 98 to 100% with a 200 ms side:
  the shooter's screen shows the runner in the past, and the server judges
  the shot on where the runner is now. The 16 matches at 30/200 gave 7 rounds
  in all, each won by the 30 ms shooter: a holder who never hits keeps the
  runner running for the whole match. This is what the rule `rewind` of step 10 is for.
- *Prediction's runner is shot behind cover.* The runner's screen shows their
  own circle ahead of the server. The 200 ms runner was hit 7 times, all with
  their whole circle behind the wall on their own screen; at 30/30, 12 of 33.
- *Rollback is even, but refuses a fifth of what it shows.* Seen hits refused
  stay between 19 and 27% whatever the pings. A key is played 2 ticks after
  it is pressed (the input delay), so a moving target has moved on when the
  shot leaves (reasoning, not measured separately). No hit is taken behind
  cover. Wins stay even in `peek` (853 and 896 rounds); in `walls` the 200 ms
  player won 473 rounds and the 30 ms player 407. Each player's own packets
  carry their latency, so the 200 ms player sees the other after 15 ms and is
  seen after 100 ms; that this explains the gap is a guess, not measured.

**Found while building.**
- *Shots were judged after the tick's movement*, while the player aims on the
  frame before. With prediction, the state received after a hit is already the
  next round, so "the frame the shot is drawn on" showed the respawned
  opponent. Rule changed: an instant shot fires from, and is tested against,
  the positions at the start of the tick. Slow bullets unchanged, step 7 grid
  identical. Side effect: with no aim, the facing used is the one before this
  tick's move.
- *Prediction and the opponent's shots:* under hitscan, the client does not
  guess them. Test: at 200 ms, Blue sees a hit, the server refuses it, and
  Blue's circle jumps back more than 100 px.
- *The duelist, perfect network, 8 seeds:* `peek` 122 to 126 rounds, the
  peeker winning 49 to 61%; `crossing` 37 to 55 rounds, the holder winning all
  of them (the runner never fires); `walls` 61 to 68; `open` 273 to 283.
- *Shots "unjudged"* are pressed on a frame of an earlier round: the bot keeps
  firing for a few ticks into the next round.

**Failures.**
- The duelist's greedy choice of waypoint oscillated, stuck at (302, 227) for a
  whole match; replaced by a shortest path over the waypoints, keeping a
  waypoint until it is reached.
- Its aim error was never drawn again: the cooldown is decremented before the
  fire test, so no screen showed it at 0. It is now drawn again when the bot's
  own shot shows. A runner stuck at the bottom gave 4 rounds per match in
  `crossing`: it now turns back.
- Counting rounds by the sum of the scores, then by `state.round` in the
  screen, changed 4 lines of the step 7 grid; undone, a separate
  `Screen::own_round` field was added.
- With rollback, a trade found late added a hit to a round the screen had
  already left, and counted it "behind cover" against the next round's frame;
  cover is now judged only when the hit ends the round shown.
- The planned test, "on `crossing` at 30/200 the high-ping shooter is refused
  more", could not hold: a 200 ms shooter never hits the runner, the match
  stays in its first round and the 30 ms player gets 1 seen hit in two
  matches. And with prediction the claim is false in `peek` (2/88 at 30 ms,
  0/86 at 200 ms). The tests now check what was measured (user's choice):
  naive in `peek`, the high ping refused more; prediction at 200 ms, refused
  on `crossing`, given on `peek`.
- The first hit grid put the 30 ms player always in seat 0, who runs first:
  with prediction in `crossing`, the 30 ms player never shot. The swapped
  pairs were added (user's choice), rather than a time limit per round, which
  would have been a new game rule.

**Not checked.**
- Mouse aim in the window has not been tried by hand.
- The cover test treats a circle as hidden when its centre and its two sides
  across the line of sight are; a corner can cut between them.

**Decisions**
- The bots draw their reaction times and aim errors from the match seed, so
  the 8 seeds are 8 different duels, not one duel on 8 networks.
- Jitter (10 ms), duplicates and reordering (1% each), the server buffer
  (2 ticks), interpolation (3 ticks) and the rollback input delay (2 ticks)
  stay at their defaults in the grid.
- No time limit per round: the rules of the duels stay as designed.

Made with:

```
build/msvc/src/tools/Release/latency_hit_tool.exe --grid > docs/data/step9-hits.csv
python scripts/hit_table.py
```

## 2026-12-19: step 10, the rule `rewind`

Plan: [step 10](plans/2026-12-18-hit-registration-plan.md).

**What was built.**
- Every input sent to the server carries `view_tick`: the server tick of the
  opponent on the screen the key was pressed on (interpolated tick included).
  4 more bytes per input; protocol version 3.
- `--hit-rule rewind` (prediction only; naive and rollback ignore it): the
  server keeps its last 64 states and tests an instant shot against the
  opponent where the shooter's screen showed them, if that screen is at most
  `--rewind-limit` old (default 200 ms, the value published for CS2, not
  verified). Older, the shot is judged on the present. A shot pressed on a
  screen of an earlier round is dropped: the player has been hit, or has hit,
  since. The default rule stays `present`: the step 7 and step 9 CSVs are
  unchanged, byte for byte.
- Measures: shots tested in the past and how far back, shots dropped.
- `latency_hit_tool --sweep`: prediction under `present`, then `rewind` with
  the limit at 0, 50, 100, 150, 200, 300, 500, 800 and 1,000 ms; 30/200 and
  100/200 both ways round; peek, crossing and walls; 5% loss; seeds 1 to 8:
  960 matches in about 30 s. `python scripts/measure.py` now also plays it
  into `docs/data/step10-rewind.csv` and draws
  [the chart](media/step10-rewind.png).

**Proof.** The sweep gives the same CSV in the four builds, byte for byte
(SHA-256 starting 431ae62232c4f553), with no compiler warning; `ctest`
passes in the four; `python scripts/measure.py` remakes it and leaves
`step7-grid.csv` unchanged. Tests: a shot whose screen is 10 ticks old hits
the opponent where they were with a limit of 10 or 12 ticks, and misses with
9; a shot from an earlier round's screen is dropped under `rewind` and plays
under `present`; on a perfect network nothing is rewound or dropped.

At 30/200 ms, 5% loss, 8 seeds and both seat orders summed. Refused: of the
shots the shooter's screen showed on target. Cover: of the hits the player
took, those with their whole circle hidden on their own screen.

| Arena | Rule | 30 ms player: refused / cover / rounds won | 200 ms player: refused / cover / rounds won |
|---|---|---|---|
| Crossing | present | 98% (47/48) / no hit taken / 7 of 7 | 100% (298/298) / 100% (7/7) / 0 of 7 |
| Crossing | rewind 200 ms | 0% (0/8) / no hit taken / 8 of 8 | 100% (337/337) / 100% (8/8) / 0 of 8 |
| Crossing | rewind 1,000 ms | 0% (0/291) / 100% (290/290) / 291 of 581 | 0% (0/290) / 100% (291/291) / 290 of 581 |
| Peek | present | 4% (27/705) / 0% / 678 of 1,354 | 0% (3/679) / 0% / 676 of 1,354 |
| Peek | rewind 1,000 ms | 0% (0/715) / 1% (9/663) / 715 of 1,364 | 7% (48/711) / 0% (3/715) / 663 of 1,364 |
| Walls | present | 0% (2/654) / 0% / 652 of 923 | 5% (17/361) / 0% / 344 of 923 |
| Walls | rewind 1,000 ms | 0% (0/635) / 0% / 635 of 922 | 0% (0/363) / 0% / 363 of 922 |

(Rounds won can add up to more than the rounds: a trade scores for both.)

**What the numbers say.**
- *How far back is the round trip plus 83 ms.* The rewind's median per match,
  at a limit of 1,000 ms, was 133 ms for the 30 ms player and 300 ms for the
  200 ms player, in every arena: the round trip, plus
  the server buffer (2 ticks) and the interpolation (3 ticks), plus the tick
  boundaries. So a limit of 200 ms covers the 30 ms player and never the
  200 ms player: at 200 ms the 200 ms shooter is still refused 337 times out
  of 337 in `crossing`, as under `present`. The 100 ms player sits at the
  edge: 88% refused at 200 ms, none at 300 ms. A "200 ms limit" means
  different pings in different games, depending on what they add to the
  round trip.
- *Rewind makes the crossing playable.* With a limit of 500 ms or more,
  nothing seen is refused, and the rounds split evenly (291 and 290 of 581)
  instead of the match being stuck in one round.
- *The price: every hit on the runner lands behind cover.* At 1,000 ms, all
  581 hits taken in `crossing` came with the runner's whole circle hidden on
  their own screen, for both pings. The shot is judged where the shooter saw
  the runner, a reaction time plus a rewind ago, and the runner's own screen
  is ahead of the server; by then they have reached the next cover
  (reasoning, not measured separately). Under `present` at 30/30 it was 36%.
- *Peek and walls barely move.* In `peek` the holder stands still, so the
  past and the present are the same place; the wins stay even (715 and 663
  of 1,364). In `walls` the 30 ms player keeps the edge: 652 rounds to 344
  under `present`, 635 to 363 at 1,000 ms. Rewind does not take the low-ping
  player's earlier view of the opponent away.
- *Not explained:* in `peek`, the 200 ms player's seen hits refused go from
  0% (3/679) under `present` to 7% (48/711) under `rewind`, at every limit,
  even 1,000 ms where all their shots are rewound. Rewind moves the target,
  not the shooter: a 200 ms peeker who sees themselves out of cover may still
  be behind the wall on the server. That is a guess; refusals are not split
  by role or by wall.

**Failures.**
- A test expected a fire button held during the cooldown, on an old screen,
  not to count. A new round resets the cooldown, so it really fires: the test
  was wrong, removed.
- The first count of dropped shots gave 99 for 22 shots fired in one match: a
  dropped shot leaves no cooldown, so a held button was refused at every
  tick. Now counted at most once per cooldown. Even so, in `peek` the 200 ms
  player has about 1,050 dropped shots for 735 fired: the duelist keeps
  firing for 300 ms on the old round's screen after every hit.
- A limit of 250 ms in a test gave no rewound shot at all in `crossing` at
  30/200 (the 200 ms player needs 300 ms); the test uses 500 ms.

**Not checked.**
- Rewind in the window by hand.
- Shots from the shooter's own past position (the other half of what a
  client saw) are not tried: the design rewinds the target only, as Source
  does.

**Decisions**
- Default limit 200 ms; sweep at 5% loss only (user's choices).
- A rewind of 0 ticks is counted as "in the present".
- `view_tick` is a 32-bit tick per input rather than a delta: simpler, and
  no simulated loss depends on the size of a packet.

Made with:

```
python scripts/measure.py
```

## 2026-12-19: correction, prediction shot at an opponent from another round

Found in step 11, task 1 ([plan](plans/2026-12-18-hit-registration-plan.md)),
while explaining the step 10 entry's "not explained": in `peek`, the 200 ms
player's seen hits refused went from 0% under `present` to 7% under `rewind`.

**The cause, traced tick by tick (peek, 30/200, seed 1).** The 30 ms player
hits; the server starts a new round. The 200 ms client's own circle comes from
the newest state, so it is in the new round, while the opponent is shown 3
ticks in the past, still in the old one, close to where the client has just
respawned. The bot was already firing: the client played that shot against the
opponent it showed, predicted a win, then a second one (a new round resets the
cooldown). In that trace its screen ran 2 rounds ahead of the server (round 3
against 1) for 15 ticks, until its inputs were confirmed. In that time it
fired at an opponent drawn right next to it, and the server refused. Each
refused shot was split by cause (new `PlayerMetrics::refused_by_cause`, not in
the CSVs): from the server's shooter, the target as shown is missed. In a
diagnostic run (8 seeds, both seat orders, 1,000 ms, 5% loss and 10 ms jitter
but no duplicated or reordered packet, unlike the sweep: 51 refusals there, 48
in the sweep), all 51 refusals of the 200 ms player in `peek` under `rewind`
were of that kind, all on a screen whose own round was ahead of the server's.
The screens run ahead under `present` too (see the test below), but there only
1 such shot was refused; why is not shown. A guess: `rewind` drops those
shots, so the server sets no cooldown on them.

**The fix.** A prediction client does not play, on its own screen, a shot
pressed at an opponent shown in another round than its own circle: it aims at
a ghost. The server still judges it. Test: at 30/200 with 5% loss, under
`present` and `rewind`, 4 seeds each, no screen is ever more than one round
ahead of the server; before the fix, all 8 runs failed, with screens 4 to 16
rounds ahead. Another test: every refusal has one cause, and the 200 ms
holder's refusals in `crossing` are all "the target was elsewhere".

**What changed.** Naive and rollback are untouched; `step7-grid.csv` is
identical. `step9-hits.csv` (205 rows) and `step10-rewind.csv` (724 rows)
were remade, identical in the four builds (SHA-256 starting 8fd98278f2384e44
and 5a160739a5e7bfcc), and the step 10 chart redrawn. The step 9 and step 10
entries above keep the old numbers; these are the ones that moved:

| Where | Before | After |
|---|---|---|
| Step 9, prediction, peek, 30/30: hits taken behind cover | 0% (2/765) | 0% (0/765) |
| Step 9, prediction, peek, 30 vs 200: seen hits refused | 4% (27/705) | 5% (34/710) |
| Step 9, prediction, peek, 200 vs 30: seen hits refused | 0% (3/679) | 0% (2/677) |
| Step 9, prediction, peek: rounds won by the holder | 3 of 2,117 | 3 of 2,114 |
| Step 10, peek, rewind 1,000 ms, 200 ms player: seen hits refused | 7% (48/711) | 0% (2/669) |
| Step 10, peek, rewind 1,000 ms, 30 ms player: hits taken behind cover | 1% (9/663) | 0% (0/667) |
| Step 10, peek, rewind 1,000 ms: rounds won, 30 and 200 ms | 715 and 663 of 1,364 | 704 and 667 of 1,351 |

`crossing` and `walls` did not move in the step 10 table, and neither did the
depths (133 and 300 ms). The 200 ms player's refusals in `peek` are now 2 or
3 at every limit.

**Not checked.** The UDP proof was not run again: `latency_peer` plays
rollback only, and the change is in the prediction client.

## 2026-12-19: correction, a held fire button scored on every tick

Found by the user, playing the window by hand under `--weapon hitscan`
(mouse aim and `present` against `rewind` both behaved as expected): with the
mouse button held, the tracer showed a shot about every 0.3 s, but the score
went up on every tick.

**The cause.** A new round resets both cooldowns. With an instant shot, a fire
button held on the opponent's spawn hits on the first tick of every round.
Test before the fix: in `open`, player 0 holding fire at player 1's spawn
scored 60 points in 60 ticks. Slow bullets were spared: a bullet has to
travel first.

**The rule (the user's choice, among a full cooldown at round start or one
shot per press).** Under instant shots only, each round starts with both
players frozen for 20 ticks (a third of a second, no move, no shot), then
free to move but not to fire for one more cooldown (20 ticks): the first shot
of a round is at its 41st tick. It lives in `Player::cooldown`, which a round
starts at 41; a player whose cooldown is above 20 is frozen (a shot never
sets it that high). No new field: the state's hash, and the recorded hashes
of steps 1 to 7, are unchanged. Tests: the freeze and the no-fire time tick
by tick; a held fire button now scores 14 points in 600 ticks, once per round;
slow bullets start with no freeze.

**What changed.** `step7-grid.csv` is identical (slow bullets). The step 9
and step 10 CSVs were remade again, identical in the four builds (SHA-256
starting 4908147cd8e5c94d and fb209234e1fcad2d), and the step 10 chart
redrawn. Rounds last longer, so there are fewer: at 5% loss in
the step 9 grid, 2 to 33% fewer by method and arena, except rollback in
`walls` (3,031 to 3,313). Shots pressed on a screen of an earlier round ("unjudged" in step 9,
"dropped" under `rewind`) fell to 0 everywhere: they were all the duelist's
fire button held into the next round, which the freeze now blocks.

| Where (5% loss) | Before | After |
|---|---|---|
| Step 9, naive, peek, 200 vs 30: seen hits refused | 100% (1050/1055) | 100% (941/943) |
| Step 9, prediction, peek: rounds won by the holder | 3 of 2,114 | 0 of 1,700 |
| Step 9, prediction, crossing, 30/30: seen hits refused | 94% (183/194) | 97% (167/172) |
| Step 9, prediction, crossing, 30/30: hits taken behind cover | 36% (12/33) | 48% (15/31) |
| Step 9, rollback, peek: seen hits refused | 19 to 22% | 17 to 20% |
| Step 10, crossing, rewind 1,000 ms: rounds won, 30 and 200 ms | 291 and 290 of 581 | 206 and 205 of 411 |
| Step 10, crossing, rewind 1,000 ms: hits on the runner behind cover | 100% (581/581) | 100% (411/411) |
| Step 10, walls, present, 30/200: rounds won by the 30 ms player | 71% (652/923) | 83% (615/738) |
| Step 10, shots dropped, all rows | 1,029 to 1,053 per cell in `peek` | 0 |

The depths (133 and 300 ms) did not move, and neither did the shape of the
step 10 chart: in `crossing`, refusals still fall to 0 at a limit of 500 ms
for every pair (1 of 207 at 1,000 ms), and the rounds still split evenly from 300 ms. In `walls`,
the 30 ms player's edge grew from 71% to 83% of the rounds, and rewind still
changes nothing there; why the freeze widens it is not measured.

**For step 11.** With the freeze, a dead shooter's shots are made in the next
round's frozen time, so the simulation never fires them. The trade window of
`claim` must therefore judge such a claim on the server, against the history,
and not by letting the shot through `step`.

## 2026-12-19: step 11, task 2: the rule `claim`, with its trade window

**What it does.** Under `--hit-rule claim` (prediction, instant shots), each
input with the fire button carries the client's verdict on its shot: "hit",
with where its screen showed the opponent, or "miss" (protocol version 4: one
more byte per fire input, eight more for a hit). The client works it out by
playing ahead of time the very step its screen is about to play, so the claim
is the hit the player sees. The server:

- gives no hit for a "miss", even where its present would hit;
- checks a "hit" against the states it kept: the screen is at most 800 ms
  old (`ClaimRule::limit_ticks`, 48), the opponent claimed is within 8 px of
  where the server had them on that screen (`--claim-tolerance`), and the
  ray from the shooter's place on the server reaches the claimed opponent,
  walls included. A refused claim is a shot that leaves and misses, counted
  by reason: too old, too far, blocked;
- **trade window**: a hit claimed on a screen of the round that just ended,
  by the player who lost it, played at most `--trade-window` after the death
  (75 ms: 4 ticks), is checked the same way from the shooter's last place in
  that round, and scores without a new round. Once per round at most.

`sim::step` stays as it was but for one field: `HitContext::miss`, a shot
that leaves and cannot hit. The trade's point is added by the server after
the step. With the freeze, the dead shooter's shot lands in the next round's
frozen time and `step` never fires it, as task 1 foresaw.

**Tests.** Server level, inputs by hand (`tests/claim_test.cpp`): a claim
matching the past scores (gap 0 px); 9 px away with a tolerance of 8 is
refused as too far, given with 9; a "miss" stays a miss where `present`
scores; a claim 48 ticks deep scores, 49 is refused as too old; a shot aimed
away from the claimed opponent is refused as blocked; a dead shooter's claim
4 ticks after the death scores without a new round, 5 ticks after does not; a
window of 0 still takes the tick right after the death; one trade per round;
an unclaimed shot never trades. **A hole found while writing it**: nothing
checked that the trader had lost the round, so the winner's own stale claim
could have traded too. The test "the winner of a round cannot trade in it"
failed (score 2, 1 trade) before the check, passes after. The bots never hit
that case: the trade counts below are the same with and without the check.
Match level (`hit_metrics_test.cpp`): at 30/200 ms, 5% loss, in the three
duel arenas, no hit the screen did not show is given, every refused seen hit
is one the server counted, and each point is a hit or a trade.

**Nothing else moved.** `step7-grid.csv` is identical, and the step 9 and
step 10 CSVs keep the hashes 4908147cd8e5c94d and fb209234e1fcad2d in the
four builds: under `present` and `rewind` the claim byte is sent but never
read, and no simulated loss depends on a packet's size.

**First look, not the measure** (task 5 measures it on 8 seeds; this is 4
seeds, 5% loss, the pairs 30/200, 200/30 and 100/200, printed by a temporary
probe since removed):

- no claim was refused, for any reason, in 2,138 claimed hits;
- the opponent claimed was where the server had them in all but 22 of those,
  and never more than 2 px away: what the screen shows is a state the server
  sent, except when one was lost and the screen filled in between;
- trades are many. In `walls` at 30/200, the 200 ms player scored 82 of their
  116 claimed hits after their death, the 30 ms player 27 of 184; in `peek`
  at 30/200, the 30 ms peeker 32 of 182. On one seed of `walls`, 30/200, no
  loss, the 200 ms player's trades went from 5 to 27 to 34 with a window of
  0, 75 and 150 ms.

So with the tolerance at 8 px, `claim` is close to "the shooter is always
right" for an honest client, and the trade window is where its cost shows:
a player who is already dead still scores. Task 5 puts numbers on both, per
round trip pair.

## 2026-12-20: step 11, task 3: measured round trips, and the rule `threshold`

**The server measures each round trip.** Every input message now carries,
once, the tick of the newest state the client has received
(`InputMessage::server_tick`, protocol version 5, 4 more bytes). When the
server receives it, it counts the ticks since it sent that state: one measure.
Each state is measured once, from the first message that sends it back: a
copy, a late packet, or the same old tick sent again after a newer state was
lost would measure it again, later. A player's round trip is the median of
their last 16 measures (the upper middle one), in whole ticks, kept in a
fixed array; every measure is also kept in `ServerMetrics::round_trips` for
the measures of task 5.

**The rule `threshold`.** Under `--hit-rule threshold`, a player whose round
trip is at most `--rewind-threshold` (default 140 ms, 8 ticks rounded down,
the top of the 100 to 140 ms published for Rainbow Six Siege; not verified)
has their shots judged as under `rewind`, with `--rewind-limit`; the others
in the present. Before any measure, no one is compensated. The decision is
per player, from the round trip; `rewind`'s limit decides per shot, from its
depth.

**Tests.**
- Protocol: the new field survives a trip through bytes; sizes up by 4.
- Server level, hand-made messages (`rewind_test.cpp`): players sending back
  states 10 and 2 ticks late measure 10 and 2; when the first improves to 2,
  8 new measures against 8 old still give 10 (upper middle), the 9th gives 2;
  a state sent back twice, overtaken, or not yet sent is measured once or not
  at all; with round trips of 2 and 10 ticks and a threshold of 8, both fire on
  a screen 5 ticks old: the first is rewound 5 ticks, the second judged in the
  present (under `rewind`, both are rewound); with no measure yet, no one is.
- Match level (`hit_metrics_test.cpp`), naive and prediction, no jitter or
  loss: 0, 30, 100, 200 and 300 ms measure exactly 0, 2, 6, 12 and 18 ticks,
  every measure of the match. 30 ms reads 2 ticks (33 ms): a measure counts
  whole ticks, so each half of the trip is rounded up to the next tick.
- At the target conditions (150 ms, 10 ms jitter, 5% loss, 1% copies, 1% held
  back), prediction, 4 seeds of 600 ticks: about 455 measures each (the lost
  states and lost inputs are the rest), median 10 ticks every time, from 8 to
  11 or 12. 10, not 9: 75 ms each way is 4.5 ticks, rounded up to 5. So the
  rounding moves the threshold: with 8 ticks, a real round trip up to about
  130 ms is compensated (4 ticks each way), 140 ms is not (5 each way, 10).
- At 30/200 ms, both ways round, `threshold` with a 500 ms rewind limit, the
  three duel arenas: the 200 ms player's shots are never rewound (68 shots in
  `peek`, 55 in `crossing`, 21 in `walls`), though a 500 ms limit would cover
  them; the 30 ms player's are, all of them (74 of 74, 1 of 1, 77 of 77). In
  `crossing` the 30 ms player shot once: the 200 ms holder never hits the
  runner, and the match stays in its first round, as in step 9.

**Nothing else moved.** `step7-grid.csv` (SHA-256 starting 5a2618c4656203ec),
`step9-hits.csv` (4908147cd8e5c94d) and `step10-rewind.csv` (fb209234e1fcad2d)
are remade identical in the four builds: the default rule is still `present`,
and no simulated loss depends on a packet's size. The UDP proof plays
rollback, whose messages did not change; it was not run again.

## 2026-12-20: step 11, task 4: the rule `per_shot`

**What it does.** Under `--hit-rule per_shot` a shot is judged as under
`rewind` (within `--rewind-limit`), unless its target is hidden on their own
screen as the server can rebuild it; then in the present. The server rebuilds
that screen from what it has:

- the target's own circle is predicted, so it is where the server's state
  lands once this tick and the target's inputs received but not yet played
  are played, in order, up to the first missing one; the shooter's input is
  held and no one fires, so only the places move;
- the shooter is shown in the past: where the server's kept states had them
  at the view tick of the newest of those inputs (the present if that state
  is gone or of an earlier round).

"Hidden" is the test the measures used for hits behind cover: the centre of
the circle and its two sides across the line, one radius away, all blocked.
A shot sent back to the present that rewind would have made hit, and the
present does not, is counted (`ServerMetrics::shots_cover_refused`).

**The cover test moved into the simulation, in integers.** `sim::hidden`
replaces the floating point version in `session.cpp` (a square root and
`lround`), since the server now decides with it. The side offset is the
exact value rounded to the nearest unit, halves away from zero, found with an
integer square root of a quotient bounded by 2^26 (bounds in the comment).
Proof that nothing moved: a test compares it with the floating point version
on 518,400 circles (three arenas with walls, three viewpoints, a grid with odd
offsets; 191,585 hidden): no difference. The step 9 and 10 CSVs, which count
hits behind cover with it, are unchanged.

**Tests.**
- Server level, inputs by hand (`rewind_test.cpp`), in `peek` with the server
  holding 20 ticks of inputs: the peeker walks out for 30 ticks, the holder
  fires 11 ticks late at the place of the turn. If the peeker walks on, out in
  the open, `per_shot` hits as `rewind` does (`present` misses). If they turn
  back up, the 20 inputs the server holds take them behind the wall on their
  own screen: `per_shot` misses, counts one shot sent back, and rewinds
  nothing, where `rewind` hits.
- Match level (`hit_metrics_test.cpp`), prediction at 30/200 ms both ways
  round, buffer 2, interpolation 3, no loss, rewind limit 1,000 ms, seed 1:

| arena | rule | hits taken behind cover (30 / 200 ms) | seen hits refused (30 / 200 ms) | sent back (30 / 200 ms) |
|---|---|---|---|---|
| `crossing` | `rewind` | 18 / 18 | 0/18 / 0/18 | |
| `crossing` | `per_shot` | 0 / 1 | 1/2 / 38/38 | 1 / 38 |
| `peek` | both | 0 / 0 | 0/74 / 0/68 | 0 / 0 |
| `walls` | both | 0 / 0 | 0/77 / 0/21 | 0 / 0 |

**What it shows (one seed; task 5 measures 8 with loss).**
- *As expected, `crossing` goes back to the stuck matches of `present`.*
  Every hit rewind gave on the runner was on a runner already in cover on
  their own screen, so `per_shot` sends them all back to the present, where
  the runner has gone: the 200 ms holder's 38 seen hits are refused, the
  match stays in its first round, and the 30 ms player has 2 seen hits.
- *`peek` and `walls` do not change*: no target there was hidden on their own
  screen when shot. In `peek` the holder stands still, and a peeker shot is
  shot where the holder can see them.
- *One hit behind cover is left*: the server's rebuilt screen is not the
  client's. It stops at the first input it has not received, and the
  client's interpolation is not rebuilt.

**Nothing else moved.** Four builds, no warning, `ctest` passes in each;
`step7-grid.csv` (5a2618c4656203ec), `step9-hits.csv` (4908147cd8e5c94d) and
`step10-rewind.csv` (fb209234e1fcad2d) remade identical in the four builds.

## 2026-12-20: step 11, task 5: the table of rules

**What was added.** `latency_hit_tool --rules` plays naive; prediction under
`present`, `rewind` at 200 and 1,000 ms, `claim`, `threshold` and
`per_shot`; and rollback; at 30/30, 30/200, 200/30, 100/200 and 200/100 ms,
in `peek`, `crossing` and `walls`, 5% loss, seeds 1 to 8: 960 matches, 17 s
in Release. `--trades` plays `claim` with the trade window at 0, 75, 150, 300
and 800 ms, at 30/200 both ways round: 240 matches. Their rows add to
`--sweep`'s columns the measured round trip, the threshold, the shots
`per_shot` sent back, the claims refused by reason, the trades, the claim gap
in px and the trade window. `scripts/measure.py` writes them to
`docs/data/step11-rules.csv` and `step11-trades.csv`;
`scripts/rule_table.py [--pair 30,200]` prints the tables.

**Choices made here.**
- `threshold` and `per_shot` rewind up to 1,000 ms in the table, so that only
  their own test cuts: with a 200 ms limit, the 100 ms player (who needs
  about 183 ms, step 10) would be cut by the limit, not by the threshold.
- The limit, threshold and window columns give what the server applied, in
  whole ticks, rounded down to the ms: a 75 ms window shows as 66, the 140 ms
  threshold as 133.

**Checks.** Four builds, no warning, `ctest` passes in each; the two new CSVs
are identical across the four (SHA-256 starting 977b70effc152242 and
85d3fafcbd70948c), and the step 7, 9 and 10 CSVs unchanged
(5a2618c4656203ec, 4908147cd8e5c94d, fb209234e1fcad2d). The UDP proof, run
again since the protocol is now version 5: 6 matches of 3,600 ticks, the same
hashes on both processes.

**First facts seen in the table** (task 6 writes the proof):
- With 10 ms jitter, the measured round trips are 50, 116 and 216 ms for 30,
  100 and 200 ms, in every match: one tick above the round trip. Under the
  133 ms threshold the 100 ms player is compensated, the 200 ms player is not.
- *`per_shot` cannot tell "the target is in cover" from "the shooter is not
  yet in sight of the target".* In `peek` at 30/200, it rewound only 199 of
  the 30 ms player's 592 hits, against 592 under `rewind`, with the same
  verdicts. A probe (since removed) on 3 seeds both ways round: of the shots
  it judged with the target hidden, 150 were the peeker's and 26 the
  holder's. On the 200 ms holder's screen the peeker is still behind the
  wall, and a line is blocked both ways. The holder stands still, so the
  present hits too and no verdict changes here; against a holder who moved,
  `per_shot` would refuse the peeker.
- Only `rewind` 1,000 ms and `claim` make `crossing` playable at 30/200
  (411 rounds, against 7 to 8 under every other prediction rule), and under
  both, every hit on the runner lands behind cover on their screen.
- Trades under `claim` grow with the window, mostly for the 200 ms player in
  `walls`: 51, 308, 540, 577 and 577 at 0, 66, 150, 300 and 800 ms, and their
  points go 211, 468, 700, 737 and 737, while the 30 ms player keeps 663 to
  735, of 738 rounds. From 300 ms, both players score in nearly every round.

## 2026-12-20: step 11, the rules `claim`, `threshold` and `per_shot`, compared

Plan: [step 11](plans/2026-12-18-hit-registration-plan.md). Each
task has its own entry above: the 7% in `peek` (a client bug, fixed), the
rule `claim` and its trade window, the measured round trips and the rule
`threshold`, the rule `per_shot`, the table.

**What was built.**
- `claim`: the shooter's screen says hit or miss; the server checks a hit
  against its own past (depth at most 800 ms, target within 8 px of the
  claimed place, no wall on the line). A shooter who just died still scores a
  hit claimed within the trade window (75 ms, played as 66: whole ticks).
- `threshold`: as `rewind`, but only for a player whose round trip, measured
  by the server, is at most 140 ms (8 ticks, played as 133 ms).
- `per_shot`: as `rewind`, but a shot whose target was already behind cover
  on the target's own screen, as the server rebuilds it, is judged on the
  present.
- `latency_hit_tool --rules` and `--trades`, 1,200 duels, into
  `docs/data/step11-rules.csv` and `step11-trades.csv`;
  `python scripts/rule_table.py [--pair 30,200]` prints the tables below.

**Proof.** Both CSVs are the same in the four builds, byte for byte
(SHA-256 starting 977b70effc152242 and 85d3fafcbd70948c); the step 7, 9 and
10 CSVs are unchanged; no compiler warning; `ctest` passes in the four; the
UDP proof gives the same hashes on both processes in its 6 matches.

At 30/200 ms, 5% loss, 8 seeds and both seat orders summed. Each cell: the
30 ms player / the 200 ms player. Seen hits refused: of the shots the
player's screen showed on target (as shooter). Hits taken behind cover: of
the hits the player took, those with their whole circle hidden on their own
screen (as target). Points: a trade scores without a new round, so points
can add up to more than the rounds. Rewound: shots tested in the past. Sent
back: shots `per_shot` judged on the present because the target was hidden.
The same table at 100/200 is printed by `--pair 100,200`.

| Arena | Rule | Seen hits refused | Hits taken behind cover | Points of rounds | Rewound | Sent back | Claims refused | Trades |
|---|---|---|---|---|---|---|---|---|
| peek | naive | 58% (942/1630) / 100% (941/943) | 0% (0/2) / 0% (0/688) | 688 / 2 of 690 | 0 / 0 | 0 / 0 | 0 / 0 | 0 / 0 |
| peek | present | 4% (24/591) / 0% (1/568) | 0% (0/567) / 0% (0/567) | 567 / 567 of 1134 | 0 / 0 | 0 / 0 | 0 / 0 | 0 / 0 |
| peek | rewind 200 ms | 0% (0/592) / 0% (1/559) | 0% (0/558) / 0% (0/592) | 592 / 558 of 1136 | 592 / 0 | 0 / 0 | 0 / 0 | 0 / 0 |
| peek | rewind 1,000 ms | 0% (0/592) / 0% (1/559) | 0% (0/558) / 0% (0/592) | 592 / 558 of 1136 | 592 / 559 | 0 / 0 | 0 / 0 | 0 / 0 |
| peek | claim | 0% (0/592) / 0% (1/559) | 0% (0/566) / 0% (0/705) | 705 / 566 of 1136 | 592 / 558 | 0 / 0 | 0 / 0 | 113 / 8 |
| peek | threshold | 0% (0/592) / 0% (1/559) | 0% (0/558) / 0% (0/592) | 592 / 558 of 1136 | 592 / 0 | 0 / 0 | 0 / 0 | 0 / 0 |
| peek | per_shot | 0% (0/592) / 0% (1/559) | 0% (0/558) / 0% (0/592) | 592 / 558 of 1136 | 199 / 559 | 0 / 0 | 0 / 0 | 0 / 0 |
| peek | rollback | 17% (121/697) / 20% (142/728) | 0% (0/586) / 0% (0/576) | 576 / 586 of 1103 | 0 / 0 | 0 / 0 | 0 / 0 | 0 / 0 |
| crossing | naive | 0% (0/8) / 36% (5/14) | 0% (0/9) / 0% (0/9) | 9 / 9 of 18 | 0 / 0 | 0 / 0 | 0 / 0 | 0 / 0 |
| crossing | present | 99% (67/68) / 100% (278/278) | - / 100% (7/7) | 7 / 0 of 7 | 0 / 0 | 0 / 0 | 0 / 0 | 0 / 0 |
| crossing | rewind 200 ms | 0% (0/8) / 100% (327/327) | - / 100% (8/8) | 8 / 0 of 8 | 12 / 0 | 0 / 0 | 0 / 0 | 0 / 0 |
| crossing | rewind 1,000 ms | 0% (1/207) / 0% (0/205) | 100% (205/205) / 100% (206/206) | 206 / 205 of 411 | 270 / 250 | 0 / 0 | 0 / 0 | 0 / 0 |
| crossing | claim | 0% (1/207) / 0% (0/205) | 100% (205/205) / 100% (206/206) | 206 / 205 of 411 | 206 / 205 | 0 / 0 | 0 / 0 | 0 / 0 |
| crossing | threshold | 0% (0/8) / 100% (327/327) | - / 100% (8/8) | 8 / 0 of 8 | 12 / 0 | 0 / 0 | 0 / 0 | 0 / 0 |
| crossing | per_shot | 33% (4/12) / 100% (323/323) | - / 100% (8/8) | 8 / 0 of 8 | 12 / 0 | 4 / 323 | 0 / 0 | 0 / 0 |
| crossing | rollback | 27% (70/259) / 27% (69/253) | 0% (0/224) / 0% (0/226) | 226 / 224 of 450 | 0 / 0 | 0 / 0 | 0 / 0 | 0 / 0 |
| walls | naive | 6% (40/645) / 12% (6/48) | 0% (0/44) / 0% (0/605) | 605 / 44 of 647 | 0 / 0 | 0 / 0 | 0 / 0 | 0 / 0 |
| walls | present | 0% (0/615) / 0% (0/160) | 0% (0/160) / 0% (0/615) | 615 / 160 of 738 | 0 / 0 | 0 / 0 | 0 / 0 | 0 / 0 |
| walls | rewind 200 ms | 0% (0/615) / 0% (0/160) | 0% (0/160) / 0% (0/615) | 615 / 160 of 738 | 615 / 0 | 0 / 0 | 0 / 0 | 0 / 0 |
| walls | rewind 1,000 ms | 0% (0/615) / 0% (0/160) | 0% (0/160) / 0% (0/615) | 615 / 160 of 738 | 615 / 160 | 0 / 0 | 0 / 0 | 0 / 0 |
| walls | claim | 0% (0/615) / 0% (0/160) | 0% (0/468) / 0% (0/735) | 735 / 468 of 738 | 615 / 160 | 0 / 0 | 0 / 0 | 120 / 308 |
| walls | threshold | 0% (0/615) / 0% (0/160) | 0% (0/160) / 0% (0/615) | 615 / 160 of 738 | 615 / 0 | 0 / 0 | 0 / 0 | 0 / 0 |
| walls | per_shot | 0% (0/615) / 0% (0/160) | 0% (0/160) / 0% (0/615) | 615 / 160 of 738 | 615 / 160 | 0 / 0 | 0 / 0 | 0 / 0 |
| walls | rollback | 0% (0/368) / 0% (0/448) | 0% (0/448) / 0% (0/368) | 368 / 448 of 751 | 0 / 0 | 0 / 0 | 0 / 0 | 0 / 0 |

`claim` at 30/200 by trade window, same conditions:

| Arena | Trade window | Trades | Hits taken behind cover | Points of rounds |
|---|---|---|---|---|
| peek | 0 ms | 11 / 7 | 0% (0/565) / 0% (0/603) | 603 / 565 of 1136 |
| peek | 66 ms | 113 / 8 | 0% (0/566) / 0% (0/705) | 705 / 566 of 1136 |
| peek | 150 ms | 122 / 24 | 0% (0/582) / 0% (0/714) | 714 / 582 of 1136 |
| peek | 300 ms | 122 / 170 | 0% (0/728) / 0% (0/714) | 714 / 728 of 1136 |
| peek | 800 ms | 122 / 170 | 0% (0/728) / 0% (0/714) | 714 / 728 of 1136 |
| crossing | 0 ms | 0 / 0 | 100% (205/205) / 100% (206/206) | 206 / 205 of 411 |
| crossing | 66 ms | 0 / 0 | 100% (205/205) / 100% (206/206) | 206 / 205 of 411 |
| crossing | 150 ms | 0 / 0 | 100% (205/205) / 100% (206/206) | 206 / 205 of 411 |
| crossing | 300 ms | 0 / 0 | 100% (205/205) / 100% (206/206) | 206 / 205 of 411 |
| crossing | 800 ms | 0 / 0 | 100% (205/205) / 100% (206/206) | 206 / 205 of 411 |
| walls | 0 ms | 48 / 51 | 0% (0/211) / 0% (0/663) | 663 / 211 of 738 |
| walls | 66 ms | 120 / 308 | 0% (0/468) / 0% (0/735) | 735 / 468 of 738 |
| walls | 150 ms | 120 / 540 | 0% (0/700) / 0% (0/735) | 735 / 700 of 738 |
| walls | 300 ms | 120 / 577 | 0% (0/737) / 0% (0/735) | 735 / 737 of 738 |
| walls | 800 ms | 120 / 577 | 0% (0/737) / 0% (0/735) | 735 / 737 of 738 |

**What the numbers say.**
- *No rule removes both errors; each picks who pays.* With `present`, the
  shooter pays: in `crossing` 100% (278/278) of the 200 ms player's seen hits
  are refused and the matches stick at 7 rounds. With `rewind` 1,000 ms or
  `claim`, the target pays: nothing seen is refused and the rounds split
  (206 and 205 of 411), but every hit on the runner lands behind cover on
  their own screen, for both pings. `threshold` and `per_shot` give the
  shooter's side back to the 200 ms player only.
- *`threshold` cuts on the ping, not on the depth.* At 30/200 it gives the
  same numbers as `rewind` 200 ms in all three arenas: the 30 ms player is
  compensated, the 200 ms player (measured 216 ms) is not. At 100/200 they
  part: the 100 ms player, measured at 116 ms, is under the threshold and is
  compensated however deep the rewind (183 to 217 ms). In `crossing`, `rewind`
  200 ms still refuses 87% (40/46) of their seen hits, `threshold` 0% (0/8).
- *`per_shot` gives `crossing` back its stuck matches.* At 30/200 it sends
  323 of the 200 ms player's shots back to the present, all of them refused:
  8 rounds, as under `present`. It cannot stop a hit that reaches the target
  after they reached cover: the 200 ms runner still took 8 hits of 8 behind
  cover, as under `present` (7 of 7). At 30/30 it is a middle way: hits
  behind cover go from 47% (97/206) under `rewind` to 30% (45/151), for 26%
  (50/195) of seen hits refused and 151 rounds instead of 206.
- *`per_shot` also refuses shots whose shooter is not yet in sight.* In
  `peek` it rewound 199 of the 30 ms player's 592 hits, not 592: on the
  200 ms holder's screen, the peeker is still behind the wall, and a line is
  blocked both ways (probe in the task 5 entry). The holder stands still, so
  no verdict changes here; against a holder who moves, the rule would refuse
  the peeker. Not played.
- *Here, `claim` is `rewind` without a limit, plus trades.* Of every claim in
  both CSVs, 2 were refused; the largest gap between a claim and the server's
  history was 3 px (0 in `peek` and `crossing`). The client shows the
  server's own states, interpolated, from a deterministic game, so it claims
  what the server has (reasoning). A game with client animation or
  extrapolation would claim places the server never had; there the tolerance
  would matter.
- *The trade window chooses whose trades count.* A trade must reach the
  server within the window after the shooter's death; the 200 ms player's
  shot needs about 100 ms more to get there than the 30 ms player's
  (reasoning). In `peek` at 66 ms, the 30 ms player traded 113 times and the
  200 ms player 8; at 300 ms, 122 and 170. In `walls` the 200 ms player
  trades most even at 66 ms (308 against 120), and from 300 ms both players
  score in nearly every round (735 and 737 points of 738). 300 and 800 ms
  give the same numbers: no trade arrived later than 300 ms. Why `walls`
  differs from `peek` is not measured (trades are not split by role).
- *For reference:* naive gives the 30 ms player 688 of 690 rounds in `peek`;
  rollback stays even (576 and 586 of 1,103) with no hit behind cover, but
  refuses 17 to 27% of what each screen shows in `peek` and `crossing`, as in
  step 9.

**Failures.** No new one in tasks 5 and 6. The flaw of `per_shot` above is a
result of the rule as designed, not a bug: a line of sight is blocked both
ways, and the rule cannot tell which side moved behind the wall.

**Not checked.**
- The target conditions (150 ms each, 10 ms jitter) are not in the table:
  its pairs are 30/30, 30/200 and 100/200, at 5% loss only.
- `per_shot` against a holder who moves; trades under any rule but `claim`.
- The values taken from games (threshold 140 ms, claim depth 800 ms, trade
  window 75 ms) are the published ones, not verified in the games.

**Decisions.**
- In the table, `threshold` and `per_shot` rewind up to 1,000 ms, so that
  only their own test cuts (Claude's call).
- `claim` and `threshold` defaults from the games' published values (task 2
  and 3 entries).

Made with:

```
python scripts/measure.py
python scripts/rule_table.py
python scripts/rule_table.py --pair 100,200
```

## 2026-12-20: step 12, task 1: the list of disputed hits

Plan: [step 12](plans/2026-12-18-hit-registration-plan.md).

**What was added.** `PlayerMetrics` keeps, besides its counters, one event
per judged shot that was seen on target or hit (when pressed, when played,
round, seen, hit) and one per hit a screen showed (when, round, behind cover,
for how long). `latency_hit_tool --hits` plays one match and prints them, in
tick order. Ticks are the session's, the ones `latency_app --frames` numbers
its images by; the round ties a shot to the hit it caused.

**Proof.** Two tests: in every method and arena at 30/200 ms with 5% loss,
the lists give the same seen hits, refusals, unseen hits, hits taken and
cover times as the counters; on a perfect network every hit a screen shows
comes from a hit of the opponent in the same round, played no later, and
none is behind cover. The CSVs of steps 7 to 11 are unchanged.

**The shot for the video.** Crossing at 30/200, 5% loss, seed 1. Red (200 ms,
holding) presses at tick 141; the server plays the shot at tick 149. Under
`present` it is refused; under `rewind` 1,000 ms it hits, and Blue (30 ms,
running) sees the hit at tick 151, after 216 ms with the whole circle behind
the wall on their own screen. Until tick 149 both matches are the same.

```
latency_hit_tool --hits --method prediction --arena crossing --rtt 30,200 --loss 5 --seed 1 --hit-rule present
latency_hit_tool --hits --method prediction --arena crossing --rtt 30,200 --loss 5 --seed 1 --hit-rule rewind --rewind-limit 1000
```

## 2026-12-20: step 12, task 2: the window plays duels

Plan: [step 12](plans/2026-12-18-hit-registration-plan.md).

**What was added.** `latency_app --duel`: both players are the duelist bots of
`latency_hit_tool`, drawn from the match seed, with instant shots, so the
window plays the hit tool's match. Each screen's title gives its player's
round trip and the hit rule ("Blue's screen, 30 ms, rewind"). `--from <tick>`
and `--ticks <n>` choose which ticks `--frames` saves (defaults 1 and 600, as
before); images are still named by the session's tick. `methods::name(HitRule)`
replaces the hit tool's own list of names.

**Proof.** No unit test: `main.cpp` is not testable, and the window's match
cannot be hashed from outside. Instead, the window's images at the ticks
`--hits` lists for the same options, crossing at 30/200, 5% loss, seed 1:
- `rewind` 1,000 ms: on Blue's screen, image 150 shows 0 - 0 with Blue behind
  the lower wall, image 151 shows 0 - 1 (`--hits`: hit taken at tick 151,
  216 ms behind cover). On Red's screen, image 290 shows 0 - 1 and image 291
  1 - 1 (`--hits`: hit taken at tick 291, the second round).
- `present`: image 151 shows 0 - 0 and Blue still there (`--hits`: Red's shot
  refused).
- `latency_app --smoke` gives the same image, byte for byte, as before the
  change (sha256 b23145a4...).
- All four builds pass their tests; the CSVs of steps 7 to 11, made again,
  are unchanged.

**Failures.**
- The first try at the proof was refused by the window: its own options
  (`--duel`, `--frames`, `--from`, `--ticks`) must come before the network
  options, which the parser stops at. The README says so now.
- With `--frames`, a minimised window pauses the program: raylib waits for
  events while the window is minimised (it has no `FLAG_WINDOW_ALWAYS_RUN`).
  Two runs stood still until the window was restored. Not fixed yet.

**Not checked.** The whole match against the hit tool's, tick by tick: only
three events were compared.

Made with:

```
latency_app --smoke smoke-after.png
latency_app --duel --frames duel-rewind --from 140 --ticks 20 --method prediction --arena crossing --rtt 30,200 --loss 5 --seed 1 --hit-rule rewind --rewind-limit 1000
latency_app --duel --frames duel-present --from 140 --ticks 20 --method prediction --arena crossing --rtt 30,200 --loss 5 --seed 1 --hit-rule present --rewind-limit 1000
latency_app --duel --frames duel-rewind-2 --from 290 --ticks 2 --method prediction --arena crossing --rtt 30,200 --loss 5 --seed 1 --hit-rule rewind --rewind-limit 1000
```

## 2026-12-20: step 12, task 3: one shot under two rules

Plan: [step 12](plans/2026-12-18-hit-registration-plan.md).

**What was made.** [`media/step12-disputed.mp4`](media/step12-disputed.mp4):
the duel of task 1 (crossing, 30/200 ms, 5% loss, seed 1), ticks 90 to 210,
about a second before and after Red's shot, slowed 4 times (15 images a
second for 60 ticks a second, 8 seconds). Top: `present`; bottom: `rewind`
1,000 ms. In each half, Blue's screen (30 ms, running) on the left and Red's
(200 ms, holding) on the right. Until tick 149 the two halves are the same
match.

**What it shows, checked on images taken from the video itself.**
- Tick 141, Red presses fire: on Red's screen the green tracer crosses Blue,
  who still shows above the lower wall; on Blue's own screen Blue is already
  behind it.
- `present` (top): the score stays 0 - 0 on both screens; Blue keeps running.
- `rewind` (bottom): the server plays the shot at tick 149 and Blue's hollow
  circle (where Blue really is) jumps to the respawn point at tick 150. Blue's
  screen shows 0 - 1 at tick 151, the tick `--hits` gives, after 216 ms behind
  the wall on that screen. Red's screen shows 0 - 1 at tick 156, 7 ticks
  after the server (100 ms one way); `--hits` does not list this tick, it was
  read on the images.

**Failures.** None. The last image `--frames` saves shows "end", the end of
the capture: the frames go to tick 211 and the video stops at 210.

Made with (images in two directories, then stacked):

```
latency_app --duel --frames present --from 90 --ticks 122 --method prediction --arena crossing --rtt 30,200 --loss 5 --seed 1 --hit-rule present --rewind-limit 1000
latency_app --duel --frames rewind --from 90 --ticks 122 --method prediction --arena crossing --rtt 30,200 --loss 5 --seed 1 --hit-rule rewind --rewind-limit 1000
ffmpeg -framerate 15 -start_number 90 -i present/frame_%05d.png -framerate 15 -start_number 90 -i rewind/frame_%05d.png -filter_complex "[0][1]vstack" -frames:v 121 -c:v libx264 -crf 28 -pix_fmt yuv420p step12-disputed.mp4
```

## 2026-12-20: step 12, task 4: the research notes against the measures

Plan: [step 12](plans/2026-12-18-hit-registration-plan.md).

**What was written.** [`research/hit-registration.md`](research/hit-registration.md)
has a new section, "What the measures showed": for each claim from a game or
a paper, what steps 9 to 11 measured and whether it agrees, differs or cannot
be tested. In short: Bernier (present misses a moving target) and Valve (a
rewind hits behind cover) agree; the CS2 200 ms limit cannot be tested, and
a limit in ms stands for a different ping in each game; Hunt's 800 ms cap
never cuts here; Hunt's 75 ms trade window does not treat connections the
same; Siege's threshold agrees as simplified; Lee and Chang's per-shot rule
differs in two ways; Riot's peeker's advantage agrees in direction. Two lines
that were no longer true were fixed: `present` is the default rule, not
"what the prediction method does today", and the six rows of "What this
project can test" have been built.

**A new measure: the peeker without network delay.** In `peek`, 8 seeds,
0 ms round trip, no jitter, loss, copies or reordering: with prediction the
peeker won 543 of 568 rounds (96%), with rollback 274 of 552 (50%). So under
prediction the peeker's edge does not need ping: the server's buffer and the
interpolation are enough (reasoning on the cause).

```
for m in prediction rollback; do for s in 1 2 3 4 5 6 7 8; do
  latency_hit_tool --method $m --arena peek --rtt 0 --jitter 0 --loss 0 --duplicate 0 --reorder 0 --seed $s | tail -2
done; done   # summed: won_moving of rounds_moving
```

**Failures.** The first draft took its numbers from the step 9 and step 10
entries above. Checked against the current CSVs, several are out of date: the
corrections of 2026-12-19 changed both CSVs after those entries were written.
Prediction in `crossing` at 30/30 refuses 97% (167/172) of seen hits, not 94%;
in `peek` the holder wins no round at all (0 of 566 at 30/30, 0 of 1,134 at
30/200), not 3 of 763; at 30/200 under `rewind` 200 ms, the 200 ms player is
refused 327 of 327 seen hits, not 337, and the 100 ms player 87% (40/46), not
88%. The step 9 "perfect network" figure (peeker winning 49 to 61%) was not
reproduced at 0 ms (96%, above); how it was measured is not recorded. The
notes now use the current data only. The older entries are left as they were
written.

**Not checked.** The sources themselves were not read again: the claims are
the ones gathered on 2026-12-18, with their stated caveats.

## 2026-12-20: step 12, the write-up

Plan: [step 12](plans/2026-12-18-hit-registration-plan.md). Each
task has its own entry above.

**What was made.**
- `latency_hit_tool --hits`: one match's judged shots and hits taken, by tick
  (task 1).
- `latency_app --duel`, with `--from` and `--ticks` for `--frames`: the window
  plays the hit tool's match, each screen labelled with its round trip and the
  hit rule (task 2).
- [`media/step12-disputed.mp4`](media/step12-disputed.mp4): one shot at
  30/200 ms judged under `present` (refused) and `rewind` (the runner hit
  216 ms after reaching cover), slowed 4 times (task 3).
- [What the measures showed](research/hit-registration.md#what-the-measures-showed):
  each claim from the games and papers against steps 9 to 11 (task 4).
- README: a "Hit registration" section (the question, one table at 30/200 in
  `crossing`, the video, links) and the step 12 row; `CLAUDE.md`: the duel
  command (task 5).

**Proof.** Four builds, no warning, `ctest` passes in each (task 2). The CSVs
of steps 7 to 11 remade identical (5a2618c4656203ec, 4908147cd8e5c94d,
fb209234e1fcad2d, 977b70effc152242, 85d3fafcbd70948c); `latency_app --smoke`
gives the same image as before step 12. The window's images show each event
`--hits` lists at its tick (three checked); the video was checked on images
taken from it and watched by the user. The README table's numbers are the
`crossing` rows of `python scripts/rule_table.py --pair 30,200`.

**Failures.** None in the code. The first draft of task 4 used out-of-date
numbers from the step 9 and 10 entries (task 4 entry).

**Not checked.** The window's whole match against the hit tool's, tick by
tick; the sources were not read again for task 4.

## 2026-12-20: step 13, task 1: the first sight of each round

Plan: [step 13](plans/2026-12-20-deepening-plan.md).

**What was added.** In `peek` and `crossing`, `PlayerMetrics::sight_events`
holds, per round, the first tick this player's screen showed a clear line
between the two circles (`sim::clear_line`, the test the duelist bots react
to). A screen counts only once both circles it shows come from the same
round: at a round start it can still show the opponent where they stood in
the round before. `Session::true_sights()` holds the same first ticks in the
real game: the session's tick the server played it at, or with rollback the
game tick itself. Simpler than the plan's `{round; role; own_tick;
true_tick}`: the role follows from the round (`sim::mover`), and the real game
is one list for both players.

**Proof.** Four tests, written before the code:
- in every method and duel arena at 30/200 ms, at most one sight per round
  and screen, in order; none in `walls`;
- rollback on a perfect network, input delay 0 and 2: in every round both
  screens see the other at the tick the reference game does;
- naive on a perfect network: both screens see the other at the same tick;
- prediction on a perfect network: the holder sees the peeker exactly
  `buffer + interpolation` ticks after the peeker sees the holder, in every
  round (0, 2, 3 and 5 ticks for 0/0, 2/0, 0/3 and 2/3).

**Failure.** The plan expected a rounding term on top of the buffer and the
interpolation, and the first version of the prediction test asked for one
extra tick. Every round measured none (0 instead of 1, 5 instead of 6): on a
perfect network a packet arrives on the tick it is sent, so nothing but the
buffer and the interpolation delays the holder's screen. The test now asks
for `buffer + interpolation`.

The CSVs of steps 7 to 11 are unchanged; all four builds pass their tests.

## 2026-12-20: step 13, task 2: the peeker's advantage in milliseconds

Plan: [step 13](plans/2026-12-20-deepening-plan.md).

**What was added.** `latency_hit_tool --peek` plays `peek` and writes one row
per method, settings and pair of round trips (the peeker's first), pooling
seeds 1 to 8 and both seat orders: the advantage (the holder's first sight
minus the peeker's) at its 10th, 50th and 90th percentiles; its two halves,
the lead (how far the peeker's screen is ahead of the real game) and the lag
(how far the holder's is behind it); the rounds where a screen never saw the
other; the rounds the peeker won. Into
[`data/step13-peek.csv`](data/step13-peek.csv); `scripts/measure.py` draws
[`media/step13-peek.png`](media/step13-peek.png) from it and
`scripts/peek_table.py` prints the tables. Rows per pair rather than per
player: the pair's order says who peeks.

**Default settings, 5% loss, 10 ms jitter** (median advantage in ms, peeker
first):

| Method | 0/0 | 30/30 | 100/100 | 150/150 | 200/200 | 30/200 | 200/30 |
|---|---|---|---|---|---|---|---|
| naive | 0 | 0 | 0 | 0 | 0 | 83 | -83 |
| prediction | 100 | 116 | 200 | 250 | 300 | 216 | 216 |
| rollback | 0 | 0 | 0 | 0 | 0 | -33 | 33 |

On a perfect network: naive 0, prediction 83 (lead 33, lag 50), rollback 0.
No screen ever missed the other in a round (0 rounds in every row).

**The prediction written before measuring holds within one tick.** Prediction:
the peeker's one way + the buffer (33 ms) + the holder's one way + the
interpolation (50 ms). At 150/150: 75 + 33 + 75 + 50 = 233 ms, measured 250;
at 30/30: 113, measured 116; at 200/200: 283, measured 300. The lead is the
peeker's one way plus the buffer (116 ms at 150/150), the lag the holder's one
way plus the interpolation (133 ms). Each tick of buffer or interpolation adds
16.7 ms at 0/0 and 150/150 (median of every round); at 30/30 too, except
that interpolation 3 adds nothing to 2 with a buffer of 1 (100 ms both) or 2
(116 ms both): the 10 ms jitter and 15 ms one way sit near a tick boundary.

**Both pings count the same.** Prediction at 30/200 and at 200/30: 216 ms
both ways. Naive is different: nothing is predicted, both screens show the
server late, and the advantage is the difference of the two lags (+83 ms for
a 30 ms peeker against a 200 ms holder, -83 ms the other way round).

**Rollback's surprise: time sync.** With equal pings both screens see each
other at the same tick. At 30/200 the 30 ms player is 33 ms late, whether they
peek (-33) or hold (+33). Their packets reach the other peer in 15 ms, the
other's reach them in 100 ms, so they are the one ahead, and time sync makes
them wait (rollback.cpp: "wait half the difference, so that both end up
level"); their whole screen then runs 2 ticks behind the other's. With
`--sync off` the advantage is 0 both ways (a row of the CSV). The split into
lead and lag counts game tick T as due at the session's tick T, which a peer
that waited shows later: here the halves say which peer waited, not who is
ahead of a server.

**Rounds won follow the advantage, with a threshold.** The bots react 150 to
300 ms after their screen shows the other. Prediction at 30/30: 50 ms of
advantage (no buffer, no interpolation) gives the peeker 80% of rounds
(215/270), 100 ms gives 95% (248/262), the defaults (116 ms) 100% (286/286).
Rollback's ±33 ms leaves rounds near even (54% and 55%); naive's ±83 ms gives
99% (342/344) and 0% (0/346).

**Also seen.** With rollback and equal pings, the matches are the same from
0/0 to 150/150 (138 of 277 rounds to the peeker each time): a peer guesses
the other's keys by repeating the last ones, which is right for a player who
keeps moving, so every screen shows the real game and the bots play alike
(reasoning, not checked tick by tick). At 200/200 the matches differ (144 of
276); why was not looked into: the rollback limit (8 ticks, against 4 to
guess at 100 ms each way with 2 of input delay) is one suspect.

**Proof.** The CSV is the same bytes from all four builds (eeecae435e8c8202)
and from two runs; the CSVs of steps 7 to 11 are unchanged, and redrawing the
older charts gives the same files.

Made with:

```
latency_hit_tool --peek > docs/data/step13-peek.csv
latency_hit_tool --peek --sync off      # the rollback rows, without time sync
python scripts/measure.py --plots-only
python scripts/peek_table.py
```

## 2026-12-20: step 13, the write-up

Plan: [step 13](plans/2026-12-20-deepening-plan.md). Tasks 1 and
2 have their own entries above.

**What was made.** Sight events per round and screen (task 1);
`latency_hit_tool --peek`, [`data/step13-peek.csv`](data/step13-peek.csv),
[`media/step13-peek.png`](media/step13-peek.png) and `scripts/peek_table.py`
(task 2); in [the reading notes](research/hit-registration.md#what-the-measures-showed),
Riot's claim now "agrees, measured" and Ubisoft's "differs under prediction";
README: the step 13 row and the advantage in ms in the hit registration
section; `CLAUDE.md`: the new command, and step13-peek.csv among the data that
must not change.

**Not checked.** `crossing` records sight events too, but no table uses them.
Why rollback's matches differ at 200/200 (task 2 entry).

## 2026-12-21: step 14, tasks 1 and 2: losses in bursts, and stalls

Plan: [step 14](plans/2026-12-20-deepening-plan.md).

**What was added.** Two new network options, both off by default. They are
per player, like the others.

- `--burst <packets>`: losses come in bursts of that many packets on average,
  while keeping the same share lost. It is a two-state model (Gilbert): in a
  bad stretch every packet is lost, and a bad stretch ends with chance
  1 / burst at each packet. The chance of starting one is set so that the
  long-run share of bad packets is the loss percentage.
- `--spike-every <ms>` and `--spike-length <ms>`: the link stalls about every
  `every` ms (the gap is uniform between half and one and a half times
  `every`) for `length` ms. A packet sent during a stall leaves when the stall
  ends, then takes its normal latency and jitter: everything sent during it
  arrives in a bunch.

**The rule on random draws still holds.** Each packet still makes the same 5
draws. The burst state and the stall times come from two other generators,
each seeded from the link's seed. So bursts change only which packets are
lost, and stalls only when packets leave. With bursts of 1, the fates of 200
packets are the recorded ones, packet by packet. The stall times are the same
whether one packet per tick or none is sent.

**Tests.** Over 1,000,000 packets at 5% loss with bursts of 2, 4 and 8, the
share lost is within 0.2 points of 5% and the mean run of losses within 0.2
of the burst. Independent losses give runs of 1/0.95 on average. Packets sent
during a stall arrive in order at its end plus their own delay, to the
microsecond. Stalls change no loss, bursts change no arrival time, and the
options reject 0 and values above 100 packets, 60 s and 10 s.

**Failure.** The first stall test expected times in whole ms and was off by
one (1094 against 1095): delivery times are in µs, rounded up to the ms when
read. The test now computes in µs.

## 2026-12-21: step 14, task 3: the sweep, and a rollback bug it found

Plan: [step 14](plans/2026-12-20-deepening-plan.md).

**The new measure: the longest freeze.** For each screen: the most ticks in a
row in which what it shows of the opponent came from no newer key. Counting
starts at the first key, which takes a whole trip to arrive, and stops once
the screen shows the match over. Under a server, a server's copy of a missing
key counts as that key, so only the down link's stalls count. Under rollback,
the opponent's link counts too: see below. Test: on a perfect network, 0 for
every method; with a 500 ms stall about every 5 s, at least 29 ticks minus
what interpolation hides (3 ticks). Measured on random bots, seed 3 (calm, then with
stalls): naive 3 then 30 ticks, prediction 3 then 27, rollback 3 then 50.

**Failures on the way to that definition.**

1. "The opponent moved on their own screen and stayed still on mine": naive
   counted 14 ticks with stalls, because a random bot often stands still.
2. "The run since they last moved on their own screen": naive counted 42
   ticks on a calm network, for the same reason.
3. "No newer input tick": 2, 5 and 2 ticks on a perfect network, and 12 for
   naive on a calm one. The cause was the start of the match, before any key
   can have arrived. Counting from the first key fixed it.
4. The tools play 2 s more after the match ends so the last packets arrive.
   Those 2 s counted as one long freeze (about 2,000 ms on every row). The
   count now stops at the end of the match.

**The bug: under losses in bursts, rollback matches never ended.**
`latency_delay_tool --spikes` never returned, and its memory passed 5 GB.

- Where: rollback only, with bursts of 2 (seeds 1, 2, 5, 6 and 7, both kinds
  of bots) and with bursts of 4 and 8 (every seed). Stalls and the other
  methods were fine.
- Mechanism: a rollback message carries the sender's 8 newest inputs and no
  acknowledgement. When more than 7 messages in a row are lost, some inputs
  are in none of the messages that arrive, so they are lost for good. The
  other peer reaches its rollback limit (8 ticks), waits for them forever,
  and so does the sender after it. The session kept ticking while its
  vectors grew.
- This holds over real UDP too (`latency_peer`): 8 lost packets in a row are
  enough. At 5% independent loss, 8 given packets are all lost with chance
  0.05^8, about 4 in 10^11, which is why steps 5 to 13 never saw it.

**The fix (protocol version 6).**

- Each message now also carries `ack`: the newest tick up to which the
  sender has every input of the other peer.
- When that ack is older than the 8 inputs being sent, the message adds a
  resend block: the inputs from ack + 1 onwards, at most 32, oldest first.
- On arrival, inputs from both blocks are stored the same way, and copies
  already known are ignored.
- Messages grow from 22 to 43 bytes to 27 to 148 bytes. The resend block is
  there only when there is a gap.
- Test first: a rollback match with bursts of 8, seeds 1 to 3, must end within
  twice the match length with no desync. On the old code the test fails for
  all 3 seeds (the match is not over); on the new code it passes. Two message
  tests cover the new layout and refuse a resend tick of 0 and a block of 33.
- The 6 reference CSVs (steps 7, 9, 10, 11 and 13) are unchanged, the same
  bytes, so the fix changes nothing where the old messages were enough.

The server methods have the same 8-input window from client to server, with
no ack either. There a lost input is not waited for: the server plays a copy
of the last one, and the delay tool counts it in `missing_inputs` (9 per
match with independent losses, 326 with bursts of 8). Prediction and naive
therefore never hang, but they play wrong keys for longer.

**The sweep.**

- `latency_delay_tool --spikes`: random and aiming bots, as in step 7.
- `latency_hit_tool --spikes`: duels in peek, crossing and walls.
- Both use naive, prediction (present and rewind 1,000 ms) and rollback, at
  150 ms round trip, 5% loss and 10 ms jitter, seeds 1 to 8.
- Seven networks: losses one by one; bursts of 2, 4 and 8; and a stall of 100,
  300 or 500 ms about every 5 s.
- Into [`data/step14-network.csv`](data/step14-network.csv) and
  [`data/step14-duels.csv`](data/step14-duels.csv). `scripts/spike_table.py`
  prints the tables, and `scripts/measure.py` draws
  [`media/step14-spikes.png`](media/step14-spikes.png).

**Random bots: mean of 8 seeds (worst seed), ms.**

| Network | Freeze: naive | prediction | rollback | Own key, worst: naive | rollback | Rollback limit waits (ticks, both peers) |
|---|--:|--:|--:|--:|--:|--:|
| one by one | 54 (67) | 44 (67) | 54 (67) | 235 | 33 | 0 |
| bursts of 2 | 160 (217) | 158 (217) | 148 (200) | 310 | 94 | 35 |
| bursts of 4 | 256 (300) | 258 (317) | 265 (350) | 388 | 192 | 165 |
| bursts of 8 | 513 (850) | 510 (850) | 581 (850) | 723 | 475 | 363 |
| stall 100 ms | 100 (100) | 58 (67) | 108 (117) | 277 | 73 | 41 |
| stall 300 ms | 298 (300) | 248 (267) | 396 (450) | 540 | 335 | 572 |
| stall 500 ms | 498 (500) | 446 (467) | 781 (900) | 840 | 642 | 1189 |

Prediction never delays the player's own key: 0 ms in every network. No
desync in any row.

**What the measures say.**

- A stall freezes the opponent for about its length. Under naive, exactly its
  length: 100, 300 and 500 ms. Prediction's interpolation hides about 50 ms
  of it (58, 248, 446).
- Bursts of n packets freeze about as long as n ticks of packets, plus the
  usual delay. Bursts of 8 come to 513 ms on average and 850 ms at worst. A
  burst is worse than its share of lost packets suggests.
- Rollback freezes longer than the stall: 781 ms for stalls of 500 ms. A
  stall on either link stops news of the opponent. If my link to them
  stalls, they reach their limit after 8 ticks and wait, and while they wait
  they make no new keys for me to see. The two links stall at different
  times, so the freezes can add up. Time sync then makes the peer that got
  ahead wait (45 sync-wait ticks per match at 500 ms).
- Rollback is the only method where a stall also freezes the player's own
  circle: at the limit the whole game waits (own key to screen up to 850 ms).
  Naive delays it too, but only by the trip to the server and back.
- In duels, prediction with the present rule refuses more seen hits as the
  stalls grow: 16% with losses one by one, 29% with stalls of 500 ms. Rewind
  stays at 3% or less, and hits taken behind cover stay at 15 to 17%: the
  rewind limit (1,000 ms) is never reached (worst rewind 683 ms). Naive stays
  near 70% refused, and rollback at 13 to 16%.

**Not looked into.** Prediction with rewind dropped 4 shots with stalls of
500 ms and 2 with bursts of 8 (`shots_dropped`), and 0 elsewhere.

**Proof.** Both CSVs are the same bytes from the MSVC and clang-cl Release
builds (step14-network 54dfdde8c20365be, step14-duels 0f928d04b7bbb863). The 6
older CSVs are unchanged, and redrawing the older charts gives the same files.
All 4 builds pass their tests.

Made with:

```
latency_delay_tool --spikes > docs/data/step14-network.csv
latency_hit_tool --spikes > docs/data/step14-duels.csv
python scripts/measure.py --plots-only
python scripts/spike_table.py
```

## 2026-12-21: step 14, task 4: one stall on video, and the write-up

Plan: [step 14](plans/2026-12-20-deepening-plan.md). Tasks 1 to 3
have their own entries above.

**Video.** [`media/step14-spike.mp4`](media/step14-spike.mp4), 5 s. It shows
Blue's screen with prediction on the left and with rollback on the right, at
ticks 150 to 229 (1.3 s), slowed to a quarter of the speed.

- Settings: seed 1, the target conditions, and a 500 ms stall about every 4 s.
- The link into Blue (server to Blue under prediction, Red to Blue under
  rollback) stalls from tick 172 to 202. Both methods draw that link from the
  same seed, so it is the same stall. No other link reaches Blue's screen
  before tick 224.
- The stall ticks came from a throwaway program that builds each link's
  `net::Impairment` and prints when `stall_end` moves. It is not kept.

What the images show:

- Prediction: Blue keeps moving with no delay while Red stands still. When
  the stall ends, Red jumps, and Blue's own circle is corrected (the
  corrections go from 0 to 15 by tick 218).
- Rollback: after the rollback limit, the whole screen stops, Blue included,
  until the stall ends. Then the game catches up.

Made with:

```
latency_app --compare --left prediction --frames <dir> --from 150 --ticks 80 --method rollback --spike-every 4000 --spike-length 500 --seed 1
ffmpeg -framerate 15 -start_number 150 -i <dir>/frame_%05d.png -frames:v 80 -c:v libx264 -crf 28 -pix_fmt yuv420p step14-spike.mp4
```

**The guesses written in the plan before the sweep, against the measures.**

| Guess | Measured |
|---|---|
| Prediction's own circle keeps moving, then jumps back if the server repeated old keys | It keeps moving: own key to screen is 0 ms in every network. The server played copies of the lost keys (`missing_inputs` 9 per match with losses one by one, 631 with 500 ms stalls), and the corrections follow: 4 per match, then 231. |
| Its opponent freezes, then jumps | Yes. The freeze is the stall minus about 50 ms of interpolation (446 ms for 500), and the opponent's jumps go from 0 to 23 per match. |
| Rollback hits its 8-tick limit and waits, then plays many ticks again | Yes. Limit waits go from 0 to 1,189 ticks per match (both peers), and the longest replay is 8 ticks, the limit. Not guessed: the wait freezes the player's own circle too (up to 850 ms), and the freezes last longer than the stall (781 ms for 500), because either link's stall stops both peers. |
| (Not guessed) | Rollback never ended a match with bursts of 2 or more. Found by the sweep and fixed (task 3). |

**UDP proof with stalls.** `scripts/udp_proof.ps1` now takes `-Network`, and
was run with `-Network "--spike-every 5000 --spike-length 300"`. All 6 runs
gave the same hashes on both processes for 3,600 ticks, with no desync. Each
player waited at the limit 276 to 322 ticks per match, and the longest replay
was 8 ticks.

**Also changed.** README (the step 14 row). `CLAUDE.md` (the new options and
commands, and step14-*.csv added to the data that must not change).

**Not checked.** The reading notes (docs/research) say nothing about bursts or
stalls, so there was nothing to compare with them.

## 2026-12-21: step 15: a space-time diagram of one shot

Plan: [step 15](plans/2026-12-20-deepening-plan.md).

**What was added.**

- `Session::trace(from, to)`, called before the first tick. For every packet
  sent from tick `from` to tick `to`, it records the kind, the machines, the
  sending tick, the ticks it carries, and every tick it was read. A packet
  never read is lost, and one read twice was copied by the network. It also
  records, at each of those ticks, what each screen showed: the rounds its
  score counts, and whether it shows its own player hidden from the other.
- `latency_hit_tool --trace <from>,<to> [options]` prints that as CSV, with
  the shots and hits taken of `--hits` in those ticks.
- `scripts/timeline.py` draws it: one line per machine, time going down,
  one grey arrow per packet (a lost one stops halfway with a cross). In
  colour: the first packet to bring the shot's key across and the first state
  sent after the shot. A band marks the target hidden on their own screen.
- `scripts/measure.py` remakes the three traces
  ([`data/step15-*.csv`](data/step15-rewind.csv)) and diagrams
  ([`media/step15-rewind.png`](media/step15-rewind.png),
  [`present`](media/step15-present.png),
  [`rollback`](media/step15-rollback.png)).
- The shot is step 12's: crossing, 30/200 ms, seed 1, ticks 135 to 160,
  under `present` and `rewind` 1,000 ms. With rollback, the same seed has no
  shot there, so its diagram shows its first hit, ticks 250 to 272.

**What the diagrams show.**

- `rewind`: Red presses at tick 141. The packet sent at 141 is lost, and the
  one sent at 142 carries the press too (each packet repeats the last 8
  ticks of keys). It reaches the server at 148, and the server plays the
  shot at 149 (buffer of 2 ticks). The first state sent after it reaches
  Blue at 151 and Red at 156, the ticks each screen shows the hit. Blue's
  own screen has shown Blue hidden since tick 138: 13 ticks, the 216 ms of
  `--hits`.
- `present`: the same packets, sent and read at the same ticks, but the shot
  misses at 149.
- Rollback: Red presses at 257, and its own screen shows the hit at 259, 2
  ticks later (the input delay). Blue's screen shows it at 263, when Red's
  key arrives 6 ticks after it was sent.

**Check against step 12.** The ticks are the ones `--hits` gives (press 141,
played 149, Blue's screen 151) and the ones of the step 12 video (Red's
screen 156).

**Tests** (tests/trace_test.cpp):

- On a perfect network with 50 ms of latency, every packet of 1,000 traced
  ticks is read exactly once, 3 ticks after it was sent, for all three
  methods.
- At the target conditions with 20% copies, the trace has exactly as many
  packets, losses and copies as the network counted.
- A whole match gives the same final state and screens with and without
  tracing.
- A trace of 10 ticks keeps the 40 packets sent in them, and 20 screens.

**Failures.**

1. First, received packets were matched to sent ones by their bytes. The
   counts were off (780 lost against 736), because the same bytes are sent
   more than once: the server repeats its last state after the match ends,
   and a waiting rollback peer repeats its message. Now, while tracing, each
   packet ends with 4 more bytes, its number, which are taken off before the
   packet is read. The simulated network's luck does not depend on the size,
   and the test of an unchanged match passes.
2. The counts were then still a few packets off: the packets sent in the last
   traced ticks were still on their way when the test stopped. The test now
   reads the network's counts at the last traced tick (losses and copies are
   decided when a packet is sent), then plays 2 s more.
3. The trace was committed with a clang-cl error (a designated initializer
   without `received_ticks`, refused with -Werror). My check filtered out
   every line containing "Werror", to drop CMake's "Testing if -Werror=...
   can be used" lines. That also hid the real error, and ctest went on
   testing the old clang-cl binaries. It was found when the clang-cl tool did
   not know `--trace`, and fixed in its own commit. The filter now drops only
   "Testing if" lines. The step 14 clang-cl build was checked: its binary
   produced the step 14 CSVs, so it had compiled.

**Cost when off.** One comparison per packet sent or read. Not timed.

**Proof.** The three traces are the same bytes from the MSVC and clang-cl
builds. The CSVs of steps 7 to 14 are unchanged, and redrawing the older
charts gives the same files. All 4 builds pass their tests, with clang-cl
rebuilt this time.

Made with:

```
latency_hit_tool --trace 135,160 --arena crossing --rtt 30,200 --loss 5 --seed 1 --method prediction --hit-rule rewind --rewind-limit 1000 > docs/data/step15-rewind.csv
python scripts/timeline.py docs/data/step15-rewind.csv docs/media/step15-rewind.png --rtt 30,200 --title "..."
python scripts/measure.py --plots-only    # all three
```

## 2026-12-21: step 16: the adaptive method

Plan: [step 16](plans/2026-12-20-deepening-plan.md).

**A fourth method, not a new rollback.** At the user's request, the two
improvements of the plan make a method of their own, `--method adaptive`.
It is the rollback peer with two more things switched on, so that rollback
itself, its defaults and all its data stay as they were: every reference CSV
of steps 7 to 15 is unchanged (same hashes).

**What was added.**

- **Round trip.** Each message already says up to which tick the sender has
  all the other peer's inputs (`ack`, protocol 6). The first time a tick is
  named, the time since that input was first sent is one round trip; the
  peer keeps the median of the last 16, as the server does since step 11. No
  protocol change. On a perfect network it is 1 tick (the answer leaves the
  tick after), so the one-way trip is (round trip - 1) / 2.
- **The delay.** `delay = clamp(one way - b, 0, 6)`, where b is the guess
  budget (`--guess-budget`, default 2): the ticks of the opponent's keys the
  player accepts to guess. `--delay` is the delay before the first change,
  the same on both machines.
- **When it changes.** With instant shots, at a round start, while the
  present state has the player frozen for every tick the change touches (the
  new delay when raising; twice the old minus the new when lowering), once
  per round. Raising by n repeats the last keys for n ticks; lowering drops
  the keys pressed in the next n ticks, as the ticks they would go to already
  have keys. No tick ever gets other keys than its first ones, so both
  machines still play the same inputs. With slow bullets there is no freeze:
  it is chosen once, after one second.
- **Time sync.** The advantage each peer sends now subtracts twice its delay
  minus the first one. Without it, the peer with more delay looks ahead by
  twice the difference and waits for nothing. Rollback's delay never moves:
  its advantages are the same as before.
- **Smoothing** (`--smooth`, default 0). When a rollback moves the opponent
  on screen by more than a step, the screen starts from where it showed them
  and closes the gap over that many ticks, while they keep moving as in the
  game. Display only: the game, its hashes and the hits do not change, but
  the duelist bots aim at what the screen shows.
- `latency_delay_tool --adaptive` and `latency_hit_tool --adaptive`, into
  [`data/step16-network.csv`](data/step16-network.csv) and
  [`data/step16-duels.csv`](data/step16-duels.csv); `scripts/adaptive_table.py`
  prints the tables; `scripts/measure.py` remakes both and draws
  [`media/step16-adaptive.png`](media/step16-adaptive.png).
- `latency_peer --method adaptive` plays it over UDP; its result line adds
  the method, the final delay and the number of changes.

**The sweep.** Prediction, rollback with delays 0 to 3, adaptive with budgets
0, 1, 2, 3 and 6 and smoothing over 0, 3 and 6 ticks; 5% loss and the target
jitter; seeds 1 to 8. Random and aiming bots at 30, 100, 150 and 200 ms (1,280
matches, no desync); duels in peek, crossing and walls at 30/30, 30/200 both
ways, 150/150 and 200/200 (2,520 matches). The round trip measured is 4, 8,
11 and 14 ticks at 30, 100, 150 and 200 ms: a packet waits for the next tick
to be read, so it is a little above the network's.

**What it shows.**

1. **The delay decides, not the way it is chosen.** Every adaptive point
   falls on rollback's curve: adaptive with budget 2 at 150 ms ends with
   delay 3, and plays like rollback with delay 3 (237 opponent jumps per
   match against 236, 22.3% seen hits refused in duels against 22.3%). What
   adaptive adds is that the same budget gives a similar amount of guessing
   at every ping, where a fixed delay of 2 goes from 4 jumps a match at 30 ms
   to 267 at 200 ms.
2. **In a shooter, delay is paid in refused shots.** A shot leaves its delay
   after it is pressed, and the target has moved meanwhile. Seen hits
   refused in duels at 150/150: 0% with delay 0, 2.8% with 1, 14.2% with 2,
   22.3% with 3, 35% with 3 to 4 (budget 1), 47% with 5 (budget 0); 58% at
   200/200 with delay 6. The fighting-game rule, enough delay that the keys arrive in
   time, makes a shooter's screen lie about half of its hits. For duels the
   best budget is the largest: delay 0.
3. **Smoothing hides small corrections, and helps little against many.**
   With few corrections (enough delay), smoothing over 6 ticks takes the
   jumps from 23 to 0 a match (150 ms, budget 0). With delay 0 the
   corrections come every few ticks; a glide spreads each over several ticks
   whose moves are still above the 8 px a jump is counted from, so the count
   grows (278 to 593 at 150 ms) while their mean size falls (28.5 to 10.5
   px). In duels at delay 0 and 150/150, smoothing over 3 ticks takes the
   opponent jumps from 308 to 54 per player and match, with 1.5% of seen
   hits refused (0% without); over 6 ticks, to 5, with 6.9% refused and 17
   hits behind cover (0 without): a glided opponent is shown in the past,
   which is what prediction's interpolation does.
4. **No setting is free.** From 30/30 to 150/150, delay 0 with smoothing
   over 3 ticks is the best duel setting measured: 0.1 to 1.5% of seen hits
   refused, no hit behind cover, 3 to 56 opponent jumps per player and match.
   Prediction with present refuses 16 to 18%, and with rewind gives 97 to
   411 hits behind cover. At 200/200, delay 0 meets the rollback limit (8
   ticks): the screens show 751 to 808 hits on target (1,174 with smoothing
   over 6) against 1,157 for prediction, and the players take 2 to 4 hits
   behind cover (rollback with delay 0: 3). The defaults of adaptive (budget 2, no smoothing)
   are not changed without the user's approval.

**Tests** (tests/adaptive_test.cpp):

- On a perfect network every round trip is 1 tick, and the delay goes from
  2 to 0 once, in the first freeze; starting at 0, it never changes.
- At 200 ms round trip and budget 2, the round trip is 13 ticks and the delay
  4 from the first round. With slow bullets, it changes once, at tick 60.
- 96 duels (four arenas, three networks, eight seeds): both peers end with
  the same hashes, the game replayed from each peer's own keys gives the
  final state, and each of the 334 changes touched only ticks where the
  player was frozen in the real game.
- Smoothing over 4 ticks, random bots, seeds 1 to 3: the same confirmed
  hashes as without it; without it every screen is the peer's own game.
  Within a round, the largest opponent jump falls from 28 to 36 px to 11 to
  13 px, and no move is larger than two steps plus a third of the farthest
  glide.

**Over UDP.** `scripts/udp_proof.ps1 -Network "--method adaptive --weapon
hitscan --smooth 3"`, then the same with slow bullets: 12 matches between two
`latency_peer` processes, the same hashes on both for all 3,600 ticks, no
desync, the 1% fast clock included. Every peer measured the target
conditions and ended with delay 3 after one change, as in the sweep at
150 ms with budget 2.

**Failures.**

1. The first check of the reference CSVs crashed both tools (access
   violation). `measure.py` was building in Release while I changed
   `client.hpp`, and the tools mixed two layouts of `ClientMetrics`. After a
   clean build, every CSV was the same as before.
2. The first smoothing test asked for 4 times fewer jumps. It got 247 to 202:
   the glide makes jumps smaller, not rarer (see 3 above). The test now
   checks the size.
3. In the first sweep, glides went up to 250 px off. A probe found that all
   32 ticks shown more than 60 px off came within 6 ticks of a round taken
   back (a hit guessed wrong): the glide drew the opponent running from
   their start to their place. Any change of round now puts them there at
   once; the farthest glide is 53 px.
4. The first sweep had budgets 0 to 3 only, and showed that delay 0 is the
   best in duels, which only budgets of 6 or more give at these pings.
   Budget 6 was added and both sweeps played again.

**Not done.** The cost of the longer replays was not timed (`latency_bench`
measures rollback only): adaptive's rollbacks are never deeper than
rollback's at delay 0, which step 7 timed.

## 2026-12-21: step 16: adaptive's defaults

The user left the choice of adaptive's defaults to Claude: the values that
compare best with the other methods. They become a guess budget of 5 (was 2)
and smoothing over 3 ticks (was 0). Rollback and every dataset are
unchanged: the sweeps set both values themselves.

**Why not budget 6, the best in the step 16 duels.** Budget 6 gives delay 0
up to 200 ms, and at 200 ms delay 0 meets the rollback limit (8 ticks of
guessed keys): the player waits there, and their whole screen freezes for
the tick. The step 16 sweeps did not count these waits in duels, and stopped
at 200 ms. Played again for this choice, random bots at the target
conditions with the round trip changed, seeds 1 to 8, mean per player and
match (`latency_delay_tool --rtt <ms> --seed <s> --method adaptive
--guess-budget <b>`): own key delay in ms / ticks waited at the limit.

| Round trip | Rollback 0 | Rollback 2 | Budget 2 | Budget 4 | Budget 5 | Budget 6 |
|---|---|---|---|---|---|---|
| 150 ms | 0 / 4 | 33 / 0 | 50 / 0 | 17 / 0 | 0 / 4 | 0 / 4 |
| 200 ms | 0 / 304 | 33 / 2 | 67 / 0 | 33 / 2 | 17 / 24 | 0 / 299 |
| 250 ms | 0 / 1,347 | 33 / 91 | 100 / 1 | 67 / 1 | 50 / 6 | 33 / 91 |
| 300 ms | 0 / 2,642 | 33 / 836 | 100 / 15 | 83 / 16 | 67 / 39 | 50 / 273 |

300 ticks are 5 s frozen in a 60 s match. Duels at equal round trips, peek,
crossing and walls, seeds 1 to 8, smoothing 3 (`latency_hit_tool --hits
--rtt <ms> --arena <a> --seed <s> --method adaptive --guess-budget <b>
--smooth 3`, summed): seen hits refused / hits taken behind cover.

| Round trip | Budget 4 | Budget 5 | Budget 6 |
|---|---|---|---|
| 150 ms | 3.5% / 0 | 1.5% / 0 | 1.5% / 0 |
| 200 ms | 15.6% / 1 | 5.4% / 1 | 4.5% / 4 |
| 250 ms | 37.2% / 1 | 24.7% / 1 | 15.9% / 7 |
| 300 ms | 45.8% / 1 | 49.0% / 15 | 26.5% / 3 |

Budget 6 at 150 and 200 ms gives the step 16 figures again (1.5% and 0,
4.5% and 4), a check of the summing. At 30/30 and 30/200 both ways round,
budgets 5 and 6 play the same duels, shot for shot (delay 0 for both).

**The choice.** Budget 5 is budget 6 up to 150 ms, the target conditions
included: delay 0, 1.5% refused. At 200 ms it pays one tick of delay
(17 ms on the player's own keys) and 0.9 points of refused shots to freeze
0.4 s a match instead of 5. Beyond 200 ms the trade gets worse, and at
300 ms no setting is good: budget 5 refuses half the seen hits, budget 6
freezes 4.5 s a match, rollback with delay 2 freezes 14 s. The 15 hits
behind cover of budget 5 at 300 ms were not looked into. Smoothing 3: at
150/150 the opponent jumps 54 times a match instead of 308, for 1.5% of
seen hits refused (0% without); smoothing 6 shows the opponent too far in
the past (17 hits behind cover).

**Checked.** A test plays the defaults at the target conditions (delay 0)
and at 200 ms (delay 1, under 60 ticks waited); the other adaptive tests
now set budget 2 and no smoothing themselves.

## 2026-12-21: step 8, task 1: the showcase numbers

Step 8 (the showcase), postponed on 2026-12-18, is planned in
`docs/plans/2026-12-21-showcase-plan.md`: a one-page README, a
30-second video of the four methods, and the long step table and command
reference moved to their own pages.

`python scripts/showcase_table.py` prints the README's summary: one row per
method at the target conditions (150 ms round trip, 5% loss, 10 ms jitter),
random bots, means over seeds 1 to 8, counted as in the step 7 charts.

| Method | Your keys on your screen | The opponent's keys on your screen | Opponent jumps per match (mean size) | Corrections or rollbacks per match | Work per tick |
|---|---|---|---|---|---|
| naive | 199 ms | 199 ms | 76 (12 px) | none | 0.7 µs |
| prediction | 0 ms | 245 ms | 0 (0 px) | 4 | 1.6 µs |
| rollback (input delay 2) | 33 ms | 84 ms | 294 (18 px) | 361 | 1.1 µs |
| adaptive (input delay 0, smoothing 3) | 1 ms | 84 ms | 566 (13 px) | 362 | not timed |

Naive, prediction and rollback come from `step7-grid.csv` and
`step7-timing.csv`, adaptive from `step16-network.csv`. That file has no row
for adaptive's default guess budget of 5, so the script reads budget 6 with
smoothing 3. **Checked**: `latency_delay_tool --method adaptive --seed <s>`
with the defaults, seeds 1 to 8, gives the budget 6 rows again on all 49
columns they share; the script also stops if adaptive's delay is not 0, or
if prediction's row differs between the two files (it does not).

Adaptive's own keys show after 1 ms on average, not 0: each match starts at
rollback's delay of 2 ticks and drops to 0 after 1 s (with bullets the delay
changes once, at 1 s). Its opponent jumps twice as often as under rollback
with delay 0 (300 a match), each half as large: the smoothing spreads one
correction over 3 frames, and a correction still larger than a jump once
spread counts more than once (smoothing over 6 ticks: 563 jumps of 10 px).
In duels it went the other way (54 jumps instead of 308 at 150/150, step 16);
why the bots differ was not looked into. A count of jumps does not say how
smoothing looks; the video of task 2 shows it.

The work per tick is from step 7's timing run, on one PC; times change from
run to run. Adaptive was never timed, as the timing run only covers the
step 7 methods.

**A note on the reference hashes.** `sha256sum docs/data/step7-grid.csv` now
gives 6c85f3041f4b1fb2, not 5a2618c4656203ec: the working file has LF line
endings, and the reference was taken on the CRLF file that the tool writes.
With CRLF restored it gives 5a2618c4656203ec again, and git sees no change.
Compare the CSVs with the same line endings as the reference.

## 2026-12-21: step 8, task 2: the video of the four methods

[docs/media/step8-methods.mp4](media/step8-methods.mp4), 30 s, and a still
of tick 420, [step8-methods.png](media/step8-methods.png): Blue's screen
under naive and prediction on top, rollback and adaptive below, at the
target conditions (150 ms, 5% loss), bullets, network seed 1, with the
aiming bots of `latency_delay_tool --aim`. Hollow circles are the real
game: under naive Blue trails its own (5 ticks behind), under prediction it
leads it (6 ticks ahead), under rollback it is 2 ticks behind (the input
delay), under adaptive on it (delay 0 after the first second). The counters
under each screen are Blue's: under adaptive the opponent jumps more often
than under rollback (276 against 123 by the end), in smaller jumps (task 1).

**Tried and dropped: random bots.** The first video used the random bots of
`--frames`, as the step 4 and 5 videos did. They stay against the walls: 0-0
after 20 s, no bullet on screen. Not a showcase.

**Tried and dropped: one set of keys for all four.** A first `--aim` had the
aiming bots look at the game without network (the one `--record` keeps), so
that every method got the same keys. Naive, prediction and rollback then play
the same match (26-11 at tick 1800). Adaptive leaves it before tick 300
(3-3 against 4-3) and never comes back: its bots steer by a game that is no
longer the one on its screens, both walk into the walls and fire away from
each other, and the round never ends. With adaptive's delay held at 3
(`--guess-budget 2`) it plays the same match as the others (26-11), so the
drop of its delay from 2 to 0 at 1 s is what changes the game; that keys
are lost at that moment is a guess, not checked.

**Kept: each game has its own bots.** With `--aim`, each game gets its own
pair of aiming bots, with `latency_delay_tool`'s seed, looking at that
game's screens: each game is the match `latency_delay_tool --aim` plays with
the same options, and the keys differ from one method to the other, as a
human's would. Each screen shows the keys of its own game. **Checked**: the
whole match in the window (3,700 ticks) ends 22-30 under naive, 36-29 under
prediction, 36-32 under rollback and 35-36 under adaptive: 52, 65, 68 and
71 hits, the `server_hits` of seed 1 with aiming bots at 150 ms and 5% in
`step7-grid.csv` and, for adaptive, `step16-network.csv` (budget 6, which
plays the default budget 5's matches, task 1). The image of
`latency_app --smoke` is unchanged (284814dbd879f37f before and after); all
four builds without a warning, all tests pass.

Made with:

```
latency_app --compare --aim --left naive --frames <top> --ticks 1800 --method prediction
latency_app --compare --aim --left rollback --frames <bottom> --ticks 1800 --method adaptive
ffmpeg -framerate 60 -i <top>/frame_%05d.png -framerate 60 -i <bottom>/frame_%05d.png -filter_complex "[0][1]vstack" -c:v libx264 -crf 28 -pix_fmt yuv420p step8-methods.mp4
ffmpeg -i <top>/frame_00420.png -i <bottom>/frame_00420.png -filter_complex "[0][1]vstack" step8-methods.png
```

The status line under each pair prints `delay 2`: that is the `--delay`
setting, rollback's input delay and adaptive's before its first change, not
adaptive's delay during the match.

## 2026-12-21: step 8, task 3: the one-page README

The README now presents the project in one page: the question and the four
methods, the still of the step 8 video, the table of task 1 and the delay
chart, hit registration cut to its main table and finding, the limits, what
to do next, and how to build. It went from 276 lines to 113.

What it held moved, unchanged apart from the paths of links:

- `docs/steps.md`: "Done when", the table of every step with its proof
  (the old "Status", now "Steps"), and the full hit registration section;
- `docs/usage.md`: the rules and keys, and every command (the old "Build").

**Checked.** Every line of the old README is in one of the three files,
except the introduction, rewritten for four methods, and the "Status"
heading. Every relative link and anchor in the three files leads somewhere
(a script reads each target and the headings of the Markdown it points to).
Nothing else in the repository linked to the README. The README's new
command `latency_app --compare --aim --method rollback` was started and ran
for 8 s without an error; its window was not looked at.

The limits and the next steps are Claude's draft, for the user to reword:
one machine, bots instead of people, a tiny game, a simulated network; then
playing by hand, two machines on different networks, a heavier state for
rollback, and whether adaptive loses keys when it lowers its delay (task 2).

## 2026-12-21: step 8 done

Step 8 of the original plan, the showcase, is done, after steps 9 to 16:
a one-page README with the table of the four methods at the target
conditions (task 1), a 30-second video of the four methods with aiming bots
(task 2), and the step table and every command in `docs/steps.md` and
`docs/usage.md` (task 3). The original plan's third item, a CV line with a
measured number, is left to the user. `CLAUDE.md` now says where new
commands and steps go.

Left open: whether adaptive loses keys when it lowers its input delay in
the middle of a match (task 2, a guess), the `delay 2` shown under adaptive
in the window, and why smoothing raises the count of jumps with random bots
but lowers it in duels (task 1).

## 2026-12-21: adaptive drops two keys a match with slow bullets

A question left open by step 8 (task 2): does adaptive lose keys when it
lowers its input delay? **Yes, with slow bullets: the keys pressed in the n
ticks after the change, n being how much it lowers.** Step 16 built it so
(lowering "drops the keys pressed in the next n ticks, as the ticks they
would go to already have keys"), which keeps both peers on the same inputs;
with instant shots those ticks are frozen, so the dropped keys would have
done nothing. With slow bullets there is no freeze: the change comes at
1 s, in the middle of play, and the dropped keys are real ones.

**Measured.** A new test plays a match on a perfect network where Blue
presses a different key at every tick (its number, written in the aim, which
bullets ignore), then looks for each key among the keys the game played.
Rollback with delay 2: every key is played, 2 ticks late. Adaptive going
from 2 to 0 at 1 s: the keys pressed at ticks 61 and 62 are never played;
ticks 61 and 62 play the keys pressed at 59 and 60 a second time. With the
defaults (guess budget 5) the delay goes from 2 to 0 at every round trip up
to 150 ms, so each player loses 2 ticks of keys (33 ms) once a match; at
200 ms, where they give a delay of 1 (step 16, with instant shots), it
would be one tick, not measured with bullets. Raising the delay drops nothing: it repeats the
last keys, so the next keys come later.

This explains the step 8 video's first try: with the keys of the game
without network, rollback's game is that game 2 ticks late, while adaptive's
plays a different sequence of keys from tick 61 on, and drifted away.

Not done: no fix was tried. Any fix changes adaptive's matches with bullets,
and so the step 16 data, which must not change unasked.

## 2026-12-21: the window shows each peer's own delay

The window's status line printed the `--delay` setting under both views,
so `delay 2` stood under adaptive after it had gone to 0, and under naive
and prediction, which have no input delay (step 8, task 2). The delay now
sits in each view's title, read from the peer at that tick, for rollback
and adaptive only ("Blue's screen, adaptive, delay 0"); the status line no
longer prints it. `latency_peer` prints its peer's delay in the same way.

Checked: `latency_app --compare --aim --left rollback --method adaptive`
shows both at delay 2 at tick 30, then rollback 2 and adaptive 0 at tick
90. The `--smoke` image changes (284814dbd879f37f to 1c52f2d475035d1f in
the first 16 hex characters of its SHA-256), as its status line lost the
setting. Not checked: `latency_peer`'s window. The step 8 video and still
frame were made before and still show `delay 2` in the status line.

## 2026-12-21: the README's delay chart at the target loss only

The README showed the step 7 delay chart, four panels (0, 1, 5 and 10%
loss) that look alike, without saying why. Losses barely move the mean
delays: at 150 ms, from 0% to 10% loss, the opponent's keys go from 198 to
200 ms under naive, 244 to 246 under prediction, 83 to 85 under rollback
(random bots, means of seeds 1 to 8). Every message repeats the last 8
ticks of keys, so a lost one is covered by the next, a tick later. Losses
show elsewhere: the slowest key of a match (rollback 108 to 125 ms,
prediction 256 to 290 ms, naive 223 to 248 ms) and naive's opponent jumps
(35 to 130 a match), as naive has nothing to guess a lost update from.
Rollback's jumps do not move (294 to 292): they come from wrong guesses of
the opponent's keys, not from losses.

`measure.py` now also draws docs/media/step7-delay-target.png, the same
chart at 5% loss only, which the README shows with those numbers; the four
panels stay linked. Redrawing left every other chart byte for byte the same.

## 2026-12-21: why smoothing adds jumps with random bots and removes them in duels

A question left open by step 8 (task 1): at 150 ms, adaptive's smoothing
over 3 ticks takes the opponent jumps from 300 to 566 a match with random
bots, but from 308 to 54 per player in duels (step 16, delay 0). **The rule
is the same; the corrections are not.**

**Measured.** A temporary log (not committed) in `RollbackPeer::compose`
wrote, at every frame, where the opponent is in the game and where the
screen shows it. Counting the jumps from it as `Session::measure_screen`
does (more than 2 steps in a frame) gives back the CSVs: 907 and 921 for
one duel, 559 for one random-bot match (560 in the CSV). Then adaptive at
150 ms, 5% loss, seeds 1 to 8, delay 0 (budget 6) and 3 (budget 2),
smoothing 0 and 3: random bots, and duels in the three arenas at 150/150.
Per screen, delay 0:

| | Random bots | Duellists |
|---|---|---|
| Corrections | 180 | 1,492 |
| Frames between two corrections (median) | 20 | 1 |
| Corrections of 2 steps or less (never a jump) | 17% | 79% |
| After one of 3 steps or more, the opponent's next move: away from where it was shown / back towards it / stands | 77% / 0% / 23% | 30% / 60% / 6% |
| Jumps without smoothing / with | 149 / 282 | 308 / 53 |

**How the glide counts.** A correction of g steps glides over 3 frames:
each frame the shown circle moves g/3 towards the game, plus the
opponent's own step. Without smoothing it is one jump if g is above 2
steps.

- Random bots keep their keys about 20 ticks, then turn: one large
  correction (77% above 4 steps at delay 0), and the opponent runs on the
  new way, the same way as the glide. Each glide frame then moves its own
  step plus g/3: above 2 steps from g = 3, so one jump becomes up to three
  (2.43 a correction, against 1). More jumps, each smaller (27 to 13 px).
- Duellists steer to waypoints and aim tick by tick: their keys change
  almost every tick, by a little. Most corrections are under 2 steps, they
  follow each other frame after frame, and after a larger one the opponent
  mostly comes back towards where it was shown (it was wobbling). The glide
  restarts from the shown place and averages the wobble out.

**Not fully proven.** Predicting one kind's smoothed jumps from the other
kind's jumps per class of correction fails (random: 64 predicted, 282
counted; duels: 271 predicted, 53 counted): even where the opponent moves
away, a smoothed correction gives 2.43 jumps with random bots and 0.55 in
duels. The one difference found between them is that in duels the next
correction comes before the glide ends (96% within 3 frames), so no glide
runs its course; that this is what removes the rest is likely, not
measured. At delay 3 the same split shows more sharply: random 118 to 112
jumps a screen, duels 272 to 0.

No change to the game, the methods or the data.

## 2026-12-21: adaptive lowers its delay without losing keys

The fix for the entry "adaptive drops two keys a match with slow bullets".
With slow bullets, adaptive still chooses its delay once, after one second,
and still raises it at once (repeating keys loses none). It now lowers it
**one tick at a time, each at a tick whose keys repeat the last keys
taken**: the keys pressed then would go to a tick that already holds the
same keys, so the dropped keys are a copy of keys that are played. No tick
is ever given other keys than its first ones, so both peers still play the
same inputs. Instant shots keep their rule (changes during the round-start
freeze, where keys are ignored).

**The risk, measured first.** If the keys never repeat, the delay never
comes down. With a temporary print, at the target conditions, seeds 1 to 8:
random bots go from 2 to 1 at tick 61 and to 0 at 62, as before; aiming bots
the same for Blue and one tick later for Red (62 and 63). A first try said
the aiming bots never lowered: the command was wrong (`latency_delay_tool`
wants `--aim` before the other options, or prints its usage and exits 1).

**Checked.**

- The test of the old entry is turned around (`tests/adaptive_test.cpp`,
  "with slow bullets, lowering the delay loses no key"): Blue pressing a new
  key at every tick keeps the delay at 2 and loses no key; holding each key
  4 ticks, the delay goes to 0 and every key is played; rollback loses none.
- All four builds without a warning; `ctest` passes on all four presets.
- `scripts/measure.py`: every file in `docs/data` is byte for byte the same
  (step 7 timing files restored, `step7-grid.csv` differs by its line ends
  only), except `step16-network.csv`: 426 of its 1,280 rows, all adaptive
  rows where the delay goes down. `step16-duels.csv` does not change (duels
  use instant shots). In the changed rows: the count of delay changes
  (2 to 4 a match where the delay drops by 2), and with aiming bots the
  opponent's key delay by at most 0.1 ms on average and a few jumps; no
  `server_hits`, own key delay or desync moves. With random bots the old
  rule had in fact dropped copies: their keys last about 20 ticks. The
  README's table and the step 16 tables differ by at most 3 jumps a match
  and 0.1 px; `docs/media/step16-adaptive.png` is redrawn. New reference:
  `step16-network.csv` 4fb861a54738c5ec (first 16 hex characters of its
  SHA-256, CRLF as written); `step16-duels.csv` stays 7ac0ae1376fe1277.
- Real UDP: `scripts/udp_proof.ps1 -Network "--method adaptive --weapon
  bullets"`, 6 matches, same hashes on all 3,600 ticks; each peer ends at
  delay 0 after 2 changes.

## 2026-12-21: the UDP window plays adaptive

The entry "the window shows each peer's own delay" left `latency_peer`'s
window unchecked. `latency_peer` has no window; the window of a real-UDP
match is `latency_app --udp`, and looking at it showed that it **always
played rollback**: it set the method to rollback whatever `--method` said
(`latency_peer` has taken adaptive since step 16, the window had not been
changed). Two windows started with `--method adaptive` and bots showed
"Red's screen, rollback over UDP" and `delay 2` at tick 309, and still at
tick 3,600.

Now the window plays rollback, or adaptive if asked for, as `latency_peer`
does, and its title names the method. **Checked**: two windows on this PC,
`latency_app --udp --player 0|1 --bot --end-image <png> --method adaptive`:
both last frames read "adaptive over UDP", `delay 0`, tick 3,600, confirmed
3,600, in sync, and show the same game (0-1). All four builds without a
warning, all tests pass. Not checked: the frames between, where the delay is
2 for the first second (no image of them: the screen captures of the first
run also caught other windows on the desktop, so no more were taken).

## 2026-12-21: the step 8 video remade

The step 8 video and its still were made before each view's title showed
its own delay, so they printed `delay 2` under adaptive. Remade with the
commands of step 8, task 2 (frames of the whole match, the video from the
first 1,800). Each title now shows its own delay: adaptive's reads `delay 2`
at tick 30 and `delay 0` from its change on (tick 420 in the still).
**Checked**: the whole match (3,700 ticks) still ends 22-30 under naive,
36-29 under prediction, 36-32 under rollback and 35-36 under adaptive: 52,
65, 68 and 71 hits, as before and as `server_hits` in the CSVs (adaptive's
new way of lowering its delay changed no hit, see "adaptive lowers its delay
without losing keys"); the video is 1,800 frames, 30 s, 1284×940.

## 2026-12-21: step 8's open questions done

The three questions step 8 left open are answered, plan
`docs/plans/2026-12-21-open-questions-plan.md`:

1. Smoothing adds jumps with random bots and removes them in duels because
   the corrections differ: rare, large turns the opponent runs on from,
   against small corrections frame after frame around a wobble. Not fully
   proven: that the next correction cutting the glide short explains the
   rest is likely, not measured (now in the README's next steps).
2. Adaptive no longer loses keys when it lowers its delay with slow bullets:
   one tick at a time, where the keys repeat. `step16-network.csv` changed
   (426 rows, no hit), with the user's approval; new reference
   4fb861a54738c5ec. `step16-duels.csv` did not change.
3. The windows show each peer's own delay: the UDP window, which turned out
   to play rollback whatever `--method` said, now plays adaptive when asked;
   the step 8 video is remade (same scores).

The README's "What I would do next" became "Next steps", without the first
person.

## 2026-12-21: second deepening, task A1: a replay of the glide

Plan `docs/plans/2026-12-21-deepening-2-plan.md`. To test why
smoothing removes most jumps in duels, the glide is replayed outside the
game, where its rule can be changed.

The temporary log of "why smoothing adds jumps..." again (not committed),
recorded anew after adaptive's new lowering: adaptive at 150 ms, 5% loss,
seeds 1 to 8, budgets 6 (delay 0) and 2 (delay 3), smoothing 0 and 3, random
bots, and duels in walls, crossing and peek at 150/150. A Python script (not
committed) replays `RollbackPeer::glide` on the game positions of the log,
integers truncated as in C++, and counts jumps as `Session::measure_screen`.

**Checked**: the replay gives back the shown position of every frame
(1,007,336 of 1,007,336, both screens of 128 matches) and the jump counts of
the tools to the unit (for instance 2,579 and 41 in duels with smoothing at
delays 0 and 3, 4,524 and 1,793 with random bots). With random bots, whose
games do not depend on their screens, smoothing replayed on the games played
without it gives the counts of the smoothed matches (4,524 and 1,793).

**Found on the way**: a screen's first frame is measured against
`Screen`'s default, `sim::initial_state()` of the open arena. In walls the
players start where they do in the open arena; in peek and crossing they do
not, so every match there counts one opponent jump per screen at its first
frame. One jump in about 3,700 frames, in every setting alike; left as it is
(fixing it would change the step 9 to 16 duel data).

## 2026-12-21: second deepening, task A2: smoothing in duels, answered

The replay of task A1, on the same games (adaptive, 150 ms, 5% loss, seeds 1
to 8, smoothing 3), with two variants of the glide's rule. Both leave
unsmoothed the corrections that arrive while a glide runs:

- **No restart**: a glide always runs its 3 frames; a correction during it
  moves the game under it, shown as it is.
- **First of a run**: only a correction 3 frames or more after the last one
  may start a glide.

Opponent jumps per screen:

| | Rule | No restart | First of a run | No smoothing |
|---|---|---|---|---|
| Random bots, delay 0 | 283 | 283 | 283 | 150 |
| Duels, delay 0 | 54 | 149 | 199 | 308 |
| Random bots, delay 3 | 112 | 112 | 112 | 118 |
| Duels, delay 3 | 0.9 | 11.5 | 239 | 272 |

**Answer.** With random bots no correction arrives during a glide (they are
about 20 frames apart): the variants change nothing. In duels most of what
smoothing removes comes from corrections that arrive during a glide and
restart it, so that the screen glides through a whole run of corrections.
Of the 255 jumps smoothing removes at delay 0, showing those corrections as
they are brings back 96 (no restart) to 145 (first of a run); of 271 at
delay 3, 11 to 238. The rest (110 at delay 0, with first of a run) are the
first corrections of runs, which the glide hides because the opponent comes
back towards where it was shown (60% of the large ones, earlier entry). The
guess of "why smoothing adds jumps..." holds, as the larger part.

**What was wrong before.** That entry compared jumps per correction (2.43
with random bots, 0.55 in duels where the opponent moves away) and predicted
one kind of bots from the other with those rates, which failed. In duels the
next correction comes one frame later, so a glide's jumps are counted under
several corrections, and that rate cannot go much above 1: it measured the
spacing, not the glide. Totals over the same games, rule against variants,
are the test that holds.

The README's "Smoothing in duels" next step is removed. No change to the
game, the methods or the data; the log and the replay were not committed.

## 2026-12-21: step 17, task 17.1: counting the bytes

`Session` now counts, from each machine to each other one, the packets it
sends and their bytes as `protocol::encode` makes them (the 4 bytes tracing
adds left out), and the largest packet. Each direction has one kind of
message: keys to the server, states back, a peer's keys to the other peer.
On the wire, each packet adds 28 bytes: IPv4 header without options (20)
and UDP header (8). A packet the network loses is counted (it was sent),
a copy it makes is not.

**Tests** (`tests/traffic_test.cpp`): on a perfect network, the bytes counted
equal the sizes worked out by hand from the layouts in
`protocol/messages.cpp`, packet by packet from the trace (naive: 10 bytes
plus 7 a tick of keys; rollback: 24 plus 3), largest packet included; at the
target conditions, the packets counted are the ones the simulated network
was given, for the four methods; tracing changes neither the match nor the
count.

**Over real UDP**: `latency_peer` prints `game_packets` and `game_bytes`
(what it gives the network, as `Session` counts it) and `udp_bytes_sent`
(what the socket took). One rollback match on this PC, 150 ms and 5% loss
added, seed 1: player 0 gave 3,663 packets, 236,093 bytes (64.5 a packet,
largest possible 76); the socket sent 3,542 packets, 228,281 bytes, after
the added losses and copies. The same match on the simulated network (same
bots, seed and settings, to 1 s after the end): 3,658 packets, 234,140
bytes, 64.0 a packet. The 0.7% gap is what each peer sends again: it
depends on when the other's acknowledgements arrive, which real time
changes.

Checked on the way: the two peers' totals came out equal on the simulated
network (234,140 bytes each). Not a fault of the count: their packet
sizes differ on 1,850 of 3,600 ticks, but what is sent again follows the
round trip, the same both ways, and the sums meet.

## 2026-12-21: step 17, task 17.2: the bandwidth of each method

`latency_delay_tool --bandwidth` plays naive, prediction, rollback (delay 2)
and adaptive (budget 5, smoothing 3) at 30, 100, 150 and 200 ms round trip,
0, 5 and 10% loss (the target jitter, copies and reordering), seeds 1 to 8,
random and aiming bots: 768 matches, 9 s in Release. One row per player in
`docs/data/step17-bandwidth.csv`: packets and bytes sent (up) and received
(down) until the match ends, the largest packet, and per second with and
without the 28 bytes of IPv4 and UDP headers. The count stops at the end of
the match: the 120 ticks played after it to drain the network would only
add what is sent while nobody plays. `scripts/bandwidth_table.py` prints
the tables, `measure.py` remakes the CSV and draws
`docs/media/step17-bandwidth.png`.

**At the target conditions** (150 ms, 5% loss), per player, means of seeds,
bots and players:

| method | packets/s each way | up, payload | up, on the wire | down, payload | down, on the wire |
|---|---:|---:|---:|---:|---:|
| naive | 60 | 71.0 B, 4,260 B/s | 5,940 B/s | 102.8 B, 6,170 B/s | 7,850 B/s |
| prediction | 60 | 71.0 B, 4,260 B/s | 5,940 B/s | 99.1 B, 5,944 B/s | 7,624 B/s |
| rollback | 60 | 64.3 B, 3,858 B/s | 5,538 B/s | same as up | 5,538 B/s |
| adaptive | 60 | 64.3 B, 3,855 B/s | 5,535 B/s | same as up | 5,535 B/s |

About 48 kbit/s up and 63 down for a naive player, 44 each way for a
rollback peer. The server of naive sends 15.7 kB/s and receives 11.9: twice
a player. Every method sends one packet a tick each way, so the 28 bytes of
headers cost 1,680 B/s each way whatever the method: 28% of naive's keys on
the wire, 30% of rollback's.

**What a packet is made of** (from the layouts in `protocol/messages.cpp`):

- A key message to the server: 10 bytes of fields, then 8 ticks of 7 bytes
  (3 of keys, 4 of view tick, the server tick of the opponent the player
  saw, for the rewind rules), then a claim per shot: 66 bytes plus the
  claims, 71.0 on average. The 8 repeated ticks are 56 of the 71 bytes,
  and of those the view ticks (32) weigh more than the keys (24).
- A state: 15 bytes of fields, then the state, whose size grows with the
  bullets in flight. With random bots, naive and prediction send the same
  states (86.1 bytes: same keys, same server game); with aiming bots, 120
  and 112, since the bots fire and play differently under each method.
- A peer message: 24 bytes of fields (kind, tick, count, advantage, hash
  and its tick, ack, resend count), then 8 ticks of 3 bytes: 48 bytes.
  Then the keys the other peer has not acknowledged yet and that fall
  outside the 8: sent again on every packet (4 bytes plus 3 a tick).

So the two expectations hold: the states weigh more than the keys (103
against 71 bytes for naive), and the 8 repeated ticks are most of a key
message. Real UDP agrees: task 17.1's match over sockets at the same
conditions sent 64.5 bytes a packet, against 64.3 here.

**Rollback costs more with the round trip, not with losses.** Its mean
packet at 0% loss: 48.0 bytes at 30 ms, 54.0 at 100, 64.0 at 150, 73.0 at
200. An acknowledgement takes a round trip to come back, so at 150 ms about
4 ticks beyond the 8 newest are always unacknowledged, and sent again on
every packet with no loss at all; at 200 ms about 7. That is a third more
payload at 150 ms and half more at 200 than the 8 ticks alone. The resend
was added for long bursts (more than 8 losses in a row); task 17.3 will
weigh it against what it buys.

**Losses change almost nothing.** From 0 to 10% loss, no mean on the wire
moves by more than 0.56%: a lost packet was sent and is counted, and each
machine sends one packet a tick whatever arrives. Only rollback's resends
grow a little (64.0 to 64.7 bytes at 150 ms).

**Checked:** `measure.py` remade every CSV: the 13 older ones (step 7 grid,
steps 9 to 16) have the same content as before, line endings aside, and
step17-bandwidth.csv came out byte for byte as a first run by hand; the
step 7 timing files were restored. The chart's note says 0 and 10% loss
move no point by more than 1%: 0.56% at most, computed from the CSV. Four
builds without a warning, ctest 4/4. `--bandwidth` with `--timing` or with
another sweep is refused (usage, exit 2).

## 2026-12-21: step 17, task 17.3: what the repeated keys cost and buy

Every key message repeats a player's last 8 ticks of keys
(`protocol::kInputHistory`), so that the next message makes up for a lost
one. A setting, `--history 1..8` (`Settings::input_history_ticks`, 8 by
default), changes how many of them are encoded; nothing else changes, and
with 8 every older CSV stays byte for byte. `latency_delay_tool --histories`
plays the four methods with histories of 1, 2, 4 and 8 at 150 ms (target
jitter, copies and reordering), losses of 0, 5 and 10% one by one, then 5%
in bursts of 2, 4 and 8 packets, seeds 1 to 8, both kinds of bots: 1,536
matches, 19 s, into `docs/data/step17-history.csv`.
`scripts/history_table.py` prints the tables.

**Naive and prediction**, keys missing per player and match (out of 3,600),
and bytes a second a player sends on the wire:

| network | history 1 | history 2 | history 4 | history 8 |
|---|---:|---:|---:|---:|
| 0% loss | 34.6 / 2,738 | 0.8 / 3,196 | 0.5 / 4,111 | 0.5 / 5,940 |
| 5% loss | 216.8 / 2,738 | 14.8 / 3,196 | 4.4 / 4,111 | 4.4 / 5,940 |
| 10% loss | 396.4 / 2,738 | 46.6 / 3,196 | 15.1 / 4,111 | 15.1 / 5,940 |
| 5%, bursts of 2 | 213.8 / 2,738 | 96.6 / 3,196 | 56.1 / 4,111 | 56.1 / 5,940 |
| 5%, bursts of 4 | 207.9 / 2,738 | 133.9 / 3,196 | 103.9 / 4,111 | 103.9 / 5,940 |
| 5%, bursts of 8 | 235.1 / 2,738 | 180.8 / 3,196 | 163.1 / 4,111 | 163.1 / 5,940 |

Losses start to show below 4 ticks. Above 4, nothing changes: with
histories 4 and 8 the 96 matches of each method are the same in every
column but the bytes, and 4 sends 31% less (4,111 bytes a second against
5,940). The reason is the server's buffer of 2 ticks: it plays a tick about
2 ticks after its key should arrive, and a key 4 or more ticks old in a
message is older than that: by the time it arrives, its tick was played
with the previous key. Checked with a longer buffer (prediction, 5% loss in bursts of
8, seeds 1 to 8, keys missing in the 8 matches): with `--buffer 2`, 2,893
(history 2), 2,609 (4), 2,609 (8); with `--buffer 6`, 2,874, 2,259, 1,596.
The useful history follows the buffer.

A missing key is played as the player's previous one. Under prediction it
costs corrections of the player's own screen: 18 a match with history 8 at
5% loss, 19 with 2, 37 with 1; the opponent's key delay moves less (95th
percentile 254 ms with 8, 263 with 1). In bursts of 8, even history 8 misses
163 keys a match: a burst lasts longer than the buffer, and no history helps
a key whose tick was already played. With 0% loss, history 1 still misses
34.6 keys: jitter and reordering bring some messages after their tick.

**Rollback and adaptive**: the history changes no match. For every network,
the 64 matches of each history (8 seeds, both bots, 4 histories) are the
same as with 8 in every column, and the bytes move by 0.2% at most. A peer
already sends again every key the other has not acknowledged (step 17.2):
at 150 ms about 12 ticks are unacknowledged at any time, more than 8, so a
message carries the same keys whatever the history. Only at short round
trips does it count, by a few bytes: at 30 ms and 5% loss, the mean packet
is 48.0 bytes with history 8, 41.7 with 4, 42.9 with 1 (the keys sent again
add a 4-byte field); at 100 ms, 54.5 with 8, 55.4 with 1 or 4 (from
`--bandwidth --history 1`, `4` and `8`, not kept).

So for this game, the 8 ticks are more than needed: client to server, 4
send the same game for 31% fewer bytes as long as the buffer is 2 ticks;
peer to peer, the resend makes the history redundant beyond the newest
tick. The defaults stay at 8: changing them would change every older CSV,
and the history should follow the buffer rather than be another constant.

**Tests** (`tests/traffic_test.cpp`): on a perfect network, the largest key
message is 10 + 7 h bytes to the server and 24 + 3 h to a peer (with 1 and
2, a peer sends again the 3 ticks not yet acknowledged, 37 bytes); at the
target conditions, naive with history 1 misses keys and with 8 none.

**Checked:** `measure.py` remade every CSV: the 14 older ones (step 7 grid,
steps 9 to 17.2) have the same content as before, line endings aside, and
step17-history.csv came out byte for byte as a first run by hand. Four
builds without a warning, ctest 4/4.

## 2026-12-21: step 18, task 18.1: a round trip that changes during a match

A network option, `--rtt-change <ms>@<s>` (or `<ms>,<ms>@<s>`, one value
per player as the other network options): a packet that leaves at second
`<s>` or later takes the new round trip. `net::Conditions` gets two fields,
`change_at` and `changed_latency`; `Impairment::send` picks the latency by
the time the packet leaves (after a stall, if any). Packets on their way
keep their arrival time, so when the round trip drops, later packets
overtake earlier ones, as on a real route change. It draws nothing: the
five draws of every packet stay where they are. Off by default. With
`latency_peer`, the seconds count from when each peer opens its socket, not
from the start of the match.

**Tests:**
- `tests/network_test.cpp`: 200 packets at the target conditions, the
  round trip going from 150 to 50 ms at 1 s. The same packets are lost,
  copied and held back (same stats); every packet sent before 1 s arrives
  at the same time, every one sent after arrives exactly 50 ms sooner,
  copies included; some packet sent after the change arrives before one
  sent before it. A new latency with no time changes nothing.
- `tests/options_test.cpp`: `50@20` and `30,200@5` are read; `50`, `50@0`,
  `@20`, `50@x`, `50@` and `50,@3` are refused.

**Checked:** four builds without a warning, ctest 4/4; `measure.py` with the
option off: every CSV in `docs/data` has the same content as before (the
step 7 timing files aside, restored).

**What it shows already** (one match each, seed 1, random bots, target
conditions, the change at 20 s of the 60):

| method | no change | 150 to 50 ms | 150 to 300 ms |
|---|---|---|---|
| naive | opponent 184 ms | 150 ms | 4,993 ms, 4,815 keys missing |
| prediction | opponent 226 ms | 226 ms | 5,008 ms, 4,815 keys missing |
| rollback (delay 2) | opponent 84 ms, 361 rollbacks | 52 ms, 149 rollbacks | 138 ms, 567 waits at the rollback limit |

The server cannot follow a change: the first key it receives sets, once,
which client tick it plays at each of its ticks (`Server::receive`, "sets
the pace for the whole match"), and prediction's client does the same for
the opponent it shows: the first state received sets which tick it shows,
then it moves one tick a tick (`PredictionClient::store`). When the round
trip drops, keys wait longer in the server's buffer and states in the
client's: prediction's opponent delay does not move (226 ms), and naive,
which shows the newest state, gains only on the way back (184 to 150 ms). When it
rises, every key arrives after its tick was played: all 4,800 keys of the
last 40 s (2 players, 60 a second) are missing, and each is played as the
previous one. Rollback has no such pace: it follows the round trip at once,
and with 300 ms its fixed delay of 2 makes it wait at the rollback limit
567 times, which task 18.2's adaptive delay is for.

Following the route there would take a server that re-paces its queue and
a client that moves the tick it shows, or a client that sends its keys
earlier or later (what some games call time dilation). Neither is in the
plan; whether step 18 adds it is left to the user.

## 2026-12-21: step 18, task 18.2: adaptive follows the round trip

A setting, `--adapt once|follow` (`methods::Adapt`, once by default, so the
step 16 data stays as it was). It only changes adaptive with slow bullets:
with instant shots the delay is already chosen again at every round start.

With `follow` (`RollbackPeer::follow_delay`), the peer looks again every
second of frames (keys taken). The first look, after one second, acts at
once, as `once` does. After it, the delay changes only when two looks in a
row want the same one, so that jitter does not make it flap. Raising
happens at once, as before (the repeated keys lose nothing); lowering goes
one tick at a time where the keys repeat (task 2 of the open questions). A
new wanted delay replaces a lowering under way; a look that wants the delay
of now stops it.

**Tests** (`tests/adaptive_test.cpp`), a perfect network whose round trip
goes from 50 to 200 ms at 20 s, and one from 200 to 50 ms, budget 2 (delay
0 at 50 ms, 4 at 200 ms), random bots:
- With `once`, the delay of the first second stays to the end.
- With `follow`, both peers end at the delay of the new round trip, the
  first change comes at most 3 s after the route change (up: straight to
  4), the last at most 10 s after (down: one tick at a time), no desync and
  both peers on the true state.
- No key lost (the `keys_played` test, now with a network): going up with
  a new key every tick, going down with keys held 4 ticks.

**Checked:** four builds without a warning, ctest 4/4; `measure.py` with
the defaults: every CSV in `docs/data` has the same content as before (the
step 7 timing files aside, restored). Over real UDP, `udp_proof.ps1
-Network "--method adaptive --adapt follow --rtt 50 --rtt-change 200@20"`:
same hashes in 6 matches out of 6 (3,600 ticks each, clock 1% fast in two
of them). Every peer ends at delay 1, the delay of 200 ms with the budget
of 5, after 3 to 5 changes: down from 2 to 0 one tick at a time in the first
seconds, up to 1 after the change, and in two runs a change back and forth.

**First numbers** (one match each, seed 1, random bots, target conditions
but the round trip, defaults: budget 5):

| route | adapt | own key delay | opponent's | waits at the limit |
|---|---|---|---|---|
| 200 to 50 ms at 20 s | once | 17.1 ms | 59.1 ms | 6 |
| | follow | 6.6 ms | 59.1 ms | 6 |
| 50 to 200 ms at 20 s | once | 1.4 ms | 86.1 ms | 202 |
| | follow | 11.3 ms | 84.8 ms | 24 |
| 150 to 300 ms at 20 s | once | 4.8 ms | 144.5 ms | 1,773 |
| | follow | 43.1 ms | 135.5 ms | 104 |

Following trades own key delay for freezes, in both directions: down, it
gives back the delay chosen for the old round trip (17 to 7 ms); up, it
takes the delay the new one needs, and the waits at the rollback limit
(each a frozen frame) fall by 8 to 17 times. Task 18.3 measures it on 8
seeds and both kinds of bots.

## 2026-12-21: step 18, task 18.3: does following the round trip pay?

`latency_delay_tool --routes` plays prediction, rollback (delay 2) and
adaptive (budget 5, smoothing 3) choosing its delay once or following, on
two route changes at 20 s: 50 to 200 ms and 200 to 50 ms round trip, 5%
loss, the target jitter, seeds 1 to 8, both kinds of bots (128 matches).
Each row is one match and 5 s of it, with what was measured in those 5 s:
the play function marks where every list and count stood at the start of
the window, so nothing in the game or the methods changed. A key's delays
count in the window where the screen showed it. `--route-trace` plays the
same with seed 1 and random bots, by second, for the chart.
`scripts/route_table.py` prints the tables; `measure.py` remakes
docs/data/step18-routes.csv and step18-trace.csv and draws
docs/media/step18-routes.png.

**Checked:** four builds without a warning, ctest 4/4; `measure.py`: every
older CSV has the same content as before, and both step 18 CSVs are the
same as the first run's.

**From 50 to 200 ms** (per player; frozen: frames a peer waits at the
rollback limit; both kinds of bots):

| method | period | own key delay | opponent's | opponent jumps/s | frozen frames/s | keys missing a match |
|---|---|---:|---:|---:|---:|---:|
| prediction | 5 to 20 s | 0 | 145 ms | 0 | 0 | 2.5 |
| | 20 to 25 s | 0 | 341 ms | 0.25 | 0 | 594 |
| | 25 s to the end | 0 | 7,369 ms | 0 | 0 | 4,200 |
| rollback | 5 to 20 s | 33 ms | 36 ms | 0.12 | 0 | 0 |
| | 25 s to the end | 33 ms | 110 ms | 2.31 | 0.01 | 0 |
| adaptive once | 25 s to the end | 0.7 ms | 110 ms | 5.44 | 2.46 | 0 |
| adaptive follow | 20 to 25 s | 8.9 ms | 111 ms | 5.40 | 1.14 | 0 |
| | 25 s to the end | 16.8 ms | 110 ms | 4.93 | 0.22 | 0 |

(Adaptive before the change, once and follow alike: delay 0, 34 ms, 1.89
jumps/s, nothing frozen.)

**From 200 to 50 ms:**

| method | period | own key delay | opponent's | opponent jumps/s | frozen frames/s |
|---|---|---:|---:|---:|---:|
| prediction | 5 to 20 s | 0 | 297 ms | 0 | 0 |
| | 25 s to the end | 0 | 297 ms | 0 | 0 |
| rollback | 5 to 20 s | 33 ms | 110 ms | 2.10 | 0.01 |
| | 25 s to the end | 33 ms | 37 ms | 0.21 | 0 |
| adaptive, both | 5 to 20 s | 16.8 ms | 110 ms | 4.46 | 0.19 |
| adaptive once | 25 s to the end | 16.7 ms | 34 ms | 0.35 | 0 |
| adaptive follow | 20 to 25 s | 7.2 ms | 35 ms | 1.96 | 0 |
| | 25 s to the end | 0 | 34 ms | 2.05 | 0 |

**Prediction cannot take a route change** (task 18.1's finding, now on 128
matches). Up, its server, paced by the first keys, receives every key after
the change too late: 594 of the 600 keys of the 5 s after it, then all
4,200 of the last 35 s (60 a second, 2 players), are missing in every
match. Each is played as the previous one, so from about 20 s on the server
plays the last key it got in time until the end: the players stop
answering. The 7 s of opponent's key delay are not keys that got through:
a change counts as seen once a screen shows, for some later tick, the key
the player held at that tick (`Session::measure_delays`), and now and then
the key the server keeps playing is the one held.
Down, nothing breaks, but the opponent stays 297 ms behind where 145 ms
would do, for the rest of the match.

**Rollback** follows the network by itself: its opponent's delay is the
new one way plus its 2 ticks within the 5 s after the change. Its fixed
delay costs 33 ms of own key delay everywhere.

**Following pays when the round trip rises.** With the delay chosen at
50 ms (0), the peer at 200 ms guesses more ticks than the rollback limit
allows and freezes 2.46 frames a second for the rest of the match (about 1
s frozen in 40). Following raises the delay to 1 about 2 to 3 s after the
change (the trace: 22 s) and freezes 0.22 frames a second, 11 times fewer,
for 17 ms of own key delay.

**When it drops, following is a choice.** It gives back the 17 ms of own
key delay, at the cost of 6 times more opponent jumps (2.05 a second
against 0.35): with delay 0 the peer guesses 2 ticks of the opponent's keys
instead of 1. That is the trade the guess budget of 5 makes on purpose
(step 16: each tick of delay refuses shots seen on target), not a cost of
following.

**After the change, following plays as if the match had started on the
new route.** From 25 s, `follow` from 50 to 200 ms gives 16.8 ms, 110 ms,
4.93 jumps/s and 0.22 frozen frames/s; adaptive on 200 ms from the start
(the other scenario's first 20 s) gives 16.8 ms, 110 ms, 4.46 and 0.19. From
200 to 50 ms: 0 ms, 34 ms, 2.05 jumps/s, against 0 ms, 34 ms and 1.89 on 50
ms from the start. Only the 5 s after the change differ, while the
measures (the median of the last 16 round trips) and the two looks agree.

The aiming bots alone give the same frozen frames and missing keys (they
depend on packets, not on keys); their jumps differ from the random bots' by
up to 57% (adaptive at 50 ms: 2.31 a second against 1.47), with every
comparison above going the same way: up, `follow` jumps less than `once`
(4.74 against 4.93, 5.11 against 5.95); down, 5 to 6 times more (2.20
against 0.40, 1.90 against 0.29).
`once` stays the default, so step 16's data stays as it was; `follow` is
what a real match on a changing route would want.

## 2026-12-21: step 19, task 19.1: a crowd beside the game

**Why.** Two circles cost about 1 µs a tick, so rollback never runs short of
time here (step 7: going back 16 ticks takes 0.8 µs, 0.005% of a frame). In a
real game each tick played again costs far more, and that is what limits
rollback. Step 19 gives the game a cost per tick that can be turned up.

**Tried first and dropped: the crowd inside `sim::State`.** The plan asked to
measure this before going on. A fixed array of bodies in the state, never
moved nor hashed, every match played as before (the step 7 grid's CSV did
not change by a byte), in Release:

| state | tests | step 7 grid | work per tick, rollback client |
|---|---|---|---|
| as it is (about 420 bytes) | 8.4 to 8.7 s | 22 s | 1.85 µs |
| + 64 bodies (1 KB) | 7.5 to 8.3 s | 18 to 20 s | 1.47 µs |
| + 256 bodies (4 KB) | 15.2 to 15.9 s | 37 to 40 s | 2.90 µs |

(3 runs of the tests, 2 of the grid; the work per tick is the mean at 150 ms
and 5% loss.) 64 bodies are lost in the noise, 256 make everything 75 to 80%
slower with an empty crowd: rollback copies the state at every tick, the
server and prediction keep 64 of them. And bodies moving in straight lines
cost a few nanoseconds each, so reaching a few milliseconds a tick would
take about a million of them. No array inside the state gets there without
slowing every match.

**What was built instead.** A heavier world for the benchmarks only
(`src/bench`, library `latency_crowd`; the game never links it): a
`bench::World` is a game state plus N bodies that move in straight lines,
bounce off the arena's edges, and bounce off each other: every pair is
checked at every tick, so the cost grows as N squared, as a game's physics
does without a grid. Two bodies that touch and move towards each other swap
their velocities; integers only. The game part is stepped by `sim::step`
with the same keys: it is the game. A `bench::Rollback` keeps the last 32
worlds as `RollbackPeer` keeps its states, every slot sized from the start
so that saving copies and never allocates, and goes back d ticks by
restoring one and playing (and saving) every tick again.

Nothing in `src/sim`, `src/methods` or the tools changed, so no CSV can.

**Checked:** five tests. The same keys give the same world for 600 ticks,
and another seed another crowd. A full match of each weapon with 200 bodies
keeps the game's hash at every tick, rounds included. 500 bodies stay in the
arena, with speeds that never reach 0 nor grow, and bounce off each other.
Going back 1 to 31 ticks every 7 ticks and playing again gives back, every
time, the world played straight. An empty crowd plays the game alone.
Four builds without a warning, ctest 4/4.

**First timing** (Release, random bots, a mean over 600 ticks, 120 from 2,048
bodies; not a CSV, task 19.2 measures it properly):

| bodies | tick (step and save) | going back 8 ticks |
|---|---|---|
| 0 | 0.2 µs | 0.8 µs |
| 64 | 5 µs | 36 µs |
| 256 | 62 µs | 0.54 ms |
| 512 | 0.21 ms | 1.7 ms |
| 1,024 | 0.85 ms | 7.4 ms |
| 2,048 | 3.5 ms | 26 ms |
| 3,072 | 7.9 ms | 69 ms |
| 4,096 | 15.6 ms | 119 ms |

Doubling the crowd multiplies the cost by 4, as it should. A rollback of 8
ticks costs about 8 ticks: copying a world is small next to playing it. From
about 2,000 bodies, going back 8 ticks no longer fits in a 16.7 ms frame.

## 2026-12-21: step 19, task 19.2: when a heavier game runs out of frame

**What was measured.** `latency_bench --crowd` times, for 0 to 4,096 bodies
beside the game, a tick (play it and save the world) and a rollback of each
depth from 1 to 16 (restore a world, then play and save every tick again),
with `bench::Rollback` (task 19.1). Each crowd plays 600 ticks of random
bots (240 from 1,280 bodies) and measures every depth once every 30 ticks
(20 times in a row up to 256 bodies, for the clock's resolution). At the end
the world must equal the world played straight, or the tool fails: it never
did. About 30 s; docs/data/step19-cost.csv, times that change at every run.

**What a frame costs is computed, not timed in a match.** A simulated match
does not depend on how long the computer takes: with the crowd, the same
match plays the same frames, and each frame's work is a tick plus, if it
went back d ticks, a rollback of depth d. The step 7 grid's rollback matches
(input delay 2, limit 8, both peers, 8 seeds, random and aiming bots) already
count, in step7-timing.csv, how many frames played 0, 1, 2... ticks again.
Those counts came out the same in six runs (checked on the file without its
times); only the times change. `scripts/crowd_table.py` crosses the two. A
frame that waits at the rollback limit is counted as a tick, which it is
not: a little more work than there is.

**The cost** (the committed run; three more runs were within 11% of it up to 3,072
bodies, and 4,096 bodies varies more: 5.6 to 6.8 ms a tick):

| bodies | tick | going back 8 | deepest rollback in 16.7 ms |
|---|---|---|---|
| 1,024 | 0.33 ms | 2.6 ms | 16 or more |
| 1,536 | 0.70 ms | 5.7 ms | 16 or more |
| 2,048 | 1.5 ms | 11 ms | 10 |
| 2,560 | 2.1 ms | 16 ms | 6 |
| 3,072 | 3.5 ms | 25 ms | 3 (4 in the other runs) |
| 4,096 | 6.8 ms | 66 ms | 1 |

**The frames** (5% loss, % of all frames above 16.7 ms):

| round trip | rolled back | deepest | 2,048 | 2,560 | 3,072 | 4,096 |
|---|---|---|---|---|---|---|
| 50 ms | 0.58% | 3 | 0 | 0 | 0 | 0.04 |
| 100 ms | 4.35% | 4 | 0 | 0 | 0.01 | 2.37 |
| 150 ms | 4.31% | 6 | 0 | 0 | 0.57 | 4.31 |
| 250 ms | 4.33% | 8 | 0 | 0.70 | 4.32 | 4.32 |

- **Only frames that go back can run over**, and in these matches that is
  about 4% of them from 100 ms: the random bots hold their keys 8 to 30
  ticks, so most guesses are right. A game whose players change keys more
  often would go back more often, and run over more often at the same cost.
- **What decides is the deepest rollback the round trip needs against the
  deepest that fits.** A round trip of 250 ms goes back up to 8 ticks (the
  limit): frames start to run over from about 2,500 bodies, a tick of about
  2 ms. At 150 ms (up to 6 ticks) from about 3,000 bodies, 3 to 3.5 ms. At 100 ms
  (up to 4) only at 4,096, 7 ms. At the crowd where the deepest that fits
  falls below the median depth, nearly every frame that goes back runs over
  (250 ms, 3,072 bodies: 4.32% of 4.33%).
- **Rule of thumb from these numbers:** a frame that goes back d ticks plays
  d + 1 ticks, so a tick must cost at most 16.7 ms / (d + 1): 1.9 ms for the
  8 ticks of 250 ms, 2.4 ms for the 6 of 150 ms. Copying the world is small
  next to playing it: going back 8 ticks costs 8 ticks, within the noise.
- **The machine matters as much as the game.** This PC's processor has fast
  and slow cores. Pinned to a slow core, a tick costs 3.7 ms at 2,048 bodies
  instead of 1.4 to 1.6 ms (the first timing of task 19.1, 3.5 ms, had run
  on a slow core). The crowd where frames run over moves down by about the
  square root of that factor, 1.5: what fits on one machine runs over on
  another.

**Checked:** four builds without a warning, ctest 4/4; `measure.py` (now
with `--crowd`): every older CSV has the same content as before.

The chart, docs/media/step19-crowd.png: the deepest rollback that fits
against the crowd, with the deepest each round trip needs, and the share of
frames that run over.

## 2026-12-21: step 19, task 19.3: over budget, wait or delay?

**The question.** With a crowd where a tick costs 2 to 7 ms (task 19.2),
frames that go back deep run over 16.7 ms. Two ways to go back less:

- a **lower rollback limit**: a peer that has played as many ticks with
  guessed keys as the limit waits for the opponent's keys instead: a frozen
  frame;
- **more input delay**: each key is played that many ticks after its press,
  so it often reaches the other peer before it is needed, and the guesses
  cover fewer ticks; the cost is the player's own key delay.

**The matches.** `latency_delay_tool --budget`: rollback at 100, 150 and
250 ms round trip, 5% loss (the grid's network), seeds 1 to 8, random and
aiming bots, with the grid's delay and limit (2 and 8), limits 6 to 2, or
delays 3 to 6: 480 matches in 5 s, docs/data/step19-budget.csv. Its rows
add the frames both peers played and how many went back 1 to 8 ticks, read
from the session with a clock that never moves, so the file is the same
bytes at every run. Check: its 48 matches with delay 2 and limit 8 are the
grid's, every column the same as step7-grid.csv and every count of frames
the same as step7-timing.csv. `scripts/budget_table.py` crosses the counts
with the cost of step19-cost.csv, as task 19.2 did.

**A frozen frame makes the match longer.** A peer that waits shows a frame
and plays no tick: at 250 ms with limit 2, each peer shows 8,367 frames for
the 3,720 ticks of a match (the 60 s and 2 s after the end): seed 1 lasts
139 s instead of 62.
So frozen frames are a share of all frames, and jumps are per second of
that longer match.

At 250 ms, 5% loss (both bots):

| delay | limit | own key delay | opponent's key delay | frozen | match lasts | over 16.7 ms, 3,072 bodies | 4,096 bodies |
|---|---|---|---|---|---|---|---|
| 2 | 8 | 34 ms | 135 ms | 1.2% | 63 s | 4.32% | 4.32% |
| 2 | 4 | 59 ms | 143 ms | 35% | 95 s | 2.21% | 4.12% |
| 2 | 3 | 72 ms | 148 ms | 45% | 113 s | 0 | 3.98% |
| 4 | 8 | 67 ms | 134 ms | 0 | 62 s | 4.17% | 4.49% |
| 5 | 8 | 83 ms | 134 ms | 0 | 62 s | 0.59% | 4.52% |
| 6 | 8 | 100 ms | 134 ms | 0 | 62 s | 0.04% | 4.34% |

At 150 ms: limit 3 brings the frames over budget with 3,072 bodies from
0.57% to 0, with 21% of frames frozen (the match lasts 79 s); delay 4 does
it with nothing frozen, for 67 ms of own key delay instead of 33. With 4,096
bodies, delay 6 (100 ms) is needed at 150 ms; at 250 ms no setting played
here is enough.

**More input delay wins.**

- **A lower limit trades late frames for frozen ones**, which are worse: a
  frame 5 ms late is a stutter, a frozen frame is a game that stops. To
  bring 250 ms under budget with 3,072 bodies, limit 3 freezes 45% of
  frames and the match runs at about half speed. Freezing also delays the
  player's own keys (72 ms instead of 34), since the frozen peer plays
  nothing.
- **More delay costs only the player's own key delay**, 16.7 ms a tick, and
  nothing else: the opponent's keys reach the screen as late as before (134
  ms at every delay at 250 ms; at 100 ms they come later only once the
  delay passes the one-way trip), nothing freezes, and the opponent jumps
  less often. It is step 16's trade (input delay against guessing) with the
  computer's cost in it: each tick of delay takes a tick off the deepest
  rollback.
- **The rule:** the deepest rollback that fits in a frame,
  16.7 ms / tick cost - 1, becomes a guess budget. With 3,072 bodies a
  tick costs 3.5 ms and 3 ticks fit: at 150 ms that takes delay 4 (from
  2), at 250 ms delay 6, for 0.04% of frames over. This is what adaptive already does with the round trip
  (step 16, guess budget 5); it could take the smaller of its budget and
  the one the computer allows. Not built: the cost of a tick would have to
  be measured as the match runs, and a slower peer would choose for both.

The aiming bots alone go the same way: same frozen frames (they depend on
the network), and the same settings bring each round trip under budget.
They go back less often, so fewer of their frames run over, up to a
quarter fewer (250 ms, 3,072 bodies, delay 2 and limit 8: 3.77% against
4.87% for the random bots).

**Checked:** four builds without a warning, ctest 4/4; `measure.py`: every
older CSV has the same content, and step19-budget.csv the same as the first
run.

## 2026-12-21: step 20, task 20.1: the server follows the round trip

Step 18 showed prediction stopping when the round trip grows during a
match, because of our server: the first keys set, once, which client tick
it plays at each of its ticks. A setting `--pace once|follow` (`Pace` in
`methods/settings.hpp`, once by default, today's server) lets it follow.
With `follow`, for each player (`Server::take`, `Server::look_at_pace`):

- **Later, at once.** When a key has not arrived and no later key has
  either, the whole stream is late: the queue waits a tick (the previous
  keys are played again, and the key at the next tick) instead of replacing
  it. The plan said "one key replaced instead of all of them"; waiting
  replaces none. A key missing while later ones have arrived was lost, and
  is replaced as before. At most 8 waits in a row (`kMaxHoldRun`), so that a
  stall does not leave the queue far behind.
- **Sooner, slowly.** Every 30 ticks (`kPaceCheckTicks`) the server looks at
  the fewest ticks before its turn any newest key arrived. If it was more
  than the buffer (2) twice in a row, the queue skips one key: the first
  that repeats the one before, with no claim, and whose next key is there,
  so no press, release or claimed hit is lost and no key goes missing.

The client needs nothing: it already plays again the keys the server has
not played, and every state says which it played
(`PredictionClient::reconcile`). When the server waits, the client predicts
one tick further.

**Tests** (`tests/pace_test.cpp`, 7 tests, and the option in
`tests/options_test.cpp`):
- the server alone, keys fed by hand: keys that arrive 5 ticks later from
  key 100 on: `once` misses all 201 after it, `follow` waits 3 times (5
  minus the buffer's 2) and plays every key; keys that arrive 6 ticks
  sooner: 6 skips, each a repeated key, at least a look apart, back to 2
  ticks after sending (`once` stays at 8); a key with a claim is never
  skipped; a key lost while the next one came is replaced, not waited for;
  a 30-tick stall waits 8 ticks, then replaces;
- sessions, prediction on a perfect network: from 50 to 200 ms at 20 s,
  `once` misses more than 2,000 keys per player, `follow` none, with 2 or 3
  waits, and both screens end on the server's state, the same twice; from
  200 to 50 ms, 4 or 5 skips, no key missing.

**On step 18's route changes** (`latency_delay_tool --routes --pace
follow`, prediction rows, 16 matches; step18-routes.csv unchanged, `once`
being the default):

| route | period | opponent's delay, once | follow | keys missing a 5 s, once | follow |
|---|---|---:|---:|---:|---:|
| 50 to 200 ms | before 20 s | 145 ms | 150 ms | 0.9 | 0 |
| | 25 s to the end | up to 5,293 ms, or none seen | 251 to 260 ms | 600 | 0 |
| 200 to 50 ms | before 20 s | 297 ms | 302 ms | 0.6 | 0 |
| | 25 s to the end | 297 ms | 238 ms | 0 | 0 |

Prediction plays again after the route grows: no key is missing. Two
things are left for task 20.2, the client: from 50 to 200 ms the opponent
jumps 6 to 8 times in 5 s (none before), since the client still shows the
opponent at the tick it chose at the start, which states now reach too
late; and from 200 to 50 ms, the server gives back about 4 ticks (297 to
238 ms), while the states then wait in the client's own buffer (a match
started at 50 ms shows the opponent at 145 ms).

**What it costs when nothing changes** (one match per seed, 1 to 8, random
bots, waits and skips for both players together, 16 player-matches):

| loss | waits | skips |
|---|---:|---:|
| 0% | 2 | 0 |
| 5% | 14 to 15 | 1 to 5 |
| 10% | 34 to 50 | 14 to 38 |

(at 50, 150 and 200 ms alike.) Each wait plays a player's keys a tick
later from then on, until a skip; the opponent's delay grows 3 to 7 ms on
average, and no key is replaced where `once` replaced 0.2 to 1.2 every 5 s.

**The look, every 15, 30 or 60 ticks.** From 200 to 50 ms, the opponent's
delay from 25 s on: 226, 238 and 240 ms; a shorter look also sees fewer
keys, so its smallest lead is larger and it skips further. At 10% loss, 15
ticks waits and skips back and forth: 86 waits and 79 skips against 34 and
14. Each wait is a tick the server plays the previous keys again, which the
client then corrects: 30 ticks kept.

**Checked:** four builds without a warning, ctest 4/4 (221 tests);
`measure.py`: every CSV in docs/data has the same content as before (the
timing files aside, restored).

## 2026-12-21: step 20, task 20.2: the opponent on screen follows too

Task 20.1 left the client: prediction chose once, at the first state, the
tick it shows the opponent at. With `--pace follow` that tick now moves
(`PredictionClient::follow_states`), one tick at a time, as the server's
queue does:

- **Later, at once.** When the state to show has not arrived and no later
  one has either, the same tick is shown once more and every later one a
  tick later. At most 8 times in a row without a newer state
  (`kMaxHoldRun`), so that a stall does not leave the opponent far behind.
- **Sooner, slowly.** Every 30 ticks (`kPaceCheckTicks`) the client looks at
  how far ahead of the tick shown each newest state arrived. If the least
  was more than `interpolation_ticks` twice in a row, one tick is stepped
  over: the first whose state is here and in which the opponent did not
  fire, so that no shot goes unseen.

Both are counted in `ClientMetrics` (`pace_holds`, `pace_steps`); no message
changes, and with `once` nothing does.

**Tests** (7 more in `tests/pace_test.cpp`):
- the client alone, states fed by hand: states 5 ticks later: 2 waits (5
  minus interpolation's 3), then always on time, where `once` misses every
  one; 6 ticks sooner: 6 steps, at least a look apart, back to 3 ticks
  behind (`once` stays at 9); a tick with a shot is never stepped over; a
  lost state is filled in, not waited for; a 30-tick stall moves the
  opponent back 8 ticks; states that all come 20 ticks later are caught up
  with;
- sessions, prediction on a perfect network: from 200 to 50 ms, 4 or 5
  steps, and the opponent's delay ends within a tick of a match played at 50
  ms throughout (`once` stays at least 8 ticks above); from 50 to 200 ms, 1 or 2
  waits, no frame without its state, no jump, within a tick of a match at
  200 ms; at a fixed 50 ms, no wait and no step.

**On step 18's route changes** (`latency_delay_tool --routes --pace
follow`, prediction rows, 16 matches, 5% loss):

| route | period | opponent's delay, once | server follows (20.1) | both follow | jumps a 5 s, 20.1 | both |
|---|---|---:|---:|---:|---:|---:|
| 50 to 200 ms | 15 to 20 s | 144 ms | 153 ms | 154 ms | 0 | 0 |
| | 20 to 25 s | 341 ms | 241 ms | 266 ms | 6.1 | 0 |
| | 25 s to the end | seconds, or none seen | 251 to 260 ms | 281 to 303 ms | 6.6 to 8.4 | 0 |
| 200 to 50 ms | 15 to 20 s | 296 ms | 304 ms | 306 ms | 0 | 0 |
| | 20 to 25 s | 296 ms | 280 ms | 250 ms | 0 | 0 |
| | 25 to 30 s | 297 ms | 242 ms | 171 ms | 0 | 0 |
| | 30 s to the end | 297 ms | 238 to 240 ms | 165 to 167 ms | 0 | 0 |

The jumps are gone; the 20 to 45 ms they cost are the interpolation that
was missing (a match at a fixed 200 ms shows the opponent at 297 ms with
`once`, 308 with `follow`). From 200 to 50 ms, most of the way back takes 5
to 10 s, one step a second at most, and stops at 165 ms: 10 ms above a
match at a fixed 50 ms with `follow` (155), 20 above `once` (145). The
server and the client each give a tick back only when sure it is spare.

**What it costs when nothing changes** (server and client together, seeds 1
to 8, both kinds of bots, means of 16 matches):

| round trip | loss | opponent's delay, once | follow | keys missing a match, once | follow | frames without their state, once | follow |
|---|---|---:|---:|---:|---:|---:|---:|
| 50 ms | 0% | 143.7 ms | 145.7 ms | 1.0 | 0 | 0 | 0 |
| | 5% | 144.5 ms | 155.0 ms | 8.9 | 0 | 0.6 | 0 |
| | 10% | 145.5 ms | 165.5 ms | 30.1 | 0 | 3.2 | 0 |
| 150 ms | 0% | 243.8 ms | 245.7 ms | 1.0 | 0 | 0 | 0 |
| | 5% | 244.7 ms | 255.1 ms | 8.9 | 0 | 0.6 | 0 |
| | 10% | 245.8 ms | 265.4 ms | 30.1 | 0 | 3.2 | 0 |
| 200 ms | 0% | 295.8 ms | 296.9 ms | 0.2 | 0 | 0 | 0 |
| | 5% | 296.8 ms | 307.6 ms | 8.2 | 0 | 0.5 | 0 |
| | 10% | 297.9 ms | 315.5 ms | 33.0 | 0 | 3.6 | 0 |

At the target conditions, following costs 10 ms of the opponent's delay
over a whole match and buys back 9 keys: `once` stays the default.

**Found on the way, not fixed: the server gives up on a large change.** From
50 to 200, 300 and 400 ms, `follow` misses 0, 0 and 4 keys a match (no
loss, seed 1); from 50 to 500 ms, 4,778, as many as `once` (4,799). Once a
queue has waited its 8 ticks, it may wait again only after a key arrives in
time, which never happens if the keys are still late. The client had the
same trap in its first design and avoids it: any newer state lets it wait
again.

**Checked:** four builds without a warning, ctest 4/4 (228 tests); the 18
CSV files of docs/data that must not change, played again with
`measure.py`'s commands (and `latency_hit_tool --grid`), have the same
content. `measure.py` itself was not run: no chart or timing depends on this
task.

## 2026-12-21: step 20: the server's queue catches up with a large change

The limit found in task 20.2 is fixed. A queue that had waited its 8 ticks
could wait again only after a key played in time, which never comes when
every key is still late. It may now wait again as soon as a newer key
arrives (`Server::receive`), the rule prediction's client already had: the
limit is on waits while nothing comes, a stall, and not on how late the
stream is.

**Test** (`tests/pace_test.cpp`), keys that all come 27 ticks later: before
the fix, 8 waits and every one of the 301 late keys missing; after, 25 waits
and 17 missing, those due while nothing came, then none.

One match, `latency_delay_tool --method prediction --rtt 50 --rtt-change
<ms>@20 --pace follow`, seed 1, keys missing for both players:

| to | loss | before | after |
|---|---:|---:|---:|
| 200 ms | 0% | 0 | 0 |
| 400 ms | 0% | 4 | 1 |
| 500 ms | 0% | 4,778 | 7 |
| 800 ms | 0% | not measured | 25 |
| 500 ms | 5% | not measured | 8 |
| 800 ms | 5% | not measured | 26 |

Step 18's route changes (`--routes --pace follow`) give the same bytes as in
task 20.2: they never needed more than 8 waits.

**Checked:** four builds without a warning, ctest 4/4 (229 tests).

## 2026-12-21: step 20, task 20.3: what following costs and buys

`latency_delay_tool --paces` plays naive and prediction, `--pace once` and
`follow`, through step 18's two route changes and at a fixed 50, 150 and 200
ms: 5% loss, the target jitter, seeds 1 to 8, both kinds of bots, 320
matches by 5 s, into `docs/data/step20-routes.csv` (the same bytes twice).
`--pace-trace` plays prediction through the two changes by second, seed 1,
into `docs/data/step20-trace.csv`, for the chart
([step20-pace.png](media/step20-pace.png)).

Two departures from the plan: the columns are step 18's without the
rollback ones, always empty here, plus the waits, skips, steps and frames
without a state; and the trace file, which the chart by second needs.

**Through a route change** (`python scripts/pace_table.py`), once / follow:

| route | method | period | own key delay | opponent's key delay | opponent jumps/s | keys missing/s |
|---|---|---|---:|---:|---:|---:|
| 50 to 200 ms | naive | 5 to 20 s | 99 / 105 ms | 99 / 105 ms | 0.72 / 0.70 | 0.08 / 0 |
| | | 20 to 25 s | 458 / 244 ms | 448 / 243 ms | 0.25 / 0.62 | 59.44 / 0 |
| | | 25 to 30 s | 3,770 / 251 ms | 3,775 / 251 ms | 0 / 0.72 | 60 / 0 |
| | | 30 s to the end | 8,185 / 258 ms | 8,189 / 258 ms | 0 / 0.75 | 60 / 0 |
| | prediction | 5 to 20 s | 0 / 0 ms | 145 / 151 ms | 0 / 0 | 0.08 / 0 |
| | | 20 to 25 s | 0 / 0 ms | 341 / 266 ms | 0.25 / 0 | 59.44 / 0 |
| | | 25 to 30 s | 0 / 0 ms | 3,775 / 281 ms | 0 / 0 | 60 / 0 |
| | | 30 s to the end | 0 / 0 ms | 8,191 / 298 ms | 0 / 0 | 60 / 0 |
| 200 to 50 ms | naive | 5 to 20 s | 249 / 255 ms | 249 / 255 ms | 0.70 / 0.71 | 0.05 / 0 |
| | | 20 to 25 s | 175 / 157 ms | 175 / 157 ms | 0.92 / 0.89 | 0 / 0 |
| | | 25 to 30 s | 173 / 119 ms | 174 / 119 ms | 0.61 / 0.59 | 0 / 0 |
| | | 30 s to the end | 174 / 116 ms | 174 / 116 ms | 0.76 / 0.77 | 0 / 0 |
| | prediction | 5 to 20 s | 0 / 0 ms | 297 / 304 ms | 0 / 0 | 0.05 / 0 |
| | | 20 to 25 s | 0 / 0 ms | 296 / 250 ms | 0 / 0 | 0 / 0 |
| | | 25 to 30 s | 0 / 0 ms | 297 / 171 ms | 0 / 0 | 0 / 0 |
| | | 30 s to the end | 0 / 0 ms | 297 / 165 ms | 0 / 0 | 0 / 0 |

The delays of `once` in seconds are not delays anyone could play with: every
key is a copy, and one that happens to equal a much older key counts as it.

**How long until they play again.** From 50 to 200 ms, no time at all: no
key goes missing, and in the match of the chart the delay is on its new
level (267 ms) from the second second on. From 200 to 50 ms nobody ever
stopped; what takes time is giving the delay back: 5 s for most of it, about
10 for all.

**At a fixed round trip**, a match, once / follow:

| method | round trip | own key delay | opponent's key delay | opponent jumps | keys missing | server waits, skips | opponent waits, steps |
|---|---:|---:|---:|---:|---:|---:|---:|
| naive | 50 ms | 99 / 108 ms | 99 / 108 ms | 89.9 / 88.9 | 8.9 / 0 | 1.8, 0.1 | none |
| | 150 ms | 199 / 208 ms | 199 / 208 ms | 89.8 / 89.3 | 8.9 / 0 | 1.8, 0.1 | none |
| | 200 ms | 249 / 258 ms | 249 / 258 ms | 86.6 / 87.2 | 8.2 / 0 | 1.9, 0.6 | none |
| prediction | 50 ms | 0 / 0 ms | 145 / 155 ms | 0 / 0 | 8.9 / 0 | 1.8, 0.1 | 0.4, 0.1 |
| | 150 ms | 0 / 0 ms | 245 / 255 ms | 0 / 0 | 8.9 / 0 | 1.8, 0.1 | 0.4, 0.1 |
| | 200 ms | 0 / 0 ms | 297 / 307 ms | 0 / 0 | 8.2 / 0 | 1.9, 0.6 | 0.5, 0 |

Following is not free: about 10 ms of delay, for about 2 waits a match that
are rarely given back, since one look with a late key is enough to keep
them. In exchange no key is ever replaced. With naive, those 10 ms are on
the player's own keys too. `once` stays the default, so that every earlier
measure keeps its meaning; a game on real routes would want `follow`.

**Against rollback and adaptive `follow`** (step 18, 5% loss, 25 s to the
end; prediction with `follow`, from 30 s):

| route | method | own key delay | opponent's key delay | opponent jumps/s | frozen frames/s |
|---|---|---:|---:|---:|---:|
| 50 to 200 ms | prediction follow | 0 ms | 298 ms | 0 | none |
| | rollback | 33 ms | 110 ms | 2.31 | 0.01 |
| | adaptive follow | 17 ms | 110 ms | 4.93 | 0.22 |
| 200 to 50 ms | prediction follow | 0 ms | 165 ms | 0 | none |
| | rollback | 33 ms | 37 ms | 0.21 | 0 |
| | adaptive follow | 0 ms | 34 ms | 2.05 | 0 |

All three now survive a route change, and what is left between them is the
trade of step 7: prediction shows a smooth opponent far in the past, the
peers a recent one who jumps. Step 18's result, prediction stopping from 50
to 200 ms, stands for a server that keeps the pace of the first keys: it was
our server's choice, not the method's.

**Limits.** Simulated network only: `latency_peer` has no server, so
nothing here was played over UDP. One change per match, at once and the same
for both players.

**Checked:** four builds without a warning; 229 tests on the four presets
(both Debug runs cut in 8 parts with doctest's `--first` and `--last`, whose
assertions add up to a full run's 1,102,257); the 20 CSV files that must not
change, played again, have the same content. `measure.py` was changed but not
run whole: its commands were played one by one and only the step 20 chart
was drawn.

## 2026-12-21: the README shows every part

The README showed 2 images, for steps 7 and 8, and named the later parts in
paragraphs. It now has one short section per part, each with its chart, its
diagram or its video, a table of the code's folders, and says in its first
lines what was found. Numbers are the ones already in [steps](steps.md) and in
this journal; nothing was measured again for it.

- **Previews.** GitHub does not play a linked `.mp4` in a page, so three videos
  have a GIF that links to them, 20 images a second (15 for the disputed
  shot):

```
ffmpeg -ss 4 -t 8 -i step8-methods.mp4 -vf "fps=20,scale=960:-1:flags=lanczos,split[a][b];[a]palettegen=max_colors=48:stats_mode=full[p];[b][p]paletteuse=dither=none:diff_mode=rectangle" step8-methods.gif
ffmpeg -i step12-disputed.mp4 -vf "fps=15,scale=640:..." step12-disputed.gif
ffmpeg -i step14-spike.mp4 -vf "fps=20,scale=960:..." step14-spike.gif
```

- **Two charts fixed** in `scripts/measure.py`: step 19's note covered the name
  of its axis, step 18's legend covered its curves. Same data.
- **Plans** moved from `docs/superpowers/` to `docs/plans/`.

**Checked:** a fresh clone configures, builds and passes its tests;
`measure.py` run whole, about 6 minutes: only the three files of times
change (restored); every link between the Markdown files leads somewhere.
