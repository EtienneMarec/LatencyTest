"""Print the step 17 history tables, as Markdown, from
docs/data/step17-history.csv.

Every key message carries a player's latest ticks of keys: the history, 1, 2,
4 or 8 ticks (8 by default). Played at 150 ms round trip with the target
jitter, copies and reordering, losses of 0, 5 and 10% one by one, then 5% in
bursts of 2, 4 and 8 packets; seeds 1 to 8, random and aiming bots.

Naive and prediction share the server, which plays a missing key as the
player's previous one: per network and history, the keys missing per player
and match, and what a player sends a second on the wire. Then, for
prediction, the opponent's key delay (95th percentile, longest of any match)
and the corrections of the player's own screen per match.

Rollback and adaptive: a peer also sends again every key the other has not
acknowledged, so the history changes no match; per network, the bytes, the
opponent's key delay, rollbacks and the longest freeze.

    python scripts/history_table.py
"""

import csv
import statistics
from collections import defaultdict
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
DATA = ROOT / "docs" / "data" / "step17-history.csv"
HISTORIES = [1, 2, 4, 8]
NETWORKS = [("0", "1"), ("5", "1"), ("10", "1"), ("5", "2"), ("5", "4"), ("5", "8")]
# What the history changes; every other column of a match is compared.
HISTORY_COLUMNS = {"history_ticks", "up_wire_bytes_per_s", "down_wire_bytes_per_s"}


def network_name(network):
    loss, burst = network
    return f"{loss}% loss" if burst == "1" else f"{loss}%, bursts of {burst}"


def main():
    with open(DATA, newline="") as file:
        rows = list(csv.DictReader(file))
    cells = defaultdict(list)
    for row in rows:
        cells[(row["method"], (row["loss_percent"], row["burst_packets"]),
               int(row["history_ticks"]))].append(row)

    def mean(rows_, column):
        return statistics.mean(float(row[column]) for row in rows_)

    print("Naive and prediction: keys missing per player and match / bytes a second sent "
          "on the wire:\n")
    print("| network | " + " | ".join(f"history {h}" for h in HISTORIES) + " |")
    print("|---|" + "---:|" * len(HISTORIES))
    for network in NETWORKS:
        values = []
        for history in HISTORIES:
            pooled = cells[("naive", network, history)] + cells[("prediction", network, history)]
            missing = sum(int(row["missing_inputs"]) for row in pooled) / (2 * len(pooled))
            values.append(f"{missing:.1f} / {mean(pooled, 'up_wire_bytes_per_s'):,.0f}")
        print(f"| {network_name(network)} | " + " | ".join(values) + " |")

    print("\nPrediction: opponent's key delay, 95th percentile / longest (ms), and "
          "corrections per match:\n")
    print("| network | " + " | ".join(f"history {h}" for h in HISTORIES) + " |")
    print("|---|" + "---:|" * len(HISTORIES))
    for network in NETWORKS:
        values = []
        for history in HISTORIES:
            cell = cells[("prediction", network, history)]
            values.append(f"{mean(cell, 'opp_p95_ms'):.0f} / "
                          f"{max(float(row['opp_max_ms']) for row in cell):.0f}, "
                          f"{mean(cell, 'corrections'):.0f}")
        print(f"| {network_name(network)} | " + " | ".join(values) + " |")

    print("\nRollback and adaptive, every history (matches identical to history 8 unless "
          "said):\n")
    print("| method | network | bytes/s sent, history 1 to 8 | opponent's key p95 / longest "
          "(ms) | rollbacks | longest freeze (ms) | matches as with 8 |")
    print("|---|---|---:|---:|---:|---:|---:|")
    for method in ("rollback", "adaptive"):
        for network in NETWORKS:
            eight = cells[(method, network, 8)]
            reference = {(row["bots"], row["seed"]): row for row in eight}
            same = 0
            total = 0
            for history in HISTORIES:
                for row in cells[(method, network, history)]:
                    other = reference[(row["bots"], row["seed"])]
                    total += 1
                    same += all(row[c] == other[c] for c in row if c not in HISTORY_COLUMNS)
            sent = [mean(cells[(method, network, h)], "up_wire_bytes_per_s") for h in HISTORIES]
            print(f"| {method} | {network_name(network)} | "
                  f"{min(sent):,.0f} to {max(sent):,.0f} | "
                  f"{mean(eight, 'opp_p95_ms'):.0f} / "
                  f"{max(float(row['opp_max_ms']) for row in eight):.0f} | "
                  f"{mean(eight, 'rollbacks'):.0f} | "
                  f"{max(float(row['freeze_max_ms']) for row in eight):.0f} | "
                  f"{same}/{total} |")


if __name__ == "__main__":
    main()
