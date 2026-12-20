"""Print the step 13 tables, as Markdown, from docs/data/step13-peek.csv.

The peeker's advantage in `peek`: in each round, the tick the holder's screen
first shows a clear line to the peeker, minus the tick the peeker's screen
first shows one to the holder. Lead: how far the peeker's screen is ahead of
the real game. Lag: how far the holder's is behind it. Medians, with the 10th
and 90th percentiles of the advantage, in ms; one tick is 16.7 ms. Each row
pools seeds 1 to 8 and, for an unequal pair, both seat orders.

    python scripts/peek_table.py
"""

import csv
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
PEEK = ROOT / "docs" / "data" / "step13-peek.csv"
DEFAULTS = {"buffer": "2", "interp": "3", "delay": "2", "sync": "on"}


def read():
    with open(PEEK, newline="") as file:
        return list(csv.DictReader(file))


def is_default(row):
    return all(row[key] in ("", value) for key, value in DEFAULTS.items())


def lossy(row):
    return row["loss_percent"] == "5"


def pair(row):
    return f"{row['peeker_rtt_ms']} / {row['holder_rtt_ms']}"


def advantage(row):
    return (f"{row['advantage_median_ms']} ({row['advantage_p10_ms']} to "
            f"{row['advantage_p90_ms']})")


def won(row):
    rounds = int(row["rounds"])
    peeker = int(row["peeker_won"])
    return f"{100 * peeker / rounds:.0f}% ({peeker}/{rounds})"


def main():
    rows = read()
    print("## Every method, default settings, 5% loss\n")
    print("| Method | Peeker / holder round trip (ms) | Advantage, median (10th to 90th) |"
          " Lead | Lag | Holder never saw | Peeker won |")
    print("|---|---|---|---|---|---|---|")
    for row in rows:
        if lossy(row) and is_default(row):
            print(f"| {row['method']} | {pair(row)} | {advantage(row)} | {row['lead_median_ms']} |"
                  f" {row['lag_median_ms']} | {row['holder_never_saw']} | {won(row)} |")

    print("\n## Prediction: buffer and interpolation (median advantage, ms)\n")
    pairs = []
    for row in rows:
        if lossy(row) and row["method"] == "prediction" and pair(row) not in pairs:
            pairs.append(pair(row))
    cells = {(pair(row), row["buffer"], row["interp"]): row["advantage_median_ms"]
             for row in rows if lossy(row) and row["method"] == "prediction"}
    for each in pairs:
        if (each, "0", "0") not in cells:
            continue
        print(f"\n{each} ms:\n")
        print("| Buffer \\ interpolation (ticks) | 0 | 1 | 2 | 3 |")
        print("|---|---|---|---|---|")
        for buffer in "012":
            print(f"| {buffer} | " +
                  " | ".join(cells.get((each, buffer, interp), "-") for interp in "0123") + " |")

    print("\n## Rollback: input delay and time sync\n")
    print("| Peeker / holder (ms) | Delay (ticks) | Sync | Advantage, median (10th to 90th) |"
          " Lead | Lag | Peeker won |")
    print("|---|---|---|---|---|---|---|")
    chosen = [row for row in rows if lossy(row) and row["method"] == "rollback"]
    chosen.sort(key=lambda row: (int(row["peeker_rtt_ms"]) + int(row["holder_rtt_ms"]),
                                 int(row["peeker_rtt_ms"]), row["sync"] == "off",
                                 int(row["delay"])))
    for row in chosen:
        print(f"| {pair(row)} | {row['delay']} | {row['sync']} | {advantage(row)} |"
              f" {row['lead_median_ms']} | {row['lag_median_ms']} | {won(row)} |")

    print("\n## A perfect network (no latency, jitter or loss), default settings\n")
    print("| Method | Advantage, median (10th to 90th) | Lead | Lag | Peeker won |")
    print("|---|---|---|---|---|")
    for row in rows:
        if row["loss_percent"] == "0" and row["jitter_ms"] == "0":
            print(f"| {row['method']} | {advantage(row)} | {row['lead_median_ms']} |"
                  f" {row['lag_median_ms']} | {won(row)} |")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
