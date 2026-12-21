"""Print the step 14 tables, as Markdown, from docs/data/step14-network.csv and
docs/data/step14-duels.csv.

Seven networks, all at 150 ms round trip, 10 ms jitter and 5% loss: losses one
by one, then in bursts of 2, 4 and 8 packets on average, then a stall of 100,
300 or 500 ms about every 5 s. A stall holds every packet sent during it until
it ends.

Freeze: the most time a screen goes without a newer key of the opponent.
Key to screen: how long a key takes to show, on the presser's screen (own) or
the opponent's (opp). Means over seeds 1 to 8 (and both players), with the
worst value in brackets where it is given.

    python scripts/spike_table.py
"""

import csv
import statistics
from collections import defaultdict
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
NETWORK = ROOT / "docs" / "data" / "step14-network.csv"
DUELS = ROOT / "docs" / "data" / "step14-duels.csv"
METHODS = ["naive", "prediction", "rollback"]


def read(path):
    with open(path, newline="") as file:
        return list(csv.DictReader(file))


def network_of(row):
    if row["spike_length_ms"] != "0":
        return f"stall {row['spike_length_ms']} ms"
    if row["burst_packets"] == "1":
        return "losses one by one"
    return f"bursts of {row['burst_packets']}"


def networks(rows):
    seen = []
    for row in rows:
        if network_of(row) not in seen:
            seen.append(network_of(row))
    return seen


def mean_and_max(rows, column):
    values = [float(row[column]) for row in rows]
    return f"{statistics.mean(values):.0f} ({max(values):.0f})"


def mean(rows, column):
    return f"{statistics.mean(float(row[column]) for row in rows):.0f}"


def random_bots():
    rows = [row for row in read(NETWORK) if row["bots"] == "random"]
    print("Random bots: freeze and key to screen, ms; rollback's waits, ticks\n")
    print("| Network | Method | Freeze | Opp key to screen, p95 | Opp, worst "
          "| Own key to screen, worst | Rollback limit waits |")
    print("|---|---|--:|--:|--:|--:|--:|")
    for network in networks(rows):
        for method in METHODS:
            cell = [row for row in rows
                    if network_of(row) == network and row["method"] == method]
            waits = mean(cell, "limit_waits") if method == "rollback" else ""
            print(f"| {network} | {method} | {mean_and_max(cell, 'freeze_max_ms')} "
                  f"| {mean(cell, 'opp_p95_ms')} | {mean_and_max(cell, 'opp_max_ms')} "
                  f"| {mean_and_max(cell, 'own_max_ms')} | {waits} |")
    print()


def rule_of(row):
    if row["method"] != "prediction":
        return row["method"]
    return f"prediction, {row['hit_rule']}"


def percent(part, whole):
    return f"{100 * part / whole:.0f}% ({part}/{whole})" if whole else "-"


def duels():
    rows = read(DUELS)
    print("Duels at 150 / 150 ms, arenas peek, crossing and walls pooled\n")
    print("| Network | Rule | Seen hits refused | Hits taken behind cover "
          "| Hits given unseen | Freeze, worst ms |")
    print("|---|---|--:|--:|--:|--:|")
    rules = []
    for row in rows:
        if rule_of(row) not in rules:
            rules.append(rule_of(row))
    for network in networks(rows):
        for rule in rules:
            cell = [row for row in rows if network_of(row) == network and rule_of(row) == rule]
            total = defaultdict(int)
            for row in cell:
                for column in ("shots_seen_hit", "seen_refused", "hits_taken",
                               "hits_behind_cover", "unseen_given"):
                    total[column] += int(row[column])
            worst = max(int(row["freeze_max_ms"]) for row in cell)
            print(f"| {network} | {rule} "
                  f"| {percent(total['seen_refused'], total['shots_seen_hit'])} "
                  f"| {percent(total['hits_behind_cover'], total['hits_taken'])} "
                  f"| {total['unseen_given']} | {worst} |")
    print()


def main():
    random_bots()
    duels()


if __name__ == "__main__":
    main()
