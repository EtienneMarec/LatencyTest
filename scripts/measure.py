"""Remakes every step 7 number and chart with one command.

    python scripts/measure.py              build, measure, plot
    python scripts/measure.py --plots-only plot from the CSV files already there

Builds in Release, plays the grid (3 methods x 5 round trips x 4 losses x 8
seeds x 2 kinds of bots, on the simulated network), measures the cost of a
rollback, then draws the charts from the random bots' matches.

Writes docs/data/step7-grid.csv (the same bytes every run),
docs/data/step7-timing.csv and docs/data/step7-rollback-cost.csv (times, which
change from run to run), and docs/media/step7-*.png.
"""

import argparse
import csv
import statistics
import subprocess
import sys
import textwrap
from collections import defaultdict
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
DATA = ROOT / "docs" / "data"
MEDIA = ROOT / "docs" / "media"
TOOLS = ROOT / "build" / "msvc" / "src" / "tools" / "Release"

GRID = DATA / "step7-grid.csv"
TIMING = DATA / "step7-timing.csv"
ROLLBACK_COST = DATA / "step7-rollback-cost.csv"

METHODS = ["naive", "prediction", "rollback"]
LABELS = {"naive": "Naive", "prediction": "Prediction", "rollback": "Rollback"}
# The first three slots of the reference categorical palette, in order.
COLORS = {"naive": "#257de0", "prediction": "#f47230", "rollback": "#00b894"}
LOSSES = [0, 1, 5, 10]
ROUND_TRIPS = [0, 50, 100, 150, 250]
TEXT = "#191919"
TEXT_SECONDARY = "#666666"
GRID_LINE = "#e6e6e6"


def run(command, output=None):
    print(" ".join(str(part) for part in command), flush=True)
    if output is None:
        subprocess.run(command, cwd=ROOT, check=True)
    else:
        with open(output, "wb") as file:
            subprocess.run(command, cwd=ROOT, check=True, stdout=file)


def measure():
    if not (ROOT / "build" / "msvc").exists():
        run(["cmake", "--preset", "msvc"])
    run(["cmake", "--build", "--preset", "msvc-release"])
    DATA.mkdir(parents=True, exist_ok=True)
    run([TOOLS / "latency_delay_tool.exe", "--grid", "--timing", TIMING], GRID)
    run([TOOLS / "latency_bench.exe"], ROLLBACK_COST)


def read(path):
    with open(path, newline="") as file:
        return list(csv.DictReader(file))


def means_by_cell(rows, value):
    """Mean over the seeds of value(row), per (method, loss, round trip)."""
    cells = defaultdict(list)
    for row in rows:
        cells[(row["method"], int(row["loss_percent"]), int(row["rtt_ms"]))].append(value(row))
    return {cell: statistics.mean(values) for cell, values in cells.items()}


def small_multiples(plt, rows_of_panels, title, path, note):
    """One row of four panels (one per loss) per measure, round trip across."""
    figure, axes = plt.subplots(len(rows_of_panels), len(LOSSES), sharex=True, sharey="row",
                                figsize=(13, 3.3 * len(rows_of_panels) + 0.9), squeeze=False)
    for row_index, (y_label, series) in enumerate(rows_of_panels):
        for column, loss in enumerate(LOSSES):
            ax = axes[row_index][column]
            for method, values in series.items():
                ys = [values[(method, loss, rtt)] for rtt in ROUND_TRIPS]
                ax.plot(ROUND_TRIPS, ys, color=COLORS[method], linewidth=2,
                        solid_capstyle="round", solid_joinstyle="round", marker="o",
                        markersize=4.5, markeredgecolor="white", markeredgewidth=1.2,
                        clip_on=False, zorder=3)
                if column == len(LOSSES) - 1:
                    ax.annotate(LABELS[method], (ROUND_TRIPS[-1], ys[-1]), xytext=(6, 0),
                                textcoords="offset points", va="center", fontsize=9,
                                color=TEXT)
            if row_index == 0:
                ax.set_title(f"{loss}% loss", fontsize=10, color=TEXT)
            if column == 0:
                ax.set_ylabel(y_label, fontsize=10, color=TEXT)
            if row_index == len(rows_of_panels) - 1:
                ax.set_xlabel("round trip (ms)", fontsize=9, color=TEXT_SECONDARY)
            ax.set_xticks(ROUND_TRIPS)
            ax.grid(axis="y", color=GRID_LINE, linewidth=1)
            ax.set_axisbelow(True)
            for side in ("top", "right"):
                ax.spines[side].set_visible(False)
            for side in ("left", "bottom"):
                ax.spines[side].set_color(GRID_LINE)
            ax.tick_params(colors=TEXT_SECONDARY, labelsize=8.5)
    for row_index, (_, series) in enumerate(rows_of_panels):
        top = max(value for values in series.values() for value in values.values())
        axes[row_index][0].set_ylim(0, top * 1.08)
    handles = [plt.Line2D([], [], color=COLORS[m], linewidth=2, marker="o", markersize=4.5)
               for m in METHODS]
    figure.legend(handles, [LABELS[m] for m in METHODS], loc="upper right", ncol=3,
                  frameon=False, fontsize=9.5)
    figure.suptitle(title, x=0.01, ha="left", fontsize=12.5, color=TEXT)
    figure.text(0.01, 0.005, textwrap.fill(note, 190), fontsize=8, color=TEXT_SECONDARY,
                ha="left", va="bottom")
    figure.tight_layout(rect=(0, 0.045, 0.97, 0.97))
    figure.savefig(path, dpi=110, facecolor="white")
    plt.close(figure)
    print(f"wrote {path.relative_to(ROOT)}")


NOTE = ("Random bots, mean of 8 seeds per point, simulated network with 10 ms jitter, "
        "1% duplicates, 1% reordered. Default settings: buffer 2, interpolation 3, "
        "input delay 2, rollback limit 8. Data: docs/data/step7-grid.csv.")


def plot():
    import matplotlib
    matplotlib.use("Agg")
    import matplotlib.pyplot as plt

    MEDIA.mkdir(parents=True, exist_ok=True)
    grid = [row for row in read(GRID) if row["bots"] == "random"]

    own = means_by_cell(grid, lambda r: float(r["own_mean_ms"]))
    opponent = means_by_cell(grid, lambda r: float(r["opp_mean_ms"]))
    small_multiples(plt, [
        ("your keys on your screen (ms)", {m: own for m in METHODS}),
        ("the opponent's keys on your screen (ms)", {m: opponent for m in METHODS}),
    ], "Delay between a key press and the screen", MEDIA / "step7-delay.png", NOTE)

    jumps = means_by_cell(grid, lambda r: int(r["opp_jumps"]))
    fixes = means_by_cell(grid, lambda r: int(r["corrections"]) + int(r["rollbacks"]))
    small_multiples(plt, [
        ("opponent jumps per match", {m: jumps for m in METHODS}),
        ("corrections or rollbacks per match", {m: fixes for m in ("prediction", "rollback")}),
    ], "Visible jumps of the opponent, and the fixes behind them",
        MEDIA / "step7-jumps.png",
        NOTE + " Both players counted. Naive has nothing to correct: it never guesses.")

    timing = [row for row in read(TIMING)
              if row["bots"] == "random" and row["replayed_ticks"] == "all"
              and row["machine"] != "server"]
    mean_us = means_by_cell(timing, lambda r: float(r["mean_us"]))
    p99_us = means_by_cell(timing, lambda r: float(r["p99_us"]))
    small_multiples(plt, [
        ("mean work per tick (µs)", {m: mean_us for m in METHODS}),
        ("99th percentile per tick (µs)", {m: p99_us for m in METHODS}),
    ], "Work of a player's machine per tick (a tick lasts 16,667 µs)",
        MEDIA / "step7-compute.png",
        "One Release build on one PC; times vary from run to run. Clock resolution 0.1 µs. "
        "Includes the simulated network's sending and receiving. "
        "Data: docs/data/step7-timing.csv.")

    cost = read(ROLLBACK_COST)
    normal = float(cost[0]["mean_ns"])
    depths = [int(row["replayed_ticks"]) for row in cost[1:]]
    nanoseconds = [float(row["mean_ns"]) for row in cost[1:]]
    figure, ax = plt.subplots(figsize=(8, 4.2))
    ax.bar(depths, nanoseconds, width=0.55, color=COLORS["rollback"])
    ax.axhline(normal, color=TEXT_SECONDARY, linewidth=1.5, linestyle=(0, (6, 4)))
    ax.annotate(f"one normal tick: {normal:.0f} ns", (depths[0] - 0.4, normal), xytext=(0, 5),
                textcoords="offset points", fontsize=9, color=TEXT_SECONDARY)
    eight = nanoseconds[depths.index(8)]
    ax.annotate(f"{eight:.0f} ns", (8, eight), xytext=(0, 4), textcoords="offset points",
                ha="center", fontsize=9, color=TEXT)
    ax.set_xticks(depths)
    ax.set_xlabel("ticks played again", fontsize=9, color=TEXT_SECONDARY)
    ax.set_ylabel("time per rollback (ns)", fontsize=10, color=TEXT)
    ax.grid(axis="y", color=GRID_LINE, linewidth=1)
    ax.set_axisbelow(True)
    for side in ("top", "right"):
        ax.spines[side].set_visible(False)
    for side in ("left", "bottom"):
        ax.spines[side].set_color(GRID_LINE)
    ax.tick_params(colors=TEXT_SECONDARY, labelsize=8.5)
    figure.suptitle("What a rollback costs", x=0.01, ha="left", fontsize=12.5, color=TEXT)
    figure.text(0.01, 0.005, "Mean over every tick of a random-bot match, each depth replayed "
                "20 times in a row (warm caches). Data: docs/data/step7-rollback-cost.csv.",
                fontsize=8, color=TEXT_SECONDARY, ha="left", va="bottom")
    figure.tight_layout(rect=(0, 0.04, 1, 0.97))
    path = MEDIA / "step7-rollback-cost.png"
    figure.savefig(path, dpi=110, facecolor="white")
    plt.close(figure)
    print(f"wrote {path.relative_to(ROOT)}")


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--plots-only", action="store_true",
                        help="plot from the CSV files already there")
    arguments = parser.parse_args()
    if not arguments.plots_only:
        measure()
    plot()
    return 0


if __name__ == "__main__":
    sys.exit(main())
