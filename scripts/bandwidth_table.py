"""Print the step 17 tables, as Markdown, from docs/data/step17-bandwidth.csv.

Every method with its default settings (rollback: input delay 2; adaptive:
guess budget 5, smoothing 3), the target jitter, copies and reordering. Up is
what a player sends, to the server or the other peer; down is what they are
sent. Bytes are the protocol's payload; on the wire adds 28 bytes of IPv4 and
UDP headers per packet. Counts stop when the match ends.

At the target conditions (150 ms, 5% loss): per player, packets and bytes a
second each way, the mean and largest packet. Means over seeds 1 to 8, both
kinds of bots and both players.

By round trip and loss: what a player sends and is sent a second on the
wire, up / down, in bytes; same means.

    python scripts/bandwidth_table.py
"""

import csv
import statistics
from collections import defaultdict
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
DATA = ROOT / "docs" / "data" / "step17-bandwidth.csv"
METHODS = ["naive", "prediction", "rollback", "adaptive"]
ROUND_TRIPS = [30, 100, 150, 200]
LOSSES = [0, 5, 10]


def read():
    with open(DATA, newline="") as file:
        return list(csv.DictReader(file))


def cells(rows):
    """Rows per (method, loss, round trip)."""
    grouped = defaultdict(list)
    for row in rows:
        grouped[(row["method"], int(row["loss_percent"]), int(row["rtt_ms"]))].append(row)
    return grouped


def mean(rows, column):
    return statistics.mean(float(row[column]) for row in rows)


def mean_packet(rows, way):
    """Bytes over packets, summed over the rows."""
    return sum(int(row[f"{way}_bytes"]) for row in rows) / sum(
        int(row[f"{way}_packets"]) for row in rows)


def main():
    grouped = cells(read())

    print("At 150 ms round trip and 5% loss, per player:\n")
    print("| method | up packets/s | up bytes/s | up on the wire | up mean packet | up largest "
          "| down packets/s | down bytes/s | down on the wire | down mean packet | down largest |")
    print("|---|" + "---:|" * 10)
    for method in METHODS:
        rows = grouped[(method, 5, 150)]
        cells_text = []
        for way in ("up", "down"):
            cells_text += [
                f"{mean(rows, f'{way}_packets_per_s'):.1f}",
                f"{mean(rows, f'{way}_bytes_per_s'):,.0f}",
                f"{mean(rows, f'{way}_wire_bytes_per_s'):,.0f}",
                f"{mean_packet(rows, way):.1f}",
                f"{max(int(row[f'{way}_largest_bytes']) for row in rows)}",
            ]
        print(f"| {method} | " + " | ".join(cells_text) + " |")

    print("\nOn the wire, bytes a second per player, up / down:\n")
    print("| method | loss | " + " | ".join(f"{rtt} ms" for rtt in ROUND_TRIPS) + " |")
    print("|---|---:|" + "---:|" * len(ROUND_TRIPS))
    for method in METHODS:
        for loss in LOSSES:
            values = []
            for rtt in ROUND_TRIPS:
                rows = grouped[(method, loss, rtt)]
                values.append(f"{mean(rows, 'up_wire_bytes_per_s'):,.0f} / "
                              f"{mean(rows, 'down_wire_bytes_per_s'):,.0f}")
            print(f"| {method} | {loss}% | " + " | ".join(values) + " |")


if __name__ == "__main__":
    main()
