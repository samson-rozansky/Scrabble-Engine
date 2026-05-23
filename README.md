# Scrabble Engine

A C++20 Scrabble-like rules engine with a browser GUI, simple greedy bots, and a deterministic benchmark harness. The long-term direction is a fast C++ game/search core that can be driven from Python/PyTorch for self-play and model training.

## What Works Today

- Standard 15x15 board premiums and English tile distribution.
- Tile bag, racks, deterministic seeding, pass/exchange/play flow, bingo bonus, blank tiles, rack refill, and final rack penalties.
- Pluggable newline-delimited lexicon loading.
- Trie-backed word lookup.
- Anchor-driven legal move generation with cross-check pruning and stable greedy tie-breaking.
- Browser GUI for human/manual play, bot-vs-human play, and bot-vs-bot play.
- Terminal CLI for quick manual testing.
- C API bridge for Python and future non-C++ clients.
- Realistic-information stochastic search bot foundation with public observation encoding for future neural training.
- Self-play JSONL generation and a PyTorch policy/value training script.
- Deterministic greedy/stochastic benchmark runner with CSV output and an HTML graph report.
- CTest coverage for scoring, legality, exchanges, blanks, cross words, generator helpers, and game-end behavior.

The current move generator walks the lexicon trie from board anchor squares and prunes empty squares with cross-check masks. It is still simpler than a production GADDAG/KWG generator, but it avoids the old full-dictionary/full-board brute-force scan.

## Repository Layout

```text
include/scrabble/        Public C++ headers and C ABI
src/                     C++ engine implementation
apps/scrabble_cli.cpp    Terminal game runner
apps/greedy_benchmark.cpp Deterministic greedy/stochastic bot benchmark
apps/self_play_data.cpp  Stochastic self-play JSONL dataset generator
python/scrabble_web_gui.py Browser-based GUI server
python/scrabble_gui.py   Legacy Tkinter GUI, not recommended on macOS 26
python/train_scrabble_model.py PyTorch policy/value trainer for self-play JSONL
scripts/run_web_gui.sh   Launch the browser GUI
scripts/run_greedy_benchmark.sh Build/run benchmark and generate report
scripts/run_self_play_training.sh Generate self-play data and train a model
scripts/run_continuous_training.sh Keep generating self-play data and training until stopped
scripts/plot_benchmark.py Generate benchmark HTML graphs from CSV
scripts/run_thread_scaling_benchmark.sh Run thread-count timing comparison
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
cmake --build build --target self_play_data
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

## Stochastic Search Bot

The engine also includes a first AlphaZero-style stepping stone: `StochasticSearchBot`. It builds a public observation from the board, current rack, scores, bag size, opponent rack size, pass state, premiums, and unseen tile pool. It does not use the opponent rack letters or exact true bag contents.

For each move, it keeps a ranked root candidate set of placements plus exchange/pass options, samples plausible hidden worlds from the public unseen-tile pool, applies candidate moves into those worlds, samples refill draws through the simulated bag, runs short greedy rollouts, and chooses by root visit counts. The same observation can be encoded as a fixed float vector for a future PyTorch value/policy model.

Benchmark it against greedy with:

```sh
PLAYER0=stochastic PLAYER1=greedy GAMES=50 ./scripts/run_greedy_benchmark.sh
```

## Training

Generate self-play examples and train the first PyTorch policy/value model with:

```sh
GAMES=10 SIMS=32 EPOCHS=2 DEVICE=auto ./scripts/run_self_play_training.sh
```

The self-play generator writes JSONL rows with the public observation feature vector, candidate actions, MCTS visit counts, and final score-spread target. The trainer learns a value head for final spread and a variable-candidate policy head over the legal candidates generated for each position. `DEVICE=auto` uses PyTorch MPS on Apple silicon when `torch.backends.mps.is_available()` is true; use `DEVICE=mps` to require the Apple GPU.

To track training in Weights & Biases, install and log in once:

```sh
python3 -m pip install wandb
wandb login
```

Then enable logging:

```sh
WANDB=1 WANDB_PROJECT=scrabble-engine GAMES=10 SIMS=32 EPOCHS=2 ./scripts/run_self_play_training.sh
```

The trainer logs epoch loss, policy loss, value loss, selected device, run config, and the final `model.pt` artifact. Use `WANDB_MODE=offline` to collect a local W&B run without uploading immediately.

For continuous training, run:

```sh
GAMES_PER_ITER=5 SIMS=32 EPOCHS_PER_ITER=1 ./scripts/run_continuous_training.sh
```

This keeps appending self-play examples to `OUT_DIR/examples.jsonl`, resumes training from `OUT_DIR/model.pt`, and logs into the same W&B run using `WANDB_RUN_ID`. Stop it with `Ctrl-C`, or from another terminal:

```sh
touch training_runs/continuous_TIMESTAMP/STOP
```

Useful lower-level commands:

```sh
./build/self_play_data --lexicon data/lexicons/en.txt --out training_runs/self_play/examples.jsonl --games 100
python3 python/train_scrabble_model.py --data training_runs/self_play/examples.jsonl --out training_runs/self_play/model.pt --wandb
```

## Legal Move Generation

`MoveGenerator::generate(game)` uses an anchor-driven trie search. The old implementation tried every dictionary word at every board start in both directions, then called `Game::preview_move` to reject almost all candidates. That shape was roughly:

```text
O(dictionary_words * directions * board_squares * word_length)
```

With a tournament-size lexicon, that meant millions of doomed placement attempts per turn.

The current generator pushes the board and rack constraints to the front of the search:

1. Precompute cross-check masks for every empty square in both directions. A mask is a 26-bit set of letters that can legally be placed on that square without making an invalid perpendicular word.
2. Find anchor squares: empty squares adjacent to existing tiles, or the center square on the opening move.
3. For each anchor and direction, try possible main-word start offsets that could cover the anchor.
4. Walk the lexicon trie from that start square while consuming rack tiles and existing board letters.
5. At each empty square, intersect the trie node's child mask with the precomputed cross-check mask. Branches with no legal next letter stop immediately.
6. Emit a move only when the trie reaches a terminal word after covering the anchor and placing at least one tile.
7. Score generated candidates directly from cached board and cross-check state, including premium squares, cross words, blanks, bingos, and full-main-word boundary checks.
8. Keep either all moves or only the requested top-K moves, sorted by score and deterministic tie-breaks.

The hot path is now closer to:

```text
O(board_squares * directions * cross_check_cost)
+ O(anchors * directions * start_offsets * rack-reachable trie branches)
```

The important shift is that generation no longer scales directly with the number of dictionary words. It mostly scales with the number of anchor squares and the trie branches reachable from the current rack, existing board letters, and cross-check constraints.

The trie stores a cached 26-bit child mask per node so the generator can test possible next letters with a single bitwise intersection:

```text
possible_letters = trie_child_mask & cross_check_mask
```

Blank tiles are handled as separate branches when a natural tile and a blank can both represent the same letter. That preserves distinct legal moves where the blank lands on a different premium square and changes the score.

For bot play and benchmarks, `MoveGenerator::generate_ranked(game, limit, compute_leaves, thread_count)` keeps an exact legal-move count while retaining only the best `limit` moves. That avoids sorting and formatting huge move lists when the caller only needs the best play or a small candidate display. Leave strings are also deferred until after ranking, so discarded candidates do not pay presentation costs.

The generator currently caps `thread_count` at 4. Parallel search uses a lock-free hot path: workers claim anchor/direction jobs from an atomic counter and write to per-worker candidate partitions, then the caller merges those partitions deterministically after the workers finish.

## Benchmarking

Run deterministic bot games and generate an HTML graph report:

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
TURN_PROGRESS_EVERY  Print verbose per-turn state every N turns, default 0
GAME_PROGRESS_EVERY  Update the progress bar every N games, default 1
MOVE_THREADS  Move generator worker threads; capped at 4, 0 auto, default 0
PLAYER0     greedy or stochastic, default greedy
PLAYER1     greedy or stochastic, default greedy
STOCHASTIC_CANDIDATES  Root placements retained by stochastic search, default 20
STOCHASTIC_EXCHANGES   Exchange candidates retained by stochastic search, default 128
STOCHASTIC_SIMS        Root stochastic simulations per move, default 200
STOCHASTIC_ROLLOUT_PLIES  Greedy rollout plies after each sampled root move, default 4
STOCHASTIC_SEED        Stochastic search seed mixed with public observations, default 1
```

While the benchmark runs, it updates a single progress bar with games completed, games remaining, elapsed time, ETA, average turn time, passes, and bingos. Set `TURN_PROGRESS_EVERY=N` only when you want verbose per-turn debug lines with game/turn, rack, legal moves, chosen move, score, and timing details.

The benchmark writes:

- `turns.csv`: one row per bot turn with game/seed/turn/player, rack before the turn, legal move count, elapsed ms, moves/sec, move type, chosen move, score delta, bingo flag, board tiles, bag count, and scores after the turn.
- `games.csv`: one row per game with final scores, spread, winner, pass/bingo counts, total legal moves searched, total search time, average turn time, average moves/sec, `trace_hash`, and whether the max-turn cap was hit.
- `index.html`: graphs for average moves/sec per turn, average time per turn, average legal candidates per turn, pass rate, board fill, and game total search-time distribution.

Each game uses seed `BASE_SEED + game_index`, so starting racks and tile draws are reproducible. If two implementations use the same rules, tie-breaks, and stochastic-search seed, their chosen-move sequence should match for the same seeds. Compare `trace_hash` first; if hashes match, timing is the meaningful difference.

To compare move-generation thread counts, run:

```sh
GAMES=50 MIN_THREADS=1 MAX_THREADS=4 ./scripts/run_thread_scaling_benchmark.sh
```

This runs deterministic games for the requested thread-count range and writes one report at `OUT/index.html`. The graph's X axis is turn number and the Y axis is the average milliseconds spent finding the best move. The script also writes `thread_turn_averages.csv` with the aggregated values used by the graph and `thread_scaling.svg` as a standalone graph.

## Engine/API Shape

The reusable core lives in `include/scrabble` and `src`.

Important C++ boundaries:

- `Game::preview_move(move)` validates and scores without mutation.
- `Game::apply_move(move)` mutates the game state.
- `MoveGenerator::generate(game)` returns legal candidate moves with scores and leaves.
- `MoveGenerator::anchor_squares` and `MoveGenerator::cross_check_mask` expose the same primitives used by the optimized generator.
- `scrabble_c_api` exposes an opaque C ABI used by Python.

The current Python GUI uses `ctypes` against `scrabble_c_api`. Training currently uses the C++ `self_play_data` executable for high-throughput example generation and PyTorch for model fitting.

## Current Limitations

- Move generation is optimized around anchors and cross checks, but it is not yet a compact GADDAG/KWG implementation.
- Greedy bots only maximize immediate score. The stochastic bot adds sampled hidden-state search, but the trained PyTorch model is not yet wired back into gameplay inference.
- No official Scrabble/NWL/CSW list is bundled because those word lists have licensing restrictions.
- The browser GUI is for inspection and manual play, not high-throughput training.

## Next Good Steps

- Replace the trie-backed generator with a compact GADDAG/KWG representation.
- Wire the trained PyTorch policy/value model back into stochastic search for neural priors and leaf evaluation.
- Add batched model inference so search can evaluate many leaf states efficiently.
- Add leave-value evaluation so greedy scoring can become equity scoring.
- Add benchmark comparison mode for trained model checkpoints.
