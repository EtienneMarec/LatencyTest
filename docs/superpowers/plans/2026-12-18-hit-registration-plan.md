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

## Steps 11 and 12 (outline)

### Step 11: `claim`, `threshold`, `per_shot`

- `claim`: the input carries the claimed target position; tolerance; cap
  800 ms; trade window (default 75 ms, swept 0 to 800 ms).
- `threshold`: the server measures each client's round trip from the input
  ticks it receives; compensates under the threshold.
- `per_shot`: the target's newest known position (server state played with
  its queued inputs) decides whether to compensate.
- Proof: one table, every rule (and naive and rollback) at the same latency
  pairs, the three points of view and the duels.

### Step 12: write-up

- Journal and a README section; the split-screen video of one disputed shot
  (shooter's screen and target's screen) with `--compare`-style frames;
  update `docs/research/hit-registration.md` with what the measures showed
  against what the games claim.
