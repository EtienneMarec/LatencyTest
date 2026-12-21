"""Print the step 16 tables, as Markdown, from docs/data/step16-network.csv and
docs/data/step16-duels.csv.

Settings: prediction; rollback with a fixed input delay d of 0 to 3 ticks;
adaptive with a guess budget b of 0 to 3 or 6 ticks (its delay: the one-way
trip it measures minus b, from 0 to 6) and smoothing s over 0, 3 or 6 ticks.
All with 5% loss and the target jitter.

Random bots, per round trip: the delay each peer ended with, the median time
a key takes to show on its presser's screen, the opponent jumps per match
(both screens) and their mean size, and how far a glide showed the opponent
from their place (median, then the largest of any match). Means over seeds 1
to 8 and both kinds of bots.

Duels, per pair of round trips: the delay, the seen hits refused (shots the
shooter's screen showed on target that the game judged a miss), hits taken
behind cover, and opponent jumps per player and match. Sums over peek,
crossing and walls, seeds 1 to 8 and both players; 30/200 pools both ways.

    python scripts/adaptive_table.py
"""

import csv
import statistics
from collections import defaultdict
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
NETWORK = ROOT / "docs" / "data" / "step16-network.csv"
DUELS = ROOT / "docs" / "data" / "step16-duels.csv"


def read(path):
    with open(path, newline="") as file:
        return list(csv.DictReader(file))


def setting(row):
    method = row["method"]
    if method == "prediction":
        rule = row.get("hit_rule")
        return f"prediction {rule}" if rule else "prediction"
    if method == "rollback":
        return f"rollback d{row['delay_ticks']}"
    return f"adaptive b{row['guess_budget_ticks']} s{row['smooth_ticks']}"


def group(rows, key):
    groups = defaultdict(list)
    for row in rows:
        groups[(key(row), setting(row))].append(row)
    return groups


def delays(rows):
    values = sorted({int(delay) for row in rows for delay in row["delay_end_ticks"].split()})
    return "-".join(str(value) for value in (values[0], values[-1])) if len(values) > 1 else \
        (str(values[0]) if values else "")


def mean(rows, column, digits=0):
    values = [float(row[column]) for row in rows if row[column] != ""]
    return f"{statistics.mean(values):.{digits}f}" if values else ""


def largest(rows, column):
    values = [float(row[column]) for row in rows if row[column] != ""]
    return f"{max(values):.0f}" if values else ""


def random_bots():
    rows = read(NETWORK)
    groups = group(rows, lambda row: int(float(row["rtt_ms"])))
    print("Random and aiming bots, one network for both players\n")
    for rtt in sorted({key for key, _ in groups}):
        print(f"{rtt} ms round trip\n")
        print("| setting | delay | own key ms | opp jumps | jump px | glide px (max) |")
        print("|---|---|---|---|---|---|")
        for (key, name), cell in groups.items():
            if key != rtt:
                continue
            glide = mean(cell, "glide_median_px", 1)
            print(f"| {name} | {delays(cell)} | {mean(cell, 'own_median_ms')} | "
                  f"{mean(cell, 'opp_jumps')} | {mean(cell, 'opp_jump_mean_px', 1)} | "
                  f"{glide + ' (' + largest(cell, 'glide_max_px') + ')' if glide else ''} |")
        print()


def pair_of(row):
    pair = sorted((int(float(row["rtt_ms"])), int(float(row["opp_rtt_ms"]))))
    return f"{pair[0]}/{pair[1]}"


def duels():
    rows = read(DUELS)
    groups = group(rows, pair_of)
    print("Duels\n")
    for pair in ["30/30", "30/200", "150/150", "200/200"]:
        print(f"{pair} ms\n")
        print("| setting | delay | seen hits | refused | behind cover | opp jumps |")
        print("|---|---|---|---|---|---|")
        for (key, name), cell in groups.items():
            if key != pair:
                continue
            seen = sum(int(row["shots_seen_hit"]) for row in cell)
            refused = sum(int(row["seen_refused"]) for row in cell)
            cover = sum(int(row["hits_behind_cover"]) for row in cell)
            print(f"| {name} | {delays(cell)} | {seen} | {100 * refused / seen:.1f}% | {cover} | "
                  f"{mean(cell, 'opp_jumps')} |")
        print()


if __name__ == "__main__":
    random_bots()
    duels()
