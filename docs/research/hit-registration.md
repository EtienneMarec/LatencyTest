# Hit registration in shooters: how real games decide who hit whom

Reading notes on instant shots ("hitscan") and the ways a game can decide a
hit when the shooter, the target and the server each see a different moment.
Gathered on 2026-12-18, before steps 9 to 11 built these rules; the section
[What the measures showed](#what-the-measures-showed) compares them with what
those steps measured. Each fact names its source; what could not be checked
against a primary source says so.

## The problem in one picture

With a server and client prediction (step 4 of this project), each screen mixes
two moments: my own character in the present, the others in the past, by about
one round trip plus the interpolation delay. When I fire at the opponent I see,
I fire at where they were. Three parties disagree:

- the **shooter** saw the target in the line of fire;
- the **server** has the target somewhere else, a little later;
- the **target**, predicted ahead on their own screen, may already be behind
  cover.

Whoever the game believes, someone sees something impossible. Bernier (Valve,
2001) frames it as a game design choice, not a bug to fix.

## The ways to decide

### 1. The server decides in its present ("lead your target")

The server traces the shot against the positions it has when the command
arrives. The shooter must aim ahead of the target by an amount that depends on
their own latency. Bernier calls this the old system's inconsistency: aiming
directly at a player is "almost assured to miss" [1]. In this project it is
the rule `present`, the default of the prediction method (step 9).

### 2. The server rewinds to what the shooter saw ("favor the shooter")

Also called lag compensation or backward reconciliation.

- **Source / Counter-Strike** [2]: the server keeps one second of player
  positions. For each command it estimates
  `command time = server time - packet latency - client view interpolation`,
  moves the other players (only players) back to that time, runs the command,
  then puts them back. Interpolation is 100 ms by default (`cl_interp 0.1`),
  and the server knows it, so the shooter does not lead. Limit: `sv_maxunlag`,
  default and maximum 1 s in Source [3]. Valve names the cost: you can be hit
  after taking cover, "can't be solved in general". Hit detection is kept on
  the server because a client, or a proxy between it and the server, could
  forge "I hit" messages [2].
- **Counter-Strike 2**: 64 ticks per second with "sub-tick": a shot carries
  its exact time inside the tick, so the rewind does not round it to a tick.
  Valve's release notes of 6 and 12 November 2024 fixed cases where the rewind
  went further back than what was on screen, and where it ignored the player's
  jitter buffer setting. Third-party guides state a 200 ms rewind limit;
  **not confirmed by Valve** (not found in Valve's own notes) [4].
- **VALORANT** [5]: 128 ticks per second. The client sends the number of the
  move it was viewing when it fired, and the server rewinds the world to it.
  Riot puts "limits on how far the server is willing to rewind", tuned per
  region, without publishing the value: without one, a player at 500 ms could
  kill you half a second after you reached cover. Riot's later post on hit
  registration found most "bad hitreg" reports were a clarity problem (the
  server judged a rewound state the player could not see), not wrong
  verdicts [6].
- **Overwatch**: "favor the shooter" by default, with exceptions where the
  victim's defensive ability wins (from the 2016 developer update, Tim Ford
  and Philip Orwig; **only secondary sources read**, no transcript) [7].

### 3. The client claims the hit, the server checks it ("client-side hit detection")

- **Hunt: Showdown** [8]: the client says it hit; the server's hit validation
  checks the claim against its history of the world, matched to the delay at
  which that client sees it: position, aim, weapon, ammunition, within
  tolerances. "The bigger your latency [...] the further back in time" the
  check may go, with a hard cap of 800 ms. Crytek lists the two alternatives
  and why they rejected them: trust the server (you lead by your latency), or
  trust the target (you lead by both latencies, hits become inconsistent).
  Desync between client and server makes honest shots look like cheating, so
  the tolerances trade false refusals against exploits.
- **Hunt, 2024** [9]: most refused hits came from shooters who had already
  died on the server. A window of "roughly 800 ms" let such shots count; it
  became **75 ms after death, whatever the connection**, for guns and melee.
  This is the "trade window": how long a dead player can still land a hit.
- **Battlefield 3 and 4**: described by players as client-side hit
  detection; **no DICE source found** [10].
- **Halo: Reach** (Aldridge, GDC 2011, "I Shot You First"): a third-party
  summary describes the client telling the server what it aimed at and the
  server checking for a clean shot; **primary source not read** [11].

### 4. Favor the target, or the stable connection

- **Rainbow Six Siege, 2017** [12]: shots are validated on the server, which
  holds each player as a "ghost" half a ping behind. Stated aim: favor the
  player with the faster, more stable connection. Above about 100 to 140 ms
  the server runs extra validation steps; around 400 to 500 ms almost every
  hit is refused. Once dead on the server, a player's actions are refused.
  Ubisoft explains peeker's advantage as depending on the victim's connection,
  not the peeker's.

### 5. Decide per shot: compensate only when it does no harm

- **Advanced lag compensation**, Lee and Chang [13]: a shot is compensated
  "if and only if" it does not cause a shot behind cover, whatever the
  shooter's latency. Their 2017 paper on "shot around a corner" reports a
  250 ms compensation limit as reasonable for a movement speed of 4 m/s
  (from the abstract; full text not read).

### 6. No server: everyone plays the same inputs (rollback)

Not a hit rule as such: with rollback (step 5 of this project), every machine
ends with the same game, so there is one truth. The cost moves elsewhere: a hit
can appear late, or appear and then be taken back when the opponent's real keys
arrive.

### 7. Other families (Liu, Xu and Claypool's taxonomy)

The ACM Computing Surveys taxonomy [14] sorts over 80 papers into eleven
techniques in four groups. Besides rewinding time and prediction, those that
touch hits: **time delay** (delay everyone to the slowest player, so all see
the same moment late), **latency exposure** (show the player their latency),
**attribute scaling** (for example larger hit areas when latency is high).

## The numbers that frame "peeker's advantage"

Riot [5] counts how much longer a peeker has to react than the player holding
the angle: about 141 ms before their work, 40 ms less with 128-tick servers and
a 35 ms ping target, and about 71 ms in total at 144 frames per second. In their
playtests a 10 ms change in that advantage was noticeable to skilled players,
and gunfights often came down to 20 to 50 ms.

## What this project can test

Every family above can be built on this project's simulation, because every
machine's view is known exactly at every tick. Steps 9 to 11 built all six rows
below (rollback in step 5), as the hit rules `present`, `rewind`, `claim`,
`threshold` and `per_shot`:

| Rule | Who it favors | Knob |
|---|---|---|
| Server present, no rewind | the target, and low latency | none |
| Rewind, capped | the shooter, up to the cap | rewind limit: 0 ms (= no rewind) to 1 s |
| Client claim with tolerance, trade window | the shooter, more | tolerance, trade window |
| Rewind only for low pings (Siege) | the stable connection | latency threshold |
| Per-shot rewind (Lee and Chang) | the shooter, unless it shoots behind cover | cover test |
| Rollback | nobody: one game, hits late or taken back | input delay, rollback limit |

The rewind limit alone sweeps from "favor the stable connection" (0) to "favor
the lag" (Hunt's former 800 ms and beyond): the CS2 versus Hunt question the
user asked about.

## What the measures showed

What steps 9 to 13 measured, set against each claim above. The duels are
played by bots in three arenas (`peek`: one player peeks a corner, the other
holds still; `crossing`: one runs between two walls, the other holds; `walls`:
both hunt), with prediction unless stated, at 5% loss, 8 seeds, both seat
orders. The numbers come from the current data in `docs/data` (steps 9 to 11,
printed by `scripts/hit_table.py` and `scripts/rule_table.py`; step 13, the
peeker's advantage in ms, printed by `scripts/peek_table.py`) and, for the
duels at 0 ms, from the commands in the [journal](../journal.md) entry of step
12, task 4. Some older journal entries give numbers from before the
corrections of 2026-12-19; the data here is the current one. "Reasoning" marks
what was explained but not measured separately. These are bots in a 2D model,
not the games: a verdict says whether the model behaves as the claim says, not
whether the game does.

- **Bernier: judged in the present, aiming at a player "is almost assured to
  miss" [1]. Agrees, for a moving target.** In `crossing` at 30/200, 99%
  (67/68) of the 30 ms player's seen hits and 100% (278/278) of the 200 ms
  player's are refused; even at 30/30, 97% (167/172). On a target standing still (`peek`)
  only 0 to 4% are: the past and the present are the same place.
- **Valve: with a rewind, "you can be hit after taking cover", and it "can't
  be solved in general" [2]. Agrees.** With a rewind of up to 1,000 ms, every
  hit on the runner in `crossing` landed with their whole circle behind the
  wall on their own screen: 205 of 205 and 206 of 206 at 30/200. The video
  (`docs/media/step12-disputed.mp4`) shows one: Blue is hit 216 ms after
  reaching cover. No rule tried removes both errors: each picks who pays.
- **CS2's 200 ms rewind limit (third-party guides, not confirmed by Valve)
  [4]. Cannot be tested; the measure shows what such a limit means.** How far
  back a shot must go is the round trip plus about 83 ms (the server's 2-tick
  buffer, 3 ticks of interpolation and tick boundaries): a median of 133 ms
  for the 30 ms player and 300 ms for the 200 ms player. So a 200 ms limit
  covers 30 ms and never 200 ms (327 of 327 seen hits still refused in
  `crossing`); the 100 ms player sits at the edge (87%, 40 of 46, refused at
  200 ms, none at 300 ms). A limit in ms stands for a different ping in each
  game, depending on what the game adds to the round trip.
- **Hunt: client claims checked against the server's past, capped at 800 ms
  [8]. Agrees, with nothing to check here.** No shot in the data went back
  more than 317 ms, so the cap never cut. Of every claim in the step 11 data,
  2 were refused, and the largest gap between a claimed place and the server's
  history was 3 px: an honest client of a deterministic game shows the
  server's own states, so `claim` played as `rewind` without a limit, plus
  trades. Crytek's warning that desync makes honest shots look like cheating
  cannot be tested: this model has no desync to cause it.
- **Hunt's trade window: 75 ms after death "whatever the connection", down
  from about 800 ms [9]. Differs: a fixed window does not treat connections
  the same.** Played as 66 ms (whole ticks). The window counts on the server,
  and the 200 ms player's shot needs about 100 ms more to reach it
  (reasoning). In `peek` at 30/200 the 30 ms player traded 113 times and the
  200 ms player 8; at 300 ms, 122 and 170. In `walls` it goes the other way
  (308 trades for the 200 ms player, 120 for the 30 ms one at 66 ms), not
  explained. The old long window agrees with Crytek's reason to shorten it:
  from 300 ms on, both players score in nearly every round of `walls` (735 and
  737 points of 738).
- **Siege: compensate only up to about 100 to 140 ms of ping, to favor the
  stable connection [12]. Agrees, as simplified here.** The rule `threshold`
  rewinds only players whose measured round trip is at most 140 ms (133 ms in
  whole ticks; 30, 100 and 200 ms measure 50, 116 and 216). At 30/200 it gives
  exactly the numbers of `rewind` 200 ms; at 100/200 it compensates the 100 ms
  player however deep the rewind (in `crossing`, 0% of their seen hits
  refused, against 87% under `rewind` 200 ms). Siege's extra validation steps
  above the threshold, and its near-total refusal at 400 to 500 ms, were not
  modelled.
- **Lee and Chang: compensate a shot "if and only if" it causes no shot behind
  cover [13]. Differs in two ways.** At 30/30 the rule `per_shot` lowers hits
  behind cover from 47% (97/206) to 30% (45/151), for 26% of seen hits
  refused. But (1) it cannot prevent hits behind cover that come without any
  rewind: a predicted target is ahead of the server on their own screen, so at
  30/200 the 200 ms runner took 8 hits of 8 behind cover, as under `present`
  (7 of 7); and (2) a line of sight is blocked both ways, so it also sends
  back shots whose shooter was not yet in sight on the target's screen: in
  `peek` it rewound 199 of the 30 ms player's 592 hits, not 592. The holder
  stands still there, so no verdict changed; against a holder who moves it
  would refuse the peeker (not played). Their 250 ms limit for 4 m/s was not
  tested.
- **Riot: the peeker gets about 71 to 141 ms more to react than the holder,
  and part of it is not ping: 128-tick servers and 144 frames per second cut
  it [5]. Agrees, measured in step 13.** In `peek`, the holder's screen first
  shows the peeker this much later than the peeker's screen shows the holder
  (median of every round, 5% loss): with prediction 116 ms at 30/30, 250 ms at
  150/150 and 300 ms at 200/200; with rollback 0 ms at equal pings; with naive
  0 ms. Prediction's advantage is the peeker's one way + the server's buffer
  + the holder's one way + the interpolation, to within one tick; on a
  perfect network it is exactly buffer + interpolation, 83 ms with the
  defaults (2 and 3 ticks), and each tick of either adds 16.7 ms, as Riot's
  point about tick rate says. The bots react after 150 to 300 ms: 50 ms of
  advantage gives the peeker 80% of rounds (215/270), 116 ms all of them
  (286/286). The game runs at a fixed 60 ticks per second with no frame rate,
  so Riot's 128-tick and 144 fps figures have no counterpart here.
- **Ubisoft: peeker's advantage depends on the victim's connection, not the
  peeker's [12]. Differs under prediction, measured in step 13.** At 30 ms
  peeker / 200 ms holder and at 200 ms peeker / 30 ms holder the advantage is
  the same, 216 ms: each ping counts once. Under naive it is the victim's
  connection that counts, but relative to the peeker's (+83 ms against a
  200 ms holder, -83 ms for a 200 ms peeker). Under rollback the low-ping peer
  is 33 ms behind either way, because time sync makes it wait (0 ms with time
  sync off). Siege's own model (ghosts half a ping behind) was not built.
- **Rollback: one truth, hits late or taken back (section 6). Agrees, with a
  cost not named above.** No hit was taken behind cover, and rounds stay even
  (576 and 586 of 1,103 in `peek` at 30/200). But 17 to 27% of what each
  screen showed on target was refused in `peek` and `crossing`: a key is
  played 2 ticks after it is pressed, and a moving target has moved on
  (reasoning).

Not compared: CS2's sub-tick timing, VALORANT's per-region limits, Riot's
finding on clarity [6], Overwatch's exceptions [7], and the other families of
section 7.

## Sources

1. Y. Bernier, *Latency Compensating Methods in Client/Server In-game Protocol
   Design and Optimization*, Valve, GDC 2001.
   https://developer.valvesoftware.com/wiki/Latency_Compensating_Methods_in_Client/Server_In-game_Protocol_Design_and_Optimization
2. Valve Developer Community, *Source Multiplayer Networking* (sections
   "Entity interpolation" and "Lag compensation").
   https://developer.valvesoftware.com/wiki/Source_Multiplayer_Networking
3. Valve Developer Community, *Lag Compensation* (via search summary; the page
   refused automated reading).
   https://developer.valvesoftware.com/wiki/Lag_Compensation
4. Counter-Strike 2 release notes, 6 and 12 November 2024, as reported by
   https://dotesports.com/counter-strike/news/counter-strike-2-nov-6-patch-notes-defuse-bug-fixed-lag-compensation-and-bullet-hit-feedback
   and https://www.hltv.org/news/40200/lag-compensation-change-headlines-cs2-update
5. M. deWet and D. Straily, *Peeking into VALORANT's Netcode*, Riot Games,
   28 July 2020. https://www.riotgames.com/en/news/peeking-valorants-netcode
6. K. Lee, *The State of Hit Registration*, VALORANT dev blog.
   https://playvalorant.com/en-us/news/dev/the-state-of-hit-registration/
7. Overwatch developer update on netcode, 2016 (video):
   https://youtube.com/watch?v=vTH2ZPgYujQ ; coverage:
   https://kotaku.com/overwatchs-low-tick-rate-can-be-a-problem-1778708854
8. Crytek, *The State of Hit Registration in Hunt*, 5 February 2019.
   https://www.huntshowdown.com/news/the-state-of-hit-registration-in-hunt
9. Crytek, *Hit Validation and Trade Window Improvements*, 2024, mirrored at
   https://devtrackers.gg/hunt-showdown/p/c1ce37ec-hit-validation-and-trade-window-improvements
10. EA forum thread on Battlefield 4 latency compensation (players, not DICE).
    https://forums.ea.com/discussions/battlefield-franchise-discussion-en/how-does-bf4-determine-ping-and-latency-compensation/6172779
11. GDC session summary, *Halo networking* (Wolfire, 2011).
    https://wolfire-blog.appspot.com/2011/03/GDC-Session-Summary-Halo-networking
12. Ubisoft, *Dev Blog: Ping Abuse, Peeker's Advantage and Next Steps*,
    18 October 2017.
    https://www.ubisoft.com/en-us/game/rainbow-six/siege/news-updates/1su64agGqZZQWb0mBeJUem/dev-blog-ping-abuse-peekers-advantage-and-next-steps
13. S. W. K. Lee and R. K. C. Chang, *On "Shot Around a Corner" in First-Person
    Shooter Games* (2017) and *Enhancing the Experience of Multiplayer Shooter
    Games via Advanced Lag Compensation* (2018).
    https://research.polyu.edu.hk/en/publications/on-shot-around-a-corner-in-first-person-shooter-games/
    and the thesis https://theses.lib.polyu.edu.hk/handle/200/9783
14. S. Liu, X. Xu and M. Claypool, *A Survey and Taxonomy of Latency
    Compensation Techniques for Network Computer Games*, ACM Computing Surveys
    54(11s), 2022. https://web.cs.wpi.edu/~claypool/papers/lag-taxonomy/
