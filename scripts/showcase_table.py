"""Print the README's summary table, as Markdown: one row per method at the
target conditions (150 ms round trip, 5% loss, 10 ms jitter), random bots,
means over seeds 1 to 8, counted as in the step 7 charts.

Naive, prediction and rollback (input delay 2, the default) come from
docs/data/step7-grid.csv and docs/data/step7-timing.csv. Adaptive comes from
docs/data/step16-network.csv, which has no row for the default guess budget
of 5: at 150 ms budgets 5 and 6 both give an input delay of 0, so the script
reads budget 6 with smoothing over 3 ticks (the default smoothing). Adaptive
was not timed.

    python scripts/showcase_table.py
"""

import csv
import statistics
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
DATA = ROOT / "docs" / "data"
TARGET = {"rtt_ms": "150", "loss_percent": "5", "bots": "random"}
ADAPTIVE = {"guess_budget_ticks": "6", "smooth_ticks": "3"}
METHODS = ("naive", "prediction", "rollback")


def read(name):
    with open(DATA / name, newline="") as file:
        return list(csv.DictReader(file))


def matching(rows, **wanted):
    return [row for row in rows if all(row[key] == value for key, value in wanted.items())]


def mean(rows, value):
    return statistics.mean(value(row) for row in rows)


def summary(rows):
    """The table's cells, except the work per tick, from one method's matches."""
    if len(rows) != 8:
        raise SystemExit(f"expected 8 matches (seeds 1 to 8), found {len(rows)}")
    return {
        "own": mean(rows, lambda r: float(r["own_mean_ms"])),
        "opponent": mean(rows, lambda r: float(r["opp_mean_ms"])),
        "jumps": mean(rows, lambda r: int(r["opp_jumps"])),
        "jump_px": mean(rows, lambda r: float(r["opp_jump_mean_px"])),
        "fixes": mean(rows, lambda r: int(r["corrections"]) + int(r["rollbacks"])),
        # The input delay each peer ended with (one value per peer for adaptive).
        "delays": sorted({delay for row in rows
                          for delay in (row.get("delay_end_ticks") or row["delay_ticks"]).split()}),
    }


def main():
    sys.stdout.reconfigure(encoding="utf-8")  # "µs" on a Windows console.
    grid = matching(read("step7-grid.csv"), **TARGET)
    timing = [row for row in matching(read("step7-timing.csv"), **TARGET)
              if row["replayed_ticks"] == "all" and row["machine"] != "server"]
    network = matching(read("step16-network.csv"), **TARGET)

    rows = {}
    for method in METHODS:
        rows[method] = summary(matching(grid, method=method))
        rows[method]["work"] = mean(matching(timing, method=method),
                                    lambda r: float(r["mean_us"]))
    adaptive = summary(matching(network, method="adaptive", **ADAPTIVE))
    if adaptive["delays"] != ["0"]:
        raise SystemExit(f"adaptive's delay should be 0 at 150 ms, found {adaptive['delays']}")
    adaptive["work"] = None
    rows["adaptive"] = adaptive

    # Prediction is in both files: the same matches must give the same row.
    again = summary(matching(network, method="prediction"))
    if any(again[key] != rows["prediction"][key] for key in ("own", "opponent", "jumps", "fixes")):
        raise SystemExit("prediction differs between step7-grid.csv and step16-network.csv")

    print("| Method | Your keys on your screen | The opponent's keys on your screen "
          "| Opponent jumps per match (mean size) | Corrections or rollbacks per match "
          "| Work per tick |")
    print("|---|---|---|---|---|---|")
    for method, cells in rows.items():
        name = {"rollback": "rollback (input delay 2)",
                "adaptive": "adaptive (input delay 0, smoothing 3)"}.get(method, method)
        fixes = "none" if method == "naive" else f"{cells['fixes']:.0f}"
        work = "not timed" if cells["work"] is None else f"{cells['work']:.1f} µs"
        print(f"| {name} | {cells['own']:.0f} ms | {cells['opponent']:.0f} ms "
              f"| {cells['jumps']:.0f} ({cells['jump_px']:.0f} px) | {fixes} | {work} |")
    print()
    print("Adaptive starts each match at rollback's delay of 2 ticks and drops to 0 after "
          "1 s. Its smoothing spreads a correction over 3 frames: more jumps, each smaller.")


if __name__ == "__main__":
    main()
