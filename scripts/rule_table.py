"""Print the step 11 proof tables, as Markdown.

From docs/data/step11-rules.csv: for each duel arena and each method or hit
rule, at one round trip pair played both ways round (default 30/200), each
player's share of the hits their screen showed that the real game refused
(as shooter), their share of the hits taken while their whole circle was
behind cover on their own screen (as target), the points they scored (a
trade is a point in no new round), and what the server did with their
shots: rewound, sent back to the present by per_shot, claims refused,
trades.

From docs/data/step11-trades.csv: under claim at 30/200, by trade window,
each player's trades and hits taken behind cover.

All seeds are summed before dividing.

    python scripts/rule_table.py [--pair 30,200]
"""

import argparse
import csv
from collections import defaultdict
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
DATA = ROOT / "docs" / "data"
ARENAS = ["peek", "crossing", "walls"]
# (method, hit_rule, rewind_limit_ms) in the order of --rules, with labels.
RULES = [
    ("naive", "present", "", "naive"),
    ("prediction", "present", "", "present"),
    ("prediction", "rewind", "200", "rewind 200 ms"),
    ("prediction", "rewind", "1000", "rewind 1,000 ms"),
    ("prediction", "claim", "", "claim"),
    ("prediction", "threshold", "1000", "threshold"),
    ("prediction", "per_shot", "1000", "per_shot"),
    ("rollback", "present", "", "rollback"),
]
FIELDS = ("shots_seen_hit", "seen_refused", "hits_taken", "hits_behind_cover", "score",
          "rounds_moving", "rounds_holding", "shots_rewound", "shots_cover_refused",
          "claims_too_old", "claims_too_far", "claims_blocked", "trades")


def share(part, whole):
    if whole == 0:
        return "-"
    return f"{100.0 * part / whole:.0f}% ({part}/{whole})"


def totals(path, key_of):
    sums = defaultdict(lambda: defaultdict(int))
    with open(path, newline="") as file:
        for row in csv.DictReader(file):
            key = key_of(row)
            if key is None:
                continue
            for field in FIELDS:
                if field in row:
                    sums[key][field] += int(row[field])
    return sums


def pair_of(text):
    low, high = text.split(",")
    return low, high


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--pair", default="30,200", help="two round trips, as in --rtt")
    parser.add_argument("--rules", default=str(DATA / "step11-rules.csv"))
    parser.add_argument("--trades", default=str(DATA / "step11-trades.csv"))
    args = parser.parse_args()
    low, high = pair_of(args.pair)
    pings = [low, high]

    def rule_key(row):
        if (row["rtt_ms"], row["opp_rtt_ms"]) not in ((low, high), (high, low)):
            return None
        return (row["arena"], row["method"], row["hit_rule"], row["rewind_limit_ms"],
                row["rtt_ms"])

    sums = totals(args.rules, rule_key)
    print(f"Round trips {low} and {high} ms, both ways round; 5% loss, seeds 1 to 8 summed. "
          f"Each cell: the {low} ms player / the {high} ms player.\n")
    print("| Arena | Rule | Seen hits refused | Hits taken behind cover | Points of rounds "
          "| Rewound | Sent back | Claims refused | Trades |")
    print("|---|---|---|---|---|---|---|---|---|")
    for arena in ARENAS:
        for method, rule, limit, label in RULES:
            cells = [sums[(arena, method, rule, limit, ping)] for ping in pings]

            def both(text_of):
                return " / ".join(text_of(cell) for cell in cells)

            rounds = cells[0]["rounds_moving"] + cells[0]["rounds_holding"]
            refused = lambda c: c["claims_too_old"] + c["claims_too_far"] + c["claims_blocked"]
            print(f"| {arena} | {label} "
                  f"| {both(lambda c: share(c['seen_refused'], c['shots_seen_hit']))} "
                  f"| {both(lambda c: share(c['hits_behind_cover'], c['hits_taken']))} "
                  f"| {both(lambda c: str(c['score']))} of {rounds} "
                  f"| {both(lambda c: str(c['shots_rewound']))} "
                  f"| {both(lambda c: str(c['shots_cover_refused']))} "
                  f"| {both(lambda c: str(refused(c)))} "
                  f"| {both(lambda c: str(c['trades']))} |")

    def trade_key(row):
        return (row["arena"], row["trade_window_ms"], row["rtt_ms"])

    trades = totals(args.trades, trade_key)
    windows = sorted({key[1] for key in trades}, key=int)
    print(f"\nClaim at 30 and 200 ms, both ways round, by trade window (whole ticks); "
          f"5% loss, seeds 1 to 8 summed. Each cell: the 30 ms player / the 200 ms player.\n")
    print("| Arena | Trade window | Trades | Hits taken behind cover | Points of rounds |")
    print("|---|---|---|---|---|")
    for arena in ARENAS:
        for window in windows:
            cells = [trades[(arena, window, ping)] for ping in ("30", "200")]
            rounds = cells[0]["rounds_moving"] + cells[0]["rounds_holding"]
            print(f"| {arena} | {window} ms "
                  f"| {cells[0]['trades']} / {cells[1]['trades']} "
                  f"| {share(cells[0]['hits_behind_cover'], cells[0]['hits_taken'])} / "
                  f"{share(cells[1]['hits_behind_cover'], cells[1]['hits_taken'])} "
                  f"| {cells[0]['score']} / {cells[1]['score']} of {rounds} |")


if __name__ == "__main__":
    main()
