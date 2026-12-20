# Hit registration: implementation plan

Design: [specs/2026-12-18-hit-registration-design.md](../specs/2026-12-18-hit-registration-design.md).
Step 9 is detailed task by task; steps 10 to 12 are outlined and get their own
detailed plan when step 9 is approved.

Rules for every task: test first where there is behavior (write the test, see
it fail, then the code); one commit per task, message in English, imperative,
no AI attribution; all four builds and `ctest` pass before a step is called
done; nothing pushed without the user's approval.

## Refinements found while planning

These settle details the design left open; the design is updated to match.

- **Scenarios are arenas.** `Arena` has four values: `kOpen` (today's),
  `kWalls` (a full match), `kPeek` and `kCrossing`. An arena fixes the walls
  and the spawn points, and a hit restarts the round at the same spawns, so a
  60-second match of `kPeek` is a series of peek duels with nothing extra to
  run. Roles swap every round (spawns depend on the round number), so each
  player is peeker, or runner, half of the time.
- **The last tick's shots are in the state.** `State` gains, per player,
  `Shot {bool fired; Vec2 from; Vec2 aim; bool hit;}` for the tick just
  played: hashed like the rest, drawn as tracers by the window, read by the
  measures. Always empty with slow bullets.
- **The client predicts its own shot against what it shows.** With
  prediction, `PredictionClient` steps its predicted game with a hit context
  holding the opponent where its screen shows them. So the hit the shooter
  sees is the hit its prediction plays, and a refused one becomes a
  correction, like a hit marker that turns out wrong.
- **`view_tick` waits for step 10.** Under `present` the server does not need
  it; it comes with the rule that uses it.

## Step 9: the game, per-player networks, the measures, rule `present`

### Task 1: rules in the state

- `src/sim/sim.hpp`: `enum class Weapon {kBullets, kHitscan}`,
  `enum class Arena {kOpen, kWalls, kPeek, kCrossing}`,
  `struct Rules {Weapon weapon; Arena arena;}`; `State::rules`;
  `initial_state(Rules rules = {})`; `hash_state` hashes the rules. A hit
  restarts the round with `initial_state(state.rules)`.
- `methods::Settings::rules`; the server, `PredictionClient`, `RollbackPeer`,
  the session's reference game, the window and the replay start from it.
  `HelloMessage` carries the rules, so two UDP peers refuse to play different
  games. Recording format: version 2 stores the rules.
- Tests: the default rules play exactly as before (the step 1 replay test,
  its fixed hash updated once, noted in the journal); a state with other rules
  hashes differently; recordings round-trip their rules; Hello with different
  rules is refused.

### Task 2: aim in the inputs

- `PlayerInput {buttons; int8 aim_x; int8 aim_y;}`. -128 is refused when
  decoding (the vector stays at most 127 on each axis). (0, 0) means "facing".
- Encoded in `InputMessage`, `StateMessage` (the inputs played) and
  `PeerMessage`; the recording stores it.
- Tests: round trips with aim; -128 refused; old random bots (aim 0) give the
  same game.

### Task 3: walls and spawns

- `src/sim`: a `constexpr` table of rectangles per arena (`kOpen`: none),
  symmetric left-right; spawns per arena and per round parity.
- Movement: each axis is moved, then undone if the circle overlaps a wall
  (integer circle-rectangle test), so players slide. Slow bullets stop at walls.
- Tests: a player walking into a wall stops at it and slides along it; a
  bullet stops; spawns swap each round; `kOpen` changes nothing (step 1 test).

### Task 4: the instant shot and the hit context

- `sim::ray_hits(from, aim, target, arena)`: true if the ray from `from` along
  `aim` passes within player radius of `target`, in front, and no wall crosses
  the segment to the closest point. Integers only; a comment shows why every
  product fits in 64 bits. Public, so measures and bots use the same test.
- `struct HitContext {std::array<std::optional<Vec2>, 2> target;}`:
  `target[i]` is where player i's shot looks for the opponent (default: the
  opponent's current position). `step(state, inputs, context)`, and
  `step(state, inputs)` passes the default.
- `kHitscan`: firing uses the aim (or facing if (0, 0)), fills `Shot`, tests
  the ray, scores. Both on one tick: both score.
- Tests: hit straight ahead; miss by one unit past radius; behind the shooter
  misses; a wall in between blocks; the far corners of the arena with the
  longest aim do not overflow; a context target makes a miss a hit and the
  reverse; a trade scores for both; with `kBullets` the shots stay empty.

### Task 5: one network per player

- `Session` takes `std::array<net::Conditions, 2>` (the old constructor
  passes the same conditions twice). Rollback's single peer link: each
  player's conditions apply to the packets that player sends (changed while
  building, see the design).
- `cli::Options`: each network option takes `a` or `a,b`; the usage text says
  so. Every tool and the window take the pair.
- Tests: parsing `--rtt 30,200` and refusing `30,` or three values; on a
  network with no jitter or loss, each player's measured own-key-to-opponent
  delay follows their own latencies; the single-value form gives the same
  grid as before.

### Task 6: prediction plays its own shot against what it shows

- `PredictionClient`: when its own input fires, step the predicted game with
  a context target equal to the opponent's position on screen.
- Tests: on a perfect network the shot seen equals the server's verdict; with
  latency and a moving target, a shot aimed at the shown target is a hit on
  the client and, under `present`, refused by the server, then corrected.

### Task 7: the window

- `--weapon hitscan`, `--arena open|walls|peek|crossing` (in `cli::Options`,
  through `Settings::rules`).
- Mouse aim for the keyboard player, relative to their own circle as their
  screen shows it; walls drawn; tracers for a few frames, green on a hit.
- Check: `latency_app --smoke` still identical with the defaults; a smoke
  image with `--weapon hitscan --arena walls` looked at.

### Task 8: the duelist bot

- `bots::Duelist`, built per arena. Sight: a wall-free segment between the
  two circles on the bot's own screen. On first sight, a reaction time drawn
  from 9 to 18 ticks (150 to 300 ms, seeded), then aim at the opponent as
  shown, plus an aim error drawn from a seeded integer distribution, and fire;
  aim keeps following while the cooldown runs.
- Roles: `kPeek`: the holder stands still facing the corner, the peeker walks
  out; `kCrossing`: the runner crosses the lane without firing, the shooter
  waits; `kWalls`: move towards the last place the opponent was seen, along
  waypoints, and fire on sight.
- Tests: same seed, same keys; reaction time inside its bounds; the peeker
  only fires after seeing.

### Task 9: per-shot measures

- In `Session`, for every server hit and every shot seen:
  - shooter: shot hit on the shooter's own screen (the prediction's own
    verdict, or for naive and rollback the ray on the screen state) against
    the server's verdict: `seen_refused`, `unseen_given`;
  - target, on the tick before the hit appears on their screen: covered (a
    wall between the shooter as shown to them and their own circle), ticks
    covered so far, distance to the line of fire;
  - duels: who scored each round, by role and by player.
- Tests: perfect network, `present`: nothing refused, nothing hit behind
  cover; 30/200 ms on `kCrossing`: the low-ping shooter's hits are given and
  the high-ping one's are refused more often (the numbers go in the journal,
  the test only checks the direction).
  *Amended:* on `kCrossing` a 200 ms shooter never hits the runner, so the
  match stays in its first round and the 30 ms player barely shoots; and with
  prediction the claim is false on `kPeek` (a target standing still is where
  it was shown). The tests check what was measured: naive on `kPeek`, the
  high-ping shooter refused more; prediction at 200 ms, refused on
  `kCrossing` (moving target), given on `kPeek` (still target).

### Task 10: tool, proof, journal

- `latency_hit_tool [--grid]`: for each method (naive, prediction with
  `present`, rollback), arena (`kPeek`, `kCrossing`, `kWalls`), latency pair
  (30/30, 30/100, 30/200, 100/200, 30/300), loss 0 and 5 %, seeds 1 to 8:
  one CSV row per player. `--grid` writes `docs/data/step9-hits.csv`.
- Check the old results did not move: `latency_delay_tool --grid` against the
  committed `docs/data/step7-grid.csv`, byte for byte.
- Four builds, `ctest` in each; the hit grid identical across the four.
- Journal entry "step 9" (built, proof table, found, failures, decisions);
  README row; `CLAUDE.md` command line.
- **Proof**: a table at 30/200 ms, rule `present`, peek and crossing: the
  share of seen hits refused and of hits taken behind cover, for the low-ping
  and the high-ping player, against 30/30.

## Step 10: `rewind` (detailed after step 9's approval)

Same rules for every task as in step 9. `step7-grid.csv` and `step9-hits.csv`
must not change: the default rule stays `present`, and `--grid` keeps its
columns.

### Task 1: `view_tick` in the input message

- `InputMessage` gains, per input, `view_tick`: the server tick of the
  opponent on the screen the key was pressed on (`Screen::opponent_tick`; for
  an interpolated opponent, the tick interpolated to; 0 before any state).
  Encoded as a u32 per input, next to it (simple; the message grows from 6 +
  3n to 6 + 7n bytes, which no simulated loss depends on).
- `Session::send_keys` takes it from the client's screen before the update,
  the same frame as the one the shot is measured against. Rollback's
  `PeerMessage` is unchanged.
- The server queue keeps it with each input; `Server::played_view_tick(p)`.
  A copy played for a missing input keeps the view tick of the input copied.
- Tests: encode and decode with view ticks; a message with count n is 6 + 7n
  bytes; the server reports the view tick of the input it played; step 7 and
  step 9 grids identical.

### Task 2: the rule `rewind`

- `enum class HitRule {kPresent, kRewind}`, `Settings::hit_rule` (default
  `kPresent`) and `Settings::rewind_limit_ticks`. CLI: `--hit-rule present|
  rewind` and `--rewind-limit <ms>` (default 200 ms, CS2's published value,
  unverified; converted to whole ticks, rounded down).
- The server keeps its last 64 states. Under `kRewind`, when a player's input
  fires, with depth = (tick the shot is played from) - view_tick:
  - view_tick in an earlier round than the server's: the shot is dropped
    (the fire button is cleared before the tick is played; a dead player does
    not shoot), counted in `ServerMetrics::dropped_shots`;
  - 0 <= depth <= limit and the state is kept: the hit context targets the
    opponent where that state had them;
  - otherwise (no view yet, too deep): as `present`.
- Naive and rollback ignore the rule (design: naive measures no compensation;
  rollback has no server).
- Tests (server level, hand-made inputs): a shot whose view is 10 ticks old,
  limit 12, hits the opponent where they were 10 ticks ago and misses where
  they are now; limit 6, the reverse; a view from the previous round is
  dropped and counted; `present` ignores view ticks. Session level, 30/200 on
  `crossing`: the 200 ms shooter's seen hits refused fall from about 100% to
  under 10% with a limit of 300 ms (expected; if not, the reason goes in the
  journal before the test is changed).

### Task 3: measures

- `PlayerMetrics`: `shots_rewound`, `rewind_ticks` (one per rewound shot),
  `shots_dropped`. Read from the server after each tick, like the shots.
- `latency_hit_tool --sweep`: prediction, rule `present` and `rewind` with
  the limit at 0, 50, 100, 150, 200, 300, 500, 800 and 1,000 ms, round trip
  pairs 30/200 and 100/200 each both ways round, the arenas peek, crossing
  and walls, 5% loss, seeds 1 to 8: 960 matches, one row per player, with
  the `--grid` columns plus rule, limit, shots rewound, rewind median and
  maximum in ms, shots dropped. `--grid` stays as it is.
- Tests: on a perfect network nothing is rewound; at 30/200, every rewind is
  at most the limit.

### Task 4: chart, proof, journal

- `scripts/measure.py` runs `--sweep` into `docs/data/step10-rewind.csv` and
  draws `docs/media/step10-rewind.png`: columns "seen hits refused", "hits
  taken behind cover", "rounds won"; rows peek, crossing, walls; x the limit
  (present drawn as a separate point on the left); one line for the low-ping
  and one for the high-ping player, solid at 30/200, dashed at 100/200.
- Four builds, `ctest` in each; the sweep identical across the four; the step
  7 and step 9 CSVs unchanged.
- Journal entry "step 10", README row, `CLAUDE.md` command.
- **Proof**: the chart, and a table at 30/200 with present, 200 ms and
  1,000 ms: seen hits refused and hits behind cover for each player, and
  rounds won.

## Step 11: `claim`, `threshold`, `per_shot` (detailed after step 10's approval)

Same rules for every task as in steps 9 and 10. `step7-grid.csv`,
`step9-hits.csv` and `step10-rewind.csv` must not change: the default rule
stays `present`, and `--grid` and `--sweep` keep their columns.

What step 10 changes in the outline:
- A rewind needs the round trip plus about 83 ms (buffer and interpolation),
  so a "limit" and a "ping threshold" are not the same number. `threshold`
  is measured on the real round trip, which the server measures (task 3).
- At 1,000 ms, every hit on the runner in `crossing` lands behind cover on
  their screen. `per_shot` is the rule built to refuse exactly those; the
  expectation is that `crossing` goes back to the stuck matches of `present`.
  If it does, that is a result, not a bug.

### Task 1: explain the 7% in `peek` (before any new rule)

Done on 2026-12-19. The guess was wrong: the 7% came from a prediction client
bug (shots at an opponent shown in another round), fixed, with the step 9 and
10 data remade. See the journal.

- The 200 ms player's seen hits refused in `peek` go from 0% under `present`
  to 7% under `rewind`, at every limit (journal, step 10). Guess: rewind
  moves the target, not the shooter, and a 200 ms peeker who sees themselves
  out of cover may still be behind the wall on the server.
- Split `seen_refused` by cause, on the server's side of a refused shot:
  the line from the shooter (server position) to the target crosses a wall;
  the target is out of reach of the ray; dropped (earlier round). A test-only
  diagnostic in `hit_metrics_test.cpp`, not a CSV column, unless it is needed
  in the table.
- Proof: the count by cause for peek at 30/200 under `rewind` 1,000 ms, in
  the journal. If the guess is wrong, the journal says so and what it is.

### Task 2: the rule `claim`, with its trade window

Done on 2026-12-19, approved. As built, a trade also needs the shooter to
have lost the round, and is checked from their last place in it; the claim
columns of the CSV wait for task 5. See the journal.

- The prediction client already plays its own shot against what it shows.
  Under `claim`, an input with the fire bit carries the client's verdict:
  "hit", with the target position it showed (two i32), or "miss". Encoded
  only for inputs with the fire bit (1 byte, plus 8 bytes for a hit); no
  simulated loss depends on a packet's size. Protocol version 4.
- The server, when it plays a shot under `claim`:
  - "miss": no hit (the shooter's screen decides; "unseen given" is 0 by
    construction);
  - "hit": accepted if the depth (tick played from minus `view_tick`) is at
    most the cap (800 ms, Hunt's first value), the history at `view_tick` is
    kept and has the target within `tolerance` px of the claimed position,
    and the ray from the shooter's server position to the claimed position
    hits (walls included). Refused claims are counted by reason (too deep,
    too far from the history, blocked).
  - **Trade window.** A shot whose `view_tick` is before the round start is
    dropped as under `rewind`, unless it is a "hit" claim played at most
    `trade_window` after the round start (the shooter's death): then, if the
    checks above pass, the shooter scores without a new round. Counted as
    `trades`.
- CLI: `--hit-rule claim`, `--claim-tolerance <px>` (default 8: two ticks of
  movement; the measures say how far claims really are from the history),
  `--trade-window <ms>` (default 75, Hunt's value since 2024).
- Measures: `claims_refused` by reason, `trades`, and the gap in px between
  each claim and the history (median and maximum).
- Tests (server level, hand-made inputs): a claim matching the history hits;
  9 px away with a tolerance of 8 is refused and counted; a "miss" is a miss
  even when `present` would hit; a claim 49 ticks deep is refused; a dead
  shooter's claim 4 ticks after the death with a window of 75 ms (4 ticks)
  scores without a new round, 5 ticks after is dropped.

### Task 3: the server measures each round trip; the rule `threshold`

Done on 2026-12-20. As planned; the measure counts whole ticks, so 150 ms
reads 10 and the 8-tick threshold compensates real round trips up to about
130 ms. The measured round trip columns of the CSV wait for task 5. See the
journal.

- The input message carries, once, the newest server tick the client has
  received (u32). On receiving it, the server takes a sample: its current
  tick minus that tick. Each player's round trip is the median of their last
  16 samples, in ticks (no floating point; the samples are kept in a fixed
  array).
- `--hit-rule threshold`, `--rewind-threshold <ms>` (default 140, the top of
  Siege's published 100 to 140 ms; unverified): a player whose measured round
  trip is at most the threshold has their shots judged as `rewind` (with the
  `--rewind-limit`), others as `present`. The decision is per player, not per
  shot: that is the difference with `rewind`'s limit to measure (the 100 ms
  player at a 200 ms limit was refused 88% of the time, shot by shot).
- Measures: each player's measured round trip (median over the match).
- Tests: on a perfect network with 100 ms, the measured round trip is 6 ticks
  (plus at most one); at 30/200, the 30 ms player is compensated and the
  200 ms player is not.

### Task 4: the rule `per_shot`

Done on 2026-12-20. As planned; `hidden()` moved to the simulation in
integers, checked against the floating point version. The expectation held:
`crossing` goes back to the stuck matches. See the journal.

- As `rewind`, unless the target is hidden on their own screen as the server
  can rebuild it: the target where the server state lands once their inputs
  already received but not yet played are played (the other player's input
  held), and the shooter where the history has them at the target's newest
  `view_tick`. Hidden means the same test as "behind cover" in the measures
  (`hidden()` moves from `session.cpp` to the simulation, where the server can
  use it). Hidden: the shot is judged as `present`.
- `--hit-rule per_shot`, with `--rewind-limit` (the table uses 1,000 ms:
  Lee and Chang compensate whatever the latency).
- Measures: `shots_cover_refused`, the shots a rewind would have given and
  the cover test sent back to the present.
- Tests: a target that is out in the open is hit in the past; a target whose
  queued inputs take them behind a wall is judged in the present.

### Task 5: the table

Done on 2026-12-20. As planned; `threshold` and `per_shot` rewind up to
1,000 ms in the table. See the journal.

- `latency_hit_tool --rules`: naive (present); prediction with `present`,
  `rewind` 200 ms, `rewind` 1,000 ms, `claim`, `threshold`, `per_shot`;
  rollback. Pairs 30/30, 30/200, 200/30, 100/200, 200/100; arenas peek,
  crossing, walls; 5% loss; seeds 1 to 8: 960 matches, one row per player,
  `--sweep`'s columns plus the new measures.
- `latency_hit_tool --trades`: `claim` with the trade window at 0, 75, 150,
  300 and 800 ms, 30/200 both ways round, the three arenas, seeds 1 to 8:
  240 matches.
- `scripts/measure.py` plays both into `docs/data/step11-rules.csv` and
  `step11-trades.csv`; `scripts/rule_table.py` prints the proof table.
- Four builds, `ctest` in each; both CSVs identical across the four; the
  step 7, 9 and 10 CSVs unchanged; UDP proof (protocol changed).

### Task 6: proof, journal

Done on 2026-12-20. The tables print at 30/200 and, with `--pair 100,200`,
at 100/200. See the journal entry "step 11".

- **Proof**: one table at 30/200 (and 100/200 in the CSV): for each rule,
  each player's seen hits refused (shooter), hits taken behind cover
  (target), what the server did (rewound, refused claims, trades,
  cover-refused) and rounds won (duel), per arena. A second, short table:
  trades and hits behind cover by trade window.
- Journal entry "step 11", README row, `CLAUDE.md` commands.

## Step 12: write-up (detailed after step 11's approval)

Same rules for every task as in steps 9 to 11. `step7-grid.csv`,
`step9-hits.csv`, `step10-rewind.csv`, `step11-rules.csv` and
`step11-trades.csv` must not change.

The message to show: at 30/200 ms, each rule picks who pays. Under `present`
the shooter's hit is refused; under `rewind` the target is hit behind cover.
Until the first shot the two rules judge differently, their matches are the
same, so that first shot is one shot seen under both rules.

### Task 1: list the disputed hits

Done on 2026-12-20. As planned, with the events kept in `PlayerMetrics`;
the shot for task 3 is seed 1, tick 141. See the journal.

- `latency_hit_tool --hits` (single match only): one row per hit the real
  game gave, as CSV: tick, shooter, target, the shooter's round trip, whether
  the shooter's screen showed it as a hit, whether the target's whole circle
  was behind cover on their own screen, and for how many ticks; plus one row
  per seen hit refused (tick, shooter). The match's options as for a single
  match.
- Tests: on a perfect network no row is behind cover; the counts of the rows
  equal the match's `hits_behind_cover` and `seen_refused`.

### Task 2: the window plays duels

Done on 2026-12-20. The test of state hashes was not written (the window's
code is not testable): the proof is the window's images at the ticks of
`--hits`. See the journal.

- `latency_app --duel`: both players are the duelist bots of
  `latency_hit_tool` (same seed, same match). `--from <tick>` and
  `--ticks <n>` choose which ticks `--frames` saves.
- Each screen is labelled with its player's round trip and the hit rule.
- Tests: the window's match with `--duel` gives the same state hashes as the
  hit tool's match with the same options. `latency_app --smoke` unchanged.

### Task 3: one shot under two rules

Done on 2026-12-20: `docs/media/step12-disputed.mp4`, ticks 90 to 210.
See the journal.

- Crossing at 30/200, the seed and tick from task 1: the first hit `rewind`
  1,000 ms gives with the runner behind cover on their screen. Frames from
  about 1 s before to 1 s after, once under `present` and once under
  `rewind`. ffmpeg stacks them, 2×2: top `present` (shooter's screen, the
  tracer green, the hit refused; target's screen), bottom `rewind` (the
  target hit behind the wall), slowed 4 times.
- Into `docs/media/step12-disputed.mp4`, with the commands in the journal.
- Check: the video looked at; the tick of the hit on each screen matches
  task 1's row.

### Task 4: the research notes against the measures

Done on 2026-12-20. See the journal.

- `docs/research/hit-registration.md`: a section "What the measures showed".
  For each claim from a game or a paper (CS2's 200 ms limit, Hunt's 800 ms
  cap and 75 ms trade window, Siege's ping threshold, Lee and Chang's
  per-shot rule, Riot's peeker's advantage): what was measured here, and
  whether it agrees, differs or cannot be tested in this model. Fix what is
  no longer true ("this is what this project's prediction method does
  today").

### Task 5: write-up

Done on 2026-12-20. See the journal.

- README: a short "Hit registration" section (the question, the result in
  one table, the video, links to the journal).
- Journal entry "step 12", `CLAUDE.md` commands.
