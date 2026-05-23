#!/usr/bin/env python3
"""Plot move-generation timing by turn index for multiple thread counts.

Expected input layout:
  OUT/
    threads_1/turns.csv
    threads_1/games.csv
    ...
    threads_N/turns.csv
    threads_N/games.csv

Outputs:
  OUT/thread_turn_averages.csv
  OUT/thread_scaling.svg
  OUT/index.html
"""

from __future__ import annotations

import argparse
import csv
import html
import math
import pathlib
import statistics
from collections import defaultdict


COLORS = [
    "#1f77b4",
    "#d62728",
    "#2ca02c",
    "#9467bd",
    "#ff7f0e",
    "#17becf",
    "#8c564b",
    "#e377c2",
    "#7f7f7f",
    "#bcbd22",
    "#003f5c",
    "#ffa600",
]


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


def load_thread_run(run_dir: pathlib.Path) -> tuple[list[dict], list[dict]]:
    turns_path = run_dir / "turns.csv"
    games_path = run_dir / "games.csv"
    if not turns_path.exists() or not games_path.exists():
        raise FileNotFoundError(f"missing turns.csv or games.csv in {run_dir}")
    return load_csv(turns_path), load_csv(games_path)


def turn_averages(turns: list[dict]) -> dict[int, dict]:
    grouped: dict[int, list[dict]] = defaultdict(list)
    for row in turns:
        grouped[as_int(row, "turn_index")].append(row)

    rows = {}
    for turn_index, bucket in grouped.items():
        elapsed = [as_float(row, "elapsed_ms") for row in bucket]
        rows[turn_index] = {
            "avg_elapsed_ms": mean(elapsed),
            "samples": len(bucket),
        }
    return rows


def write_aggregate_csv(out_dir: pathlib.Path, thread_counts: list[int], averages_by_thread: dict[int, dict[int, dict]]) -> pathlib.Path:
    turn_indexes = sorted({turn for averages in averages_by_thread.values() for turn in averages})
    path = out_dir / "thread_turn_averages.csv"
    fieldnames = ["turn_index"]
    for thread_count in thread_counts:
        fieldnames.append(f"threads_{thread_count}_avg_ms")
        fieldnames.append(f"threads_{thread_count}_samples")

    with path.open("w", newline="") as handle:
        writer = csv.DictWriter(handle, fieldnames=fieldnames)
        writer.writeheader()
        for turn_index in turn_indexes:
            row = {"turn_index": turn_index}
            for thread_count in thread_counts:
                values = averages_by_thread.get(thread_count, {}).get(turn_index)
                row[f"threads_{thread_count}_avg_ms"] = "" if values is None else f"{values['avg_elapsed_ms']:.6f}"
                row[f"threads_{thread_count}_samples"] = "" if values is None else values["samples"]
            writer.writerow(row)
    return path


def line_chart(thread_counts: list[int], averages_by_thread: dict[int, dict[int, dict]]) -> str:
    width = 1180
    height = 620
    left = 72
    right = 190
    top = 40
    bottom = 62
    plot_w = width - left - right
    plot_h = height - top - bottom

    turn_indexes = sorted({turn for averages in averages_by_thread.values() for turn in averages})
    if not turn_indexes:
        return "<p>No timing data found.</p>"

    y_values = [
        values["avg_elapsed_ms"]
        for averages in averages_by_thread.values()
        for values in averages.values()
    ]
    x_min, x_max = min(turn_indexes), max(turn_indexes)
    y_min, y_max = 0.0, max(y_values) if y_values else 1.0
    if x_min == x_max:
        x_max = x_min + 1
    if y_max <= 0.0:
        y_max = 1.0
    y_max *= 1.08

    def sx(x: float) -> float:
        return left + ((x - x_min) / (x_max - x_min)) * plot_w

    def sy(y: float) -> float:
        return top + (1.0 - ((y - y_min) / (y_max - y_min))) * plot_h

    x_ticks = [x_min + (x_max - x_min) * i / 6 for i in range(7)]
    y_ticks = [y_min + (y_max - y_min) * i / 5 for i in range(6)]

    grid = []
    for y in y_ticks:
        py = sy(y)
        grid.append(f'<line x1="{left}" y1="{py:.1f}" x2="{width-right}" y2="{py:.1f}" class="grid"/>')
        grid.append(f'<text x="{left-10}" y="{py+4:.1f}" text-anchor="end" class="tick">{fmt(y, 1)}</text>')
    for x in x_ticks:
        px = sx(x)
        grid.append(f'<line x1="{px:.1f}" y1="{top}" x2="{px:.1f}" y2="{height-bottom}" class="grid"/>')
        grid.append(f'<text x="{px:.1f}" y="{height-26}" text-anchor="middle" class="tick">{int(round(x))}</text>')

    polylines = []
    legend = []
    for index, thread_count in enumerate(thread_counts):
        averages = averages_by_thread.get(thread_count, {})
        points = [
            f"{sx(turn):.1f},{sy(averages[turn]['avg_elapsed_ms']):.1f}"
            for turn in sorted(averages)
        ]
        if not points:
            continue
        color = COLORS[index % len(COLORS)]
        polylines.append(
            f'<polyline fill="none" stroke="{color}" stroke-width="2.2" '
            f'points="{" ".join(points)}"><title>{thread_count} threads</title></polyline>'
        )
        legend_y = top + 22 + index * 27
        legend.append(f'<line x1="{width-right+28}" y1="{legend_y}" x2="{width-right+56}" y2="{legend_y}" stroke="{color}" stroke-width="3"/>')
        legend.append(f'<text x="{width-right+66}" y="{legend_y+5}" class="legend">{thread_count} threads</text>')

    return f"""
    <svg viewBox="0 0 {width} {height}" role="img" aria-label="Thread scaling by turn number">
      <text x="{left}" y="24" class="axis-title">Average best-move search time by turn</text>
      <text x="{left}" y="{height-10}" class="axis-label">Turn number</text>
      <text x="20" y="{top + 12}" class="axis-label" transform="rotate(-90 20 {top + 12})">Average milliseconds</text>
      {''.join(grid)}
      <line x1="{left}" y1="{top}" x2="{left}" y2="{height-bottom}" class="axis"/>
      <line x1="{left}" y1="{height-bottom}" x2="{width-right}" y2="{height-bottom}" class="axis"/>
      {''.join(polylines)}
      {''.join(legend)}
    </svg>
    """


def summary_table(thread_counts: list[int], turns_by_thread: dict[int, list[dict]], games_by_thread: dict[int, list[dict]]) -> str:
    rows = []
    for thread_count in thread_counts:
        turns = turns_by_thread[thread_count]
        games = games_by_thread[thread_count]
        elapsed = [as_float(row, "elapsed_ms") for row in turns]
        total_ms = sum(elapsed)
        rows.append(
            "<tr>"
            f"<td>{thread_count}</td>"
            f"<td>{len(games)}</td>"
            f"<td>{len(turns)}</td>"
            f"<td>{fmt(mean(elapsed), 3)}</td>"
            f"<td>{fmt(percentile(elapsed, 0.95), 3)}</td>"
            f"<td>{fmt(percentile(elapsed, 0.99), 3)}</td>"
            f"<td>{fmt(total_ms, 1)}</td>"
            "</tr>"
        )
    return "\n".join(rows)


def trace_status(thread_counts: list[int], games_by_thread: dict[int, list[dict]]) -> str:
    baseline = [row.get("trace_hash", "") for row in games_by_thread[thread_counts[0]]]
    mismatches = []
    for thread_count in thread_counts[1:]:
        trace_hashes = [row.get("trace_hash", "") for row in games_by_thread[thread_count]]
        if trace_hashes != baseline:
            mismatches.append(thread_count)
    if not mismatches:
        return "All thread counts produced matching per-game trace hashes."
    values = ", ".join(str(value) for value in mismatches)
    return f"Warning: trace hashes differ for thread counts: {values}."


def build_report(out_dir: pathlib.Path, thread_counts: list[int]) -> str:
    turns_by_thread: dict[int, list[dict]] = {}
    games_by_thread: dict[int, list[dict]] = {}
    averages_by_thread: dict[int, dict[int, dict]] = {}

    for thread_count in thread_counts:
        turns, games = load_thread_run(out_dir / f"threads_{thread_count}")
        turns_by_thread[thread_count] = turns
        games_by_thread[thread_count] = games
        averages_by_thread[thread_count] = turn_averages(turns)

    aggregate_csv = write_aggregate_csv(out_dir, thread_counts, averages_by_thread)
    chart_svg = line_chart(thread_counts, averages_by_thread)
    svg_path = out_dir / "thread_scaling.svg"
    svg_path.write_text(chart_svg.strip() + "\n")
    total_games = len(games_by_thread[thread_counts[0]]) if thread_counts else 0
    total_runs = total_games * len(thread_counts)

    return f"""<!doctype html>
<html lang="en">
<head>
  <meta charset="utf-8">
  <meta name="viewport" content="width=device-width, initial-scale=1">
  <title>Scrabble Thread Scaling Benchmark</title>
  <style>
    body {{
      margin: 0;
      font-family: -apple-system, BlinkMacSystemFont, "Segoe UI", sans-serif;
      background: #f6f7f9;
      color: #1f2328;
    }}
    main {{
      max-width: 1240px;
      margin: 0 auto;
      padding: 28px 20px 44px;
    }}
    h1 {{
      margin: 0 0 8px;
      font-size: 28px;
    }}
    p {{
      color: #5b636f;
      margin: 6px 0;
    }}
    .panel {{
      background: #ffffff;
      border: 1px solid #d8dee6;
      border-radius: 8px;
      padding: 18px;
      margin-top: 18px;
      box-shadow: 0 1px 2px rgba(20, 24, 28, 0.04);
    }}
    svg {{
      width: 100%;
      height: auto;
      display: block;
    }}
    .grid {{
      stroke: #e4e8ee;
      stroke-width: 1;
    }}
    .axis {{
      stroke: #687282;
      stroke-width: 1.2;
    }}
    .tick, .legend, .axis-label {{
      fill: #596272;
      font-size: 13px;
    }}
    .axis-title {{
      fill: #1f2328;
      font-size: 19px;
      font-weight: 700;
    }}
    table {{
      border-collapse: collapse;
      width: 100%;
      margin-top: 12px;
      font-size: 14px;
    }}
    th, td {{
      border-bottom: 1px solid #e4e8ee;
      padding: 9px 8px;
      text-align: right;
    }}
    th:first-child, td:first-child {{
      text-align: left;
    }}
    th {{
      color: #3f4652;
      font-weight: 700;
    }}
    a {{
      color: #1f61b7;
    }}
  </style>
</head>
<body>
  <main>
    <h1>Thread Scaling Benchmark</h1>
    <p>Each line is one move-generator thread count from {thread_counts[0]} to {thread_counts[-1]}.</p>
    <p>X axis: turn number. Y axis: average milliseconds to find the best move across {total_games} deterministic games.</p>
    <p>{html.escape(trace_status(thread_counts, games_by_thread))}</p>
    <p>Aggregate CSV: <a href="{html.escape(aggregate_csv.name)}">{html.escape(aggregate_csv.name)}</a>. Standalone SVG: <a href="{html.escape(svg_path.name)}">{html.escape(svg_path.name)}</a>. Total game runs: {total_runs}.</p>
    <section class="panel">
      {chart_svg}
    </section>
    <section class="panel">
      <h2>Summary</h2>
      <table>
        <thead>
          <tr>
            <th>Threads</th>
            <th>Games</th>
            <th>Turns</th>
            <th>Avg ms</th>
            <th>P95 ms</th>
            <th>P99 ms</th>
            <th>Total ms</th>
          </tr>
        </thead>
        <tbody>
          {summary_table(thread_counts, turns_by_thread, games_by_thread)}
        </tbody>
      </table>
    </section>
  </main>
</body>
</html>
"""


def parse_args() -> argparse.Namespace:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("out_dir", type=pathlib.Path, help="Directory containing threads_N benchmark subdirectories")
    parser.add_argument("--min-threads", type=int, default=1)
    parser.add_argument("--max-threads", type=int, default=12)
    return parser.parse_args()


def main() -> int:
    args = parse_args()
    thread_counts = list(range(args.min_threads, args.max_threads + 1))
    html_text = build_report(args.out_dir, thread_counts)
    index_path = args.out_dir / "index.html"
    index_path.write_text(html_text)
    print(f"Wrote {index_path}")
    print(f"Wrote {args.out_dir / 'thread_turn_averages.csv'}")
    print(f"Wrote {args.out_dir / 'thread_scaling.svg'}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
