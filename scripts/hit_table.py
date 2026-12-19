"""Print the step 9 proof table from docs/data/step9-hits.csv, as Markdown.

For each method and duel arena, at the given loss: the share of the hits a
player saw on their screen that the real game refused, and the share of the
hits they took while their whole circle was behind a wall on their screen.
30/30 pools both players; 30/200 splits the 30 ms and the 200 ms player.
All seeds are summed before dividing.

    python scripts/hit_table.py [--loss 5] [--csv docs/data/step9-hits.csv]
"""

import argparse
import csv
from collections import defaultdict
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
METHODS = ["naive", "prediction", "rollback"]
ARENAS = ["peek", "crossing"]
# (label, this player's round trip, the opponent's)
PLAYERS = [("30/30", "30", "30"), ("30 vs 200", "30", "200"), ("200 vs 30", "200", "30")]


def share(part, whole):
    if whole == 0:
        return "-"
    return f"{100.0 * part / whole:.0f}% ({part}/{whole})"


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--loss", default="5")
    parser.add_argument("--csv", default=str(ROOT / "docs" / "data" / "step9-hits.csv"))
    args = parser.parse_args()

    totals = defaultdict(lambda: defaultdict(int))
    with open(args.csv, newline="") as file:
        for row in csv.DictReader(file):
            if row["loss_percent"] != args.loss:
                continue
            key = (row["method"], row["arena"], row["rtt_ms"], row["opp_rtt_ms"])
            for field in ("shots_seen_hit", "seen_refused", "hits_taken", "hits_behind_cover"):
                totals[key][field] += int(row[field])

    print(f"Loss {args.loss}%, seeds 1 to 8 summed.\n")
    print("| Method | Arena | Player | Seen hits refused | Hits taken behind cover |")
    print("|---|---|---|---|---|")
    for method in METHODS:
        for arena in ARENAS:
            for label, rtt, opponent in PLAYERS:
                t = totals[(method, arena, rtt, opponent)]
                print(f"| {method} | {arena} | {label} | "
                      f"{share(t['seen_refused'], t['shots_seen_hit'])} | "
                      f"{share(t['hits_behind_cover'], t['hits_taken'])} |")


if __name__ == "__main__":
    main()
