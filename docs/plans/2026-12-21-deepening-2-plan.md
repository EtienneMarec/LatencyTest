# Second deepening: implementation plan

Asked by the user on 2026-12-21, after step 8's open questions were closed,
in this order: finish the smoothing proof, then the bandwidth of each method
(step 17), then a round trip that changes during a match and an adaptive
that follows it (step 18), then a heavier game state (step 19).

Rules for every part, as before: one task at a time, each ending with its
proof and the user's approval; one commit per task (more where said),
message in English, imperative, no AI attribution; numbers come from runs;
every file in `docs/data` stays byte for byte unless a task says otherwise
and the user agrees; the step 7 timing files are restored after
`measure.py`; all four builds without a warning and `ctest` on all four
presets before each commit that touches code; nothing pushed without the
user's approval. A new command goes to `docs/usage.md` (and `CLAUDE.md`), a
new step to `docs/steps.md`; the README only gets a line when the result
belongs in its summary. Out of scope stays out (more than 2 players, NAT
traversal, graphics polish...).

## Part A: the rest of the smoothing proof (no step number)

The open point (journal "why smoothing adds jumps with random bots and
removes them in duels"): a smoothed correction where the opponent moves
away gives 2.43 jumps with random bots but 0.55 in duels; the guess is that
in duels the next correction comes before the glide ends (96% within 3
frames) and cuts it short.

### Task A1: a replay of the glide that gives back the counts

The temporary log of that entry again (not committed): at every frame,
each peer's game position of the opponent, the shown one, whether the frame
was corrected and the rounds played. A Python script (scratch, not
committed) replays `RollbackPeer::glide` on the game positions of the
smoothing-0 matches and counts jumps as `Session::measure_screen` does.

Proof: for random bots, whose games do not depend on the screens, the
replay gives the jump counts of the smoothing-3 matches to the unit (seeds 1
to 8, delays 0 and 3). For duels the bots look at their screens, so the
games differ with smoothing: there the replay is run on the smoothing-3
games themselves and must give their counts to the unit.

### Task A2: the counterfactual

In the replay, two variants of the rule, on the same games:

- **No restart:** a glide always runs its 3 frames; a correction during it
  only moves the target, as if it had come after.
- **Corrections spread out:** only the first correction of each run of
  corrections closer than 3 frames starts a glide.

Proof, either way: if with "no restart" the duels' jumps per correction
where the opponent moves away come near the random bots' 2.43, the guess is
right and the journal says so with the numbers; if not, the journal says the
guess is wrong and what the variants showed. The README's "Smoothing in
duels" item is then removed or reworded. No change to the game, the methods
or the data.

## Step 17: the bandwidth of each method

Nothing measures how many bytes each method sends. Every packet goes through
`Session::send`, so it can be counted there.

### Task 17.1: counting the bytes

- `Session` counts, per player and direction (to the server or the other
  peer, and back), the packets and bytes sent, by kind (`i` keys, `s`
  states, `p` peer keys), without the 4 bytes the trace adds. Two figures:
  the payload, and on the wire with 28 bytes of IPv4 and UDP headers per
  packet (copies by the network are not counted: they are not sent).
- A test checks the count on a short match against the sizes of
  `protocol::encode` for the same messages, and that turning the count on or
  off changes no hash.
- `latency_peer` prints the bytes its socket really sent; one match over UDP
  compares that with the count of the same match (same seed and options, on
  the simulated network).

### Task 17.2: the sweep

`latency_delay_tool --bandwidth` plays naive, prediction, rollback (delay 2)
and adaptive (defaults) at 30, 100, 150 and 200 ms, 0, 5 and 10% loss, seeds
1 to 8, both kinds of bots, into `docs/data/step17-bandwidth.csv`: bytes a
second up and down per player, payload and on the wire, packets a second,
mean and largest packet. `scripts/bandwidth_table.py` prints the table at
the target conditions and by loss; `measure.py` remakes the CSV (must not
change once made) and a chart.

Proof: every older CSV byte for byte; the table; the journal reads the
numbers (expected: the server's states weigh more than the keys, and the 8
repeated ticks of keys dominate the key messages).

### Task 17.3: what the repeated keys cost and buy

Every key message repeats the last 8 ticks of keys (`kInputHistory`), so
that a lost packet is made up for by the next. A setting `--history 1..8`
(8 by default, the arrays keep their size: only what is encoded changes):
with 8, every CSV stays byte for byte. The sweep at 150 ms, 0/5/10% loss and
in bursts (step 14), history 1, 2, 4 and 8: bytes against missing keys, the
opponent's key delay (p95 and longest) and, for rollback, the rollbacks and
the freezes. Proof: the table, and the history below which losses start to
show. Then `docs/steps.md` row 17, `docs/usage.md`, journal, README line if
the answer is short.

## Step 18: a round trip that changes during a match

Today the round trip is fixed for a whole match; adaptive with slow bullets
chooses its delay once, after one second. Since the delay can now go down
without losing keys, and up without losing any, it could follow the round
trip all match long.

### Task 18.1: the network

A network option `--rtt-change <ms>@<s>`: at that time from the start, the
round trip becomes the new value (both directions, or per player as the
other network options). Packets already on their way keep their arrival
time; when the round trip drops, later packets overtake earlier ones, as on
a real route change. It draws no random number, so the five draws of every
packet stay where they are. Off by default.

Proof: a test that a packet's fate (lost, copied, held back, jitter) is the
same with and without the change, only its arrival moves; every CSV byte for
byte with the option off.

### Task 18.2: adaptive follows the round trip

A setting `--adapt once|follow` (once by default, today's behaviour, so the
step 16 data stays byte for byte). With `follow` and slow bullets, adaptive
looks again every second: raises at once when the wanted delay is higher,
lowers one tick at a time where the keys repeat (task 2 of the open
questions), and changes only if the wanted delay stays the same for two
checks in a row, so that jitter does not make it flap. With instant shots
it already chooses again at every round start: nothing changes there.

Proof: tests on a perfect network whose round trip goes from 50 to 200 ms
and back: the delay follows within a few seconds, no key is lost (the
`keys_played` test of `tests/adaptive_test.cpp`), both peers keep the same
hashes; `udp_proof.ps1 -Network "--method adaptive --adapt follow
--rtt-change ..."`: same hashes in 6 matches out of 6.

### Task 18.3: the sweep

Two scenarios, 50 to 200 ms at 20 s and 200 to 50 ms at 20 s, at 5% loss,
seeds 1 to 8, both kinds of bots: prediction, rollback delay 2, adaptive
`once` and `follow`. By 5-second window: the opponent's key delay, the own
key delay, jumps, freezes at the rollback limit. `docs/data/step18-*.csv`,
`scripts/route_table.py`, a chart of one match over time (delay chosen,
round trip, freezes). Proof: the table and the chart; the journal says
whether following beats a delay chosen once, and what it costs. Then the
docs, as for step 17.

## Step 19: a heavier game state

Two circles cost about 1 µs a tick, so rollback never runs short of time
here; in a real game each tick replayed costs far more, which is what limits
rollback.

### Task 19.1: a crowd beside the game, for the benchmarks

Measured first, as this plan asked: a body array inside `sim::State`, never
moved, costs nothing measurable at 64 bodies (1 KB), but at 256 bodies (4 KB)
the tests take 15.5 s instead of 8.5 s and the step 7 grid 38 s instead of
22 s: rollback copies the state every tick. Bodies in straight lines cost a
few nanoseconds each, so a tick of a few milliseconds would need about a
million of them. The user chose a separate heavy state used only by the
benchmarks; the game, its state and every CSV stay as they are.

`src/bench` (library `latency_crowd`, linked to `latency_sim` only): a
`World` is a game state plus N bodies that move in straight lines, bounce off
the arena's edges and off each other (every pair is checked each tick, so the
cost grows as N squared, like a real game's physics), integers only. The game
part is stepped by `sim::step` with the same keys, so it is exactly the game.
`hash_world` hashes field by field. A `bench::Rollback` keeps the last 32
worlds as `RollbackPeer` keeps its states, and can go back d ticks and play
them again, so that a rollback costs what it would in a game whose state
carries the crowd.

Proof: tests that the same keys give the same world, that going back and
playing again gives back the world played straight, that the game part has
the hashes of a game without a crowd, and that bodies stay in the arena and
collide; nothing in `src/sim`, `src/methods` or the CSVs changes; a first
timing of a tick against N; all four builds.

### Task 19.2: the cost and the budget

`latency_bench --crowd` measures, for N from 0 to where a tick costs several
milliseconds, a tick (step and save) and a rollback of each depth 1 to 16.
The simulated match does not depend on how long the computer takes, so a
match with a crowd plays exactly as the same match without it: each frame's
work is its ticks, played and played again, times the cost at N. The step 7
grid's matches give how many frames play 0, 1, 2... ticks again (counts, not
times, so the same at every run: to be checked, or written to their own CSV).
Proof: `docs/data/step19-*.csv`, the share of frames above 16.7 ms at each
round trip and N, and a chart of the deepest rollback that fits in a frame
against N, set against the depths the grid needs at each round trip.

### Task 19.3: what to do over budget

At the crowd where frames start to run over: compare a lower rollback limit
(the game waits instead) with more input delay (fewer ticks to play again),
by frames over budget (from each setting's replay counts, as in 19.2),
freezes and the opponent's key delay. Proof: the table; the journal and the
README's "A tiny game" limit updated with the measured budget. Then the docs.

## Done

- Part A (3bda314, 321d9af): the replay gives back every shown position and
  jump count; the counterfactual answers the question (corrections arriving
  during a glide account for most of what smoothing removes in duels). The
  per-correction rates of the first entry were the wrong measure. Found on
  the way: one opponent jump per screen counted at the first frame in peek
  and crossing (left as it is).
- Task 17.2: `latency_delay_tool --bandwidth`, docs/data/step17-bandwidth.csv,
  scripts/bandwidth_table.py, docs/media/step17-bandwidth.png. Both
  expectations hold (states 103 bytes against keys 71; the 8 ticks are 56
  of the 71). Found: rollback sends again on every packet the keys not yet
  acknowledged, which grow with the round trip (48 bytes at 30 ms, 73 at
  200), not with losses.
- Task 17.3: `--history 1..8`, `latency_delay_tool --histories`,
  docs/data/step17-history.csv, scripts/history_table.py. Client to server,
  losses show below 4 ticks; 4 and 8 play the same matches (the server's
  2-tick buffer), 4 for 31% fewer bytes. Peer to peer, the history changes
  no match (the resend covers it). Defaults unchanged. Step 17 done.
- Task 18.1: `--rtt-change <ms>@<s>` (`net::Conditions::change_at`,
  `changed_latency`). Found: the server and prediction's client each set
  their pace once, from the first message, so they cannot follow a change:
  from 150 to 300 ms every key after the change misses its tick; rollback
  follows at once.
- Task 18.2: `--adapt once|follow` (`RollbackPeer::follow_delay`). Tests on a
  perfect network, 50 to 200 ms and 200 to 50 ms: follows within 3 s up, 10 s
  down, no key lost, same hashes; UDP 6 out of 6. First numbers: following
  trades own key delay for freezes (150 to 300 ms: waits at the limit 1,773
  to 104, own key delay 4.8 to 43 ms).
- Task 18.3: `latency_delay_tool --routes` and `--route-trace`,
  docs/data/step18-routes.csv and step18-trace.csv, scripts/route_table.py,
  docs/media/step18-routes.png. Step 18 done. Following beats a delay chosen
  once when the round trip rises (frozen frames 2.46 to 0.22 a second, for
  17 ms of own key delay); when it drops it gives back 17 ms for 6 times
  more opponent jumps, the guess budget's trade. After 5 s it plays as if
  the match had started on the new route. Prediction cannot take a rise:
  every key after it is missing. `once` stays the default.
- Task 19.1: the crowd inside `sim::State` was measured and dropped (256
  empty bodies made the tests and the step 7 grid 75 to 80% slower); a
  separate `bench::World` (src/bench, library `latency_crowd`) carries the
  game and N bodies bouncing off each other, with `bench::Rollback`. Five
  tests; a tick costs 0.85 ms at 1,024 bodies and 3.5 ms at 2,048.
- Task 19.2: `latency_bench --crowd` (docs/data/step19-cost.csv, times),
  scripts/crowd_table.py, docs/media/step19-crowd.png. The grid's replay
  counts are the same at every run, so frames are computed from them, not
  timed with a crowd. Frames start to run over from about 2,500 bodies at
  250 ms (a tick of about 2 ms) and 3,000 at 150 ms; only frames that go
  back can, about 4% of them in these matches.
- Task 19.3: `latency_delay_tool --budget` (docs/data/step19-budget.csv,
  480 matches), scripts/budget_table.py. Step 19 done. More input delay wins:
  a lower limit trades late frames for frozen ones (250 ms, 3,072 bodies:
  limit 3 freezes 45% of frames, the match lasts 113 s), more delay costs
  only own key delay (delay 6: 0.04% of frames late, nothing frozen). A
  guess budget from the cost of a tick is noted, not built.
