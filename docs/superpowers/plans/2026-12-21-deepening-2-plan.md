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

### Task 19.1: a crowd in the game

A rule `crowd` (0 by default): that many extra bodies moving in straight
lines and bouncing off the arena's walls, integers only, in the state (fixed
array, the state stays trivially copyable), hashed field by field, the first
`crowd` of them only. They touch nothing: players, bullets and shots ignore
them, so a match plays the same whatever the crowd, and only its cost
changes. **First measure, before going on:** with crowd 0 every hash and
every CSV must stay byte for byte, and the larger state must not slow the
tests or the step 7 timings by more than a few percent. If it does, stop and
bring the numbers to the user before choosing another design (for example a
separate heavy state used only by the benchmarks).

Proof: tests that the crowd changes no match (same hits, same keys played)
and that both peers keep the same hash with a crowd; all four builds.

### Task 19.2: the cost and the budget

`latency_bench --crowd N` measures the cost of a tick and of a rollback of
each depth for N from 0 to a size where a tick costs a few milliseconds.
Then real matches with a crowd, at 30 to 200 ms: the work per frame of each
machine (a normal tick plus the ticks played again), and the share of frames
above 16.7 ms (60 frames a second). Proof: `docs/data/step19-*.csv`, a chart
of the deepest rollback that fits in a frame against the crowd, set against
the rollback depths the step 7 grid needs at each round trip.

### Task 19.3: what to do over budget

At the crowd where frames start to run over: compare a lower rollback limit
(the game waits instead) with more input delay (fewer ticks to play again),
by frames over budget, freezes and the opponent's key delay. Proof: the
table; the journal and the README's "A tiny game" limit updated with the
measured budget. Then the docs.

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
