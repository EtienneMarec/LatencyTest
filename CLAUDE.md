# LatencyTest

Compares naive, prediction and rollback netcode in a 2-player action game.
Target conditions: 150 ms round trip, 5% packet loss.

## Working rules
- Talk to the user in French. Everything in the repository is in English.
- One step at a time; wait for approval before the next one.
  A step is done when its proof exists, not when the code compiles.
- After step 4, ask whether to continue with rollback or go straight to measurements.
- Claude writes the code, then explains it so the user can explain it unaided.
  The user knows C++ basics and is new to real-time networking.
- Never claim something works without a test or a number.
- Log what was tried, measured and abandoned in docs/journal.md. Keep failures.
- Small single-topic commits. Never publish anything without the user's approval.

## Simulation (src/sim)
- `step(state, inputs)`: no clock, no I/O, no floating point, no platform code.
- No dependency on raylib or on networking code.
- 60 ticks per second. No randomness in the rules so far; if some is added, its
  seeded generator lives in the state.
- Hash the state field by field, never its raw memory (padding bytes).

## Network (src/net, src/protocol, src/methods)
- `src/net` moves bytes and knows nothing about the game. It has no clock: the
  caller gives the time.
- Game code only uses `net::Transport`, so that real UDP can replace the simulation.
- The simulated network makes the same number of random draws for every packet.
  Keep it so: the luck of packet N must not depend on the settings.

## Commands
The README shows every part of the project, one short illustrated section each; every command
is in docs/usage.md and every step with its proof in docs/steps.md. A new command or step goes
there, and in the README only if it adds a part or changes a number it shows. Plans are in
docs/plans.
- Configure: `cmake --preset msvc` (or `clang-cl`)
- Build: `cmake --build --preset msvc-debug` (or `msvc-release`, `clang-cl-debug`, `clang-cl-release`)
- Test: `ctest --preset msvc-debug` (same names); all four must pass
- Window check: `latency_app --smoke out.png` plays 240 bot ticks, saves the last frame, exits
- Aiming bots in the window: `latency_app --aim [--compare] [--frames <dir> --ticks <n>] [options]`;
  each game has its own bots and is latency_delay_tool --aim's match. The step 8 video's
  commands are in the journal (step 8, task 2)
- Duel in the window: `latency_app --duel [--frames <dir> --from <tick> --ticks <n>] [options]`
  plays latency_hit_tool's match; images are named by tick, as `--hits` numbers events. The
  window's options come before the network options. The step 12 video's commands are in the
  journal (step 12, task 3)
- Delay: `latency_delay_tool --sweep` prints the key-to-screen delay per round trip, as CSV
- Measures: `python scripts/measure.py` rebuilds in Release, remakes docs/data/step7-*.csv,
  step10-rewind.csv, step11-*.csv, step13-peek.csv, step14-*.csv, step15-*.csv, step16-*.csv,
  step17-*.csv, step18-*.csv, step19-*.csv, step20-*.csv and their charts; step7-grid.csv,
  step10-rewind.csv, step11-*.csv, step13-peek.csv, step14-*.csv, step15-*.csv, step16-*.csv,
  step17-*.csv, step18-*.csv, step19-budget.csv and step20-*.csv must not change (the step 7 timing files
  and step19-cost.csv do change: restore them unless times are the point)
- Hits: `latency_hit_tool --grid > docs/data/step9-hits.csv` plays the step 9 duels;
  `python scripts/hit_table.py` prints the proof table; the CSV must not change
- Showcase: `python scripts/showcase_table.py` prints the README's summary table (four
  methods at the target conditions) from step7-grid.csv, step7-timing.csv and step16-network.csv
- Rules: `python scripts/rule_table.py [--pair 30,200]` prints the step 11 tables from
  step11-rules.csv and step11-trades.csv; `latency_hit_tool --hits [options]` lists one
  match's shots and hits taken
- Peeker's advantage: `latency_hit_tool --peek > docs/data/step13-peek.csv` plays the step 13
  duels; `python scripts/peek_table.py` prints its tables
- Bursts and stalls: network options `--burst <packets>`, `--spike-every <ms>`,
  `--spike-length <ms>` (off by default); `latency_delay_tool --spikes` and
  `latency_hit_tool --spikes` play the step 14 sweeps into docs/data/step14-network.csv and
  step14-duels.csv; `python scripts/spike_table.py` prints their tables
- Route change (step 18): network option `--rtt-change <ms>@<s>` (off by default);
  `latency_delay_tool --routes` (by 5 s) and `--route-trace` (by second) play the step 18
  sweeps into docs/data/step18-routes.csv and step18-trace.csv (must not change);
  `python scripts/route_table.py` prints their tables
- Server pace (step 20): `--pace once|follow` (once by default) for naive and prediction: with
  follow, the server waits for late keys and skips a repeated key when they run ahead, and
  prediction's client moves the tick it shows the opponent at the same way;
  `latency_delay_tool --paces` (by 5 s) and `--pace-trace` (by second) play the step 20 sweeps
  into docs/data/step20-routes.csv and step20-trace.csv (must not change);
  `python scripts/pace_table.py` prints their tables
- Heavier game (step 19): `latency_bench --crowd` times a tick and each rollback depth with 0
  to 4,096 bodies beside the game (src/bench, benchmarks only) into docs/data/step19-cost.csv
  (times: changes at every run); `python scripts/crowd_table.py [--loss 5]` crosses it with
  the step 7 grid's replays per frame; `latency_delay_tool --budget` plays lower limits and
  more delay into docs/data/step19-budget.csv (must not change);
  `python scripts/budget_table.py` prints its tables
- Adaptive (step 16): `--method adaptive [--guess-budget 5] [--smooth 3]`, and
  `--adapt once|follow` (step 18); `latency_delay_tool --adaptive` and
  `latency_hit_tool --adaptive` play the step 16 sweeps into
  docs/data/step16-network.csv and step16-duels.csv (must not change);
  `python scripts/adaptive_table.py` prints their tables
- Bandwidth (step 17): `latency_delay_tool --bandwidth` plays the four methods at 30 to 200 ms
  and 0, 5 and 10% loss into docs/data/step17-bandwidth.csv (must not change), one row per
  player: packets and bytes sent and received; `python scripts/bandwidth_table.py` prints its
  tables. `--history 1..8` (8 by default) sets the ticks of keys per key message;
  `latency_delay_tool --histories` plays every method with 1, 2, 4 and 8 into
  docs/data/step17-history.csv (must not change); `python scripts/history_table.py`
  prints its tables
- Space-time diagram: `latency_hit_tool --trace <from>,<to> [options]` prints one match's
  packets and screens in those ticks as CSV; `python scripts/timeline.py trace.csv out.png
  [--title T] [--rtt 30,200]` draws it. measure.py remakes docs/data/step15-*.csv (must not
  change) and docs/media/step15-*.png
- UDP proof: `powershell -ExecutionPolicy Bypass -File scripts/udp_proof.ps1` plays 6 matches
  between two `latency_peer` processes (about 6 minutes) and compares their hashes;
  `-Network "<options>"` adds options, such as stalls or `--method adaptive`, to every run

## Out of scope (remind the user if the work drifts)
More than 2 players, matchmaking, accounts, encryption, anti-cheat,
NAT traversal, menus, sound, graphics polish, off-the-shelf netcode libraries.
