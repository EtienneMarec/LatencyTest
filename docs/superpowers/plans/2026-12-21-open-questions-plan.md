# Step 8's open questions: implementation plan

Step 8 (the showcase) left three questions in the journal (entries "step 8
done", "adaptive drops two keys a match with slow bullets" and "the window
shows each peer's own delay"). The user asked on 2026-12-21 to take up all
three, and to rewrite the README's first-person section.

Rules for every task, as before: one commit per task (two where said),
message in English, imperative, no AI attribution; numbers come from runs,
not from older journal entries; every file in `docs/data` stays byte for
byte, except the step 16 files in task 2, with the user's approval; nothing
pushed without the user's approval. Each task ends with its proof and waits
for the user's approval before the next.

## Task 1: why smoothing adds jumps with random bots and removes them in duels

The facts (step 8, task 1; step 16): at 150 ms, smoothing over 3 ticks takes
adaptive's opponent jumps from about 300 to 566 a match with random bots, but
from 308 to 54 per player and match in duels.

What is already known from the code:

- `Session::measure_screen` counts a jump when a circle moves more than
  2 steps (`2 * kPlayerSpeed`) between two frames.
- `RollbackPeer::glide` spreads a correction of gap g over 3 ticks: the
  circle moves its own step plus about g/3 a tick. Without smoothing, a gap
  above about 1 step is one jump; with it, a gap below about 3 steps is no
  jump at all, and a gap above it can be up to 3 jumps (fewer when a new
  correction restarts the glide).

Hypothesis to test: the two kinds of bots make corrections of different
sizes. Random bots change direction often and far ahead of the guess, so
their gaps are mostly above 3 steps (each one turns into 2 or 3 jumps);
duellists' gaps are mostly between 1 and 3 steps (each one disappears).

Work: write the size of every correction gap (before smoothing) for both
kinds of bots at 150 ms and 5% loss, seeds 1 to 8, with a temporary or
opt-in output that changes no CSV; count, from those gaps and the rule
above, how many jumps smoothing should leave; compare with the counted
jumps.

Proof: the count predicted from the gaps matches the measured jumps for both
kinds of bots (within a few percent), or the hypothesis is wrong and the
journal says what was found instead. No change to the game, the methods or
the data. Journal entry; if the answer fits in a line, the README's
adaptive sentence and step 16's row in `docs/steps.md` say it.

## Task 2: adaptive lowers its delay without losing keys

Today, with slow bullets, adaptive lowers its delay once, at 1 s, from 2 to
0 at the target conditions: the keys pressed in the 2 next ticks are never
played (test in `tests/adaptive_test.cpp`). With instant shots it only
changes during a round-start freeze, where nothing is lost: that path stays
as it is.

Proposed rule (to confirm by measure): with slow bullets, after the first
second, lower the delay **one tick at a time, and only at a tick whose keys
repeat the previous tick's keys**. The dropped keys are then a copy of keys
that are played, so nothing the player did is lost, and both peers still
play the same inputs (no tick is given other keys than the ones it first
had). Raising stays as it is (it repeats keys and loses none).

Risk: keys must be strictly equal, aim included, and the aiming bots may
change their aim at every tick, so the delay might take long to come down.
The first measure is how long the drop takes with random, aiming and
duelling bots. If it is too long (more than a few seconds), stop and bring
the numbers to the user before choosing between: comparing the aim only when
fire is pressed (the game ignores it otherwise), or accepting a later
change.

Proof:

- The existing test is turned around: with a key that changes at every tick
  except where it repeats, every distinct key is played; the delay reaches
  its target; both peers' hashes stay equal.
- All four builds without a warning, `ctest` passes on all four presets.
- `scripts/measure.py` remakes the data: every file stays byte for byte
  except `step16-network.csv` and `step16-duels.csv`, and in those only the
  slow-bullet rows (to check by diff). The new step 16 references go in the
  journal and the handoff note. Same hashes over UDP with
  `scripts/udp_proof.ps1 -Network "--method adaptive --weapon bullets"`.

Commits: the rule and its test; then the remade data with the numbers that
moved in `docs/steps.md`, the README's table (adaptive's row, if its matches
are slow-bullet ones) and the journal.

## Task 3: the windows with the current delay

a. **The online window.** `latency_app --udp` (the window of a real-UDP
match) prints `peer.input_delay()` in its status line, which since f598ddf
is the current delay, but nobody looked at it. Start two windows on this PC,
both with bots and `--method adaptive`, take a screenshot of each after 2 s
(PowerShell screen capture, no code change), and check that the line reads
`delay 0` after starting at 2. Proof: the two images, described in the
journal (not committed unless the user wants them).

b. **The step 8 video.** Its status lines still print `delay 2` under
adaptive, and after task 2 adaptive's match with aiming bots and bullets is
not the same any more. Remake `docs/media/step8-methods.mp4` and
`step8-methods.png` with the commands in the journal (step 8, task 2).
Proof: each view's title shows its own delay (adaptive: 2, then 0 after its
change); the final scores equal `server_hits` of seed 1 with aiming bots at
150 ms and 5% in `step7-grid.csv` and the new `step16-network.csv`; the
numbers given in `docs/steps.md` (row 8) and the journal follow.

## Task 4: the README without the first person

"What I would do next" becomes an impersonal section ("Next steps"), each
item said as the work, not as the author's wish; "Limits" is checked for
the same. The list follows tasks 1 to 3: the adaptive item goes away if
task 2 is done, and what is still open is said (playing by hand, two
machines on different networks, a heavier state). Proof: no first-person
word left in the README (`I`, `my`, `me`, `we`, `our`), every link and
anchor still resolves, the page stays at about 120 lines.

## Task 5: closing

Journal entry "open questions done", plan marked done, handoff note and
`CLAUDE.md` (new step 16 references if task 2 changed them).

## Done

All five tasks, on 2026-12-21:

- Task 1 (37e8bd0): explained, in part; the cross prediction failed and the
  journal says so.
- Task 2 (df2d0e6, 1989b03): the rule kept as proposed; the risk did not
  happen (the delay drops at ticks 61 to 63 with both kinds of bots).
- Task 3 (52ab1c2, a20c428): the UDP window forced rollback, fixed; checked
  with its own end images, not screen captures. The video is remade.
- Task 4 (d0e0aba): "Next steps", no first-person word left.
- Task 5: this section and the journal. `CLAUDE.md` names no hashes, so it
  did not change; the new reference is in the journal.
