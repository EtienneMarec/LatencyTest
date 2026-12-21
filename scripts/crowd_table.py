"""Print the step 19 tables, as Markdown, from docs/data/step19-cost.csv and
docs/data/step7-timing.csv.

A heavier game costs more per tick: how many frames of a real match would
run over a 60 Hz frame (16.7 ms)? The heavier game is bench::World, the game
plus N bodies that bump into each other.

Cost, from `latency_bench --crowd` (one Release build on one PC; the times
change from run to run): a tick (play it and save the world) and a rollback
of each depth (restore, then play and save every tick again).

Frames, from the step 7 grid's rollback matches (input delay 2, limit 8,
both peers, seeds 1 to 8, random and aiming bots): how many frames played 0,
1, 2... ticks again. These counts are the same at every run; only their
times change. A simulated match does not depend on how long the computer
takes, so a match with the crowd plays the same frames: each frame's work is
a tick, plus a rollback of depth d if it went back d ticks. A frame that
waits at the rollback limit is counted as a tick, which it is not: a little
more work than there is.

    python scripts/crowd_table.py [--loss 5]
"""

import argparse
import csv
from collections import Counter, defaultdict
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
COST = ROOT / "docs" / "data" / "step19-cost.csv"
TIMING = ROOT / "docs" / "data" / "step7-timing.csv"
FRAME_US = 1_000_000 / 60
CROWDS_SHOWN = [1024, 1536, 1792, 2048, 2560, 3072, 4096]


def read_cost(path=COST):
    """Mean µs by crowd, then by depth (0 is a normal tick)."""
    cost = defaultdict(dict)
    with open(path, newline="") as file:
        for row in csv.DictReader(file):
            cost[int(row["crowd"])][int(row["replayed_ticks"])] = float(row["mean_us"])
    return dict(cost)


def read_frames(loss, path=TIMING):
    """Frames by depth played again, by round trip: rollback, both peers."""
    frames = defaultdict(Counter)
    with open(path, newline="") as file:
        for row in csv.DictReader(file):
            if (row["method"] == "rollback" and row["machine"] != "server"
                    and row["replayed_ticks"] != "all" and int(row["loss_percent"]) == loss):
                frames[int(row["rtt_ms"])][int(row["replayed_ticks"])] += int(row["ticks"])
    return dict(frames)


def frame_us(cost, crowd, depth):
    by_depth = cost[crowd]
    return by_depth[0] + (by_depth[depth] if depth > 0 else 0.0)


def deepest_fit(cost, crowd):
    """The deepest rollback whose frame fits in 16.7 ms; -1 if a tick alone
    does not."""
    fitting = [depth for depth in cost[crowd] if frame_us(cost, crowd, depth) <= FRAME_US]
    return max(fitting) if fitting else -1


def over_budget(cost, crowd, frames):
    """The share of frames above 16.7 ms, in %."""
    late = sum(count for depth, count in frames.items() if frame_us(cost, crowd, depth) > FRAME_US)
    return 100 * late / sum(frames.values())


def longest_frame(cost, crowd, frames):
    return max(frame_us(cost, crowd, depth) for depth, count in frames.items() if count > 0)


def depth_quantile(frames, share):
    """The depth below which `share` of the frames that rolled back fall."""
    rolled = sorted((depth, count) for depth, count in frames.items() if depth > 0)
    total = sum(count for _, count in rolled)
    seen = 0
    for depth, count in rolled:
        seen += count
        if seen >= share * total:
            return depth
    return 0


def table(header, rows):
    print("| " + " | ".join(header) + " |")
    print("|" + "---|" * len(header))
    for row in rows:
        print("| " + " | ".join(str(cell) for cell in row) + " |")
    print()


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--loss", type=int, default=5, choices=[0, 1, 5, 10])
    arguments = parser.parse_args()
    cost = read_cost()
    frames = read_frames(arguments.loss)

    print("Cost of a tick and of going back, by bodies beside the game")
    print()
    rows = []
    for crowd in sorted(cost):
        fit = deepest_fit(cost, crowd)
        rows.append([f"{crowd:,}", f"{cost[crowd][0] / 1000:.3f}",
                     f"{cost[crowd][8] / 8 / 1000:.3f}", f"{cost[crowd][8] / 1000:.2f}",
                     "none" if fit < 0 else (f"{fit}+" if fit == max(cost[crowd]) else fit)])
    table(["bodies", "tick (ms)", "per tick played again (ms)", "going back 8 (ms)",
           "deepest rollback in 16.7 ms"], rows)

    print(f"Ticks played again per frame, rollback matches of the step 7 grid, "
          f"{arguments.loss}% loss")
    print()
    rows = []
    for rtt in sorted(frames):
        counts = frames[rtt]
        total = sum(counts.values())
        rolled = total - counts[0]
        rows.append([rtt, f"{total:,}", f"{100 * rolled / total:.2f}",
                     depth_quantile(counts, 0.5) if rolled else "-",
                     depth_quantile(counts, 0.99) if rolled else "-",
                     max(depth for depth, count in counts.items() if count > 0)])
    table(["round trip (ms)", "frames", "rolled back (%)", "median depth", "p99 depth",
           "deepest"], rows)

    shown = [crowd for crowd in CROWDS_SHOWN if crowd in cost]
    print(f"Frames above 16.7 ms (% of all frames), {arguments.loss}% loss")
    print()
    rows = [[rtt] + [f"{over_budget(cost, crowd, frames[rtt]):.2f}" for crowd in shown]
            for rtt in sorted(frames)]
    rows.append(["deepest that fits"] + [deepest_fit(cost, crowd) for crowd in shown])
    table(["round trip (ms)"] + [f"{crowd:,}" for crowd in shown], rows)

    print(f"The longest frame (ms), {arguments.loss}% loss")
    print()
    rows = [[rtt] + [f"{longest_frame(cost, crowd, frames[rtt]) / 1000:.1f}" for crowd in shown]
            for rtt in sorted(frames)]
    table(["round trip (ms)"] + [f"{crowd:,}" for crowd in shown], rows)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
