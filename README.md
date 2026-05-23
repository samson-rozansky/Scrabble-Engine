# Scrabble Engine

A C++20 Scrabble-like rules engine with a browser GUI, simple greedy bots, and a deterministic benchmark harness. The long-term direction is a fast C++ game/search core that can be driven from Python/PyTorch for self-play and model training.

## What Works Today

- Standard 15x15 board premiums and English tile distribution.
- Tile bag, racks, deterministic seeding, pass/exchange/play flow, bingo bonus, blank tiles, rack refill, and final rack penalties.
- Pluggable newline-delimited lexicon loading.
- Trie-backed word lookup.
- Correctness-first legal move generation with stable greedy tie-breaking.
- Browser GUI for human/manual play, bot-vs-human play, and bot-vs-bot play.
- Terminal CLI for quick manual testing.
- C API bridge for Python and future non-C++ clients.
- Deterministic greedy-vs-greedy benchmark runner with CSV output and an HTML graph report.
- CTest coverage for scoring, legality, exchanges, blanks, cross words, generator helpers, and game-end behavior.

The current move generator is deliberately simple and correctness-oriented. With a large dictionary, greedy bot turns can take seconds. That is expected for now and is exactly what the benchmark tools are meant to measure before replacing the generator with a GADDAG/KWG-style implementation.

## Repository Layout

```text
include/scrabble/        Public C++ headers and C ABI
src/                     C++ engine implementation
apps/scrabble_cli.cpp    Terminal game runner
apps/greedy_benchmark.cpp Deterministic greedy bot benchmark
python/scrabble_web_gui.py Browser-based GUI server
python/scrabble_gui.py   Legacy Tkinter GUI, not recommended on macOS 26
scripts/run_web_gui.sh   Launch the browser GUI
scripts/run_greedy_benchmark.sh Build/run benchmark and generate report
scripts/plot_benchmark.py Generate benchmark HTML graphs from CSV
tests/                   C++ tests and tiny test lexicon
data/lexicons/           Local dictionaries, ignored by git
benchmark_runs/          Local benchmark outputs, ignored by git
```

## Lexicon Setup

No official tournament word list is bundled. Put your local newline-delimited word list here:

```text
data/lexicons/en.txt
```

The GUI, CLI, and benchmark use `data/lexicons/en.txt` by default when it exists. You can override it with `--lexicon /path/to/words.txt`.

The repo only includes `tests/fixtures/tiny_lexicon.txt` for tests and smoke checks.

## Build And Test

```sh
cmake -S . -B build
cmake --build build
ctest --test-dir build --output-on-failure
```

Useful targets:

```sh
cmake --build build --target scrabble_cli
cmake --build build --target scrabble_c_api
cmake --build build --target greedy_benchmark
cmake --build build --target engine_tests
```

## Browser GUI

The recommended UI is browser-based: a local Python server talks to the C++ engine through the shared-library C API, and your browser renders the board.

```sh
./scripts/run_web_gui.sh --seed 1
```

Then open:

```text
http://127.0.0.1:8765/
```

Options:

```sh
./scripts/run_web_gui.sh --lexicon data/lexicons/en.txt --seed 1
./scripts/run_web_gui.sh --port 8770 --no-open
```

In the GUI:

- Pick `Human`, `Greedy Bot 1`, or `Greedy Bot 2` for each player.
- Human players can click a board square, enter a word, choose across/down, and press `Play`.
- Use lowercase letters in a word to mark blanks, for example `HELLo`.
- Greedy bots automatically play the highest-point generated move, or pass if no legal play exists.
- The `Bot Thinking` panel shows the latest bot turn: legal candidate count, elapsed search time, moves/sec, and top candidates.
- The C++ bot path also prints timing and top candidates to the terminal running `scripts/run_web_gui.sh`.

The older Tkinter GUI remains at `python/scrabble_gui.py`, but it is not the recommended path. Some macOS 26 installs crash when Tk initializes with a message like `macOS 26 ... required, have instead 16 ...`; use the browser GUI instead.

## Terminal CLI

```sh
./build/scrabble_cli --seed 1
```

Or with an explicit dictionary:

```sh
./build/scrabble_cli --lexicon data/lexicons/en.txt --seed 1
```

Commands inside the CLI:

```text
board
scores
rack
play H8 across HELLO
exchange AE?
pass
moves 10
help
quit
```

Use lowercase letters in a `play` word to mark blank tiles.

## Greedy Bots

`Greedy Bot 1` and `Greedy Bot 2` currently use the same basic policy:

1. Generate all legal moves for the current rack/board.
2. Sort by highest immediate score.
3. Break ties deterministically by word, row, column, then direction.
4. Play the first move, or pass if no legal move exists.

They are intentionally separate labels so future trained or heuristic bots can replace either slot without changing the UI.

## Benchmarking

Run deterministic greedy-vs-greedy games and generate an HTML graph report:

```sh
GAMES=1000 BASE_SEED=1 ./scripts/run_greedy_benchmark.sh
```

For a quick smoke run:

```sh
GAMES=5 MAX_TURNS=50 BASE_SEED=1 ./scripts/run_greedy_benchmark.sh
```

Environment variables accepted by `scripts/run_greedy_benchmark.sh`:

```text
GAMES       Number of games, default 1000
BASE_SEED   First game seed, default 1
MAX_TURNS   Safety cap per game, default 500
LEXICON     Word list path, default data/lexicons/en.txt
OUT         Output directory, default benchmark_runs/greedy_TIMESTAMP
TURN_PROGRESS_EVERY  Print per-turn state every N turns, default 1
GAME_PROGRESS_EVERY  Print per-game summary every N games, default 1
```

While the benchmark runs, it prints live progress lines with game/turn, seed, player, rack, board tiles, bag count, legal moves found, turn time, moves/sec, chosen move, score, running averages, elapsed time, and a rough ETA. Set `TURN_PROGRESS_EVERY=0` if you only want per-game summaries.

The benchmark writes:

- `turns.csv`: one row per bot turn with game/seed/turn/player, rack before the turn, legal move count, elapsed ms, moves/sec, move type, chosen move, score delta, bingo flag, board tiles, bag count, and scores after the turn.
- `games.csv`: one row per game with final scores, spread, winner, pass/bingo counts, total legal moves searched, total search time, average turn time, average moves/sec, `trace_hash`, and whether the max-turn cap was hit.
- `index.html`: graphs for average moves/sec per turn, average time per turn, average legal candidates per turn, pass rate, board fill, and game total search-time distribution.

Each game uses seed `BASE_SEED + game_index`, so starting racks and tile draws are reproducible. If two greedy implementations use the same rules and tie-break, their chosen-move sequence should match for the same seeds. Compare `trace_hash` first; if hashes match, timing is the meaningful difference.

## Engine/API Shape

The reusable core lives in `include/scrabble` and `src`.

Important C++ boundaries:

- `Game::preview_move(move)` validates and scores without mutation.
- `Game::apply_move(move)` mutates the game state.
- `MoveGenerator::generate(game)` returns legal candidate moves with scores and leaves.
- `MoveGenerator::anchor_squares` and `MoveGenerator::cross_check_mask` expose primitives needed for a future optimized generator.
- `scrabble_c_api` exposes an opaque C ABI used by Python.

The current Python GUI uses `ctypes` against `scrabble_c_api`. Future training code can either keep using this C ABI for simple orchestration or move to `pybind11` once the core engine stabilizes.

## Current Limitations

- Move generation is brute-force over the lexicon and board placements. It is correct enough for this milestone, but slow with large word lists.
- Greedy bots only maximize immediate score. They do not evaluate rack leave, board defense, win probability, simulations, or endgames.
- No official Scrabble/NWL/CSW list is bundled because those word lists have licensing restrictions.
- The browser GUI is for inspection and manual play, not high-throughput training.

## Next Good Steps

- Replace correctness-first move generation with a GADDAG/KWG-style anchor and cross-check generator.
- Add leave-value evaluation so greedy scoring can become equity scoring.
- Add a fast self-play runner that records training examples.
- Add Python bindings/data export for policy-value model experiments.
- Add benchmark comparison mode for multiple move-generator implementations.
