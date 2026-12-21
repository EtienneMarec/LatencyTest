"""Remakes every measure of docs/data and its charts with one command.

    python scripts/measure.py              build, measure, plot
    python scripts/measure.py --plots-only plot from the CSV files already there

Builds in Release, plays the grid (3 methods x 5 round trips x 4 losses x 8
seeds x 2 kinds of bots, on the simulated network), measures the cost of a
rollback, then draws the charts from the random bots' matches.

Writes docs/data/step7-grid.csv (the same bytes every run),
docs/data/step7-timing.csv and docs/data/step7-rollback-cost.csv (times, which
change from run to run), and docs/media/step7-*.png.

Step 10: plays the rewind sweep (prediction, rule present then rewind with
limits from 0 to 1,000 ms) into docs/data/step10-rewind.csv (the same bytes
every run) and draws docs/media/step10-rewind.png.

Step 11: plays every method and hit rule into docs/data/step11-rules.csv, and
claim by trade window into docs/data/step11-trades.csv (the same bytes every
run); scripts/rule_table.py prints the tables from them.

Step 13: measures the peeker's advantage in `peek` into
docs/data/step13-peek.csv (the same bytes every run) and draws
docs/media/step13-peek.png; scripts/peek_table.py prints the tables.

Step 14: plays random bots and duels on networks with losses in bursts and
stalls into docs/data/step14-network.csv and docs/data/step14-duels.csv (the
same bytes every run) and draws docs/media/step14-spikes.png;
scripts/spike_table.py prints the tables.

Step 15: traces one shot of crossing at 30/200 ms, seed 1, under prediction
with the rules present and rewind (ticks 135 to 160) and under rollback (its
first hit, ticks 250 to 272), into docs/data/step15-*.csv (the same bytes every
run), and draws each as a space-time diagram, docs/media/step15-*.png, with
scripts/timeline.py.

Step 16: plays prediction, rollback with fixed input delays and the adaptive
method (guess budgets and smoothing), random bots and duels, into
docs/data/step16-network.csv and docs/data/step16-duels.csv (the same bytes
every run), and draws docs/media/step16-adaptive.png;
scripts/adaptive_table.py prints the tables.

Step 17: counts what each player sends and is sent under every method into
docs/data/step17-bandwidth.csv (the same bytes every run) and draws
docs/media/step17-bandwidth.png; scripts/bandwidth_table.py prints the tables.
Then plays every method with key histories of 1 to 8 ticks into
docs/data/step17-history.csv (the same bytes every run);
scripts/history_table.py prints its tables.

Step 18: plays prediction, rollback and adaptive (once and follow) through
two route changes at 20 s, 50 to 200 ms and 200 to 50 ms, by 5 s of match,
into docs/data/step18-routes.csv, and one match of each by second into
docs/data/step18-trace.csv (the same bytes every run), and draws
docs/media/step18-routes.png; scripts/route_table.py prints the tables.

Step 19: measures a tick and a rollback of each depth with 0 to 4,096 bodies
beside the game into docs/data/step19-cost.csv (times, which change from run
to run), and draws docs/media/step19-crowd.png from it and the step 7 grid's
replay counts; scripts/crowd_table.py prints the tables. Then plays rollback
at 100, 150 and 250 ms with lower rollback limits or more input delay into
docs/data/step19-budget.csv (the same bytes every run);
scripts/budget_table.py prints the tables.

Step 20: plays naive and prediction, --pace once and follow, through step
18's two route changes and at a fixed 50, 150 and 200 ms, by 5 s of match,
into docs/data/step20-routes.csv, and prediction through the two changes by
second into docs/data/step20-trace.csv (the same bytes every run), and draws
docs/media/step20-pace.png; scripts/pace_table.py prints the tables.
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
sys.dont_write_bytecode = True  # no __pycache__ in scripts/
sys.path.insert(0, str(ROOT / "scripts"))
import crowd_table  # noqa: E402  (the frame budget, shared with the tables)

DATA = ROOT / "docs" / "data"
MEDIA = ROOT / "docs" / "media"
TOOLS = ROOT / "build" / "msvc" / "src" / "tools" / "Release"

GRID = DATA / "step7-grid.csv"
TIMING = DATA / "step7-timing.csv"
ROLLBACK_COST = DATA / "step7-rollback-cost.csv"
REWIND = DATA / "step10-rewind.csv"
RULES = DATA / "step11-rules.csv"
TRADES = DATA / "step11-trades.csv"
PEEK = DATA / "step13-peek.csv"
SPIKE_NETWORK = DATA / "step14-network.csv"
SPIKE_DUELS = DATA / "step14-duels.csv"
ADAPTIVE_NETWORK = DATA / "step16-network.csv"
ADAPTIVE_DUELS = DATA / "step16-duels.csv"
BANDWIDTH = DATA / "step17-bandwidth.csv"
HISTORY = DATA / "step17-history.csv"
ROUTES = DATA / "step18-routes.csv"
ROUTE_TRACE = DATA / "step18-trace.csv"
CROWD_COST = DATA / "step19-cost.csv"
BUDGET = DATA / "step19-budget.csv"
PACES = DATA / "step20-routes.csv"
PACE_TRACE = DATA / "step20-trace.csv"
# Step 15: name, trace range, method options, title.
SHOT = ["--arena", "crossing", "--rtt", "30,200", "--loss", "5", "--seed", "1"]
TRACES = [
    ("present", "135,160", ["--method", "prediction", "--hit-rule", "present"],
     "Prediction, rule present: Red's shot reaches the server after Blue is behind cover"),
    ("rewind", "135,160", ["--method", "prediction", "--hit-rule", "rewind",
                           "--rewind-limit", "1000"],
     "Prediction, rule rewind: the server tests Red's shot as Red saw it, and hits"),
    ("rollback", "250,272", ["--method", "rollback"],
     "Rollback: no server, each screen shows the hit once it has Red's key"),
]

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
    run([TOOLS / "latency_hit_tool.exe", "--sweep"], REWIND)
    run([TOOLS / "latency_hit_tool.exe", "--rules"], RULES)
    run([TOOLS / "latency_hit_tool.exe", "--trades"], TRADES)
    run([TOOLS / "latency_hit_tool.exe", "--peek"], PEEK)
    run([TOOLS / "latency_delay_tool.exe", "--spikes"], SPIKE_NETWORK)
    run([TOOLS / "latency_hit_tool.exe", "--spikes"], SPIKE_DUELS)
    for name, ticks, method, _ in TRACES:
        run([TOOLS / "latency_hit_tool.exe", "--trace", ticks, *SHOT, *method],
            DATA / f"step15-{name}.csv")
    run([TOOLS / "latency_delay_tool.exe", "--adaptive"], ADAPTIVE_NETWORK)
    run([TOOLS / "latency_hit_tool.exe", "--adaptive"], ADAPTIVE_DUELS)
    run([TOOLS / "latency_delay_tool.exe", "--bandwidth"], BANDWIDTH)
    run([TOOLS / "latency_delay_tool.exe", "--histories"], HISTORY)
    run([TOOLS / "latency_delay_tool.exe", "--routes"], ROUTES)
    run([TOOLS / "latency_delay_tool.exe", "--route-trace"], ROUTE_TRACE)
    run([TOOLS / "latency_bench.exe", "--crowd"], CROWD_COST)
    run([TOOLS / "latency_delay_tool.exe", "--budget"], BUDGET)
    run([TOOLS / "latency_delay_tool.exe", "--paces"], PACES)
    run([TOOLS / "latency_delay_tool.exe", "--pace-trace"], PACE_TRACE)


def read(path):
    with open(path, newline="") as file:
        return list(csv.DictReader(file))


def means_by_cell(rows, value):
    """Mean over the seeds of value(row), per (method, loss, round trip)."""
    cells = defaultdict(list)
    for row in rows:
        cells[(row["method"], int(row["loss_percent"]), int(row["rtt_ms"]))].append(value(row))
    return {cell: statistics.mean(values) for cell, values in cells.items()}


def small_multiples(plt, rows_of_panels, title, path, note, losses=LOSSES, width=13,
                    note_width=190):
    """One row of panels (one per loss) per measure, round trip across."""
    figure, axes = plt.subplots(len(rows_of_panels), len(losses), sharex=True, sharey="row",
                                figsize=(width, 3.3 * len(rows_of_panels) + 0.9), squeeze=False)
    for row_index, (y_label, series) in enumerate(rows_of_panels):
        for column, loss in enumerate(losses):
            ax = axes[row_index][column]
            for method, values in series.items():
                ys = [values[(method, loss, rtt)] for rtt in ROUND_TRIPS]
                ax.plot(ROUND_TRIPS, ys, color=COLORS[method], linewidth=2,
                        solid_capstyle="round", solid_joinstyle="round", marker="o",
                        markersize=4.5, markeredgecolor="white", markeredgewidth=1.2,
                        clip_on=False, zorder=3)
                if column == len(losses) - 1:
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
    figure.text(0.01, 0.005, textwrap.fill(note, note_width), fontsize=8, color=TEXT_SECONDARY,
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
    # The README's chart: the target loss only. Losses move these means by 1 to
    # 2 ms (each message repeats the last 8 ticks of keys), so the four panels
    # above look alike.
    small_multiples(plt, [
        ("your keys on your screen (ms)", {m: own for m in METHODS}),
        ("the opponent's keys on your screen (ms)", {m: opponent for m in METHODS}),
    ], "Delay between a key press and the screen", MEDIA / "step7-delay-target.png",
        NOTE, losses=(5,), width=7.5, note_width=105)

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

    plot_rewind(plt)
    plot_peek(plt)
    plot_spikes(plt)
    plot_adaptive(plt)
    plot_bandwidth(plt)
    plot_routes(plt)
    plot_paces(plt)
    plot_crowd(plt)
    for name, _, _, title in TRACES:
        run([sys.executable, ROOT / "scripts" / "timeline.py", DATA / f"step15-{name}.csv",
             MEDIA / f"step15-{name}.png", "--title", title, "--rtt", "30,200"])


REWIND_LIMITS = [0, 50, 100, 150, 200, 300, 500, 800, 1000]
REWIND_ARENAS = ["peek", "crossing", "walls"]
# (this player's round trip, the opponent's): colour by ping, line by pair.
REWIND_PLAYERS = [
    ((30, 200), "30 ms player, against 200 ms", COLORS["naive"], "solid"),
    ((200, 30), "200 ms player, against 30 ms", COLORS["prediction"], "solid"),
    ((100, 200), "100 ms player, against 200 ms", COLORS["naive"], (0, (5, 3))),
    ((200, 100), "200 ms player, against 100 ms", COLORS["prediction"], (0, (5, 3))),
]
# Numerator and denominator columns of each measure, summed over seeds and
# seat orders before dividing.
REWIND_MEASURES = [
    ("seen hits refused (%)", "seen_refused", "shots_seen_hit"),
    ("hits taken behind cover (%)", "hits_behind_cover", "hits_taken"),
    ("rounds won (%)", "score", None),
]


def plot_rewind(plt):
    totals = defaultdict(lambda: defaultdict(int))
    for row in read(REWIND):
        limit = -1 if row["hit_rule"] == "present" else int(row["rewind_limit_ms"])
        key = (row["arena"], int(row["rtt_ms"]), int(row["opp_rtt_ms"]), limit)
        for column in ("seen_refused", "shots_seen_hit", "hits_behind_cover", "hits_taken",
                       "score"):
            totals[key][column] += int(row[column])
        totals[key]["rounds"] += int(row["rounds_moving"]) + int(row["rounds_holding"])

    def share(key, numerator, denominator):
        t = totals[key]
        whole = t[denominator or "rounds"]
        return 100.0 * t[numerator] / whole if whole else float("nan")

    # The limits evenly spaced; "present" alone on the left.
    xs = list(range(len(REWIND_LIMITS)))
    present_x = -1.4
    figure, axes = plt.subplots(len(REWIND_ARENAS), len(REWIND_MEASURES), sharex=True,
                                sharey=True, figsize=(13, 3.6 * len(REWIND_ARENAS) + 1.2),
                                squeeze=False)
    for row_index, arena in enumerate(REWIND_ARENAS):
        for column, (label, numerator, denominator) in enumerate(REWIND_MEASURES):
            ax = axes[row_index][column]
            for pair, _, color, style in REWIND_PLAYERS:
                ys = [share((arena, *pair, limit), numerator, denominator)
                      for limit in REWIND_LIMITS]
                ax.plot(xs, ys, color=color, linestyle=style, linewidth=2,
                        solid_capstyle="round", dash_capstyle="round", marker="o",
                        markersize=4.5, markeredgecolor="white", markeredgewidth=1.2,
                        clip_on=False, zorder=3)
                ax.plot([present_x], [share((arena, *pair, -1), numerator, denominator)],
                        color=color, marker="o", markersize=6,
                        markeredgecolor="white", markeredgewidth=1.2, linestyle="none",
                        clip_on=False, zorder=3)
            ax.axvline((present_x + xs[0]) / 2, color=GRID_LINE, linewidth=1)
            if row_index == 0:
                ax.set_title(label, fontsize=10, color=TEXT)
            if column == 0:
                ax.set_ylabel(arena, fontsize=10.5, color=TEXT)
            if row_index == len(REWIND_ARENAS) - 1:
                ax.set_xlabel("rewind limit (ms)", fontsize=9, color=TEXT_SECONDARY)
            ax.set_xticks([present_x] + xs)
            ax.set_xticklabels(["present"] + [str(limit) for limit in REWIND_LIMITS])
            ax.set_ylim(0, 100)
            ax.set_xlim(present_x - 0.5, xs[-1] + 0.4)
            ax.grid(axis="y", color=GRID_LINE, linewidth=1)
            ax.set_axisbelow(True)
            for side in ("top", "right"):
                ax.spines[side].set_visible(False)
            for side in ("left", "bottom"):
                ax.spines[side].set_color(GRID_LINE)
            ax.tick_params(colors=TEXT_SECONDARY, labelsize=8.5)
    handles = [plt.Line2D([], [], color=color, linestyle=style, linewidth=2, marker="o",
                          markersize=4.5) for _, _, color, style in REWIND_PLAYERS]
    figure.legend(handles, [name for _, name, _, _ in REWIND_PLAYERS], loc="upper right",
                  ncol=2, frameon=False, fontsize=9.5)
    figure.suptitle("Rewind: who is right about a hit, by how far back the server may look",
                    x=0.01, ha="left", fontsize=12.5, color=TEXT)
    note = ("Prediction, duelist bots, 5% loss, 10 ms jitter, buffer 2, interpolation 3; "
            "8 seeds and both seat orders summed per point. A gap: no shot or no round to "
            "count. Left of the line: the rule present, without rewind. Seen hits refused: of the shots the shooter's screen showed on target. "
            "Behind cover: of the hits a player took, their whole circle hidden on their own "
            "screen. Data: docs/data/step10-rewind.csv.")
    figure.text(0.01, 0.005, textwrap.fill(note, 190), fontsize=8, color=TEXT_SECONDARY,
                ha="left", va="bottom")
    figure.tight_layout(rect=(0, 0.05, 1, 0.94), h_pad=2.2)
    path = MEDIA / "step10-rewind.png"
    figure.savefig(path, dpi=110, facecolor="white")
    plt.close(figure)
    print(f"wrote {path.relative_to(ROOT)}")


def style(ax):
    ax.grid(axis="y", color=GRID_LINE, linewidth=1)
    ax.set_axisbelow(True)
    for side in ("top", "right"):
        ax.spines[side].set_visible(False)
    for side in ("left", "bottom"):
        ax.spines[side].set_color(GRID_LINE)
    ax.tick_params(colors=TEXT_SECONDARY, labelsize=8.5)


PEEK_DEFAULTS = {"buffer": "2", "interp": "3", "delay": "2", "sync": "on"}


def plot_peek(plt):
    rows = [row for row in read(PEEK) if row["loss_percent"] == "5"]
    default = [row for row in rows
               if all(row[key] in ("", value) for key, value in PEEK_DEFAULTS.items())]
    figure, (left, right) = plt.subplots(1, 2, figsize=(13, 5.2),
                                         gridspec_kw={"width_ratios": [1.5, 1]})

    # Left: the advantage against the sum of both round trips, equal pairs as
    # lines, the unequal pair as two markers (who peeks matters).
    for method in METHODS:
        ours = [row for row in default if row["method"] == method]
        equal = sorted((row for row in ours if row["peeker_rtt_ms"] == row["holder_rtt_ms"]),
                       key=lambda row: int(row["peeker_rtt_ms"]))
        xs = [2 * int(row["peeker_rtt_ms"]) for row in equal]
        median = [int(row["advantage_median_ms"]) for row in equal]
        low = [int(row["advantage_p10_ms"]) for row in equal]
        high = [int(row["advantage_p90_ms"]) for row in equal]
        color = COLORS[method]
        left.fill_between(xs, low, high, color=color, alpha=0.15, linewidth=0)
        # Naive and rollback are both at 0: naive dashed, on top.
        naive = method == "naive"
        left.plot(xs, median, color=color, linewidth=2, marker="o", markersize=4.5,
                  markeredgecolor="white", markeredgewidth=1.2, label=LABELS[method],
                  linestyle=(0, (5, 3)) if naive else "solid", zorder=4 if naive else 3)
        for row in ours:
            if row["peeker_rtt_ms"] == row["holder_rtt_ms"]:
                continue
            low_peeker = int(row["peeker_rtt_ms"]) < int(row["holder_rtt_ms"])
            left.plot([int(row["peeker_rtt_ms"]) + int(row["holder_rtt_ms"])],
                      [int(row["advantage_median_ms"])], color=color,
                      marker="^" if low_peeker else "v", markersize=8, linestyle="none",
                      markeredgecolor="white", markeredgewidth=1.0, zorder=4)
    left.axhline(0, color=TEXT_SECONDARY, linewidth=1)
    left.set_xlabel("peeker's round trip + holder's round trip (ms)", fontsize=9,
                    color=TEXT_SECONDARY)
    left.set_ylabel("holder sees the peeker this much later (ms)", fontsize=10, color=TEXT)
    left.set_title("By round trip, default settings", fontsize=10, color=TEXT)
    handles, labels = left.get_legend_handles_labels()
    handles += [plt.Line2D([], [], color=TEXT_SECONDARY, marker=marker, linestyle="none",
                           markersize=7) for marker in ("^", "v")]
    labels += ["30 ms peeker, 200 ms holder", "200 ms peeker, 30 ms holder"]
    left.legend(handles, labels, frameon=False, fontsize=8.5, loc="upper left")
    style(left)

    # Right: prediction at the target conditions, by buffer and interpolation.
    shades = {"0": "#fbc7a6", "1": "#f69a63", "2": COLORS["prediction"]}
    for buffer, color in shades.items():
        cells = sorted((row for row in rows if row["method"] == "prediction"
                        and row["peeker_rtt_ms"] == "150" and row["holder_rtt_ms"] == "150"
                        and row["buffer"] == buffer), key=lambda row: int(row["interp"]))
        right.plot([int(row["interp"]) for row in cells],
                   [int(row["advantage_median_ms"]) for row in cells], color=color, linewidth=2,
                   marker="o", markersize=4.5, markeredgecolor="white", markeredgewidth=1.2,
                   label=f"server buffer {buffer} tick{'s' if buffer != '1' else ''}")
    right.set_xticks([0, 1, 2, 3])
    right.set_xlabel("interpolation (ticks of 16.7 ms)", fontsize=9, color=TEXT_SECONDARY)
    right.set_title("Prediction at 150 / 150 ms", fontsize=10, color=TEXT)
    right.legend(frameon=False, fontsize=8.5, loc="upper left")
    style(right)

    figure.suptitle("The peeker's advantage: how long the peeker sees the holder before the "
                    "holder sees them", x=0.01, ha="left", fontsize=12.5, color=TEXT)
    note = ("Arena peek, duelist bots, 5% loss, 10 ms jitter, seeds 1 to 8 and both seat "
            "orders. Median per round; the band runs from the 10th to the 90th percentile. "
            "With equal round trips, naive (dashed) and rollback are both at 0. "
            "Defaults: prediction buffer 2 and interpolation 3, rollback input delay 2 with "
            "time sync. Data: docs/data/step13-peek.csv.")
    figure.text(0.01, 0.005, textwrap.fill(note, 200), fontsize=8, color=TEXT_SECONDARY,
                ha="left", va="bottom")
    figure.tight_layout(rect=(0, 0.07, 1, 0.94))
    path = MEDIA / "step13-peek.png"
    figure.savefig(path, dpi=110, facecolor="white")
    plt.close(figure)
    print(f"wrote {path.relative_to(ROOT)}")


def spike_network(row):
    if row["spike_length_ms"] != "0":
        return f"stall\n{row['spike_length_ms']} ms"
    if row["burst_packets"] == "1":
        return "one by\none"
    return f"bursts\nof {row['burst_packets']}"


def plot_spikes(plt):
    rows = [row for row in read(SPIKE_NETWORK) if row["bots"] == "random"]
    networks = []
    for row in rows:
        if spike_network(row) not in networks:
            networks.append(spike_network(row))
    figure, panels = plt.subplots(1, 2, figsize=(13, 5.2), sharey=True)
    measures = [
        ("freeze_max_ms", "How long my screen goes without news of the opponent"),
        ("own_max_ms", "How long my own key takes to show, worst case"),
    ]
    width = 0.26
    for ax, (column, title) in zip(panels, measures):
        for index, method in enumerate(METHODS):
            means, worsts = [], []
            for network in networks:
                values = [float(row[column]) for row in rows
                          if row["method"] == method and spike_network(row) == network]
                means.append(statistics.mean(values))
                worsts.append(max(values))
            xs = [x + (index - 1) * width for x in range(len(networks))]
            ax.bar(xs, means, width=width * 0.92, color=COLORS[method], label=LABELS[method])
            ax.plot(xs, worsts, linestyle="none", marker="_", markersize=9,
                    markeredgewidth=2, color=TEXT)
        ax.set_xticks(range(len(networks)), networks)
        ax.axvline(3.5, color=GRID_LINE, linewidth=1)
        ax.set_title(title, fontsize=10, color=TEXT)
        style(ax)
    panels[0].set_ylabel("ms (bar: mean of 8 seeds; dash: worst seed)", fontsize=10,
                         color=TEXT)
    handles, labels = panels[0].get_legend_handles_labels()
    handles.append(plt.Line2D([], [], linestyle="none", marker="_", markersize=9,
                              markeredgewidth=2, color=TEXT))
    labels.append("worst seed")
    panels[0].legend(handles, labels, frameon=False, fontsize=8.5, loc="upper left")
    figure.suptitle("Losses in bursts and lag spikes: what a player sees freeze",
                    x=0.01, ha="left", fontsize=12.5, color=TEXT)
    note = ("Random bots, 150 ms round trip, 10 ms jitter, 5% loss in every network: "
            "losses one by one, or in bursts of 2, 4 and 8 packets on average; then losses one "
            "by one plus a stall of 100, 300 or 500 ms about every 5 s, which holds every packet "
            "sent during it. Prediction never delays the player's own key: its zero bars are "
            "not drawn. Data: docs/data/step14-network.csv.")
    figure.text(0.01, 0.005, textwrap.fill(note, 200), fontsize=8, color=TEXT_SECONDARY,
                ha="left", va="bottom")
    figure.tight_layout(rect=(0, 0.07, 1, 0.94))
    path = MEDIA / "step14-spikes.png"
    figure.savefig(path, dpi=110, facecolor="white")
    plt.close(figure)
    print(f"wrote {path.relative_to(ROOT)}")


ADAPTIVE_COLOR = "#7b4fc9"


def plot_adaptive(plt):
    """Own key delay against what it buys: opponent jumps with random bots,
    seen hits refused in duels. One point per setting, means of seeds 1 to 8."""
    network = read(ADAPTIVE_NETWORK)
    duels = read(ADAPTIVE_DUELS)

    def pair(row):
        trips = sorted((int(float(row["rtt_ms"])), int(float(row["opp_rtt_ms"]))))
        return f"{trips[0]}/{trips[1]}"

    def series(rows, x_of, y_of):
        """Points per line: rollback by delay, adaptive by budget at smoothing
        0 and 3, prediction alone."""
        lines = {"prediction": [], "rollback": [], "adaptive s0": [], "adaptive s3": []}
        keys = []
        groups = defaultdict(list)
        for row in rows:
            method = row["method"]
            if method == "prediction":
                if row.get("hit_rule", "present") != "present":
                    continue
                key = ("prediction", 0)
            elif method == "rollback":
                key = ("rollback", int(row["delay_ticks"]))
            elif row["smooth_ticks"] in ("0", "3"):
                key = (f"adaptive s{row['smooth_ticks']}", int(row["guess_budget_ticks"]))
            else:
                continue
            if key not in groups:
                keys.append(key)
            groups[key].append(row)
        for key in keys:
            lines[key[0]].append((x_of(groups[key]), y_of(groups[key]), key[1]))
        return lines

    def own_ms(rows, column):
        return statistics.mean(float(row[column]) for row in rows)

    styles = {
        "prediction": dict(color=COLORS["prediction"], marker="o", linestyle="none",
                           label="Prediction (present)"),
        "rollback": dict(color=COLORS["rollback"], marker="o", label="Rollback, delay 0 to 3"),
        "adaptive s0": dict(color=ADAPTIVE_COLOR, marker="s",
                            label="Adaptive, guess budget (b) 0 to 3 and 6"),
        "adaptive s3": dict(color=ADAPTIVE_COLOR, marker="s", linestyle="--",
                            markerfacecolor="white", label="Adaptive, smoothed over 3 ticks"),
    }
    figure, panels = plt.subplots(2, 4, figsize=(15, 8.2))
    rows_of_panels = [
        ("Random bots: opponent jumps per match", [
            (f"{rtt} ms round trip",
             [row for row in network if int(float(row["rtt_ms"])) == rtt])
            for rtt in (30, 100, 150, 200)],
         lambda rows: own_ms(rows, "own_median_ms"),
         lambda rows: statistics.mean(int(row["opp_jumps"]) for row in rows)),
        ("Duels: seen hits refused (%)", [
            (f"{key} ms", [row for row in duels if pair(row) == key])
            for key in ("30/30", "30/200", "150/150", "200/200")],
         lambda rows: own_ms(rows, "own_delay_median_ms"),
         lambda rows: 100 * sum(int(row["seen_refused"]) for row in rows)
         / sum(int(row["shots_seen_hit"]) for row in rows)),
    ]
    for axes, (measure, cells, x_of, y_of) in zip(panels, rows_of_panels):
        for ax, (title, rows) in zip(axes, cells):
            for name, points in series(rows, x_of, y_of).items():
                if not points:
                    continue
                xs, ys, labels = zip(*points)
                ax.plot(xs, ys, markersize=5.5, linewidth=1.4, **styles[name])
                if name in ("rollback", "adaptive s0"):
                    prefix = "d" if name == "rollback" else "b"
                    for x, y, label in points:
                        ax.annotate(f"{prefix}{label}", (x, y), textcoords="offset points",
                                    xytext=(4, 3), fontsize=7, color=styles[name]["color"])
            ax.set_title(title, fontsize=10, color=TEXT)
            ax.set_xlabel("own key to own screen, median (ms)", fontsize=8.5,
                          color=TEXT_SECONDARY)
            style(ax)
        axes[0].set_ylabel(measure, fontsize=10, color=TEXT)
    panels[0][0].legend(frameon=False, fontsize=8, loc="upper right")
    figure.suptitle("Input delay: what each tick of it buys, and what it costs",
                    x=0.01, ha="left", fontsize=12.5, color=TEXT)
    note = ("Means of seeds 1 to 8, 5% loss, target jitter. Top: random and aiming bots, one "
            "network for both. Bottom: duels in peek, crossing and walls; 30/200 pools both "
            "ways; a refused seen hit is a shot the shooter's screen showed on target that the "
            "game judged a miss. Adaptive sets its delay to the measured one-way trip minus its "
            "guess budget b. Smoothing glides the opponent after a correction: it cuts the "
            "count of jumps only where corrections are few. Data: docs/data/step16-*.csv.")
    figure.text(0.01, 0.005, textwrap.fill(note, 210), fontsize=8, color=TEXT_SECONDARY,
                ha="left", va="bottom")
    figure.tight_layout(rect=(0, 0.05, 1, 0.95))
    path = MEDIA / "step16-adaptive.png"
    figure.savefig(path, dpi=110, facecolor="white")
    plt.close(figure)
    print(f"wrote {path.relative_to(ROOT)}")


# Bytes of each message without its inputs, from the layouts in
# src/protocol/messages.cpp, and what each input adds.
KEYS_FIXED_BYTES = 10      # kind, tick, count, server tick
KEYS_PER_TICK_BYTES = 7    # input (3) and its view tick (4)
STATE_FIXED_BYTES = 15     # kind, input tick and input per player
PEER_FIXED_BYTES = 24      # kind, tick, count, advantage, hash tick, hash, ack, resends
PEER_PER_TICK_BYTES = 3
HEADER_BYTES = 28          # IPv4 without options and UDP


def plot_bandwidth(plt):
    """Bytes a second per player by round trip at 5% loss, and what makes the
    mean packet at the target conditions."""
    rows = read(BANDWIDTH)
    methods = METHODS + ["adaptive"]
    colors = dict(COLORS, adaptive=ADAPTIVE_COLOR)
    labels = dict(LABELS, adaptive="Adaptive")
    trips = [30, 100, 150, 200]

    def select(method, loss, rtt):
        return [row for row in rows if row["method"] == method
                and int(row["loss_percent"]) == loss and int(row["rtt_ms"]) == rtt]

    def mean_packet(method, way):
        cell = select(method, 5, 150)
        return sum(int(row[f"{way}_bytes"]) for row in cell) / sum(
            int(row[f"{way}_packets"]) for row in cell)

    figure, panels = plt.subplots(1, 3, figsize=(15, 5.2),
                                  gridspec_kw={"width_ratios": [1, 1, 1.35]})
    for ax, way, title in ((panels[0], "up", "What a player sends"),
                           (panels[1], "down", "What a player is sent")):
        for method in methods:
            ys = [statistics.mean(float(row[f"{way}_wire_bytes_per_s"])
                                  for row in select(method, 5, rtt)) / 1000 for rtt in trips]
            dashed = method in ("prediction", "adaptive")
            ax.plot(trips, ys, color=colors[method], marker="o", markersize=5,
                    linewidth=1.6, linestyle="--" if dashed else "-",
                    markerfacecolor="white" if dashed else colors[method],
                    label=labels[method])
        ax.set_xticks(trips)
        ax.set_xlabel("round trip (ms)", fontsize=8.5, color=TEXT_SECONDARY)
        ax.set_ylim(0, 8.5)
        ax.set_title(title, fontsize=10, color=TEXT)
        style(ax)
    panels[0].set_ylabel("kB a second on the wire, per player", fontsize=10, color=TEXT)
    panels[0].legend(frameon=False, fontsize=8.5, loc="lower right")

    # Mean packet at 150 ms and 5% loss, cut into its parts.
    ax = panels[2]
    bars = []
    for method in ("naive", "prediction"):
        keys = mean_packet(method, "up")
        bars.append((f"{labels[method]}, keys up", [
            ("IPv4 and UDP headers", HEADER_BYTES), ("message fields", KEYS_FIXED_BYTES),
            ("8 ticks of keys", 8 * 3), ("8 view ticks", 8 * 4),
            ("shot claims, resent keys", keys - KEYS_FIXED_BYTES - 8 * KEYS_PER_TICK_BYTES)]))
        state = mean_packet(method, "down")
        bars.append((f"{labels[method]}, states down", [
            ("IPv4 and UDP headers", HEADER_BYTES), ("message fields", STATE_FIXED_BYTES),
            ("the game state", state - STATE_FIXED_BYTES)]))
    for method in ("rollback", "adaptive"):
        peer = mean_packet(method, "up")
        bars.append((f"{labels[method]}, keys each way", [
            ("IPv4 and UDP headers", HEADER_BYTES), ("message fields", PEER_FIXED_BYTES),
            ("8 ticks of keys", 8 * PEER_PER_TICK_BYTES),
            ("shot claims, resent keys", peer - PEER_FIXED_BYTES - 8 * PEER_PER_TICK_BYTES)]))
    parts = {"IPv4 and UDP headers": "#c8c8c8", "message fields": "#8a8a8a",
             "8 ticks of keys": "#257de0", "8 view ticks": "#8fbcf0",
             "shot claims, resent keys": "#f47230", "the game state": "#00b894"}
    for y, (_, pieces) in enumerate(reversed(bars)):
        left = 0.0
        for part, size in pieces:
            ax.barh(y, size, left=left, color=parts[part], height=0.62)
            if size >= 9:
                ax.text(left + size / 2, y, f"{size:.0f}", ha="center", va="center",
                        fontsize=7.5, color=TEXT)
            left += size
        ax.text(left + 2, y, f"{left:.0f} B", va="center", fontsize=8, color=TEXT)
    ax.set_yticks(range(len(bars)), [name for name, _ in reversed(bars)], fontsize=8.5)
    ax.set_xlim(0, 200)
    ax.set_xlabel("bytes, mean packet at 150 ms and 5% loss", fontsize=8.5,
                  color=TEXT_SECONDARY)
    ax.set_title("What a packet is made of", fontsize=10, color=TEXT)
    style(ax)
    ax.grid(axis="y", visible=False)
    ax.grid(axis="x", color=GRID_LINE, linewidth=1)
    ax.legend([plt.Rectangle((0, 0), 1, 1, color=color) for color in parts.values()],
              list(parts), frameon=False, fontsize=7.5, loc="lower right")
    figure.suptitle("Bandwidth: 60 packets a second each way, under every method",
                    x=0.01, ha="left", fontsize=12.5, color=TEXT)
    note = ("Means of seeds 1 to 8, random and aiming bots and both players, 5% loss, target "
            "jitter; 0 and 10% loss move no point by more than 1%. Prediction sends what naive "
            "sends (its line covers naive's up); adaptive what rollback sends. With rollback, "
            "a peer sends again the keys the other has not acknowledged yet: they grow with "
            "the round trip. Message parts are worked out from the layouts in "
            "src/protocol/messages.cpp; the orange and green parts are the rest of the mean "
            "packet. Data: docs/data/step17-bandwidth.csv.")
    figure.text(0.01, 0.005, textwrap.fill(note, 200), fontsize=8, color=TEXT_SECONDARY,
                ha="left", va="bottom")
    figure.tight_layout(rect=(0, 0.07, 1, 0.94))
    path = MEDIA / "step17-bandwidth.png"
    figure.savefig(path, dpi=110, facecolor="white")
    plt.close(figure)
    print(f"wrote {path.relative_to(ROOT)}")


def plot_routes(plt):
    """One match of each route change, second by second: the round trip and
    the delay adaptive chose, then the frames frozen at the rollback limit."""
    rows = read(ROUTE_TRACE)
    kinds = [("rollback", "", "Rollback, delay 2", COLORS["rollback"], "-"),
             ("adaptive", "once", "Adaptive, chosen once", ADAPTIVE_COLOR, "--"),
             ("adaptive", "follow", "Adaptive, following", ADAPTIVE_COLOR, "-")]

    def series(route, method, adapt):
        return [row for row in rows if (int(row["rtt_from_ms"]), int(row["rtt_to_ms"])) == route
                and row["method"] == method and row["adapt"] == adapt
                and float(row["window_s"]) == 1.0]

    figure, panels = plt.subplots(2, 2, figsize=(14, 7.4), sharex=True,
                                  gridspec_kw={"height_ratios": [1.2, 1]})
    for column, route in enumerate([(50, 200), (200, 50)]):
        top, bottom = panels[0][column], panels[1][column]
        follow = series(route, "adaptive", "follow")
        seconds = [float(row["window_start_s"]) + 1 for row in follow]
        top.plot([0, 20, 20, 61], [route[0], route[0], route[1], route[1]], color=TEXT_SECONDARY,
                 linewidth=1.2, linestyle=":", label="the network's round trip")
        top.plot(seconds, [float(row["round_trip_median_ms"]) for row in follow],
                 color="#8a8a8a", linewidth=1.4, label="round trip adaptive measures")
        top.set_ylim(0, 260)
        top.set_ylabel("round trip (ms)", fontsize=9.5, color=TEXT)
        delay = top.twinx()
        for method, adapt, label, color, line in kinds:
            cells = series(route, method, adapt)
            delay.step([float(row["window_start_s"]) + 1 for row in cells],
                       [(int(row["delay_blue"]) + int(row["delay_red"])) / 2 for row in cells],
                       where="post", color=color, linewidth=1.8, linestyle=line, label=label)
        delay.set_ylim(-0.2, 3.2)
        delay.set_yticks([0, 1, 2, 3])
        delay.set_ylabel("input delay (ticks)", fontsize=9.5, color=TEXT)
        for side in ("top",):
            delay.spines[side].set_visible(False)
        delay.spines["right"].set_color(GRID_LINE)
        delay.tick_params(colors=TEXT_SECONDARY, labelsize=8.5)
        top.set_title(f"Round trip {route[0]} ms, then {route[1]} ms from 20 s",
                      fontsize=10.5, color=TEXT)
        style(top)
        for method, adapt, label, color, line in kinds:
            cells = series(route, method, adapt)
            bottom.plot([float(row["window_start_s"]) + 1 for row in cells],
                        [int(row["limit_waits"]) / 2 for row in cells], color=color,
                        linewidth=1.6, linestyle=line, label=label)
        bottom.set_ylim(0, 5)
        bottom.set_ylabel("frames frozen a second, per player", fontsize=9.5, color=TEXT)
        bottom.set_xlabel("seconds of match", fontsize=8.5, color=TEXT_SECONDARY)
        bottom.set_xlim(0, 61)
        for ax in (top, bottom):
            ax.axvline(20, color=GRID_LINE, linewidth=1.2, zorder=0)
        style(bottom)
        if column == 0:
            handles = top.get_legend_handles_labels()
            more = delay.get_legend_handles_labels()
            top.legend(handles[0] + more[0], handles[1] + more[1], frameon=False,
                       fontsize=8, loc="center right", bbox_to_anchor=(1, 0.5), ncols=2)
    figure.suptitle("A route change: following the round trip trades own key delay for "
                    "freezes", x=0.01, ha="left", fontsize=12.5, color=TEXT)
    note = ("One match of each, seed 1, random bots, 5% loss and the target jitter, second by "
            "second. Delays are the mean of both peers; adaptive uses its defaults (guess budget "
            "5, smoothing 3); the round trip it measures counts whole ticks, plus the tick the answer waits, so it reads above the network's. A frozen frame is a tick a peer waits because it has played "
            "as many ticks with guessed keys as the rollback limit (8) allows. Prediction is "
            "left out: its server keeps the pace of the first keys, and from 50 to 200 ms every "
            "key after the change arrives too late (docs/journal.md, step 18). Data: "
            "docs/data/step18-trace.csv; 8 seeds and both bots in docs/data/step18-routes.csv.")
    figure.text(0.01, 0.005, textwrap.fill(note, 190), fontsize=8, color=TEXT_SECONDARY,
                ha="left", va="bottom")
    figure.tight_layout(rect=(0, 0.06, 1, 0.95))
    path = MEDIA / "step18-routes.png"
    figure.savefig(path, dpi=110, facecolor="white")
    plt.close(figure)
    print(f"wrote {path.relative_to(ROOT)}")


def plot_paces(plt):
    """Prediction through each route change, second by second, --pace once and
    follow: the opponent's key delay, then the ticks follow has moved by."""
    rows = read(PACE_TRACE)
    color, dark, longest = COLORS["prediction"], "#8a3a10", 400

    def series(route, pace):
        return [row for row in rows if (int(row["rtt_from_ms"]), int(row["rtt_to_ms"])) == route
                and row["pace"] == pace and float(row["window_s"]) == 1.0]

    def seconds(cells):
        return [float(row["window_start_s"]) + 1 for row in cells]

    def delay(row):
        """Nothing where no key was seen, or only copies of much older ones."""
        value = float(row["opp_mean_ms"])
        return value if int(row["opp_changes"]) and value <= longest else float("nan")

    figure, panels = plt.subplots(2, 2, figsize=(14, 7.4), sharex=True, sharey="row",
                                  gridspec_kw={"height_ratios": [1.4, 1]})
    for column, route in enumerate([(50, 200), (200, 50)]):
        top, bottom = panels[0][column], panels[1][column]
        once, follow = series(route, "once"), series(route, "follow")
        top.plot([0, 20, 20, 61], [route[0], route[0], route[1], route[1]], color=TEXT_SECONDARY,
                 linewidth=1.2, linestyle=":", label="the network's round trip")
        top.plot(seconds(once), [delay(row) for row in once], color="#8a8a8a", linewidth=2,
                 linestyle="--", label="pace once")
        top.plot(seconds(follow), [delay(row) for row in follow], color=color, linewidth=2,
                 label="pace follow")
        top.set_ylim(0, longest)
        top.set_title(f"Round trip {route[0]} ms, then {route[1]} ms from 20 s",
                      fontsize=10.5, color=TEXT)
        if route[0] < route[1]:
            after = [row for row in once if float(row["window_start_s"]) >= 21]
            missing = sum(int(row["missing_inputs"]) for row in after) / 2 / len(after)
            top.text(22, 25, f"pace once: {missing:.0f} keys a second missing per player,\n"
                     "the opponent no longer answers", fontsize=8.5, color=TEXT,
                     bbox={"facecolor": "white", "edgecolor": "none", "pad": 2})
        for more, less, shade, line, label in [
                ("server_waits", "server_skips", dark, "-", "the server's queue"),
                ("opp_waits", "opp_steps", color, "--", "the opponent on screen")]:
            total, moved = 0, []
            for row in follow:
                total += int(row[more]) - int(row[less])
                moved.append(total / 2)
            bottom.step(seconds(follow), moved, where="post", color=shade, linewidth=2,
                        linestyle=line, label=label)
        bottom.axhline(0, color=GRID_LINE, linewidth=1.2, zorder=0)
        bottom.set_xlabel("seconds of match", fontsize=8.5, color=TEXT_SECONDARY)
        bottom.set_xlim(0, 61)
        for ax in (top, bottom):
            ax.axvline(20, color=GRID_LINE, linewidth=1.2, zorder=0)
            style(ax)
        if column == 0:
            top.set_ylabel("the opponent's keys on your screen (ms)", fontsize=9.5, color=TEXT)
            bottom.set_ylabel("ticks later (+) or sooner (-)\nthan at the start, pace follow",
                              fontsize=9.5, color=TEXT)
            top.legend(frameon=False, fontsize=8.5, loc="upper left")
            bottom.legend(frameon=False, fontsize=8.5, loc="lower left")
    figure.suptitle("Prediction through a route change: with a pace that follows, the players "
                    "keep playing", x=0.01, ha="left", fontsize=12.5, color=TEXT)
    note = ("One match of each, seed 1, random bots, 5% loss and the target jitter, second by "
            "second. Top: mean delay of the key changes seen that second, both players; seconds "
            "above 400 ms or with none seen are left blank. Bottom: waits minus skips so far, "
            "mean of both players; a tick is 16.7 ms. Data: docs/data/step20-trace.csv; 8 seeds, "
            "both bots and naive in docs/data/step20-routes.csv.")
    figure.text(0.01, 0.005, textwrap.fill(note, 190), fontsize=8, color=TEXT_SECONDARY,
                ha="left", va="bottom")
    figure.tight_layout(rect=(0, 0.06, 1, 0.95))
    path = MEDIA / "step20-pace.png"
    figure.savefig(path, dpi=110, facecolor="white")
    plt.close(figure)
    print(f"wrote {path.relative_to(ROOT)}")


# Round trips of the step 7 grid that roll back, light to dark as they grow.
CROWD_ROUND_TRIPS = [(50, "#a6e3d3"), (100, "#5cc9ac"), (150, "#00b894"), (250, "#00705a")]


def plot_crowd(plt):
    """With bodies beside the game: the deepest rollback that fits in a
    frame, against the depths the grid's matches play again, and the share
    of frames that run over."""
    cost = crowd_table.read_cost(CROWD_COST)
    frames = crowd_table.read_frames(5, TIMING)
    crowds = sorted(cost)
    figure, (left, right) = plt.subplots(1, 2, figsize=(14, 5.8))
    left.step(crowds, [crowd_table.deepest_fit(cost, crowd) for crowd in crowds], where="post",
              color=TEXT, linewidth=2, label="deepest rollback that fits in 16.7 ms")
    for rtt, color in CROWD_ROUND_TRIPS:
        counts = frames[rtt]
        deepest = max(depth for depth, count in counts.items() if count > 0)
        left.axhline(deepest, color=color, linewidth=1.6, linestyle=(0, (6, 3)))
        left.annotate(f"{rtt} ms: up to {deepest}", (crowds[0], deepest), xytext=(4, 3),
                      textcoords="offset points", fontsize=8.5, color=color)
        right.plot(crowds, [crowd_table.over_budget(cost, crowd, counts) for crowd in crowds],
                   color=color, linewidth=1.8, marker="o", markersize=3.5, label=f"{rtt} ms")
    left.set_ylim(0, 17)
    left.set_ylabel("ticks played again", fontsize=9.5, color=TEXT)
    left.set_title("What fits in a frame, and what the matches play again", fontsize=10.5,
                   color=TEXT)
    left.legend(frameon=False, fontsize=8.5, loc="upper right")
    right.set_ylabel("frames above 16.7 ms (%)", fontsize=9.5, color=TEXT)
    right.set_title("Frames that run over, 5% loss", fontsize=10.5, color=TEXT)
    right.legend(title="round trip", title_fontsize=8.5, frameon=False, fontsize=8.5,
                 loc="upper left")
    for ax in (left, right):
        ax.set_xlabel("bodies beside the game", fontsize=8.5, color=TEXT_SECONDARY)
        ax.set_xlim(0, crowds[-1] + 100)
        style(ax)
    figure.suptitle("A heavier game: rollback runs out of frame when a tick costs a few ms",
                    x=0.01, ha="left", fontsize=12.5, color=TEXT)
    note = ("Cost: latency_bench --crowd, the game plus N bodies that bump into each other "
            "(every pair checked, so the cost grows as N squared); a tick costs "
            f"{cost[1024][0] / 1000:.2f} ms at 1,024 bodies and {cost[2048][0] / 1000:.2f} ms at "
            "2,048, left to Windows to place; pinned to one of this PC's slow cores, it costs "
            "about twice as much. One Release build, times change from run to run; 16 means 16 "
            "or more, the deepest measured. Frames: the step 7 grid's rollback matches "
            "(input delay 2, limit 8, both peers, 8 seeds, random and aiming bots, 5% loss); a "
            "simulated match plays the same frames whatever the computer's speed, and a frame's "
            "work is a tick plus the ticks it plays again. Only frames that roll back can run "
            "over: about 4% of all frames from 100 ms. Data: docs/data/step19-cost.csv, "
            "docs/data/step7-timing.csv.")
    figure.text(0.01, 0.005, textwrap.fill(note, 190), fontsize=8, color=TEXT_SECONDARY,
                ha="left", va="bottom")
    figure.tight_layout(rect=(0, 0.15, 1, 0.95))
    path = MEDIA / "step19-crowd.png"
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
