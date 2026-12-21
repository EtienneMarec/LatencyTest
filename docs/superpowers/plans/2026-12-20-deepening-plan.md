# Deepening after hit registration: implementation plan

Four steps, in this order, chosen by the user on 2026-12-20:

- **Step 13**: the peeker's advantage in milliseconds.
- **Step 14**: a more realistic network: losses in bursts, and lag spikes.
- **Step 15**: a space-time diagram of one shot.
- **Step 16**: a better rollback: adaptive input delay, smoothed corrections.

Each step waits for the user's approval of the previous one. Each is detailed
here; details found while building go into "Refinements" at the top of the
step, and the journal says why.

Rules for every task, as in steps 9 to 12: test first where there is behavior
(write the test, see it fail, then the code); one commit per task, message in
English, imperative, no AI attribution; all four builds and `ctest` pass
before a step is called done; numbers in the write-up come from the CSVs, not
from older journal entries; nothing pushed without the user's approval.

**Data that must not change** unless a step says so: `step7-grid.csv`
(5a2618c4656203ec), `step9-hits.csv` (4908147cd8e5c94d), `step10-rewind.csv`
(fb209234e1fcad2d), `step11-rules.csv` (977b70effc152242), `step11-trades.csv`
(85d3fafcbd70948c), and the image of `latency_app --smoke`. Every new setting
defaults to today's behaviour, so that these stay identical.

## Step 13: the peeker's advantage in milliseconds

**Refinements** (see the journal, step 13):
- A sight event is `{round; tick}`; the role follows from the round, and the
  real game's sights are one list in `Session::true_sights()`.
- No rounding term: on a perfect network prediction's advantage is exactly
  `buffer + interpolation` ticks.
- `--peek` writes one row per pair (the peeker's round trip first) instead of
  one per player and role; it adds rollback at 30/200 without time sync,
  which explains rollback's ±33 ms, and each method on a perfect network.

**Question.** Riot counts the peeker's advantage as the time the peeker has to
react before the holder can see them (71 to 141 ms in VALORANT). Ubisoft says
it depends on the victim's connection. Step 9 only counted rounds won, and the
measure saturated: under prediction the holder wins no round in `peek`, even
at 0 ms. Here the advantage is measured directly, in ticks then ms.

**Definition.** In each round of `peek`, three ticks:

- `peeker_sight`: the first tick the peeker's own screen shows a clear line to
  the holder (`sim::clear_line`, the test the duelist reacts to);
- `holder_sight`: the first tick the holder's screen shows a clear line to the
  peeker;
- `true_sight`: the first tick the real game (server, or the rollback
  reference) has a clear line.

The advantage is `holder_sight - peeker_sight`. It splits in two: how far the
peeker's screen is ahead of the truth (`true_sight - peeker_sight`), and how
far the holder's is behind it (`holder_sight - true_sight`). A round can end
before the holder ever sees the peeker: counted apart as "holder never saw"
(the advantage is then at least the time until the hit), never averaged in.

**Prediction to check, written before measuring.** With prediction, the peeker
moves on their screen at once; the holder sees it after the peeker's way up,
the server buffer, the server's way down to the holder and the interpolation:
advantage ≈ peeker's one way + buffer + holder's one way + interpolation, plus
whole-tick rounding. At 0 ms with the defaults (buffer 2, interpolation 3):
about 5 ticks, 83 ms. If true, both pings count the same, and Ubisoft's "the
victim's connection" is half the story in this model. With rollback, both
screens play the same game ticks; the holder sees the peeker when the peeker's
keys arrive, so the advantage ≈ the peeker's one way minus the input delay,
never below 0.

### Task 1: sight events in the session

- `PlayerMetrics::SightEvent {round; role; own_tick; true_tick}` per player
  and round of `peek` (and `crossing`, same definition, recorded but not in the
  table). `Session` records the first clear line on each screen and in the real
  game, per round; a round with no sight on a screen has no event for it.
- Tests:
  - rollback, 0 ms, no loss, input delay 0 and 2: advantage 0 in every round
    (both screens show the same game ticks);
  - prediction, 0 ms, no loss: buffer 0 and interpolation 0 give an advantage
    of the rounding only (value found by the test, explained in the journal);
    each extra tick of buffer or interpolation adds exactly one tick;
  - perfect network, naive: the advantage is the measured screen delay
    difference (naive shows both players late);
  - the counts of "holder never saw" plus rounds with both events equal the
    rounds of `peek`.

Done on 2026-12-20.

### Task 2: the sweep

- `latency_hit_tool --peek`: in `peek`, 5% loss, seeds 1 to 8, both seat
  orders:
  - naive, prediction, rollback at 0/0, 30/30, 30/200, 200/30, 100/100,
    150/150 (the target conditions, 10 ms jitter) and 200/200;
  - prediction at 0/0, 30/30 and 150/150 with buffer 0 to 2 and interpolation
    0 to 3 (Riot's levers: what the server and the client add);
  - rollback at the same pairs with input delay 0 to 3.
- One row per player and role, with: rounds, rounds with both sights,
  "holder never saw", median and 90th percentile of the advantage and of its
  two halves, in ms; rounds won.
- `scripts/measure.py` writes `docs/data/step13-peek.csv` and draws
  `docs/media/step13-peek.png`: the advantage (median, with the 90th
  percentile) against the sum of the two pings, one line per method.
  `scripts/peek_table.py` prints the tables.

Done on 2026-12-20.

### Task 3: write-up

- Journal "step 13": the prediction against the measure; the swapped pairs
  (30 peeker / 200 holder against 200 / 30) for Ubisoft's claim; what buffer
  and interpolation each cost; whether rounds won follow the advantage (the
  bots react after 150 to 300 ms).
- `docs/research/hit-registration.md`: replace the Riot and Ubisoft verdicts
  ("cannot be tested", "cannot be told") with the measure.
- README: step 13 row. `CLAUDE.md`: the new command.

**Check.** The five CSVs above unchanged; `step13-peek.csv` identical in the
four builds.

## Step 14: losses in bursts, and lag spikes

**Refinements** (see the journal, step 14):
- Stalls have a generator of their own, apart from the burst one; the gap
  between stall starts is uniform between half and one and a half times
  `spike_every`, and the length is fixed (not drawn).
- The longest freeze counts ticks with no newer key of the opponent on
  screen, from the first key to the end of the match; "the opponent did not
  move" counted bots that stood still.
- The sweep found a rollback hang: more than 7 lost messages in a row lost
  inputs for good. Fixed before measuring: messages carry an `ack` and resend
  what lies between it and the newest 8 inputs (protocol version 6, so step
  16's bump is to 7). A regression test plays bursts of 8.
- One chart with two panels against the network, rather than one per measure.
- The video uses seed 1 with a stall about every 4 s: Blue's incoming link
  stalls at tick 172, and it is the same link (same seed) under prediction
  and rollback.
- `scripts/udp_proof.ps1 -Network "<options>"` passes network options to both
  peers.

**Question.** Every loss so far is independent (5% means each packet, alone,
has a 1 in 20 chance). Real losses come in bursts, and real connections stall
(Wi-Fi scans, a busy router): every packet late by hundreds of ms, then all at
once. The step 2 journal entry already listed bursts as a limit. How does each
method take a 100 to 500 ms stall?

**Design.** Two new `net::Conditions`, off by default:

- `burst_packets`: the mean length of a run of lost packets. 1 is today's
  independent loss. Above 1, a two-state model (good: none lost; bad: all
  lost), with the switching chances chosen so that the share lost is still
  `loss_percent`, and the mean stay in the bad state is `burst_packets`.
- `spike_every` and `spike_length` (time): stalls drawn on the time line,
  with a mean gap of `spike_every`; a packet sent during a stall is held until
  its end, then leaves with its usual latency. Packets keep their order.

**Same luck, same packets.** The five draws per packet stay as they are. The
new draws come from a second generator per direction, seeded from the first
one's seed by a fixed rule, and used only when the feature is on: one draw per
packet for the burst state, and two draws per stall (gap, length) on the time
line, so the stall times depend on the seed and the clock only, not on the
packets. So, with the features off, every packet has the same fate as today,
and the data of steps 7 to 11 does not move.

### Task 1: bursts

- Tests (`tests/network_test.cpp`):
  - with `burst_packets` 1, the fate of 100,000 packets is identical to
    today's, packet by packet;
  - with 5% and bursts of 4: over 1,000,000 packets the share lost is 5% within
    0.2 points, and the mean run of losses 4 within 0.2;
  - the luck of packet N does not depend on the latency (same check as the
    existing one, with bursts on).
- `--burst <packets>` in the options (one value, or one per player).

Done on 2026-12-21.

### Task 2: spikes

- Tests: packets sent during a stall arrive together at its end plus their
  latency, in sending order; outside stalls, nothing changes; the stall times
  are the same whatever packets are sent (send none, or one per tick: same
  stalls); with stalls off, fates identical to today's.
- `--spike-every <ms>` and `--spike-length <ms>`.
- `ImpairedTransport` gets both for free: the UDP proof can be run with
  stalls, as a check that a real peer survives one.

Done on 2026-12-21.

### Task 3: the sweep

- `latency_delay_tool --spikes` (random bots, as step 7) and
  `latency_hit_tool --spikes` (duels): naive, prediction (`present` and
  `rewind` 1,000 ms) and rollback at the target conditions, with: independent
  loss; bursts of 2, 4 and 8 at the same 5%; a stall every 5 s of 100, 300 and
  500 ms. Seeds 1 to 8.
- Measured, with what exists: key-to-screen delay (own and opponent), jumps
  (count and size), corrections, rollback replays and waits (limit and sync),
  desyncs (must stay 0), and in duels seen hits refused and hits behind cover.
  New: the longest freeze of each screen (ticks where the opponent did not
  move on screen while they moved in the real game).
- `docs/data/step14-network.csv`, `step14-duels.csv`, a chart per measure
  against the stall length.

Done on 2026-12-21.

### Task 4: one stall on video, and the write-up

- `latency_app --compare --left prediction --method rollback --frames ...`
  with one 500 ms stall in the window: the two screens side by side, slowed
  down. Into `docs/media/step14-spike.mp4`.
- Journal, README row, `CLAUDE.md` commands; the hypotheses written before the
  sweep, against the measures: prediction's own circle keeps moving, then
  jumps back if the server repeated old keys; its opponent freezes, then
  jumps; rollback hits its 8-tick limit and waits, then plays many ticks again.

**Check.** The five CSVs unchanged (features off); the UDP proof with a stall
every 5 s of 300 ms: the same hashes on both processes.

Done on 2026-12-21.

## Step 15: a space-time diagram of one shot

**Refinements** (see the journal, step 15):
- Packets are matched by a 4-byte number added while tracing, taken off
  before reading: matching by bytes failed when the same bytes were sent
  twice. `trace()` must be called before the first tick.
- The screens' "hit shown" is the tick their score changes; the cover band
  stops at the hit (a new round starts there).
- The rollback diagram shows that seed's first hit (ticks 250 to 272): there
  is no shot at 141 under rollback.
- The traces are kept in `docs/data/step15-*.csv` and remade by measure.py.

**Question.** The video of step 12 shows what each screen shows. It does not
show why: which packet carried the shot, when the server played it, which
state brought the hit back. A space-time diagram does: one vertical line per
machine (shooter, server, target), time going down, one arrow per packet. It
is the picture that explains the disputed hit, and a figure for the step 8
showcase.

### Task 1: the packet trace

- `Session::trace(from_tick, to_tick)`: from then on, the session records each
  message it sends and receives, with the tick, the machines, the kind (input
  or state, or peer message) and the ticks it carries (the input's client
  tick, the state's server tick). Lost packets are the ones sent and never
  received once the match is drained. `src/net` does not change: the session
  knows the messages, the network does not.
- Also recorded: key presses with fire, the tick the real game plays a shot
  and its verdict, the tick each screen shows the hit, and the ticks each
  screen shows the target behind cover.
- Tests: on a perfect network every message sent is received once, after
  exactly its latency in ticks; with loss, the packets never received equal
  the network's lost count; with copies, a message received twice is drawn
  twice; tracing changes no state hash (the match with and without tracing
  ends on the same hash).

Done on 2026-12-21.

### Task 2: the diagram

- `latency_hit_tool --trace <from>,<to> [options]` prints the trace as CSV.
- `scripts/timeline.py trace.csv out.png`: three columns (two with rollback),
  time down in ms; every packet a thin grey arrow, lost ones dashed and
  stopping halfway with a cross; the shot's input packet and the state that
  shows the hit in colour; a band along the target's line where their screen
  shows them behind cover; labels "press", "played", "hit shown" with their
  ticks.
- Three diagrams of the step 12 shot (crossing, 30/200, seed 1, ticks 135 to
  160): `present`, `rewind` 1,000 ms, and rollback on the same seed as a
  contrast (no server: two columns). Into `docs/media/step15-*.png`.

Done on 2026-12-21.

### Task 3: write-up

- Check: the ticks on each diagram match `--hits` and the step 12 video
  (press 141, played 149, Blue's screen 151, Red's screen 156).
- Journal, README (the `rewind` diagram next to the video), `CLAUDE.md`.

**Check.** The five CSVs unchanged; tracing off by default and costs nothing
when off.

Done on 2026-12-21.

## Step 16: a better rollback

**Refinements** (see the journal, step 16):
- At the user's request (2026-12-21), the improvements make a fourth method,
  `--method adaptive`, built on the rollback peer: rollback itself does not
  change, and its defaults stay. `--delay` is adaptive's first delay;
  `--guess-budget` and `--smooth` only act under adaptive.
- No protocol change: the round trip is timed from the `ack` that protocol 6
  already carries (the first message naming a tick as received). A key sent
  at tick T is acknowledged at T + 1 on a perfect network, so the one-way
  trip is (round trip - 1) / 2.
- Time sync counts each peer's delay from the first one: with different
  delays, the raw advantages would make the peer with more delay wait.
- A change is made where the present state, as the peer plays it, has the
  player frozen for every tick it touches: the new delay when raising,
  twice the old minus the new when lowering (the dropped keys would have gone
  there). At most one change per round.
- Smoothing snaps on any change of round, including a round taken back: a
  glide from the start drew the opponent up to 250 px off.
- The sweeps are `--adaptive` (not `--rollback`), into
  `docs/data/step16-network.csv` and `step16-duels.csv`; budget 6 was added
  (delay 0 at every ping measured), and 150/150 plus 30/200 both ways.
- The replays were not timed: adaptive's rollbacks are never deeper than
  rollback's at delay 0, which step 7 timed.

**Question.** Rollback is the fair method here: no hit behind cover, rounds
even. Its costs: own keys 2 ticks late, about 290 opponent jumps per match
with random bots, and 17 to 27% of what a screen shows on target refused in
duels, because a shot leaves 2 ticks after it is pressed. Two improvements
real rollback games use, each measured against what it costs.

### Task 1: adaptive input delay

- Today the delay is fixed (`--delay 2`) whatever the ping. Fighting games
  choose it from the ping: enough delay that the opponent's keys usually
  arrive in time, the rest covered by rollback. Here each peer chooses its
  own: `delay = clamp(one_way_ticks - budget, 0, 6)`, where `budget` is the
  number of ticks it accepts to guess (`--delay auto --guess-budget 2`).
- **Round trip measure.** Each `PeerMessage` carries the newest tick received
  from the other peer; the peer times the answer, as the server does since
  step 11 (median of the last 16). Protocol version 6.
- **When the delay changes.** Only during the freeze at a round start (and
  the first freeze of the match), where keys have no effect: raising it by n
  repeats the last keys for n game ticks; lowering it skips n key samples, so
  no game tick gets two different keys. With slow bullets (no freeze) it is
  chosen once, at the end of the first second, and the first second is played
  with the fixed delay. Each peer only ever changes the ticks of its own keys,
  so the two machines still play the same inputs.
- Tests: with `--delay auto` on a perfect network, the delay stays 0; at 200 ms
  round trip and a budget of 2, it reaches 4 by the second round; no game tick
  is played with two different keys (desync check over 96 matches, as step 5);
  a change never happens outside a freeze in duels.

### Task 2: smoothed corrections

- When a rollback moves the opponent's circle on screen by more than its
  speed, the screen shows it gliding to the corrected place over `--smooth`
  ticks (0 = off, today's) instead of jumping. Display only: the game state
  and its hashes do not change; `Screen::state` shows the smoothed place,
  since that is what the player sees, aims at and reacts to.
- Tests: with `--smooth 0`, every screen identical to today's; with 4, no
  opponent jump larger than twice the speed plus the glide; the confirmed
  hashes identical with and without smoothing.
- Measured cost: how far the shown opponent is from the game's opponent
  (median and maximum px), and in duels the seen hits refused (aiming at a
  gliding circle).

### Task 3: the sweep and the write-up

- `latency_delay_tool --rollback` and `latency_hit_tool --rollback`: rollback
  at 30/30, 30/200, 150/150 and 200/200, with fixed delay 0 to 3, `auto` with
  budget 0 to 3, and smoothing 0, 3 and 6; random bots and duels; seeds 1 to
  8. Into `docs/data/step16-rollback.csv`, with a chart: own key delay against
  opponent jumps, one point per setting, prediction's point for reference.
- The cost per tick of the longer replays (`latency_bench`), if the budget
  makes them longer.
- UDP proof again (protocol 6): the same hashes on both processes, with
  `--delay auto`.
- Journal, README row and the rollback line of the "Hit registration" table
  if the defaults change (only with the user's approval), `CLAUDE.md`.

**Check.** The five CSVs unchanged with the defaults (`--delay 2`,
`--smooth 0`).

Done on 2026-12-21 (tasks 1 to 3). Defaults chosen afterwards, the user
having left the choice to Claude: budget 5, smoothing 3 (journal).

## Out of scope, noted so the work does not drift

Exploiting the rules on purpose (raising one's own ping to profit from the
rewind) is anti-cheat ground, out of scope. Changing the 60 ticks per second
is a change of the game's rules, which every dataset depends on: not planned.
