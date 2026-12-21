"""Print the step 18 tables, as Markdown, from docs/data/step18-routes.csv.

Two route changes at 20 s: the round trip goes from 50 to 200 ms, or from
200 to 50 ms (5% loss, the target jitter). Prediction, rollback (input delay
2) and adaptive (guess budget 5, smoothing 3) choosing its delay once or
following the round trip. Seeds 1 to 8, random and aiming bots (or one kind
with --bots).

By period: before the change (5 to 20 s; the first 5 s, where adaptive
chooses, aside), the 5 s after it, and the rest of the match. The key delays
are the means of every key change shown in the period, both players; the
jumps (the opponent's circle moving more than twice its speed) and the
frames frozen at the rollback limit are a second, per player; the keys the
server never got in time are per match.

By window, adaptive only: its delay at the end of each 5 s (mean of both
peers and every match), the frozen frames and the opponent's jumps a second,
per player, and the own key delay, once / follow.

    python scripts/route_table.py [--bots random|aim]
"""

import argparse
import csv
from collections import defaultdict
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
DATA = ROOT / "docs" / "data" / "step18-routes.csv"
ROUTES = [(50, 200), (200, 50)]
METHODS = [("prediction", ""), ("rollback", ""), ("adaptive", "once"), ("adaptive", "follow")]
LAST_WINDOW = 55.0
PERIODS = [("5 to 20 s", 5, 20), ("20 to 25 s", 20, 25), ("25 s to the end", 25, 1000)]


def read(bots):
    with open(DATA, newline="") as file:
        rows = list(csv.DictReader(file))
    return [row for row in rows if bots is None or row["bots"] == bots]


def label(method, adapt):
    return f"{method} {adapt}" if adapt else method


class Sums:
    """What a set of windows adds up to."""

    def __init__(self):
        self.seconds = 0.0  # Of match, summed over the matches.
        self.matches = set()
        self.own = [0.0, 0]
        self.opponent = [0.0, 0]
        self.jumps = 0
        self.frozen = 0
        self.missing = 0
        self.delay = [0.0, 0]

    def add(self, row):
        self.seconds += float(row["window_s"])
        self.matches.add((row["seed"], row["bots"]))
        for total, prefix in ((self.own, "own"), (self.opponent, "opp")):
            count = int(row[f"{prefix}_changes"])
            total[0] += count * float(row[f"{prefix}_mean_ms"])
            total[1] += count
        self.jumps += int(row["opp_jumps"])
        self.frozen += int(row["limit_waits"])
        self.missing += int(row["missing_inputs"])
        if row["delay_blue"]:
            self.delay[0] += int(row["delay_blue"]) + int(row["delay_red"])
            self.delay[1] += 2

    @staticmethod
    def mean(total):
        return total[0] / total[1] if total[1] else float("nan")

    def per_second(self, count):
        """Per player and second of match."""
        return count / 2 / self.seconds


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--bots", choices=["random", "aim"])
    arguments = parser.parse_args()
    rows = read(arguments.bots)

    periods = defaultdict(Sums)
    windows = defaultdict(Sums)
    for row in rows:
        route = (int(row["rtt_from_ms"]), int(row["rtt_to_ms"]))
        method = (row["method"], row["adapt"])
        start = float(row["window_start_s"])
        for name, begin, end in PERIODS:
            if begin <= start < end:
                periods[(route, method, name)].add(row)
        # A match can end a few ticks after 60 s: those go with the last 5 s.
        windows[(route, method, min(start, LAST_WINDOW))].add(row)

    for route in ROUTES:
        print(f"\nRound trip {route[0]} ms, then {route[1]} ms from 20 s:\n")
        print("| method | period | own key delay | opponent's key delay | opponent jumps/s "
              "| frozen frames/s | keys missing per match |")
        print("|---|---|---:|---:|---:|---:|---:|")
        for method in METHODS:
            for name, _, _ in PERIODS:
                sums = periods[(route, method, name)]
                print(f"| {label(*method)} | {name} | {Sums.mean(sums.own):.1f} ms "
                      f"| {Sums.mean(sums.opponent):.1f} ms | {sums.per_second(sums.jumps):.2f} "
                      f"| {sums.per_second(sums.frozen):.2f} "
                      f"| {sums.missing / len(sums.matches):.1f} |")

    for route in ROUTES:
        print(f"\nAdaptive by 5 s, {route[0]} then {route[1]} ms, once / follow:\n")
        print("| from | delay (ticks) | frozen frames/s | opponent jumps/s | own key delay |")
        print("|---:|---:|---:|---:|---:|")
        starts = sorted({start for (r, _, start) in windows if r == route})
        for start in starts:
            once = windows[(route, ("adaptive", "once"), start)]
            follow = windows[(route, ("adaptive", "follow"), start)]
            print(f"| {start:g} s{' to the end' if start == LAST_WINDOW else ''} "
                  f"| {Sums.mean(once.delay):.2f} / {Sums.mean(follow.delay):.2f} "
                  f"| {once.per_second(once.frozen):.2f} / {follow.per_second(follow.frozen):.2f} "
                  f"| {once.per_second(once.jumps):.2f} / {follow.per_second(follow.jumps):.2f} "
                  f"| {Sums.mean(once.own):.1f} / {Sums.mean(follow.own):.1f} ms |")


if __name__ == "__main__":
    main()
