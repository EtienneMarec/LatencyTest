# Hit registration in shooters: how real games decide who hit whom

Reading notes for the next part of the project: instant shots ("hitscan") and
the ways a game can decide a hit when the shooter, the target and the server
each see a different moment. Gathered on 2026-12-18. Each fact names its
source; what could not be checked against a primary source says so.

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
directly at a player is "almost assured to miss" [1]. This is what this
project's prediction method does today.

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
machine's view is known exactly at every tick:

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
