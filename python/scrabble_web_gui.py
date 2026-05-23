#!/usr/bin/env python3
"""Browser GUI for the C++ Scrabble engine.

This avoids tkinter because Apple's bundled Tk can abort on some macOS 26
setups with: "macOS 26 required, have instead 16".
"""

from __future__ import annotations

import argparse
import ctypes
import json
import pathlib
import platform
import subprocess
import sys
import threading
import time
import urllib.parse
import webbrowser
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer


ROOT = pathlib.Path(__file__).resolve().parents[1]
BOARD_SIZE = 15
PREMIUM_LABELS = {
    0: "",
    1: "DL",
    2: "TL",
    3: "DW",
    4: "TW",
}
PLAYER_OPTIONS = {
    "human": "Human",
    "greedy-1": "Greedy Bot 1",
    "greedy-2": "Greedy Bot 2",
}


def is_bot(player_kind: str) -> bool:
    return player_kind.startswith("greedy-")


class EngineError(RuntimeError):
    pass


def library_name() -> str:
    system = platform.system()
    if system == "Darwin":
        return "libscrabble_c_api.dylib"
    if system == "Windows":
        return "scrabble_c_api.dll"
    return "libscrabble_c_api.so"


def ensure_library(build_dir: pathlib.Path, auto_build: bool) -> pathlib.Path:
    lib_path = build_dir / library_name()
    if lib_path.exists():
        return lib_path
    if not auto_build:
        raise EngineError(f"Engine library not found: {lib_path}")

    build_dir.mkdir(parents=True, exist_ok=True)
    subprocess.run(["cmake", "-S", str(ROOT), "-B", str(build_dir)], check=True)
    subprocess.run(["cmake", "--build", str(build_dir), "--target", "scrabble_c_api"], check=True)
    if not lib_path.exists():
        raise EngineError(f"Build finished but engine library was not created: {lib_path}")
    return lib_path


def default_lexicon_path() -> pathlib.Path:
    lexicon_dir = ROOT / "data" / "lexicons"
    if lexicon_dir.exists():
        preferred = lexicon_dir / "en.txt"
        if preferred.exists():
            return preferred
        candidates = sorted(path for path in lexicon_dir.iterdir() if path.is_file() and path.suffix.lower() == ".txt")
        if candidates:
            return candidates[0]
    return ROOT / "tests" / "fixtures" / "tiny_lexicon.txt"


class Engine:
    def __init__(self, lib_path: pathlib.Path, lexicon_path: pathlib.Path, seed: int) -> None:
        self._lib = ctypes.CDLL(str(lib_path))
        self._handle = None
        self._configure_signatures()
        error = ctypes.create_string_buffer(1024)
        self._handle = self._lib.scrabble_create_game(str(lexicon_path).encode(), seed, error, len(error))
        if not self._handle:
            raise EngineError(error.value.decode() or "Unable to create game")

    def close(self) -> None:
        if self._handle:
            self._lib.scrabble_destroy_game(self._handle)
            self._handle = None

    def _configure_signatures(self) -> None:
        handle = ctypes.c_void_p
        self._lib.scrabble_create_game.argtypes = [ctypes.c_char_p, ctypes.c_uint, ctypes.c_char_p, ctypes.c_int]
        self._lib.scrabble_create_game.restype = handle
        self._lib.scrabble_destroy_game.argtypes = [handle]
        self._lib.scrabble_destroy_game.restype = None
        self._lib.scrabble_current_player.argtypes = [handle]
        self._lib.scrabble_current_player.restype = ctypes.c_int
        self._lib.scrabble_game_over.argtypes = [handle]
        self._lib.scrabble_game_over.restype = ctypes.c_int
        self._lib.scrabble_bag_remaining.argtypes = [handle]
        self._lib.scrabble_bag_remaining.restype = ctypes.c_int
        self._lib.scrabble_player_score.argtypes = [handle, ctypes.c_int]
        self._lib.scrabble_player_score.restype = ctypes.c_int
        self._lib.scrabble_player_rack.argtypes = [handle, ctypes.c_int, ctypes.c_char_p, ctypes.c_int]
        self._lib.scrabble_player_rack.restype = ctypes.c_int
        self._lib.scrabble_board_letter.argtypes = [handle, ctypes.c_int, ctypes.c_int]
        self._lib.scrabble_board_letter.restype = ctypes.c_int
        self._lib.scrabble_board_blank.argtypes = [handle, ctypes.c_int, ctypes.c_int]
        self._lib.scrabble_board_blank.restype = ctypes.c_int
        self._lib.scrabble_board_premium.argtypes = [handle, ctypes.c_int, ctypes.c_int]
        self._lib.scrabble_board_premium.restype = ctypes.c_int
        self._lib.scrabble_apply_play.argtypes = [
            handle,
            ctypes.c_int,
            ctypes.c_int,
            ctypes.c_int,
            ctypes.c_char_p,
            ctypes.c_char_p,
            ctypes.c_int,
        ]
        self._lib.scrabble_apply_play.restype = ctypes.c_int
        self._lib.scrabble_apply_exchange.argtypes = [handle, ctypes.c_char_p, ctypes.c_char_p, ctypes.c_int]
        self._lib.scrabble_apply_exchange.restype = ctypes.c_int
        self._lib.scrabble_apply_pass.argtypes = [handle, ctypes.c_char_p, ctypes.c_int]
        self._lib.scrabble_apply_pass.restype = ctypes.c_int
        self._lib.scrabble_apply_best_move.argtypes = [handle, ctypes.POINTER(ctypes.c_int), ctypes.c_char_p, ctypes.c_int]
        self._lib.scrabble_apply_best_move.restype = ctypes.c_int
        self._lib.scrabble_apply_best_move_with_candidates.argtypes = [
            handle,
            ctypes.c_int,
            ctypes.POINTER(ctypes.c_int),
            ctypes.POINTER(ctypes.c_int),
            ctypes.c_char_p,
            ctypes.c_int,
            ctypes.c_char_p,
            ctypes.c_int,
        ]
        self._lib.scrabble_apply_best_move_with_candidates.restype = ctypes.c_int
        self._lib.scrabble_generate_moves.argtypes = [handle, ctypes.c_int, ctypes.c_char_p, ctypes.c_int]
        self._lib.scrabble_generate_moves.restype = ctypes.c_int

    def state(
        self,
        lexicon_path: pathlib.Path,
        player_kinds: list[str],
        last_message: str = "",
        bot_trace: dict | None = None,
    ) -> dict:
        board = []
        for row in range(BOARD_SIZE):
            row_cells = []
            for col in range(BOARD_SIZE):
                letter_value = self._lib.scrabble_board_letter(self._handle, row, col)
                letter = "" if letter_value == 0 else chr(letter_value)
                row_cells.append(
                    {
                        "letter": letter,
                        "blank": bool(self._lib.scrabble_board_blank(self._handle, row, col)),
                        "premium": self._lib.scrabble_board_premium(self._handle, row, col),
                    }
                )
            board.append(row_cells)

        return {
            "board": board,
            "currentPlayer": self._lib.scrabble_current_player(self._handle),
            "gameOver": bool(self._lib.scrabble_game_over(self._handle)),
            "bagRemaining": self._lib.scrabble_bag_remaining(self._handle),
            "players": [
                {
                    "score": self._lib.scrabble_player_score(self._handle, 0),
                    "rack": self.rack(0),
                    "kind": player_kinds[0],
                    "label": PLAYER_OPTIONS[player_kinds[0]],
                },
                {
                    "score": self._lib.scrabble_player_score(self._handle, 1),
                    "rack": self.rack(1),
                    "kind": player_kinds[1],
                    "label": PLAYER_OPTIONS[player_kinds[1]],
                },
            ],
            "playerOptions": PLAYER_OPTIONS,
            "lexicon": str(lexicon_path),
            "message": last_message,
            "botTrace": bot_trace,
        }

    def rack(self, player: int) -> str:
        out = ctypes.create_string_buffer(64)
        self._lib.scrabble_player_rack(self._handle, player, out, len(out))
        return out.value.decode()

    def current_player(self) -> int:
        return self._lib.scrabble_current_player(self._handle)

    def game_over(self) -> bool:
        return bool(self._lib.scrabble_game_over(self._handle))

    def play(self, row: int, col: int, direction: int, word: str) -> tuple[bool, str]:
        out = ctypes.create_string_buffer(2048)
        ok = self._lib.scrabble_apply_play(self._handle, row, col, direction, word.encode(), out, len(out))
        return bool(ok), out.value.decode()

    def exchange(self, tiles: str) -> tuple[bool, str]:
        out = ctypes.create_string_buffer(2048)
        ok = self._lib.scrabble_apply_exchange(self._handle, tiles.encode(), out, len(out))
        return bool(ok), out.value.decode()

    def pass_turn(self) -> tuple[bool, str]:
        out = ctypes.create_string_buffer(2048)
        ok = self._lib.scrabble_apply_pass(self._handle, out, len(out))
        return bool(ok), out.value.decode()

    def apply_best_move(self) -> tuple[bool, str, int]:
        out = ctypes.create_string_buffer(2048)
        score = ctypes.c_int(0)
        ok = self._lib.scrabble_apply_best_move(self._handle, ctypes.byref(score), out, len(out))
        return bool(ok), out.value.decode(), score.value

    def bot_turn(self, display_limit: int = 50) -> dict:
        result_out = ctypes.create_string_buffer(2048)
        candidates_out = ctypes.create_string_buffer(262144)
        score = ctypes.c_int(0)
        candidate_count = ctypes.c_int(0)
        started = time.perf_counter()
        ok = self._lib.scrabble_apply_best_move_with_candidates(
            self._handle,
            display_limit,
            ctypes.byref(score),
            ctypes.byref(candidate_count),
            result_out,
            len(result_out),
            candidates_out,
            len(candidates_out),
        )
        elapsed_ms = max((time.perf_counter() - started) * 1000.0, 0.001)
        candidates = parse_serialized_moves(candidates_out.value.decode())
        return {
            "ok": bool(ok),
            "message": result_out.value.decode(),
            "score": score.value,
            "elapsedMs": elapsed_ms,
            "candidateCount": candidate_count.value,
            "movesPerSecond": candidate_count.value / (elapsed_ms / 1000.0),
            "displayedCandidateCount": len(candidates),
            "candidates": candidates,
        }

    def moves(self, limit: int = 20) -> list[dict]:
        out = ctypes.create_string_buffer(65536)
        self._lib.scrabble_generate_moves(self._handle, limit, out, len(out))
        return parse_serialized_moves(out.value.decode())


def parse_serialized_moves(serialized: str) -> list[dict]:
    rows = []
    for rank, line in enumerate(serialized.splitlines(), start=1):
        parts = line.split("|")
        if len(parts) == 5:
            rows.append(
                {
                    "rank": rank,
                    "coord": parts[0],
                    "direction": parts[1],
                    "word": parts[2],
                    "score": int(parts[3]),
                    "leave": parts[4],
                }
            )
    return rows


class AppState:
    def __init__(self, lib_path: pathlib.Path, lexicon_path: pathlib.Path, seed: int) -> None:
        self.lib_path = lib_path
        self.lexicon_path = lexicon_path
        self.seed = seed
        self.lock = threading.Lock()
        self.last_message = f"Loaded {lexicon_path}"
        self.player_kinds = ["human", "human"]
        self.last_bot_trace = None
        self.engine = Engine(lib_path, lexicon_path, seed)

    def reset(self) -> None:
        self.engine.close()
        self.engine = Engine(self.lib_path, self.lexicon_path, self.seed)
        self.last_message = "New game started."
        self.last_bot_trace = None

    def set_player_kind(self, player_index: int, kind: str) -> None:
        if player_index < 0 or player_index >= len(self.player_kinds):
            raise ValueError("player index out of range")
        if kind not in PLAYER_OPTIONS:
            raise ValueError("unknown player type")
        self.player_kinds[player_index] = kind
        self.last_message = f"Player {player_index + 1} set to {PLAYER_OPTIONS[kind]}."

    def maybe_apply_bot_turn(self) -> None:
        if self.engine.game_over():
            return
        current_player = self.engine.current_player()
        player_kind = self.player_kinds[current_player]
        if not is_bot(player_kind):
            return
        trace = self.engine.bot_turn(display_limit=50)
        trace["player"] = current_player
        trace["playerLabel"] = PLAYER_OPTIONS[player_kind]
        self.last_bot_trace = trace
        self.last_message = f"{PLAYER_OPTIONS[player_kind]}: {trace['message']}"


HTML_PAGE = r"""<!doctype html>
<html lang="en">
<head>
  <meta charset="utf-8">
  <meta name="viewport" content="width=device-width, initial-scale=1">
  <title>Scrabble Engine</title>
  <style>
    :root {
      color-scheme: light;
      --ink: #1e2329;
      --muted: #67707b;
      --line: #d9d1c1;
      --panel: #fffdf8;
      --page: #f4f1e8;
      --normal: #eee5d2;
      --dl: #b9d7ef;
      --tl: #5e96ce;
      --dw: #efb1ae;
      --tw: #ce5757;
      --tile: #fff2c2;
      --accent: #2f61ad;
      --accent-dark: #224b86;
      font-family: -apple-system, BlinkMacSystemFont, "Segoe UI", sans-serif;
    }
    body {
      margin: 0;
      background: var(--page);
      color: var(--ink);
    }
    main {
      display: grid;
      grid-template-columns: minmax(660px, 930px) minmax(360px, 460px);
      justify-content: center;
      align-items: start;
      gap: 22px;
      min-height: 100vh;
      padding: 22px;
      box-sizing: border-box;
    }
    .board-wrap {
      align-self: start;
      background: var(--panel);
      border: 1px solid var(--line);
      border-radius: 10px;
      padding: 16px;
      box-shadow: 0 12px 30px rgba(46, 38, 24, 0.08);
      overflow: auto;
    }
    .board-header {
      display: flex;
      justify-content: space-between;
      align-items: end;
      gap: 16px;
      margin-bottom: 12px;
    }
    .board-title {
      font-size: 22px;
      font-weight: 900;
    }
    .legend {
      display: flex;
      flex-wrap: wrap;
      justify-content: flex-end;
      gap: 6px;
      color: var(--muted);
      font-size: 12px;
      font-weight: 800;
    }
    .legend span {
      border: 1px solid rgba(0, 0, 0, 0.12);
      border-radius: 999px;
      padding: 3px 8px;
    }
    .board {
      display: grid;
      grid-template-columns: 28px repeat(15, minmax(38px, 1fr));
      gap: 3px;
      width: 100%;
      min-width: 720px;
    }
    .head, .row-head {
      display: grid;
      place-items: center;
      color: var(--muted);
      font-weight: 700;
      font-size: 13px;
    }
    .cell {
      aspect-ratio: 1 / 1;
      border: 1px solid var(--line);
      display: grid;
      place-items: center;
      font-weight: 800;
      font-size: 20px;
      cursor: pointer;
      user-select: none;
      border-radius: 7px;
      box-shadow: inset 0 -2px rgba(0, 0, 0, 0.04);
    }
    .cell.empty {
      font-size: 12px;
      color: rgba(0, 0, 0, 0.55);
    }
    .cell.tile {
      background: var(--tile);
      color: #151515;
      border-color: #d8bd74;
      box-shadow: inset 0 -3px rgba(0, 0, 0, 0.08);
    }
    .cell.blank {
      color: #48515d;
      font-style: italic;
    }
    .selected {
      outline: 3px solid var(--accent);
    }
    aside {
      display: grid;
      grid-template-rows: auto auto auto auto auto minmax(220px, 1fr);
      gap: 12px;
      max-height: calc(100vh - 44px);
      overflow: auto;
    }
    section {
      background: var(--panel);
      border: 1px solid #ddd7c7;
      border-radius: 8px;
      padding: 12px;
      box-shadow: 0 8px 20px rgba(46, 38, 24, 0.05);
    }
    h1 {
      font-size: 28px;
      margin: 0 0 8px;
      letter-spacing: 0;
    }
    h2 {
      font-size: 15px;
      margin: 0 0 10px;
      color: var(--muted);
      text-transform: uppercase;
      letter-spacing: 0.04em;
    }
    .score-grid {
      display: grid;
      gap: 10px;
      font-size: 15px;
    }
    .meta-row {
      display: flex;
      justify-content: space-between;
      gap: 10px;
      color: var(--muted);
    }
    .meta-row strong {
      color: var(--ink);
      text-align: right;
    }
    .lexicon-name {
      max-width: 230px;
      overflow: hidden;
      text-overflow: ellipsis;
      white-space: nowrap;
    }
    .player-cards {
      display: grid;
      gap: 8px;
      margin-top: 2px;
    }
    .player-card {
      border: 1px solid #e0d8c8;
      background: #faf6ec;
      border-radius: 8px;
      padding: 10px;
    }
    .player-card.active {
      border-color: var(--accent);
      box-shadow: 0 0 0 2px rgba(47, 97, 173, 0.12);
    }
    .player-card-top {
      display: flex;
      justify-content: space-between;
      gap: 8px;
      align-items: center;
      margin-bottom: 8px;
    }
    .score-pill {
      background: var(--accent);
      color: white;
      border-radius: 999px;
      padding: 4px 9px;
      font-weight: 900;
      font-size: 13px;
    }
    .rack {
      display: flex;
      flex-wrap: wrap;
      gap: 4px;
      margin-bottom: 6px;
    }
    .rack-tile {
      width: 28px;
      height: 32px;
      display: grid;
      place-items: center;
      background: var(--tile);
      border: 1px solid #d8bd74;
      border-radius: 5px;
      font-family: ui-monospace, SFMono-Regular, Menlo, monospace;
      font-size: 18px;
      font-weight: 900;
      box-shadow: inset 0 -2px rgba(0, 0, 0, 0.08);
    }
    .player-kind {
      color: var(--muted);
      font-size: 13px;
      font-weight: 800;
    }
    label {
      display: block;
      font-size: 13px;
      color: var(--muted);
      margin-bottom: 4px;
      font-weight: 700;
    }
    input, select, button {
      font: inherit;
      box-sizing: border-box;
    }
    input, select {
      width: 100%;
      border: 1px solid #c9c2b3;
      border-radius: 6px;
      padding: 8px;
      background: white;
    }
    .form-grid {
      display: grid;
      grid-template-columns: 1fr 1fr;
      gap: 10px;
    }
    .full {
      grid-column: 1 / -1;
    }
    .buttons {
      display: grid;
      grid-template-columns: 1fr 1fr;
      gap: 8px;
      margin-top: 10px;
    }
    .player-selects {
      display: grid;
      grid-template-columns: 1fr 1fr;
      gap: 10px;
    }
    .thinking-panel {
      display: grid;
      gap: 10px;
    }
    .thinking-stats {
      display: grid;
      grid-template-columns: 1fr 1fr 1fr;
      gap: 8px;
    }
    .stat {
      border: 1px solid #e0d8c8;
      border-radius: 8px;
      background: #faf6ec;
      padding: 8px;
    }
    .stat span {
      display: block;
      color: var(--muted);
      font-size: 12px;
      font-weight: 800;
      margin-bottom: 3px;
    }
    .stat strong {
      font-size: 16px;
    }
    .thinking-meter {
      height: 8px;
      background: #e8dfcf;
      border-radius: 999px;
      overflow: hidden;
    }
    .thinking-meter div {
      height: 100%;
      width: 0%;
      background: linear-gradient(90deg, var(--accent), #65a3d8);
      border-radius: inherit;
    }
    .thinking-meter.running div {
      animation: thinkingSweep 1.2s linear infinite;
      width: 45%;
    }
    @keyframes thinkingSweep {
      0% { transform: translateX(-100%); }
      100% { transform: translateX(230%); }
    }
    .candidate-list {
      max-height: 240px;
      overflow: auto;
      border: 1px solid #e7decd;
      border-radius: 8px;
    }
    .candidate-row {
      display: grid;
      grid-template-columns: 34px 54px 60px 1fr 54px 74px;
      gap: 6px;
      align-items: center;
      padding: 6px 8px;
      border-bottom: 1px solid #efe6d5;
      font-size: 13px;
    }
    .candidate-row:last-child {
      border-bottom: 0;
    }
    .candidate-row.best {
      background: #edf4ff;
      font-weight: 900;
    }
    .candidate-word {
      font-family: ui-monospace, SFMono-Regular, Menlo, monospace;
      overflow: hidden;
      text-overflow: ellipsis;
      white-space: nowrap;
    }
    button {
      border: 0;
      border-radius: 6px;
      padding: 9px 10px;
      background: var(--accent);
      color: white;
      font-weight: 800;
      cursor: pointer;
    }
    button:hover {
      background: var(--accent-dark);
    }
    button.secondary {
      background: #5f6874;
    }
    .message {
      margin-top: 10px;
      color: var(--accent);
      font-weight: 700;
      min-height: 22px;
    }
    .message.bad {
      color: #a82929;
    }
    table {
      width: 100%;
      border-collapse: collapse;
      font-size: 13px;
    }
    th, td {
      padding: 5px 4px;
      border-bottom: 1px solid #eee4d2;
      text-align: left;
    }
    tbody tr {
      cursor: pointer;
    }
    tbody tr:hover {
      background: #f0f6ff;
    }
    @media (max-width: 960px) {
      main {
        grid-template-columns: 1fr;
        padding: 12px;
      }
      aside {
        max-height: none;
      }
    }
  </style>
</head>
<body>
<main>
  <div class="board-wrap">
    <div class="board-header">
      <div class="board-title">Board</div>
      <div class="legend">
        <span>DL</span><span>TL</span><span>DW</span><span>TW</span>
      </div>
    </div>
    <div id="board" class="board"></div>
  </div>
  <aside>
    <section>
      <h1>Scrabble Engine</h1>
      <div id="summary" class="score-grid"></div>
      <div id="message" class="message"></div>
    </section>
    <section>
      <h2>Players</h2>
      <div class="player-selects">
        <div>
          <label for="player0">Player 1</label>
          <select id="player0" onchange="setPlayerKind(0, this.value)"></select>
        </div>
        <div>
          <label for="player1">Player 2</label>
          <select id="player1" onchange="setPlayerKind(1, this.value)"></select>
        </div>
      </div>
    </section>
    <section>
      <h2>Bot Thinking</h2>
      <div id="botThinking" class="thinking-panel"></div>
    </section>
    <section>
      <h2>Play</h2>
      <div class="form-grid">
        <div>
          <label for="square">Square</label>
          <input id="square" value="H8">
        </div>
        <div>
          <label for="direction">Direction</label>
          <select id="direction">
            <option value="0">Across</option>
            <option value="1">Down</option>
          </select>
        </div>
        <div class="full">
          <label for="word">Word</label>
          <input id="word" placeholder="lowercase letters are blanks">
        </div>
      </div>
      <div class="buttons">
        <button id="playButton" onclick="playWord()">Play</button>
        <button class="secondary" onclick="newGame()">New Game</button>
      </div>
    </section>
    <section>
      <h2>Turn</h2>
      <label for="exchange">Exchange Tiles</label>
      <input id="exchange" placeholder="AE?">
      <div class="buttons">
        <button id="exchangeButton" onclick="exchangeTiles()">Exchange</button>
        <button id="passButton" class="secondary" onclick="passTurn()">Pass</button>
      </div>
    </section>
    <section>
      <h2>Generated Moves</h2>
      <table>
        <thead><tr><th>Sq</th><th>Dir</th><th>Word</th><th>Score</th><th>Leave</th></tr></thead>
        <tbody id="moves"></tbody>
      </table>
    </section>
  </aside>
</main>
<script>
const premiumLabels = ["", "DL", "TL", "DW", "TW"];
const premiumClasses = ["normal", "dl", "tl", "dw", "tw"];
const premiumColors = ["var(--normal)", "var(--dl)", "var(--tl)", "var(--dw)", "var(--tw)"];
let state = null;
let selected = [7, 7];
let botTurnInFlight = false;
let thinkingStartedAt = null;
let thinkingTimer = null;

function coord(row, col) {
  return String.fromCharCode(65 + col) + String(row + 1);
}

function parseSquare(value) {
  const text = value.trim().toUpperCase();
  if (!/^[A-O](?:[1-9]|1[0-5])$/.test(text)) return null;
  return { row: Number(text.slice(1)) - 1, col: text.charCodeAt(0) - 65 };
}

async function api(path, body = null) {
  const options = body ? {
    method: "POST",
    headers: { "Content-Type": "application/json" },
    body: JSON.stringify(body),
  } : {};
  const response = await fetch(path, options);
  if (!response.ok) throw new Error(await response.text());
  return await response.json();
}

async function loadState() {
  state = await api("/api/state");
  render();
  maybeRunBotTurn();
}

function render() {
  renderBoard();
  renderPlayers();
  renderSummary();
  renderBotTrace();
  updateManualControls();
  renderMoves();
}

function renderBoard() {
  const board = document.getElementById("board");
  board.innerHTML = "<div></div>";
  for (let col = 0; col < 15; col++) {
    const head = document.createElement("div");
    head.className = "head";
    head.textContent = String.fromCharCode(65 + col);
    board.appendChild(head);
  }
  for (let row = 0; row < 15; row++) {
    const rowHead = document.createElement("div");
    rowHead.className = "row-head";
    rowHead.textContent = String(row + 1);
    board.appendChild(rowHead);
    for (let col = 0; col < 15; col++) {
      const cell = state.board[row][col];
      const el = document.createElement("div");
      el.className = "cell";
      if (cell.letter) {
        el.classList.add("tile");
        if (cell.blank) el.classList.add("blank");
        el.textContent = cell.blank ? cell.letter.toLowerCase() : cell.letter;
      } else {
        el.classList.add("empty");
        el.style.background = premiumColors[cell.premium] || premiumColors[0];
        el.textContent = premiumLabels[cell.premium] || "";
      }
      if (selected && selected[0] === row && selected[1] === col) el.classList.add("selected");
      el.onclick = () => {
        selected = [row, col];
        document.getElementById("square").value = coord(row, col);
        renderBoard();
      };
      board.appendChild(el);
    }
  }
}

function renderSummary() {
  const summary = document.getElementById("summary");
  summary.innerHTML = `
    <div class="meta-row"><span>Current Turn</span><strong>Player ${state.currentPlayer + 1}</strong></div>
    <div class="meta-row"><span>Bag</span><strong>${state.bagRemaining} tiles</strong></div>
    <div class="meta-row"><span>Lexicon</span><strong class="lexicon-name" title="${escapeHtml(state.lexicon)}">${escapeHtml(pathBaseName(state.lexicon))}</strong></div>
    <div class="player-cards">
      ${renderPlayerCard(0)}
      ${renderPlayerCard(1)}
    </div>
  `;
  const message = document.getElementById("message");
  message.textContent = state.message || "";
  message.classList.toggle("bad", state.message && state.message.startsWith("Illegal"));
}

function renderPlayerCard(player) {
  const data = state.players[player];
  const active = state.currentPlayer === player ? " active" : "";
  return `
    <div class="player-card${active}">
      <div class="player-card-top">
        <strong>Player ${player + 1}</strong>
        <span class="score-pill">Score ${data.score}</span>
      </div>
      <div class="rack" aria-label="Player ${player + 1} rack">${rackTiles(data.rack)}</div>
      <div class="player-kind">${data.label}</div>
    </div>
  `;
}

function rackTiles(rack) {
  if (!rack) return "";
  return rack.split("").map(tile => `<span class="rack-tile">${escapeHtml(tile)}</span>`).join("");
}

function pathBaseName(path) {
  const parts = path.split(/[\\/]/);
  return parts[parts.length - 1] || path;
}

function renderPlayers() {
  for (let player = 0; player < 2; player++) {
    const select = document.getElementById(`player${player}`);
    if (!select.dataset.ready) {
      for (const [value, label] of Object.entries(state.playerOptions)) {
        const option = document.createElement("option");
        option.value = value;
        option.textContent = label;
        select.appendChild(option);
      }
      select.dataset.ready = "1";
    }
    select.value = state.players[player].kind;
  }
}

function currentPlayerIsBot() {
  const kind = state.players[state.currentPlayer].kind;
  return kind.startsWith("greedy-");
}

function updateManualControls() {
  const disabled = state.gameOver || currentPlayerIsBot() || botTurnInFlight;
  for (const id of ["square", "direction", "word", "exchange", "playButton", "exchangeButton", "passButton"]) {
    document.getElementById(id).disabled = disabled;
  }
}

function renderBotTrace() {
  const panel = document.getElementById("botThinking");
  if (botTurnInFlight && thinkingStartedAt) {
    const elapsed = ((Date.now() - thinkingStartedAt) / 1000).toFixed(1);
    panel.innerHTML = `
      <div><strong>${state.players[state.currentPlayer].label}</strong> is generating legal moves...</div>
      <div class="thinking-meter running"><div></div></div>
      <div class="thinking-stats">
        <div class="stat"><span>Elapsed</span><strong id="liveElapsed">${elapsed}s</strong></div>
        <div class="stat"><span>Mode</span><strong>Greedy</strong></div>
        <div class="stat"><span>Choice</span><strong>Top score</strong></div>
      </div>
    `;
    return;
  }

  const trace = state.botTrace;
  if (!trace) {
    panel.innerHTML = `
      <div class="stat">
        <span>Status</span>
        <strong>No bot turn yet</strong>
      </div>
    `;
    return;
  }

  const elapsed = formatDuration(trace.elapsedMs);
  const speed = formatNumber(Math.round(trace.movesPerSecond));
  const candidates = trace.candidates || [];
  panel.innerHTML = `
    <div><strong>${escapeHtml(trace.playerLabel)}</strong> ${escapeHtml(trace.message)}</div>
    <div class="thinking-stats">
      <div class="stat"><span>Legal Moves</span><strong>${formatNumber(trace.candidateCount)}</strong></div>
      <div class="stat"><span>Time</span><strong>${elapsed}</strong></div>
      <div class="stat"><span>Speed</span><strong>${speed}/s</strong></div>
    </div>
    <div class="candidate-list">
      ${candidates.length ? candidates.map(renderCandidate).join("") : '<div class="candidate-row">No legal moves, bot passed.</div>'}
    </div>
  `;
}

function renderCandidate(move) {
  const best = move.rank === 1 ? " best" : "";
  return `
    <div class="candidate-row${best}">
      <span>#${move.rank}</span>
      <span>${escapeHtml(move.coord)}</span>
      <span>${escapeHtml(move.direction)}</span>
      <span class="candidate-word">${escapeHtml(move.word)}</span>
      <span>${move.score}</span>
      <span>${escapeHtml(move.leave)}</span>
    </div>
  `;
}

async function renderMoves() {
  const body = document.getElementById("moves");
  body.innerHTML = "";
  if (currentPlayerIsBot()) {
    const row = document.createElement("tr");
    row.innerHTML = `<td colspan="5">Bot turn pending...</td>`;
    body.appendChild(row);
    return;
  }
  const moves = await api("/api/moves?limit=20");
  for (const move of moves) {
    const row = document.createElement("tr");
    row.innerHTML = `<td>${move.coord}</td><td>${move.direction}</td><td>${move.word}</td><td>${move.score}</td><td>${move.leave}</td>`;
    row.onclick = () => {
      document.getElementById("square").value = move.coord;
      document.getElementById("direction").value = move.direction === "across" ? "0" : "1";
      document.getElementById("word").value = move.word;
    };
    body.appendChild(row);
  }
}

async function playWord() {
  const square = parseSquare(document.getElementById("square").value);
  const word = document.getElementById("word").value.trim();
  if (!square || !word) return;
  state = await api("/api/play", {
    row: square.row,
    col: square.col,
    direction: Number(document.getElementById("direction").value),
    word,
  });
  if (!state.message.startsWith("Illegal")) document.getElementById("word").value = "";
  render();
  maybeRunBotTurn();
}

async function exchangeTiles() {
  const tiles = document.getElementById("exchange").value.trim();
  if (!tiles) return;
  state = await api("/api/exchange", { tiles });
  if (!state.message.startsWith("Illegal")) document.getElementById("exchange").value = "";
  render();
  maybeRunBotTurn();
}

async function passTurn() {
  state = await api("/api/pass", {});
  render();
  maybeRunBotTurn();
}

async function newGame() {
  state = await api("/api/new", {});
  render();
  maybeRunBotTurn();
}

async function setPlayerKind(player, kind) {
  state = await api("/api/set-player", { player, kind });
  render();
  maybeRunBotTurn();
}

async function maybeRunBotTurn() {
  if (!state || state.gameOver || !currentPlayerIsBot() || botTurnInFlight) return;
  botTurnInFlight = true;
  thinkingStartedAt = Date.now();
  startThinkingTimer();
  updateManualControls();
  renderBotTrace();
  document.getElementById("message").textContent = `${state.players[state.currentPlayer].label} is thinking...`;
  try {
    await new Promise(resolve => setTimeout(resolve, 250));
    state = await api("/api/bot-step", {});
  } finally {
    botTurnInFlight = false;
    thinkingStartedAt = null;
    stopThinkingTimer();
    render();
    updateManualControls();
  }
  if (!state.gameOver && currentPlayerIsBot()) {
    setTimeout(maybeRunBotTurn, 250);
  }
}

function startThinkingTimer() {
  stopThinkingTimer();
  thinkingTimer = setInterval(() => {
    const target = document.getElementById("liveElapsed");
    if (target && thinkingStartedAt) {
      target.textContent = `${((Date.now() - thinkingStartedAt) / 1000).toFixed(1)}s`;
    }
  }, 100);
}

function stopThinkingTimer() {
  if (thinkingTimer) {
    clearInterval(thinkingTimer);
    thinkingTimer = null;
  }
}

function escapeHtml(text) {
  return text.replace(/[&<>"']/g, c => ({ "&": "&amp;", "<": "&lt;", ">": "&gt;", '"': "&quot;", "'": "&#039;" }[c]));
}

function formatDuration(ms) {
  if (ms >= 1000) return `${(ms / 1000).toFixed(2)}s`;
  return `${Math.round(ms)}ms`;
}

function formatNumber(value) {
  return new Intl.NumberFormat().format(value);
}

loadState();
</script>
</body>
</html>
"""


def make_handler(app_state: AppState):
    class Handler(BaseHTTPRequestHandler):
        def log_message(self, format: str, *args) -> None:
            return

        def do_GET(self) -> None:
            parsed = urllib.parse.urlparse(self.path)
            if parsed.path == "/":
                self.respond_html(HTML_PAGE)
                return
            if parsed.path == "/api/state":
                with app_state.lock:
                    self.respond_json(
                        app_state.engine.state(
                            app_state.lexicon_path,
                            app_state.player_kinds,
                            app_state.last_message,
                            app_state.last_bot_trace,
                        )
                    )
                return
            if parsed.path == "/api/moves":
                params = urllib.parse.parse_qs(parsed.query)
                limit = int(params.get("limit", ["20"])[0])
                with app_state.lock:
                    self.respond_json(app_state.engine.moves(limit))
                return
            self.send_error(404)

        def do_POST(self) -> None:
            try:
                body = self.read_json()
                with app_state.lock:
                    if self.path == "/api/play":
                        _ok, message = app_state.engine.play(
                            int(body.get("row", 0)),
                            int(body.get("col", 0)),
                            int(body.get("direction", 0)),
                            str(body.get("word", "")),
                        )
                        app_state.last_message = message
                    elif self.path == "/api/exchange":
                        _ok, message = app_state.engine.exchange(str(body.get("tiles", "")))
                        app_state.last_message = message
                    elif self.path == "/api/pass":
                        _ok, message = app_state.engine.pass_turn()
                        app_state.last_message = message
                    elif self.path == "/api/new":
                        app_state.reset()
                    elif self.path == "/api/set-player":
                        app_state.set_player_kind(int(body.get("player", 0)), str(body.get("kind", "human")))
                    elif self.path == "/api/bot-step":
                        app_state.maybe_apply_bot_turn()
                    else:
                        self.send_error(404)
                        return
                    self.respond_json(
                        app_state.engine.state(
                            app_state.lexicon_path,
                            app_state.player_kinds,
                            app_state.last_message,
                            app_state.last_bot_trace,
                        )
                    )
            except Exception as exc:
                self.send_error(500, str(exc))

        def read_json(self) -> dict:
            length = int(self.headers.get("Content-Length", "0"))
            if length <= 0:
                return {}
            return json.loads(self.rfile.read(length).decode())

        def respond_json(self, data) -> None:
            payload = json.dumps(data).encode()
            self.send_response(200)
            self.send_header("Content-Type", "application/json")
            self.send_header("Content-Length", str(len(payload)))
            self.end_headers()
            self.wfile.write(payload)

        def respond_html(self, text: str) -> None:
            payload = text.encode()
            self.send_response(200)
            self.send_header("Content-Type", "text/html; charset=utf-8")
            self.send_header("Content-Length", str(len(payload)))
            self.end_headers()
            self.wfile.write(payload)

    return Handler


def parse_args() -> argparse.Namespace:
    parser = argparse.ArgumentParser(description="Browser GUI for the C++ Scrabble engine")
    parser.add_argument("--lexicon", default=None, help="Path to a newline-delimited word list")
    parser.add_argument("--seed", type=int, default=1)
    parser.add_argument("--build-dir", default=str(ROOT / "build"))
    parser.add_argument("--host", default="127.0.0.1")
    parser.add_argument("--port", type=int, default=8765)
    parser.add_argument("--no-build", action="store_true", help="Do not auto-build the C++ shared library")
    parser.add_argument("--no-open", action="store_true", help="Do not open a browser automatically")
    return parser.parse_args()


def main() -> int:
    args = parse_args()
    try:
        lib_path = ensure_library(pathlib.Path(args.build_dir), auto_build=not args.no_build)
        lexicon_path = pathlib.Path(args.lexicon) if args.lexicon else default_lexicon_path()
        app_state = AppState(lib_path, lexicon_path, args.seed)
        server = ThreadingHTTPServer((args.host, args.port), make_handler(app_state))
        url = f"http://{args.host}:{server.server_port}/"
        print(f"Scrabble GUI running at {url}")
        print(f"Using lexicon: {lexicon_path}")
        print("Press Ctrl-C to stop.")
        if not args.no_open:
            webbrowser.open(url)
        try:
            server.serve_forever()
        except KeyboardInterrupt:
            print("\nStopping.")
        finally:
            app_state.engine.close()
            server.server_close()
        return 0
    except subprocess.CalledProcessError as exc:
        print(f"Build command failed: {' '.join(exc.cmd)}", file=sys.stderr)
        return exc.returncode
    except Exception as exc:
        print(f"Error: {exc}", file=sys.stderr)
        return 1


if __name__ == "__main__":
    raise SystemExit(main())
