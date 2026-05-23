#!/usr/bin/env python3
"""Generate an HTML performance report from greedy_benchmark CSV output.

Input directory must contain:
  - turns.csv from apps/greedy_benchmark.cpp
  - games.csv from apps/greedy_benchmark.cpp

Output:
  - index.html in the same directory
"""

from __future__ import annotations

import argparse
import csv
import html
import math
import pathlib
import statistics
from collections import defaultdict


def as_float(row: dict, key: str) -> float:
    try:
        return float(row[key])
    except (KeyError, ValueError):
        return 0.0


def as_int(row: dict, key: str) -> int:
    try:
        return int(row[key])
    except (KeyError, ValueError):
        return 0


def mean(values: list[float]) -> float:
    return statistics.fmean(values) if values else 0.0


def percentile(values: list[float], pct: float) -> float:
    if not values:
        return 0.0
    ordered = sorted(values)
    index = (len(ordered) - 1) * pct
    lower = math.floor(index)
    upper = math.ceil(index)
    if lower == upper:
        return ordered[lower]
    return ordered[lower] * (upper - index) + ordered[upper] * (index - lower)


def fmt(value: float, digits: int = 2) -> str:
    return f"{value:,.{digits}f}"


def load_csv(path: pathlib.Path) -> list[dict]:
    with path.open(newline="") as handle:
        return list(csv.DictReader(handle))


def group_turns(turns: list[dict]) -> list[dict]:
    grouped: dict[int, list[dict]] = defaultdict(list)
    for row in turns:
        grouped[as_int(row, "turn_index")].append(row)

    rows = []
    for turn_index in sorted(grouped):
        bucket = grouped[turn_index]
        rows.append(
            {
                "turn_index": turn_index,
                "count": len(bucket),
                "avg_elapsed_ms": mean([as_float(row, "elapsed_ms") for row in bucket]),
                "avg_moves_per_second": mean([as_float(row, "moves_per_second") for row in bucket]),
                "avg_legal_moves": mean([as_float(row, "legal_moves") for row in bucket]),
                "pass_rate": mean([1.0 if row.get("move_type") == "pass" else 0.0 for row in bucket]) * 100.0,
                "avg_board_tiles": mean([as_float(row, "board_tiles_after") for row in bucket]),
            }
        )
    return rows


def polyline_chart(title: str, rows: list[dict], y_key: str, y_label: str, color: str) -> str:
    if not rows:
        return empty_chart(title)

    width = 760
    height = 260
    left = 56
    right = 18
    top = 28
    bottom = 42
    plot_w = width - left - right
    plot_h = height - top - bottom

    xs = [row["turn_index"] for row in rows]
    ys = [float(row[y_key]) for row in rows]
    x_min, x_max = min(xs), max(xs)
    y_min, y_max = min(ys), max(ys)
    if x_min == x_max:
        x_max = x_min + 1
    if y_min == y_max:
        y_max = y_min + 1.0
    y_floor = min(0.0, y_min)

    def sx(x: float) -> float:
        return left + ((x - x_min) / (x_max - x_min)) * plot_w

    def sy(y: float) -> float:
        return top + (1.0 - ((y - y_floor) / (y_max - y_floor))) * plot_h

    points = " ".join(f"{sx(x):.1f},{sy(y):.1f}" for x, y in zip(xs, ys))
    y_ticks = [y_floor + (y_max - y_floor) * i / 4 for i in range(5)]
    x_ticks = [x_min + (x_max - x_min) * i / 4 for i in range(5)]

    grid = []
    for y in y_ticks:
        py = sy(y)
        grid.append(f'<line x1="{left}" y1="{py:.1f}" x2="{width-right}" y2="{py:.1f}" class="grid"/>')
        grid.append(f'<text x="{left-8}" y="{py+4:.1f}" text-anchor="end" class="tick">{fmt(y, 0)}</text>')
    for x in x_ticks:
        px = sx(x)
        grid.append(f'<text x="{px:.1f}" y="{height-16}" text-anchor="middle" class="tick">{int(round(x))}</text>')

    return f"""
    <section class="chart">
      <h2>{html.escape(title)}</h2>
      <svg viewBox="0 0 {width} {height}" role="img" aria-label="{html.escape(title)}">
        <text x="{left}" y="18" class="axis-label">{html.escape(y_label)}</text>
        {''.join(grid)}
        <line x1="{left}" y1="{top}" x2="{left}" y2="{height-bottom}" class="axis"/>
        <line x1="{left}" y1="{height-bottom}" x2="{width-right}" y2="{height-bottom}" class="axis"/>
        <polyline fill="none" stroke="{color}" stroke-width="3" points="{points}"/>
      </svg>
    </section>
    """


def histogram(title: str, values: list[float], unit: str, color: str) -> str:
    if not values:
        return empty_chart(title)
    width = 760
    height = 260
    left = 56
    right = 18
    top = 28
    bottom = 42
    plot_w = width - left - right
    plot_h = height - top - bottom

    bucket_count = min(16, max(4, int(math.sqrt(len(values)))))
    v_min, v_max = min(values), max(values)
    if v_min == v_max:
        v_max = v_min + 1.0
    bucket_size = (v_max - v_min) / bucket_count
    buckets = [0 for _ in range(bucket_count)]
    for value in values:
        index = min(bucket_count - 1, int((value - v_min) / bucket_size))
        buckets[index] += 1
    max_bucket = max(buckets) or 1
    bar_gap = 5
    bar_w = (plot_w - bar_gap * (bucket_count - 1)) / bucket_count

    bars = []
    for i, count in enumerate(buckets):
        x = left + i * (bar_w + bar_gap)
        h = (count / max_bucket) * plot_h
        y = top + plot_h - h
        label_value = v_min + bucket_size * i
        bars.append(f'<rect x="{x:.1f}" y="{y:.1f}" width="{bar_w:.1f}" height="{h:.1f}" fill="{color}" rx="3"/>')
        if i in {0, bucket_count - 1}:
            bars.append(f'<text x="{x + bar_w/2:.1f}" y="{height-16}" text-anchor="middle" class="tick">{fmt(label_value, 1)}</text>')

    return f"""
    <section class="chart">
      <h2>{html.escape(title)}</h2>
      <svg viewBox="0 0 {width} {height}" role="img" aria-label="{html.escape(title)}">
        <text x="{left}" y="18" class="axis-label">games</text>
        <text x="{width-right}" y="{height-16}" text-anchor="end" class="axis-label">{html.escape(unit)}</text>
        <line x1="{left}" y1="{top}" x2="{left}" y2="{height-bottom}" class="axis"/>
        <line x1="{left}" y1="{height-bottom}" x2="{width-right}" y2="{height-bottom}" class="axis"/>
        {''.join(bars)}
      </svg>
    </section>
    """


def empty_chart(title: str) -> str:
    return f'<section class="chart"><h2>{html.escape(title)}</h2><p>No data.</p></section>'


def summary_cards(turns: list[dict], games: list[dict]) -> str:
    elapsed_ms = [as_float(row, "elapsed_ms") for row in turns]
    moves_per_second = [as_float(row, "moves_per_second") for row in turns]
    legal_moves = [as_float(row, "legal_moves") for row in turns]
    game_times = [as_float(row, "total_elapsed_ms") / 1000.0 for row in games]
    max_turn_hits = sum(as_int(row, "max_turns_hit") for row in games)

    cards = [
        ("Games", f"{len(games):,}"),
        ("Turns", f"{len(turns):,}"),
        ("Avg Turn Time", f"{fmt(mean(elapsed_ms), 2)} ms"),
        ("P95 Turn Time", f"{fmt(percentile(elapsed_ms, 0.95), 2)} ms"),
        ("Avg Moves/Sec", f"{fmt(mean(moves_per_second), 1)}"),
        ("Avg Legal Moves", f"{fmt(mean(legal_moves), 1)}"),
        ("Avg Game Time", f"{fmt(mean(game_times), 2)} s"),
        ("Max-Turn Hits", f"{max_turn_hits:,}"),
    ]
    return "\n".join(
        f'<div class="card"><span>{html.escape(label)}</span><strong>{html.escape(value)}</strong></div>'
        for label, value in cards
    )


def recent_games_table(games: list[dict], limit: int = 12) -> str:
    rows = []
    for row in games[-limit:]:
        rows.append(
            "<tr>"
            f"<td>{html.escape(row['game_index'])}</td>"
            f"<td>{html.escape(row['seed'])}</td>"
            f"<td>{html.escape(row['turns'])}</td>"
            f"<td>{html.escape(row['player0_score'])}</td>"
            f"<td>{html.escape(row['player1_score'])}</td>"
            f"<td>{html.escape(row['spread'])}</td>"
            f"<td>{html.escape(row['avg_turn_elapsed_ms'])}</td>"
            f"<td>{html.escape(row['trace_hash'])}</td>"
            "</tr>"
        )
    return "\n".join(rows)


def build_report(run_dir: pathlib.Path) -> str:
    turns = load_csv(run_dir / "turns.csv")
    games = load_csv(run_dir / "games.csv")
    grouped = group_turns(turns)

    charts = [
        polyline_chart("Average Moves Per Second Per Turn", grouped, "avg_moves_per_second", "moves/sec", "#2f61ad"),
        polyline_chart("Average Time Taken Per Turn", grouped, "avg_elapsed_ms", "milliseconds", "#b34949"),
        polyline_chart("Average Legal Candidate Moves Per Turn", grouped, "avg_legal_moves", "candidate moves", "#6b8f3a"),
        polyline_chart("Pass Rate Per Turn", grouped, "pass_rate", "percent", "#8058a5"),
        polyline_chart("Average Board Tiles After Turn", grouped, "avg_board_tiles", "tiles", "#b6762d"),
        histogram(
            "Game Total Search Time Distribution",
            [as_float(row, "total_elapsed_ms") / 1000.0 for row in games],
            "seconds",
            "#2f61ad",
        ),
    ]

    return f"""<!doctype html>
<html lang="en">
<head>
  <meta charset="utf-8">
  <meta name="viewport" content="width=device-width, initial-scale=1">
  <title>Scrabble Greedy Benchmark</title>
  <style>
    body {{
      margin: 0;
      background: #f4f1e8;
      color: #1e2329;
      font-family: -apple-system, BlinkMacSystemFont, "Segoe UI", sans-serif;
    }}
    main {{
      max-width: 1180px;
      margin: 0 auto;
      padding: 28px;
    }}
    h1 {{
      margin: 0 0 8px;
      font-size: 34px;
    }}
    .muted {{
      color: #66707c;
      margin-bottom: 22px;
    }}
    .cards {{
      display: grid;
      grid-template-columns: repeat(auto-fit, minmax(180px, 1fr));
      gap: 12px;
      margin-bottom: 22px;
    }}
    .card, .chart, .table-card {{
      background: #fffdf8;
      border: 1px solid #ddd7c7;
      border-radius: 10px;
      box-shadow: 0 10px 24px rgba(46, 38, 24, 0.06);
    }}
    .card {{
      padding: 14px;
    }}
    .card span {{
      display: block;
      color: #66707c;
      font-size: 13px;
      font-weight: 800;
      margin-bottom: 4px;
    }}
    .card strong {{
      font-size: 24px;
    }}
    .charts {{
      display: grid;
      gap: 18px;
    }}
    .chart {{
      padding: 16px;
    }}
    .chart h2 {{
      margin: 0 0 10px;
      font-size: 18px;
    }}
    svg {{
      width: 100%;
      height: auto;
      display: block;
    }}
    .grid {{
      stroke: #e9dfce;
      stroke-width: 1;
    }}
    .axis {{
      stroke: #9b927f;
      stroke-width: 1.2;
    }}
    .tick, .axis-label {{
      fill: #66707c;
      font-size: 12px;
      font-weight: 700;
    }}
    .table-card {{
      padding: 16px;
      margin-top: 18px;
      overflow-x: auto;
    }}
    table {{
      width: 100%;
      border-collapse: collapse;
      font-size: 13px;
    }}
    th, td {{
      border-bottom: 1px solid #eee4d2;
      padding: 7px 6px;
      text-align: left;
    }}
  </style>
</head>
<body>
  <main>
    <h1>Scrabble Greedy Benchmark</h1>
    <div class="muted">Source: {html.escape(str(run_dir))}</div>
    <div class="cards">
      {summary_cards(turns, games)}
    </div>
    <div class="charts">
      {''.join(charts)}
    </div>
    <section class="table-card">
      <h2>Recent Game Traces</h2>
      <table>
        <thead>
          <tr><th>Game</th><th>Seed</th><th>Turns</th><th>P1</th><th>P2</th><th>Spread</th><th>Avg Turn ms</th><th>Trace Hash</th></tr>
        </thead>
        <tbody>{recent_games_table(games)}</tbody>
      </table>
    </section>
  </main>
</body>
</html>
"""


def main() -> int:
    parser = argparse.ArgumentParser(description="Generate HTML graphs for a greedy benchmark run")
    parser.add_argument("run_dir", help="Directory containing turns.csv and games.csv")
    args = parser.parse_args()

    run_dir = pathlib.Path(args.run_dir)
    if not (run_dir / "turns.csv").exists() or not (run_dir / "games.csv").exists():
        raise SystemExit(f"{run_dir} must contain turns.csv and games.csv")

    report = build_report(run_dir)
    out_path = run_dir / "index.html"
    out_path.write_text(report)
    print(out_path)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
