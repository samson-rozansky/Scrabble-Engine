#include "scrabble/game.hpp"
#include "scrabble/move_generator.hpp"
#include "scrabble/stochastic_bot.hpp"

#include <chrono>
#include <algorithm>
#include <cctype>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <cmath>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using Clock = std::chrono::steady_clock;
constexpr int MaxMoveThreads = 4;

enum class BotKind {
    Greedy,
    Stochastic,
};

struct Options {
    std::string lexicon_path = "data/lexicons/en.txt";
    std::string out_dir = "benchmark_runs/latest";
    int games = 1000;
    std::uint32_t base_seed = 1;
    int max_turns = 500;
    int progress_every = 1;
    int turn_progress_every = 0;
    int move_threads = 0;
    BotKind player0_bot = BotKind::Greedy;
    BotKind player1_bot = BotKind::Greedy;
    std::size_t stochastic_candidates = 20;
    std::size_t stochastic_exchange_candidates = 128;
    std::size_t stochastic_simulations = 200;
    std::size_t stochastic_rollout_plies = 4;
    std::uint32_t stochastic_seed = 1;
};

struct TurnRecord {
    int game_index = 0;
    std::uint32_t seed = 0;
    int turn_index = 0;
    int player_index = 0;
    std::string rack_before;
    int legal_moves = 0;
    double elapsed_ms = 0.0;
    double moves_per_second = 0.0;
    std::string move_type = "pass";
    std::string coord;
    std::string direction;
    std::string word;
    int score_delta = 0;
    bool bingo = false;
    int board_tiles_after = 0;
    int bag_remaining_after = 0;
    int player0_score_after = 0;
    int player1_score_after = 0;
    int spread_after = 0;
};

struct GameRecord {
    int game_index = 0;
    std::uint32_t seed = 0;
    int turns = 0;
    int player0_score = 0;
    int player1_score = 0;
    int spread = 0;
    int winner = -1;
    int passes = 0;
    int bingos = 0;
    int total_legal_moves = 0;
    double total_elapsed_ms = 0.0;
    double avg_turn_elapsed_ms = 0.0;
    double avg_moves_per_second = 0.0;
    std::uint64_t trace_hash = 1469598103934665603ull;
    bool max_turns_hit = false;
};

struct SuiteStats {
    int games_completed = 0;
    int turns_completed = 0;
    int legal_moves_total = 0;
    double elapsed_ms_total = 0.0;
    int passes = 0;
    int bingos = 0;
};

std::string csv_escape(const std::string& value) {
    bool needs_quotes = false;
    for (char c : value) {
        if (c == '"' || c == ',' || c == '\n' || c == '\r') {
            needs_quotes = true;
            break;
        }
    }
    if (!needs_quotes) {
        return value;
    }
    std::string escaped = "\"";
    for (char c : value) {
        if (c == '"') {
            escaped += "\"\"";
        } else {
            escaped.push_back(c);
        }
    }
    escaped.push_back('"');
    return escaped;
}

void hash_append(std::uint64_t& hash, const std::string& value) {
    for (unsigned char c : value) {
        hash ^= c;
        hash *= 1099511628211ull;
    }
}

void hash_append(std::uint64_t& hash, int value) {
    hash_append(hash, std::to_string(value));
}

std::string display_word(const scrabble::Move& move) {
    std::string word = move.word;
    for (int blank_position : move.blank_positions) {
        if (blank_position >= 0 && blank_position < static_cast<int>(word.size())) {
            word.at(static_cast<std::size_t>(blank_position)) =
                static_cast<char>(std::tolower(static_cast<unsigned char>(word.at(static_cast<std::size_t>(blank_position)))));
        }
    }
    return word;
}

std::string coord_for(const scrabble::Move& move) {
    if (move.type != scrabble::MoveType::Place) {
        return "";
    }
    std::ostringstream out;
    out << static_cast<char>('A' + move.col) << (move.row + 1);
    return out.str();
}

std::string format_duration(double seconds) {
    if (seconds < 0.0 || !std::isfinite(seconds)) {
        return "unknown";
    }
    const auto total = static_cast<long long>(seconds + 0.5);
    const auto hours = total / 3600;
    const auto minutes = (total % 3600) / 60;
    const auto secs = total % 60;
    std::ostringstream out;
    if (hours > 0) {
        out << hours << "h " << minutes << "m " << secs << "s";
    } else if (minutes > 0) {
        out << minutes << "m " << secs << "s";
    } else {
        out << secs << "s";
    }
    return out.str();
}

BotKind parse_bot_kind(std::string value) {
    for (char& c : value) {
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    if (value == "greedy") {
        return BotKind::Greedy;
    }
    if (value == "stochastic" || value == "mcts") {
        return BotKind::Stochastic;
    }
    throw std::invalid_argument("bot must be greedy or stochastic");
}

std::string bot_name(BotKind kind, int player_index) {
    switch (kind) {
    case BotKind::Greedy:
        return "Greedy Bot " + std::to_string(player_index + 1);
    case BotKind::Stochastic:
        return "Stochastic Bot " + std::to_string(player_index + 1);
    }
    return "Bot " + std::to_string(player_index + 1);
}

std::string move_summary(const TurnRecord& turn) {
    if (turn.move_type == "pass") {
        return "pass";
    }
    if (turn.move_type == "exchange") {
        return "exchange " + turn.word;
    }
    std::ostringstream out;
    out << turn.coord << ' ' << turn.direction << ' ' << turn.word << " +" << turn.score_delta;
    if (turn.bingo) {
        out << " bingo";
    }
    return out.str();
}

void print_turn_progress(const Options& options, const SuiteStats& stats, const TurnRecord& turn,
                         const Clock::time_point& suite_started) {
    const double suite_elapsed = std::chrono::duration<double>(Clock::now() - suite_started).count();
    const double games_progress = static_cast<double>(turn.game_index) +
                                  static_cast<double>(turn.turn_index + 1) / static_cast<double>(options.max_turns);
    const double progress_fraction = std::clamp(games_progress / static_cast<double>(options.games), 0.0, 1.0);
    const double eta_seconds = progress_fraction > 0.0
                                   ? suite_elapsed * (1.0 - progress_fraction) / progress_fraction
                                   : 0.0;
    const double avg_turn_ms = stats.turns_completed > 0
                                   ? stats.elapsed_ms_total / static_cast<double>(stats.turns_completed)
                                   : 0.0;
    const double avg_moves_per_second = stats.elapsed_ms_total > 0.0
                                            ? static_cast<double>(stats.legal_moves_total) /
                                                  (stats.elapsed_ms_total / 1000.0)
                                            : 0.0;

    std::cout << "[progress] game " << (turn.game_index + 1) << "/" << options.games
              << " seed=" << turn.seed
              << " turn=" << turn.turn_index
              << " player=" << (turn.player_index + 1)
              << " rack=" << turn.rack_before
              << " board_tiles=" << turn.board_tiles_after
              << " bag=" << turn.bag_remaining_after
              << " legal=" << turn.legal_moves
              << " turn_ms=" << std::fixed << std::setprecision(2) << turn.elapsed_ms
              << " moves_sec=" << std::setprecision(1) << turn.moves_per_second
              << " move=" << move_summary(turn)
              << " score=P1=" << turn.player0_score_after << " P2=" << turn.player1_score_after
              << " running_avg_turn_ms=" << std::setprecision(2) << avg_turn_ms
              << " running_moves_sec=" << std::setprecision(1) << avg_moves_per_second
              << " elapsed=" << format_duration(suite_elapsed)
              << " eta~" << format_duration(eta_seconds)
              << '\n';
}

void print_game_progress_bar(const Options& options, const SuiteStats& stats, const GameRecord& latest_game,
                             const Clock::time_point& suite_started, bool final) {
    constexpr int BarWidth = 32;
    const int completed = stats.games_completed;
    const int remaining = std::max(0, options.games - completed);
    const double fraction = options.games > 0
                                ? std::clamp(static_cast<double>(completed) / static_cast<double>(options.games),
                                             0.0, 1.0)
                                : 1.0;
    const int filled = static_cast<int>(fraction * static_cast<double>(BarWidth) + 0.5);
    const double elapsed = std::chrono::duration<double>(Clock::now() - suite_started).count();
    const double eta = completed > 0 ? elapsed * static_cast<double>(remaining) / static_cast<double>(completed) : 0.0;
    const double avg_turn_ms = stats.turns_completed > 0
                                   ? stats.elapsed_ms_total / static_cast<double>(stats.turns_completed)
                                   : 0.0;

    std::cout << '\r'
              << '[';
    for (int i = 0; i < BarWidth; ++i) {
        std::cout << (i < filled ? '=' : ' ');
    }
    std::cout << "] "
              << std::setw(3) << static_cast<int>(fraction * 100.0 + 0.5) << "% "
              << "games " << completed << "/" << options.games
              << " remaining=" << remaining
              << " elapsed=" << format_duration(elapsed)
              << " eta=" << format_duration(eta)
              << " avg_turn_ms=" << std::fixed << std::setprecision(2) << avg_turn_ms
              << " latest_turns=" << latest_game.turns
              << " passes=" << stats.passes
              << " bingos=" << stats.bingos
              << "        " << std::flush;
    if (final) {
        std::cout << '\n';
    }
}

Options parse_args(int argc, char** argv) {
    Options options;
    for (int i = 1; i < argc; ++i) {
        const std::string arg = argv[i];
        auto need_value = [&](const std::string& name) -> std::string {
            if (i + 1 >= argc) {
                throw std::invalid_argument(name + " requires a value");
            }
            return argv[++i];
        };

        if (arg == "--lexicon") {
            options.lexicon_path = need_value(arg);
        } else if (arg == "--out") {
            options.out_dir = need_value(arg);
        } else if (arg == "--games") {
            options.games = std::stoi(need_value(arg));
        } else if (arg == "--base-seed") {
            options.base_seed = static_cast<std::uint32_t>(std::stoul(need_value(arg)));
        } else if (arg == "--max-turns") {
            options.max_turns = std::stoi(need_value(arg));
        } else if (arg == "--progress-every") {
            options.progress_every = std::stoi(need_value(arg));
        } else if (arg == "--turn-progress-every") {
            options.turn_progress_every = std::stoi(need_value(arg));
        } else if (arg == "--threads") {
            options.move_threads = std::stoi(need_value(arg));
        } else if (arg == "--player0") {
            options.player0_bot = parse_bot_kind(need_value(arg));
        } else if (arg == "--player1") {
            options.player1_bot = parse_bot_kind(need_value(arg));
        } else if (arg == "--stochastic-candidates") {
            options.stochastic_candidates = static_cast<std::size_t>(std::stoul(need_value(arg)));
        } else if (arg == "--stochastic-exchanges") {
            options.stochastic_exchange_candidates = static_cast<std::size_t>(std::stoul(need_value(arg)));
        } else if (arg == "--stochastic-sims") {
            options.stochastic_simulations = static_cast<std::size_t>(std::stoul(need_value(arg)));
        } else if (arg == "--stochastic-rollout-plies") {
            options.stochastic_rollout_plies = static_cast<std::size_t>(std::stoul(need_value(arg)));
        } else if (arg == "--stochastic-seed") {
            options.stochastic_seed = static_cast<std::uint32_t>(std::stoul(need_value(arg)));
        } else if (arg == "--help" || arg == "-h") {
            std::cout
                << "Usage: greedy_benchmark [options]\n\n"
                << "Runs greedy and stochastic bot games and writes CSVs.\n\n"
                << "Options:\n"
                << "  --lexicon PATH       Newline-delimited word list (default data/lexicons/en.txt)\n"
                << "  --games N            Number of games (default 1000)\n"
                << "  --base-seed N        Seed for game 0; game N uses base-seed + N (default 1)\n"
                << "  --max-turns N        Safety cap per game (default 500)\n"
                << "  --progress-every N   Update progress bar every N games; 0 disables (default 1)\n"
                << "  --turn-progress-every N\n"
                << "                       Print verbose per-turn state every N turns; 0 disables (default 0)\n"
                << "  --threads N          Move generator worker threads; capped at 4, 0 auto (default 0)\n"
                << "  --player0 KIND       greedy or stochastic (default greedy)\n"
                << "  --player1 KIND       greedy or stochastic (default greedy)\n"
                << "  --stochastic-candidates N\n"
                << "                       Root legal moves retained for stochastic search (default 20)\n"
                << "  --stochastic-exchanges N\n"
                << "                       Exchange candidates retained for stochastic search (default 128)\n"
                << "  --stochastic-sims N  Root ISMCTS simulations per stochastic move (default 200)\n"
                << "  --stochastic-rollout-plies N\n"
                << "                       Greedy rollout plies after each sampled root move (default 4)\n"
                << "  --stochastic-seed N  Stochastic search seed mixed with public observations (default 1)\n"
                << "  --out DIR            Output directory (default benchmark_runs/latest)\n\n"
                << "Outputs:\n"
                << "  DIR/turns.csv        Per-turn timing/candidate/chosen-move rows\n"
                << "  DIR/games.csv        Per-game summary rows with deterministic trace_hash\n";
            std::exit(0);
        } else {
            throw std::invalid_argument("unknown argument: " + arg);
        }
    }

    if (options.games <= 0) {
        throw std::invalid_argument("--games must be positive");
    }
    if (options.max_turns <= 0) {
        throw std::invalid_argument("--max-turns must be positive");
    }
    if (options.progress_every < 0) {
        options.progress_every = 0;
    }
    if (options.turn_progress_every < 0) {
        options.turn_progress_every = 0;
    }
    if (options.move_threads < 0) {
        options.move_threads = 0;
    }
    if (options.move_threads > MaxMoveThreads) {
        options.move_threads = MaxMoveThreads;
    }
    if (options.stochastic_candidates == 0) {
        throw std::invalid_argument("--stochastic-candidates must be positive");
    }
    return options;
}

void write_turn_header(std::ofstream& out) {
    out << "game_index,seed,turn_index,player_index,rack_before,legal_moves,elapsed_ms,moves_per_second,"
        << "move_type,coord,direction,word,score_delta,bingo,board_tiles_after,bag_remaining_after,"
        << "player0_score_after,player1_score_after,spread_after\n";
}

void write_turn(std::ofstream& out, const TurnRecord& record) {
    out << record.game_index << ','
        << record.seed << ','
        << record.turn_index << ','
        << record.player_index << ','
        << csv_escape(record.rack_before) << ','
        << record.legal_moves << ','
        << std::fixed << std::setprecision(3) << record.elapsed_ms << ','
        << std::fixed << std::setprecision(3) << record.moves_per_second << ','
        << record.move_type << ','
        << record.coord << ','
        << record.direction << ','
        << csv_escape(record.word) << ','
        << record.score_delta << ','
        << (record.bingo ? 1 : 0) << ','
        << record.board_tiles_after << ','
        << record.bag_remaining_after << ','
        << record.player0_score_after << ','
        << record.player1_score_after << ','
        << record.spread_after << '\n';
}

void write_game_header(std::ofstream& out) {
    out << "game_index,seed,turns,player0_score,player1_score,spread,winner,passes,bingos,"
        << "total_legal_moves,total_elapsed_ms,avg_turn_elapsed_ms,avg_moves_per_second,trace_hash,max_turns_hit\n";
}

void write_game(std::ofstream& out, const GameRecord& record) {
    out << record.game_index << ','
        << record.seed << ','
        << record.turns << ','
        << record.player0_score << ','
        << record.player1_score << ','
        << record.spread << ','
        << record.winner << ','
        << record.passes << ','
        << record.bingos << ','
        << record.total_legal_moves << ','
        << std::fixed << std::setprecision(3) << record.total_elapsed_ms << ','
        << std::fixed << std::setprecision(3) << record.avg_turn_elapsed_ms << ','
        << std::fixed << std::setprecision(3) << record.avg_moves_per_second << ','
        << record.trace_hash << ','
        << (record.max_turns_hit ? 1 : 0) << '\n';
}

} // namespace

int main(int argc, char** argv) {
    try {
        const Options options = parse_args(argc, argv);
        std::filesystem::create_directories(options.out_dir);

        std::cout << "Loading lexicon: " << options.lexicon_path << '\n';
        const scrabble::Lexicon lexicon = scrabble::Lexicon::load_from_file(options.lexicon_path);
        std::cout << "Loaded " << lexicon.size() << " words\n";
        std::cout << "Move generation threads: " << options.move_threads
                  << (options.move_threads == 0 ? " (auto, max 4)" : " (max 4)") << '\n';
        std::cout << "Players: " << bot_name(options.player0_bot, 0)
                  << " vs " << bot_name(options.player1_bot, 1) << '\n';
        if (options.player0_bot == BotKind::Stochastic || options.player1_bot == BotKind::Stochastic) {
            std::cout << "Stochastic search: candidates=" << options.stochastic_candidates
                      << " exchanges=" << options.stochastic_exchange_candidates
                      << " sims=" << options.stochastic_simulations
                      << " rollout_plies=" << options.stochastic_rollout_plies
                      << " seed=" << options.stochastic_seed << '\n';
        }

        std::ofstream turns_out(std::filesystem::path(options.out_dir) / "turns.csv");
        std::ofstream games_out(std::filesystem::path(options.out_dir) / "games.csv");
        if (!turns_out || !games_out) {
            throw std::runtime_error("unable to open benchmark CSV outputs");
        }
        write_turn_header(turns_out);
        write_game_header(games_out);

        scrabble::MoveGenerator generator;
        scrabble::StochasticSearchConfig stochastic_config;
        stochastic_config.seed = options.stochastic_seed;
        stochastic_config.candidate_limit = options.stochastic_candidates;
        stochastic_config.exchange_candidate_limit = options.stochastic_exchange_candidates;
        stochastic_config.simulations = options.stochastic_simulations;
        stochastic_config.rollout_plies = options.stochastic_rollout_plies;
        stochastic_config.move_threads = static_cast<std::size_t>(options.move_threads);
        scrabble::StochasticSearchBot stochastic_bot(stochastic_config);
        const auto suite_started = Clock::now();
        SuiteStats suite_stats;

        for (int game_index = 0; game_index < options.games; ++game_index) {
            const std::uint32_t seed = options.base_seed + static_cast<std::uint32_t>(game_index);
            scrabble::GameConfig config;
            config.player_names = {bot_name(options.player0_bot, 0), bot_name(options.player1_bot, 1)};
            config.seed = seed;
            scrabble::Game game(lexicon, config);

            GameRecord game_record;
            game_record.game_index = game_index;
            game_record.seed = seed;

            for (int turn_index = 0; turn_index < options.max_turns && !game.game_over(); ++turn_index) {
                TurnRecord turn;
                turn.game_index = game_index;
                turn.seed = seed;
                turn.turn_index = turn_index;
                turn.player_index = game.current_player_index();
                turn.rack_before = game.current_player().rack.to_string();
                const BotKind bot_kind = turn.player_index == 0 ? options.player0_bot : options.player1_bot;

                const auto started = Clock::now();
                scrabble::Move chosen_move = scrabble::Move::pass();
                std::size_t legal_count = 0;
                if (bot_kind == BotKind::Greedy) {
                    const auto search = generator.generate_ranked(game, 1, false,
                                                                  static_cast<std::size_t>(options.move_threads));
                    legal_count = search.legal_count;
                    if (!search.moves.empty()) {
                        chosen_move = search.moves.front().move;
                    }
                } else {
                    const auto search = stochastic_bot.choose_move(game);
                    legal_count = search.legal_count;
                    chosen_move = search.best_move;
                }
                const auto finished = Clock::now();
                turn.elapsed_ms = std::chrono::duration<double, std::milli>(finished - started).count();
                turn.legal_moves = static_cast<int>(legal_count);
                turn.moves_per_second = turn.elapsed_ms > 0.0
                                            ? static_cast<double>(turn.legal_moves) / (turn.elapsed_ms / 1000.0)
                                            : 0.0;

                scrabble::MoveResult result;
                if (chosen_move.type == scrabble::MoveType::Pass) {
                    turn.move_type = "pass";
                    result = game.apply_move(scrabble::Move::pass());
                    ++game_record.passes;
                    hash_append(game_record.trace_hash, "pass");
                } else if (chosen_move.type == scrabble::MoveType::Exchange) {
                    turn.move_type = "exchange";
                    turn.word = chosen_move.exchange_tiles;
                    result = game.apply_move(chosen_move);
                    hash_append(game_record.trace_hash, "exchange");
                    hash_append(game_record.trace_hash, turn.word);
                } else {
                    turn.move_type = "place";
                    turn.coord = coord_for(chosen_move);
                    turn.direction = scrabble::to_string(chosen_move.direction);
                    turn.word = display_word(chosen_move);
                    result = game.apply_move(chosen_move);
                    turn.score_delta = result.score_delta;
                    turn.bingo = result.bingo;
                    if (turn.bingo) {
                        ++game_record.bingos;
                    }
                    hash_append(game_record.trace_hash, turn.coord);
                    hash_append(game_record.trace_hash, turn.direction);
                    hash_append(game_record.trace_hash, turn.word);
                    hash_append(game_record.trace_hash, turn.score_delta);
                }

                if (!result.legal) {
                    throw std::runtime_error("benchmark bot produced illegal move: " + result.message);
                }

                turn.board_tiles_after = game.board().occupied_count();
                turn.bag_remaining_after = game.bag().remaining();
                turn.player0_score_after = game.players().at(0).score;
                turn.player1_score_after = game.players().at(1).score;
                turn.spread_after = turn.player0_score_after - turn.player1_score_after;

                ++game_record.turns;
                game_record.total_legal_moves += turn.legal_moves;
                game_record.total_elapsed_ms += turn.elapsed_ms;
                ++suite_stats.turns_completed;
                suite_stats.legal_moves_total += turn.legal_moves;
                suite_stats.elapsed_ms_total += turn.elapsed_ms;
                if (turn.move_type == "pass") {
                    ++suite_stats.passes;
                }
                if (turn.bingo) {
                    ++suite_stats.bingos;
                }
                write_turn(turns_out, turn);

                if (options.turn_progress_every > 0 &&
                    suite_stats.turns_completed % options.turn_progress_every == 0) {
                    if (suite_stats.games_completed > 0) {
                        std::cout << '\n';
                    }
                    print_turn_progress(options, suite_stats, turn, suite_started);
                }
            }

            game_record.max_turns_hit = !game.game_over();
            game_record.player0_score = game.players().at(0).score;
            game_record.player1_score = game.players().at(1).score;
            game_record.spread = game_record.player0_score - game_record.player1_score;
            game_record.winner = game_record.player0_score == game_record.player1_score
                                     ? -1
                                     : (game_record.player0_score > game_record.player1_score ? 0 : 1);
            game_record.avg_turn_elapsed_ms = game_record.turns > 0
                                                  ? game_record.total_elapsed_ms / static_cast<double>(game_record.turns)
                                                  : 0.0;
            game_record.avg_moves_per_second = game_record.total_elapsed_ms > 0.0
                                                   ? static_cast<double>(game_record.total_legal_moves) /
                                                         (game_record.total_elapsed_ms / 1000.0)
                                                   : 0.0;
            write_game(games_out, game_record);
            ++suite_stats.games_completed;

            const bool should_print_progress = options.progress_every > 0 &&
                                               ((game_index + 1) % options.progress_every == 0 ||
                                                game_index + 1 == options.games);
            if (should_print_progress) {
                print_game_progress_bar(options, suite_stats, game_record, suite_started,
                                        game_index + 1 == options.games);
            }
        }

        const auto suite_elapsed = std::chrono::duration<double>(Clock::now() - suite_started).count();
        std::cout << "Benchmark complete in " << std::fixed << std::setprecision(1) << suite_elapsed << "s\n"
                  << "Wrote " << (std::filesystem::path(options.out_dir) / "turns.csv") << '\n'
                  << "Wrote " << (std::filesystem::path(options.out_dir) / "games.csv") << '\n';
        return 0;
    } catch (const std::exception& ex) {
        std::cerr << "Error: " << ex.what() << '\n';
        return 1;
    }
}
