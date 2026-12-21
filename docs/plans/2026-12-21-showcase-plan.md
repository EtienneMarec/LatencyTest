# Step 8, the showcase: implementation plan

Step 8 of the original plan, postponed on 2026-12-18 and taken up on
2026-12-21, after steps 9 to 16. It asks for a one-page README (the problem,
the methods, the charts, the limits, what to do next) and a 30-second split
screen video. The CV line is left to the user.

Choices made with the user on 2026-12-18 and kept: the README stays a project
README that presents a little (the real showcase will be on the user's GitHub
Pages, not in the repository); the video shows the methods side by side with
the same keys and the same network seed. Chosen on 2026-12-21 (Claude's
proposal, approved): the video is a 2×2 grid with adaptive as the fourth
method; the long step table and the full command reference leave the README
for their own pages.

Rules for every task, as before: one commit per task, message in English,
imperative, no AI attribution; numbers come from the CSVs, not from older
journal entries; no measure changes (every file in `docs/data` stays byte for
byte); nothing pushed without the user's approval.

## Task 1: the showcase numbers

`scripts/showcase_table.py` prints, as Markdown, one row per method at the
target conditions (150 ms round trip, 5% loss, 10 ms jitter), random bots,
means over seeds 1 to 8, as the step 7 charts count them:

- your keys on your screen (`own_mean_ms`);
- the opponent's keys on your screen (`opp_mean_ms`);
- opponent jumps per match, both screens (`opp_jumps`), and their mean size;
- corrections or rollbacks per match;
- mean work per tick of a player's machine (`step7-timing.csv`, all replayed
  ticks; times change from run to run).

Naive, prediction and rollback (delay 2) come from `step7-grid.csv`; adaptive
from `step16-network.csv`. That file has no row for the default guess budget
5: at 150 ms budgets 5 and 6 both give delay 0, so the script reads budget 6
with smoothing 3 and says so. Check: run `latency_delay_tool --method
adaptive` with its defaults at 150 ms, 5%, seeds 1 to 8, and compare with the
budget 6 rows; prediction's row must match between the two CSVs. Adaptive has
no timing (the timing run covers the step 7 methods only): the cell says so.

## Task 2: the video

**Refinements** (see the journal, step 8, task 2): random bots stay against
the walls (0-0 after 20 s), so the video uses aiming bots, a new
`latency_app --aim` approved by the user. Shared keys taken from the game
without network made adaptive leave the match, so, with the user's approval,
each game has its own bots looking at its own screens: the keys differ by
method, and each game is `latency_delay_tool --aim`'s match (final scores
checked against `server_hits`). The still is tick 420.

Two runs of `latency_app --compare --frames <dir> --ticks 1800` at the target
conditions, bullets, random bots, the same seed: `--left naive --method
prediction`, then `--left rollback --method adaptive`. Random bots press the
same keys whatever the method, so the four screens play the same keys; the
two server methods share their network luck, rollback and adaptive have their
own link. ffmpeg stacks the two runs into a 2×2 grid at 60 frames per second:
`docs/media/step8-methods.mp4`, about 30 s, and one still frame,
`docs/media/step8-methods.png`, for the README (GitHub does not play a video
from the repository inside a README). Check: the two runs' frames line up
(same tick count, Blue's own circle in the same place on the naive and
prediction screens once the delay is taken into account); the file stays
small (a few MB at most). The commands go in the journal.

## Task 3: the one-page README

In this order:

1. The question and the four methods, as now.
2. The still frame, linking to the video.
3. The table of task 1, with two sentences on what it shows.
4. The delay chart (`step7-delay.png`).
5. Hit registration, shortened: the 30/200 table and the finding, with links
   to the full section's content.
6. Limits: one machine (UDP between two processes on one PC, no internet
   path); bots, not people; a tiny game (a rollback of 8 ticks costs about
   0.4 µs here, a real game's state costs far more); a simulated network
   (independent losses, bursts and stalls as modelled in step 14).
7. What I would do next.
8. Build, and the three or four most used commands.

The step table with every proof moves to `docs/steps.md`, unchanged apart from
step 8's row; the full command reference moves to `docs/usage.md`. The README
links to both. Nothing is lost: every number and command now in the README is
in one of the three files.

## Task 4: the rest of the documentation

Step 8's row in `docs/steps.md`; a journal entry for step 8 (what was made and
how); `CLAUDE.md` (the README is short, commands live in `docs/usage.md`);
the relay handoff.

## Done

All four tasks on 2026-12-21: 3d2ccdd (this plan), 959b5c1 (task 1),
f0f6bad and 03ac535 (task 2), dfe26a5 (task 3), then task 4. The journal
entries "step 8, task 1" to "step 8 done" tell what was checked.
