# Steps and proofs

How LatencyTest was built, step by step, and the proof of each step. The
[README](../README.md) presents the project; the [journal](journal.md) tells
what was tried, measured and abandoned; [usage](usage.md) lists every command.

## Done when

At 150 ms round trip and 5% loss:

- [x] my character reacts on the very next frame (prediction: 0 ticks between a
      key and the screen);
- [x] the opponent moves without visible teleporting: no displayed move larger
      than twice the maximum speed in one frame (prediction with the default
      settings: none in 16 bot matches);
- [x] both machines end in exactly the same state, compared at the last
      confirmed tick once every message has arrived (rollback: 96 matches
      with no desync in step 5, then 6 matches over real UDP in step 6);
- [x] a single command produces the charts comparing the three methods
      (`python scripts/measure.py`, step 7).

## Steps

| Step | Content | Proof |
|---|---|---|
| 0 | Skeleton: CMake, raylib, one automated test | done, see the [journal](journal.md) |
| 1 | Deterministic simulation, input recording and replay | 10,000 ticks, same hash with two compilers, Debug and Release |
| 2 | Simulated network, split screen | same seed, same fate for each of 10,000 packets, with two compilers, Debug and Release |
| 3 | Naive version with a server | delay between a key and the screen follows the round trip: 167.9 ms on average at 150 ms and 5% loss (199 ms with the server buffer added in step 4) |
| 4 | Prediction, reconciliation, interpolation | own keys on screen at once instead of 199 ms; opponent jumps per match down from 76 to 0, for 46 ms more delay on the opponent; [video](media/compare.mp4) |
| 5 | Rollback with desync detection | both machines end every match on the same state (96 matches, no desync); opponent's keys seen after 84 ms instead of 245 ms, peer to peer with the same conditions per link, at the cost of about 290 opponent jumps per match with random bots (median 16 px); own keys 33 ms late (2 ticks of input delay); [video](media/compare-rollback.mp4) |
| 6 | Real UDP | two processes over UDP on one PC, target conditions added: same hash for every one of the 3600 ticks in 6 matches out of 6, including with one clock running 1% fast; [script](../scripts/udp_proof.ps1), [windows](media/udp-windows.png) |
| 7 | Automated measurements | `python scripts/measure.py` remakes the 960 matches of the grid (3 methods, 5 round trips, 4 losses, 8 seeds, 2 kinds of bots) byte for byte, and the charts: [delay](media/step7-delay.png), [jumps](media/step7-jumps.png), [work per tick](media/step7-compute.png), [rollback cost](media/step7-rollback-cost.png) (8 ticks: about 0.4 µs) |
| 8 | Showcase: a one-page README, a video of the four methods, `latency_app --aim` | `python scripts/showcase_table.py` prints the README's table from the step 7 and 16 data (adaptive's default checked against those rows on 49 columns); the [video](media/step8-methods.mp4) plays, under each method, the match `latency_delay_tool --aim` measures, with its own aiming bots: final scores 52, 65, 68 and 71 hits, as `server_hits` in the CSVs; this page and [usage](usage.md) hold what the README held |
| 9 | Hit registration: instant shot, walls, one network per player, rule `present` | 1,296 bot duels remade byte for byte by four builds; at 30/200 ms, naive refuses all but 2 of the 200 ms player's 943 on-screen hits; prediction never hits a running target (97% refused at 30/30) and gives the peeker all 1,700 rounds; rollback stays even; [table](journal.md#2026-12-19-step-9-hit-registration-with-the-rule-present) |
| 10 | Rule `rewind`: the server tests a shot against what the shooter saw, within a limit | 960 duels remade byte for byte; the depth needed is the round trip plus 83 ms (300 ms for a 200 ms player), so a 200 ms limit never covers them; at 1,000 ms nothing seen is refused and the crossing duels split evenly, but every one of the 411 hits on the runner lands behind cover on their own screen; [chart](media/step10-rewind.png) |
| 11 | Rules `claim` (with a trade window), `threshold`, `per_shot`, compared in one table | 1,200 duels remade byte for byte; no rule removes both errors at 30/200 ms, each picks who pays: `present` the shooter (100% of the 200 ms player's seen hits refused on the crossing), `rewind` and `claim` the target (every hit on the runner behind cover), `threshold` and `per_shot` the 200 ms player only; `per_shot` also refuses shots whose shooter is not yet in sight; the trade window decides whose trades count (8 for the 200 ms player at 75 ms, 170 at 300 ms, in `peek`); [table](journal.md#2026-12-20-step-11-the-rules-claim-threshold-and-per_shot-compared) |
| 12 | Write-up: the disputed hits, the window plays duels, a video, the reading notes against the measures | `latency_hit_tool --hits` lists one match's shots and hits by tick, and the window's images show each at that tick; [video](media/step12-disputed.mp4); [section below](#hit-registration); [notes against the measures](research/hit-registration.md#what-the-measures-showed) |
| 13 | The peeker's advantage in ms: how much later the holder's screen shows the peeker than the peeker's screen shows the holder | 704 bot duels in `peek` (23,582 rounds), remade byte for byte by four builds; prediction: 116 ms at 30/30, 250 ms at 150/150, the peeker's one way + server buffer + the holder's one way + interpolation to within a tick, 83 ms on a perfect network; 30/200 and 200/30 both 216 ms; rollback 0 ms at equal pings, 33 ms against the low-ping peer that time sync makes wait; [chart](media/step13-peek.png) |
| 14 | Losses in bursts and lag spikes in the simulated network; the longest time a screen goes without news of the opponent | 336 bot matches and 672 duels remade byte for byte; found and fixed a rollback hang: more than 7 lost messages in a row lost inputs for good, so messages now carry an acknowledgement and resend what is missing; a stall freezes the opponent for its length under naive and prediction, longer under rollback (781 ms for 500 ms), which also freezes the player's own circle; bursts of 8 at the same 5% freeze 513 ms on average; [chart](media/step14-spikes.png), [video](media/step14-spike.mp4) |
| 15 | A space-time diagram of one shot: every packet, when it was sent and read, lost or copied | `latency_hit_tool --trace` records one match's packets and screens (packets are numbered while tracing, so two with the same bytes are told apart; the match is unchanged); `scripts/timeline.py` draws the step 12 shot under `present`, `rewind` and rollback; its ticks match `--hits` and the step 12 video; [diagram](media/step15-rewind.png), [section below](#hit-registration) |
| 16 | A fourth method, adaptive: rollback whose input delay is the measured one-way trip minus a guess budget, changed only during round-start freezes, with optional smoothing of corrections; rollback itself unchanged | 1,280 bot matches and 2,520 duels remade byte for byte, no desync; same hashes over UDP (12 matches); the delay decides, not how it is chosen: adaptive lands on rollback's curve; in duels each tick of delay costs refused shots (150/150: 0% at delay 0, 14% at 2, 47% at 5), so up to 150/150 delay 0 with smoothing over 3 ticks does best (at most 1.5% refused, no hit behind cover; at 150/150 opponent jumps go from 308 to 54 a match); its defaults: budget 5 and smoothing 3, delay 0 up to 150 ms and, beyond, the delay that keeps the game from freezing at the rollback limit (5 s a match at 200 ms with delay 0, 0.4 s with 1); [chart](media/step16-adaptive.png) |
| 17 | Bandwidth: what each method sends, and what the 8 repeated ticks of keys cost and buy | 768 matches counted, then 1,536 with key histories of 1 to 8 ticks, remade byte for byte; every method sends 60 packets a second each way; at 150 ms and 5% loss a naive player sends 5.9 kB/s on the wire and receives 7.9, a rollback peer 5.5 each way; the 8 ticks are 56 of a key message's 71 bytes; client to server, losses start to show below 4 ticks and 4 plays the same matches as 8 for 31% fewer bytes (the server's 2-tick buffer makes older keys useless); peer to peer, sending again what is not acknowledged makes the history change no match; [chart](media/step17-bandwidth.png), [journal](journal.md#2026-12-21-step-17-task-173-what-the-repeated-keys-cost-and-buy) |
| 18 | A round trip that changes during a match (`--rtt-change`), and adaptive that follows it (`--adapt follow`) | A route change moves arrivals and no packet's fate (test); 128 matches by 5 s, remade byte for byte; adaptive `follow` keeps both peers on the same game (tests, and 6 matches out of 6 over UDP); prediction's server keeps the pace of the first keys: from 50 to 200 ms every key after the change is missing and the players stop answering, from 200 to 50 ms the opponent stays 297 ms behind; rollback follows by itself; adaptive `follow` changes its delay 2 to 3 s after the route and then plays as if the match had started on the new one: from 50 to 200 ms 11 times fewer frozen frames than a delay chosen once (0.22 a second against 2.46) for 17 ms of own key delay, from 200 to 50 ms 17 ms given back for 6 times more opponent jumps, the guess budget's own trade; [chart](media/step18-routes.png), [journal](journal.md#2026-12-21-step-18-task-183-does-following-the-round-trip-pay) |
| 19 | A heavier game for the benchmarks (`bench::World`: the game and N bodies bumping into each other), its frame budget, and what to do over it (`latency_bench --crowd`, `latency_delay_tool --budget`) | A crowd inside the game's state was measured and dropped: 256 empty bodies made every match 75 to 80% slower; the crowd world plays the same game, goes back and plays again to the same world, and stays in its arena (5 tests); a tick costs 0.33 ms at 1,024 bodies, 1.5 ms at 2,048, 6.8 ms at 4,096 (about twice as much on a slow core); the grid's frames by depth played again are the same at every run, so a frame's work is computed: frames run over from a tick of about 2 ms at 250 ms (up to 8 ticks back) and 3 ms at 150 ms; 480 matches with lower limits or more delay, remade byte for byte, the grid's own matches the same: at 250 ms with 3,072 bodies, limit 3 brings late frames to 0 by freezing 45% of frames, delay 6 to 0.04% for 66 ms of own key delay and nothing frozen; [chart](media/step19-crowd.png), [journal](journal.md#2026-12-21-step-19-task-193-over-budget-wait-or-delay) |
| 20 | A server and a screen that follow the round trip for naive and prediction (`--pace follow`): late keys and states are waited for, one spare tick at a time is given back | 15 tests, the server and the client fed by hand, then whole matches; 320 matches by 5 s, remade byte for byte; from 50 to 200 ms no key missing (60 a second per player with `once`) and no opponent jump with prediction, the opponent's delay on its new level within 2 s in the match of the chart; from 200 to 50 ms the opponent goes from 297 to 165 ms behind in about 10 s; when nothing changes, about 10 ms more delay on the opponent and no key replaced (9 a match with `once`); a change of up to 750 ms is caught up with; simulated network only; [chart](media/step20-pace.png), [journal](journal.md#2026-12-21-step-20-task-203-what-following-costs-and-buys) |

## Hit registration

**With instant shots, the shooter, the target and the server each see a
different moment. Whom should the server believe?**

Steps 9 to 11 built the rules real games use, read from their developers'
notes ([reading notes](research/hit-registration.md)), and played them in
bot duels. The clearest case is a 30 ms player against a 200 ms player, in an
arena where one player runs from wall to wall while the other holds:

| Rule (prediction) | Seen hits refused: 30 / 200 ms shooter | Hits on the runner behind cover on their own screen | Rounds played |
|---|---|---|---|
| `present`: the server's present | 99% / 100% | 7 of 7 | 7 |
| `rewind` 200 ms: what the shooter saw, up to 200 ms back | 0% / 100% | 8 of 8 | 8 |
| `rewind` 1,000 ms | 0% / 0% | 411 of 411 | 411 |
| `claim`: the shooter's screen, checked (Hunt: Showdown) | 0% / 0% | 411 of 411 | 411 |
| `threshold`: rewind only below 140 ms of ping (Rainbow Six Siege) | 0% / 100% | 8 of 8 | 8 |
| `per_shot`: rewind unless the target was in cover (Lee and Chang) | 33% / 100% | 8 of 8 | 8 |
| Rollback, for reference: no server | 27% / 27% | 0 of 450 | 450 |
| Adaptive (step 16): rollback with the input delay set from the ping, here 0, and smoothing | 1% / 2% | 0 of 610 | 610 |

16 matches per row (8 seeds, both seat orders), 5% loss. A round ends on a
hit: while the holder's shots are refused, the runner keeps running, so under
`present` the 16 matches play 7 rounds in all. The adaptive row is from
`docs/data/step16-duels.csv` (budget 6, which plays these duels like the
default 5), where rollback gives the same 27%.

**No rule removes both errors; each picks who pays.** Judged on the present,
the shooter pays: what they see is the past, and a moving target is gone. Judged
on what the shooter saw, the target pays: every hit on the runner lands after
they reached cover on their own screen. The rules between them give the
shooter's side to the low ping only. The video shows one shot under both rules:
top `present` (Red, at 200 ms, sees a hit; refused), bottom `rewind` (Blue, at
30 ms, is hit 216 ms after reaching cover), slowed 4 times:
[step12-disputed.mp4](media/step12-disputed.mp4).

The same shot under `rewind`, packet by packet: Red presses at tick 141, the
packet sent then is lost, the next one reaches the server at 148, the server
plays the shot at 149, and the first state after it reaches Blue at 151 and
Red at 156. Blue's screen has shown them in cover since tick 138.

![Space-time diagram of the shot under rewind](media/step15-rewind.png)

Under `present` ([diagram](media/step15-present.png)) the packets are the
same and the shot misses; under rollback
([diagram](media/step15-rollback.png)) there is no server: Red's own screen
shows its hit 2 ticks after the press (the input delay), and Blue's 6 ticks
after it, when Red's key arrives.

Also measured: a rewind limit in ms covers a different ping in each game, since
the depth needed is the round trip plus what the game adds (here about 83 ms);
a fixed trade window favors one connection or the other; with prediction, the
player who peeks a corner sees the holder 116 ms before the holder sees them
at 30/30 ms (250 ms at 150/150, 83 ms on a perfect network: the server's
buffer and the interpolation), and wins every round
([chart](media/step13-peek.png), `python scripts/peek_table.py`).
Each claim from the games and papers is set against these measures in
[What the measures showed](research/hit-registration.md#what-the-measures-showed).
Every rule in every arena is in the
[step 11 table](journal.md#2026-12-20-step-11-the-rules-claim-threshold-and-per_shot-compared);
`python scripts/hit_table.py` and `python scripts/rule_table.py` print the
current tables from `docs/data`. The journal entries of steps
[9](journal.md#2026-12-19-step-9-hit-registration-with-the-rule-present)
and [10](journal.md#2026-12-19-step-10-the-rule-rewind) tell how they were
built; some of their numbers predate the two corrections logged right after
them.
