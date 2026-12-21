"""Print the step 20 tables, as Markdown, from docs/data/step20-routes.csv.

Naive and prediction, --pace once and follow, 5% loss and the target jitter,
seeds 1 to 8, random and aiming bots (or one kind with --bots).

Route changes at 20 s, 50 to 200 ms and 200 to 50 ms, by period: before (5
to 20 s), then the first 5 s, the next 5 and the rest of the match. Delays
are the means of every key change shown in the period, both players; jumps
and keys missing are a second, per player.

Fixed round trips, whole matches, per match for both players: what following
costs when nothing changes.

    python scripts/pace_table.py [--bots random|aim]
"""

import argparse
import csv
from collections import defaultdict
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
DATA = ROOT / "docs" / "data" / "step20-routes.csv"
METHODS = ["naive", "prediction"]
PACES = ["once", "follow"]
PERIODS = [("5 to 20 s", 5, 20), ("20 to 25 s", 20, 25), ("25 to 30 s", 25, 30),
           ("30 s to the end", 30, 1000)]
COUNTS = ["opp_jumps", "own_jumps", "missing_inputs", "opp_holds", "server_waits",
          "server_skips", "opp_waits", "opp_steps"]


class Sums:
    """What a set of windows adds up to."""

    def __init__(self):
        self.seconds = 0.0  # Of match, summed over the matches.
        self.matches = set()
        self.delays = {"own": [0.0, 0], "opp": [0.0, 0]}
        self.counts = defaultdict(int)

    def add(self, row):
        self.seconds += float(row["window_s"])
        self.matches.add((row["seed"], row["bots"]))
        for prefix, total in self.delays.items():
            count = int(row[f"{prefix}_changes"])
            total[0] += count * float(row[f"{prefix}_mean_ms"])
            total[1] += count
        for name in COUNTS:
            self.counts[name] += int(row[name])

    def mean(self, prefix):
        """With the key changes seen: with every key missing, few or none are."""
        total, count = self.delays[prefix]
        return f"{total / count:.0f} ms" if count else "none seen"

    def seen(self):
        """Key changes of one player the other saw, a second."""
        return self.delays["opp"][1] / 2 / self.seconds

    def per_second(self, name):
        return self.counts[name] / 2 / self.seconds

    def per_match(self, name):
        return self.counts[name] / len(self.matches)


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--bots", choices=["random", "aim"])
    arguments = parser.parse_args()
    with open(DATA, newline="") as file:
        rows = [row for row in csv.DictReader(file)
                if arguments.bots is None or row["bots"] == arguments.bots]

    periods = defaultdict(Sums)
    matches = defaultdict(Sums)
    for row in rows:
        route = (int(row["rtt_from_ms"]), int(row["rtt_to_ms"]))
        key = (route, row["method"], row["pace"])
        matches[key].add(row)
        for name, begin, end in PERIODS:
            if begin <= float(row["window_start_s"]) < end:
                periods[(*key, name)].add(row)

    for route in [(50, 200), (200, 50)]:
        print(f"\nRound trip {route[0]} ms, then {route[1]} ms from 20 s, once / follow:\n")
        print("| method | period | own key delay | opponent's key delay | opponent's key changes "
              "seen/s | opponent jumps/s | keys missing/s |")
        print("|---|---|---:|---:|---:|---:|---:|")
        for method in METHODS:
            for name, _, _ in PERIODS:
                pair = [periods[(route, method, pace, name)] for pace in PACES]
                cells = [" / ".join(sums.mean("own") for sums in pair),
                         " / ".join(sums.mean("opp") for sums in pair),
                         " / ".join(f"{sums.seen():.1f}" for sums in pair),
                         " / ".join(f"{sums.per_second('opp_jumps'):.2f}" for sums in pair),
                         " / ".join(f"{sums.per_second('missing_inputs'):.2f}" for sums in pair)]
                print(f"| {method} | {name} | " + " | ".join(cells) + " |")

    print("\nFixed round trips, per match, once / follow:\n")
    print("| method | round trip | own key delay | opponent's key delay | opponent jumps "
          "| keys missing | server waits, skips (follow) | opponent waits, steps (follow) |")
    print("|---|---:|---:|---:|---:|---:|---:|---:|")
    for method in METHODS:
        for rtt in (50, 150, 200):
            pair = [matches[((rtt, rtt), method, pace)] for pace in PACES]
            follow = pair[1]
            print(f"| {method} | {rtt} ms | "
                  + " / ".join(sums.mean("own") for sums in pair) + " | "
                  + " / ".join(sums.mean("opp") for sums in pair) + " | "
                  + " / ".join(f"{sums.per_match('opp_jumps'):.1f}" for sums in pair) + " | "
                  + " / ".join(f"{sums.per_match('missing_inputs'):.1f}" for sums in pair)
                  + f" | {follow.per_match('server_waits'):.1f}, "
                  f"{follow.per_match('server_skips'):.1f} "
                  f"| {follow.per_match('opp_waits'):.1f}, {follow.per_match('opp_steps'):.1f} |")


if __name__ == "__main__":
    main()
