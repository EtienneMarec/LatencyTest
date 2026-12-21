"""Draw a space-time diagram of one shot from `latency_hit_tool --trace`.

    latency_hit_tool --trace 135,160 [options] > trace.csv
    python scripts/timeline.py trace.csv out.png [--title TEXT] [--rtt 30,200]

One vertical line per machine (Blue, the server, Red; no server with
rollback), time going down in ticks of 16.7 ms. Every packet is a thin grey
arrow from its sending tick to the tick it was read; a lost one stops halfway
with a cross. In colour: the first packet to bring the shot's key to the
other side, and for each player the first state sent once the shot was played
(with rollback, no state: only the key). A band along the target's line marks
the ticks their own screen shows them hidden from the shooter. Labels: the
press, the tick the real game played the shot, and the tick each screen shows
the hit (its score changes).
"""

import argparse
import csv
import statistics
import sys
from pathlib import Path

import matplotlib

matplotlib.use("Agg")
import matplotlib.pyplot as plt  # noqa: E402

TEXT = "#191919"
TEXT_SECONDARY = "#666666"
GRID_LINE = "#e6e6e6"
PACKET = "#b3b3b3"
PLAYER_COLORS = {0: "#257de0", 1: "#e03c3c"}
SHOT = "#f47230"
STATE = "#00b894"
COVER = "#f5c542"
NAMES = {0: "Blue", 1: "Red", 2: "Server"}


def read(path):
    with open(path, newline="") as file:
        return list(csv.DictReader(file))


def received_ticks(row):
    return [int(tick) for tick in row["received"].split(";") if tick]


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("trace")
    parser.add_argument("out")
    parser.add_argument("--title", default="")
    parser.add_argument("--rtt", default="", help="round trips of Blue and Red, for the labels")
    arguments = parser.parse_args()

    rows = read(arguments.trace)
    packets = [row for row in rows if row["event"] == "packet"]
    screens = [row for row in rows if row["event"] == "screen"]
    shots = [row for row in rows if row["event"] == "shot"]
    if not packets or not shots:
        print("no packet or no shot in this trace", file=sys.stderr)
        return 1
    # The first hit, or else the first shot seen on target.
    shot = next((row for row in shots if row["hit"] == "1"), shots[0])
    hit = shot["hit"] == "1"
    shooter = int(shot["player"])
    target = 1 - shooter
    pressed = int(shot["pressed_tick"])
    played = int(shot["tick"])
    rollback = all(row["kind"] == "p" for row in packets)
    machines = [0, 1] if rollback else [0, 2, 1]
    x_of = {machine: index for index, machine in enumerate(machines)}
    first_tick = min(int(row["tick"]) for row in packets)
    last_tick = max(int(row["tick"]) for row in screens)

    # The usual delay of each direction, to place lost packets.
    delays = {}
    for row in packets:
        for tick in received_ticks(row):
            delays.setdefault((row["from"], row["to"]), []).append(tick - int(row["tick"]))

    # The packet that first brings the shot's key across: sent at or after
    # the press, and while the press is still in its history of 8.
    key_kind = "p" if rollback else "i"
    carrying = [row for row in packets
                if row["kind"] == key_kind and int(row["from"]) == shooter
                and pressed <= int(row["tick"]) < pressed + 8 and received_ticks(row)]
    key_packet = min(carrying, key=lambda row: min(received_ticks(row)), default=None)
    # For each player, the first state sent once the shot was played.
    state_packets = []
    if not rollback:
        for player in (0, 1):
            states = [row for row in packets
                      if row["kind"] == "s" and int(row["to"]) == player
                      and int(row["tick"]) >= played and received_ticks(row)]
            if states:
                state_packets.append(min(states, key=lambda row: min(received_ticks(row))))

    # The tick each screen first shows the hit: its score changes.
    shown = {}
    for player in (0, 1):
        own = sorted((row for row in screens if int(row["player"]) == player),
                     key=lambda row: int(row["tick"]))
        for before, after in zip(own, own[1:]):
            if int(after["rounds"]) > int(before["rounds"]):
                shown[player] = int(after["tick"])
                break
    # Only in the shot's round: once the hit is shown, a new round starts.
    hidden = [int(row["tick"]) for row in screens
              if int(row["player"]) == target and row["hidden"] == "1"
              and int(row["tick"]) < shown.get(target, last_tick + 1)]

    bottom = max([last_tick] + [max(received_ticks(row)) for row in [key_packet] + state_packets
                                if row is not None]) + 1
    height = 2.0 + 0.3 * (bottom - first_tick)
    figure, ax = plt.subplots(figsize=(4.2 + 2.6 * (len(machines) - 1), height))

    rtts = arguments.rtt.split(",") if arguments.rtt else []
    for machine in machines:
        x = x_of[machine]
        color = PLAYER_COLORS.get(machine, TEXT_SECONDARY)
        ax.plot([x, x], [first_tick - 0.5, bottom], color=color, linewidth=2, zorder=1)
        label = NAMES[machine]
        if machine in (0, 1) and len(rtts) == 2:
            label += f"\n{rtts[machine]} ms round trip"
        ax.text(x, first_tick - 1.2, label, ha="center", va="bottom", fontsize=10, color=color)

    # The band: ticks the target's own screen shows them hidden.
    for tick in hidden:
        x = x_of[target]
        ax.fill_between([x - 0.07, x + 0.07], tick - 0.5, tick + 0.5, color=COVER, alpha=0.55,
                        linewidth=0, zorder=0)

    def arrow(row, color, width, z):
        x0 = x_of[int(row["from"])]
        x1 = x_of[int(row["to"])]
        sent = int(row["tick"])
        for tick in received_ticks(row):
            ax.annotate("", xy=(x1, tick), xytext=(x0, sent),
                        arrowprops={"arrowstyle": "-|>", "color": color, "lw": width,
                                    "shrinkA": 0, "shrinkB": 0, "mutation_scale": 6 + 3 * width},
                        zorder=z)
        if not received_ticks(row):
            usual = statistics.median(delays.get((row["from"], row["to"]), [2]))
            xm = (x0 + x1) / 2
            ym = sent + usual / 2
            ax.plot([x0, xm], [sent, ym], color=color, linewidth=width, linestyle=(0, (3, 2)),
                    zorder=z)
            ax.plot([xm], [ym], marker="x", color=color, markersize=6, zorder=z)

    highlighted = {id(row) for row in [key_packet] + state_packets if row is not None}
    for row in packets:
        if id(row) not in highlighted:
            arrow(row, PACKET, 0.7, 2)
    if key_packet is not None:
        arrow(key_packet, SHOT, 2.2, 4)
    for row in state_packets:
        arrow(row, STATE, 2.2, 4)

    def label(x, tick, text, color, side):
        ax.plot([x], [tick], marker="o", markersize=7, color=color, markeredgecolor="white",
                markeredgewidth=1.2, zorder=5)
        offset = 0.09 if side == "right" else -0.09
        ax.text(x + offset, tick, text, ha="left" if side == "right" else "right", va="center",
                fontsize=9, color=color, zorder=5,
                bbox={"facecolor": "white", "edgecolor": "none", "pad": 1.0, "alpha": 0.85})

    outer = "right" if x_of[shooter] == len(machines) - 1 else "left"
    label(x_of[shooter], pressed, f"press, tick {pressed}", SHOT, "left" if outer == "left" else "right")
    if rollback:
        ax.text((len(machines) - 1) / 2, bottom - 0.2,
                f"the real game plays the shot at game tick {played}"
                + ("" if hit else ": a miss"), ha="center", va="bottom",
                fontsize=9, color=TEXT_SECONDARY)
    else:
        label(x_of[2], played, f"played, tick {played}" + ("" if hit else ": a miss"), TEXT,
              "right")
    for player, tick in shown.items():
        side = "left" if x_of[player] == 0 else "right"
        label(x_of[player], tick, f"hit shown, tick {tick}", PLAYER_COLORS[player], side)

    ax.set_ylim(bottom, first_tick - 2.6)
    ax.set_xlim(-0.95, len(machines) - 1 + 0.95)
    ax.set_xticks([])
    ticks = list(range(first_tick - first_tick % 5 + 5, bottom, 5))
    ax.set_yticks(ticks)
    ax.set_ylabel("tick (16.7 ms each)", fontsize=9, color=TEXT_SECONDARY)
    ax.grid(axis="y", color=GRID_LINE, linewidth=1)
    ax.set_axisbelow(True)
    for side in ("top", "right", "bottom"):
        ax.spines[side].set_visible(False)
    ax.spines["left"].set_color(GRID_LINE)
    ax.tick_params(colors=TEXT_SECONDARY, labelsize=8.5)
    if arguments.title:
        ax.set_title(arguments.title, fontsize=11, color=TEXT, loc="left", pad=34)
    handles = [plt.Line2D([], [], color=SHOT, linewidth=2.2, label="the shot's key"),
               plt.Line2D([], [], color=PACKET, linewidth=0.7, label="other packets"),
               plt.Line2D([], [], color=PACKET, linewidth=0.7, linestyle=(0, (3, 2)),
                          marker="x", label="lost")]
    if not rollback:
        handles.insert(1, plt.Line2D([], [], color=STATE, linewidth=2.2,
                                     label="first state after the shot"))
    handles.append(plt.Rectangle((0, 0), 1, 1, color=COVER, alpha=0.55,
                                 label=f"{NAMES[target]} hidden, on {NAMES[target]}'s screen"))
    ax.legend(handles=handles, frameon=False, fontsize=8, loc="upper center",
              bbox_to_anchor=(0.5, 0.0), ncol=3)
    figure.tight_layout()
    figure.savefig(arguments.out, dpi=110, facecolor="white")
    print(f"wrote {Path(arguments.out)}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
