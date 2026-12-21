"""Print the step 19 over-budget tables, as Markdown, from
docs/data/step19-budget.csv and docs/data/step19-cost.csv.

With a heavier game, a frame that goes back many ticks runs over 16.7 ms.
Two ways to go back less: a lower rollback limit (a peer that has played as
many ticks with guessed keys as the limit waits instead: a frozen frame), or
more input delay (keys reach the other peer before they are needed more
often, and the guesses cover fewer ticks, but each key waits longer on its
own screen).

Matches: `latency_delay_tool --budget`, rollback at 100, 150 and 250 ms
round trip, 5% loss, seeds 1 to 8, random and aiming bots, with the grid's
input delay and limit (2 and 8), lower limits or more delay. The frames each
went back are counted per match, both peers; with the cost of
`latency_bench --crowd` at N bodies, each frame's work is a tick plus a
rollback of its depth (scripts/crowd_table.py); a frozen frame is counted as
a tick, a little more work than it is. The key delays are the means over
every key change, both players. A frozen frame waits without playing a tick,
so the 60 s of a match last longer: frozen frames are a share of all frames,
the match's length is the frames a peer showed, and the opponent's jumps are
a second of that length, per player.

    python scripts/budget_table.py [--bots random|aim]
"""

import argparse
import csv
from collections import Counter, defaultdict
from pathlib import Path

import crowd_table

ROOT = Path(__file__).resolve().parent.parent
BUDGET = ROOT / "docs" / "data" / "step19-budget.csv"
CROWDS = [2560, 3072, 4096]
DEPTHS = range(1, 9)
FRAMES_PER_SECOND = 60


def read(bots=None, path=BUDGET):
    """By (round trip, delay, limit): the frames by depth, and the sums and
    counts the table needs."""
    cells = defaultdict(lambda: {"frames": Counter(), "matches": 0, "own": 0.0, "opponent": 0.0,
                                 "changes": 0, "waits": 0, "jumps": 0})
    with open(path, newline="") as file:
        for row in csv.DictReader(file):
            if bots is not None and row["bots"] != bots:
                continue
            cell = cells[(int(row["rtt_ms"]), int(row["delay_ticks"]),
                          int(row["rollback_limit"]))]
            back = {depth: int(row[f"frames_back_{depth}"]) for depth in DEPTHS}
            cell["frames"][0] += int(row["frames"]) - sum(back.values())
            cell["frames"].update(back)
            changes = int(row["changes"])
            # Means weighted by the key changes they are over.
            cell["own"] += float(row["own_mean_ms"]) * changes
            cell["opponent"] += float(row["opp_mean_ms"]) * changes
            cell["changes"] += changes
            cell["waits"] += int(row["limit_waits"])
            cell["jumps"] += int(row["opp_jumps"])
            cell["matches"] += 1
    return dict(cells)


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--bots", choices=["random", "aim"])
    arguments = parser.parse_args()
    cost = crowd_table.read_cost()
    cells = read(arguments.bots)
    for rtt in sorted({key[0] for key in cells}):
        print(f"Round trip {rtt} ms, 5% loss: frames above 16.7 ms (%) by bodies beside the game")
        print()
        header = (["delay", "limit", "own key delay (ms)", "opponent key delay (ms)",
                   "frozen (% of frames)", "match lasts (s)", "opponent jumps /s", "deepest"]
                  + [f"{crowd:,}" for crowd in CROWDS])
        print("| " + " | ".join(header) + " |")
        print("|" + "---|" * len(header))
        for (trip, delay, limit), cell in sorted(cells.items(), key=lambda item: (
                item[0][0], item[0][1] != 2, -item[0][2] if item[0][1] == 2 else item[0][1])):
            if trip != rtt:
                continue
            frames = cell["frames"]
            total = sum(frames.values())
            # Per player: both peers' frames are counted.
            seconds = total / FRAMES_PER_SECOND
            deepest = max(depth for depth, count in frames.items() if count > 0)
            over = [f"{crowd_table.over_budget(cost, crowd, frames):.2f}" for crowd in CROWDS]
            print("| " + " | ".join(str(cell_text) for cell_text in [
                delay, limit, f"{cell['own'] / cell['changes']:.1f}",
                f"{cell['opponent'] / cell['changes']:.1f}", f"{100 * cell['waits'] / total:.1f}",
                f"{seconds / (2 * cell['matches']):.1f}", f"{cell['jumps'] / seconds:.2f}",
                deepest] + over) + " |")
        print()
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
