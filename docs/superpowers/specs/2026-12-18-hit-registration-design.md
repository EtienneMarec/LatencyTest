# Hit registration: design

Status: approved on 2026-12-18. Steps 9 and 10 are done; step 11 is under
way (tasks 1 and 2 done). Where the work departed from this design, the
journal says so (for instance the round start freeze, added on 2026-12-19).
Reading notes behind it:
[docs/research/hit-registration.md](../../research/hit-registration.md).

## Intent

Steps 0 to 7 compared three netcodes on how things *look*: delay, jumps,
corrections. This part asks the question players actually argue about in
shooters: **when the shooter, the server and the target see different moments,
who is right about a hit, and what does each answer cost?** Real games answer
differently (Counter-Strike and VALORANT rewind for the shooter within a limit,
Hunt: Showdown trusted the shooter up to 800 ms, Rainbow Six Siege favors the
stable connection), and the user wants to understand those choices by building
them and measuring them side by side, from "the stable connection wins" to
"the lag wins".

The user is doing this for its own sake and for depth; the polished showcase
(step 8) comes later, on their GitHub Pages.

## Goals

- An instant shot (hitscan) with free aim, and walls to hide behind, as an
  option of the game, so that every rule below can be tried on the same game.
- Each player can have their own network conditions (for example 30 ms and
  200 ms round trips), since "who benefits from lag" needs two different pings.
- The hit rules of the reading notes, each one a setting of the server:
  no rewind, rewind with a limit, client claim with tolerance and trade window,
  rewind only under a latency threshold, per-shot rewind; plus rollback and
  naive with the new weapon.
- For every shot, measures from all three points of view, and duel results by
  latency pair, reproducible byte for byte from one command.

## Non-goals

- More than two players, hit boxes other than circles, damage or health (one
  hit still wins the round), recoil, weapon variety, projectiles with rewind
  (option B, declined by the user).
- Anti-cheat. The client-claim rule is measured for what players see; that a
  client could lie is noted, not defended against.
- Any change to how steps 0 to 7 behave: with the default rules (slow bullets,
  open arena), every earlier measure must come out the same.
  `docs/data/step7-grid.csv` must not change.

## Anti-goals (it fails even if it works)

- Numbers that depend on a rule's luck rather than on the rule: every
  comparison uses the same seeds, the same bot decisions where possible, and
  states how many shots it rests on.
- Claims about real games beyond what the sources say. The notes mark what is
  unverified (for example CS2's 200 ms limit); the results must too.
- A bot that plays differently under each rule in a way that hides the rule's
  effect. Bots react to their own screen, like humans, and that is measured,
  not tuned away.

## Constraints

- `sim::step` stays pure, integer-only and deterministic; hashes are field by
  field.
- `src/net` stays game-agnostic; real UDP must keep working through
  `net::Transport`.
- Small single-topic commits, four builds pass, journal entry per step, nothing
  pushed without the user's approval, no AI attribution in commits.

## Approaches considered

How to let a server decide a hit against a past moment without breaking a pure
`step`:

1. **Hit context passed to `step` (chosen).** `step(state, inputs, shots)`
   where `shots` says, for each player firing this tick, which target position
   the shot is tested against (default: the current one). The server builds it
   from its history according to the rule. Pure, deterministic, and every rule
   is just a different way to fill it. The clients and rollback pass the
   default.
2. **Rewind the whole state on the server** (copy the past state, step the
   shooter's command in it, merge back): what Source does, but merging two
   states in this game (a hit resets the round) is error-prone and harder to
   test.
3. **Decide hits outside `step`** (a separate function after it): breaks the
   rule that `step` alone defines the game, so rollback and replays would need
   it too.

## Design

### Game rules (src/sim)

- `sim::Rules {Weapon weapon; Arena arena;}` is part of `sim::State`, set by
  `initial_state(rules)` and hashed. Default: `kBullets`, `kOpen`, the game of
  steps 0 to 7. Changing the hash of every state means updating the one fixed
  hash in `tests/replay_test.cpp` once; the journal says so.
- **Aim**: `PlayerInput` gains `aim_x`, `aim_y` (int8, -127 to 127). (0, 0)
  means "the direction I face", so the random bots and old recordings behave as
  before. Encoded in every message that carries inputs; the recording format
  gets a new version. The window sets aim from the mouse, relative to the
  player's own circle on their own screen.
- **Hitscan** (`kHitscan`): firing (same button, same 20-tick cooldown) traces
  a ray from the shooter along the aim. It hits if the ray passes within
  player radius of the target, in front of the shooter, and no wall crosses
  the segment from the shooter to the closest point. All in integers: the aim
  vector is at most 127 long, so every product fits in 64 bits. A hit scores
  and restarts the round, as today; two hits on the same tick both score (a
  trade). Since 2026-12-19 each round starts with both players frozen for 20
  ticks, then free to move but not to fire for one more cooldown: without it,
  a fire button held on the opponent's spawn scored on every tick.
- **Walls** (`kWalls`): a fixed set of axis-aligned rectangles, symmetric so
  neither start is favored. Players cannot enter them (each axis is moved and
  undone separately, so players slide along walls). Slow bullets stop at them.
  The exact layout is the builder's call: it needs corners to peek around, and
  a lane where a runner crosses open ground between two covers.
- The tracer of each shot is drawn for a few frames. The state keeps the last
  tick's shot of each player (fired, origin, aim, hit), hashed, so the window
  and the measures read it from the state.
- With prediction, the client plays its own shot against the opponent where
  its screen shows them: the hit it shows is the hit the shooter saw, and a
  refusal from the server becomes a correction.

### Per-player network conditions

- `Session` takes one `net::Conditions` per player (the link between that
  player and the server). Command line: `--rtt 30,200` and the same for the
  other network options; a single value keeps today's meaning.
- Rollback has no server: on the two peers' link, each player's conditions
  apply to the packets that player sends, so the link's round trip is the mean
  of the two. (Planned at first: the sum of the two one-way latencies. Refused
  while building: with equal values it doubles the round trip of the step 7
  rollback runs, and step7-grid.csv must not change.)

### Hit rules (src/methods, server side)

`Settings::hit_rule`, applied by the server when a player's input with a shot
is played. The client adds to every input the tick of the opponent it was
showing (`view_tick`), as VALORANT sends its move number.

| Rule | The shot is tested against | Like |
|---|---|---|
| `present` | the target now, on the server | old games; today's prediction |
| `rewind` | the target at `view_tick`, if the server is at most `limit` behind it; else as `present` | Source, CS2, VALORANT |
| `claim` | what the client claims it saw (target position and tick); accepted if the server's history at that tick is within `tolerance` px; the shooter may also have died up to `trade_window` ms before on the server | Hunt: Showdown (800 ms, then 75 ms after death) |
| `threshold` | as `rewind` if the shooter's measured round trip is under `threshold`, else as `present` | Rainbow Six Siege |
| `per_shot` | as `rewind`, unless the target is behind a wall now, on its own predicted screen | Lee and Chang |

The server keeps one second of states (60) for this, like `sv_maxunlag`.

Details the rules need:

- **Dead shooters.** A shot whose `view_tick` is before the shooter's last
  death on the server is dropped (Source refuses commands from the dead), except
  under `claim` within the trade window: the shot is then tested in the history
  at `view_tick`, and if it hits, the shooter scores without a new round (the
  round already restarted). This is the "trade" Hunt cut from 800 to 75 ms.
  As built: only the player who lost the round can trade, once per round,
  aiming from their last place in that round.
- **`claim` versus `rewind`.** In this game the opponent a client shows is
  always a past server state, or one interpolated between two, so a claim
  matches the history almost exactly. The expected difference between the two
  rules is the cap (800 ms instead of a tighter limit) and the trade window,
  not the tolerance; the measures will say whether that holds. A first look
  (journal, step 11 task 2) agrees: no claim was more than 2 px off.
- **`per_shot` cover test.** The server does not have the target's screen. It
  uses the target's newest known position: the server state played forward
  with the target's inputs already received but not yet played.
- `step(state, inputs)` stays as an overload that passes the default context,
  so every existing caller is unchanged.
Naive uses `present` (its screens are not ahead of the server, so it measures
the pure cost of no compensation). Rollback ignores the rule: one game, no
server.

### Bots and scenarios (src/bots, tools)

Random matches rarely produce clean duels, so the measures use **scenarios**
on top of full matches. Each scenario is an arena (`kPeek`, `kCrossing`, next
to `kOpen` and `kWalls`) with its own walls and spawns; a hit restarts the
round at the same spawns with the roles swapped, so one match is a series of
duels (refinement from the plan):

- **Peek**: one player holds an angle without moving; the other walks out from
  behind a wall. Each fires at the first sight of the other, after a reaction
  time drawn between 150 and 300 ms (seeded), with a small aim error. Who hits
  first, by latency pair and by rule. This is Riot's and Ubisoft's peeker's
  advantage.
- **Crossing**: one player runs across the open lane between two covers; the
  other fires when they see them. Measures the shot behind cover.
- **Match**: `Duelist` bots (move between covers, peek, fire at what their own
  screen shows) play full matches, for overall rates and trades.

### Measures (per shot, from three points of view)

- **Shooter**: did the ray hit on the shooter's own screen? Against the
  server's verdict: hits seen and refused, hits not seen and given.
- **Target**: when hit, was the target behind a wall on their own screen (a
  wall crosses the segment from the shooter, where the target's screen shows
  them, to the target's own circle), and for how long (ms)? If in the open, how
  far from the line of fire (px)?
- **Server**: how far back it rewound (ms); refused claims; trades.
- **Duels**: win rate of each player by latency pair (30/30, 30/100, 30/200,
  100/200, 30/300), peeker against holder.

`latency_hit_tool` (or `latency_delay_tool --hits`) prints them as CSV;
`scripts/measure.py` gains the charts. Same seeds, same scenarios for every
rule.

## Steps and proofs

Each step waits for the user's approval, as before.

| Step | Content | Proof |
|---|---|---|
| 9 | Rules, aim, hitscan, walls, per-player conditions, scenarios, per-shot measures; rules `present`, naive and rollback | the default game unchanged (step7-grid.csv identical); with `present` at 30/200 ms, the share of hits seen and refused, by latency, from the peek and crossing scenarios |
| 10 | `rewind` with its limit | a chart: hits seen and refused, and hits taken behind cover, against the limit from 0 to 1,000 ms, for two latency pairs; duel win rates for the low and high ping player |
| 11 | `claim` with trade window, `threshold`, `per_shot` | one table: every rule at the same latency pairs, the three points of view and the duels |
| 12 | Write-up | journal and README section; a split-screen video of one disputed shot, from the shooter and the target |

## Left to the builder

Wall layout, reaction and aim error parameters, the tracer's look, the exact
CSV columns, how `view_tick` is encoded, the claim tolerance default. Each
choice goes in the journal with the number that justified it.

## Questions answered by the user

- Weapon: add an instant shot, keep the slow bullets (option A).
- Aim: free aim, not the 8 directions.
- Walls: from the start.
- Step 8 waits; its choices are kept in memory.
