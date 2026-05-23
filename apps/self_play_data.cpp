#include "scrabble/game.hpp"
#include "scrabble/stochastic_bot.hpp"

#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

struct Options {
    std::string lexicon_path = "data/lexicons/en.txt";
    std::string out_path = "training_runs/self_play/examples.jsonl";
    int games = 100;
    std::uint32_t base_seed = 1;
    int max_turns = 500;
    int progress_every = 1;
    std::size_t move_threads = 0;
    scrabble::StochasticSearchConfig search;
};

struct PendingExample {
    int game_index = 0;
    std::uint32_t seed = 0;
    int turn_index = 0;
    int actor = 0;
    scrabble::StochasticSearchResult search;
};

std::string json_escape(const std::string& value) {
    std::string out;
    out.reserve(value.size() + 2);
    for (char c : value) {
        switch (c) {
        case '\\':
            out += "\\\\";
            break;
        case '"':
            out += "\\\"";
            break;
        case '\n':
            out += "\\n";
            break;
        case '\r':
            out += "\\r";
            break;
        case '\t':
            out += "\\t";
            break;
        default:
            out.push_back(c);
            break;
        }
    }
    return out;
}

std::string move_type_name(scrabble::MoveType type) {
    switch (type) {
    case scrabble::MoveType::Place:
        return "place";
    case scrabble::MoveType::Exchange:
        return "exchange";
    case scrabble::MoveType::Pass:
        return "pass";
    }
    return "pass";
}

int direction_value(scrabble::Direction direction) {
    return direction == scrabble::Direction::Across ? 0 : 1;
}

void write_float_array(std::ostream& out, const std::vector<float>& values) {
    out << '[';
    for (std::size_t i = 0; i < values.size(); ++i) {
        if (i != 0) {
            out << ',';
        }
        out << std::setprecision(6) << values.at(i);
    }
    out << ']';
}

void write_int_array(std::ostream& out, const std::vector<int>& values) {
    out << '[';
    for (std::size_t i = 0; i < values.size(); ++i) {
        if (i != 0) {
            out << ',';
        }
        out << values.at(i);
    }
    out << ']';
}

void write_candidate(std::ostream& out, const scrabble::CandidateSearchStats& candidate) {
    const auto& move = candidate.legal_move.move;
    out << "{\"type\":\"" << move_type_name(move.type) << '"'
        << ",\"row\":" << move.row
        << ",\"col\":" << move.col
        << ",\"direction\":" << direction_value(move.direction)
        << ",\"word\":\"" << json_escape(move.word) << '"'
        << ",\"blank_positions\":";
    write_int_array(out, move.blank_positions);
    out << ",\"exchange\":\"" << json_escape(move.exchange_tiles) << '"'
        << ",\"score\":" << candidate.legal_move.score
        << ",\"visits\":" << candidate.visits
        << ",\"prior\":" << std::setprecision(8) << candidate.prior
        << ",\"mean_value\":" << std::setprecision(8) << candidate.mean_value
        << '}';
}

void write_example(std::ostream& out, const PendingExample& example,
                   int player0_score, int player1_score) {
    const int actor_score = example.actor == 0 ? player0_score : player1_score;
    const int opponent_score = example.actor == 0 ? player1_score : player0_score;
    const int final_spread = actor_score - opponent_score;
    const std::vector<float> features = scrabble::encode_observation(example.search.observation);

    out << "{\"game\":" << example.game_index
        << ",\"seed\":" << example.seed
        << ",\"turn\":" << example.turn_index
        << ",\"actor\":" << example.actor
        << ",\"final_scores\":[" << player0_score << ',' << player1_score << ']'
        << ",\"final_spread\":" << final_spread
        << ",\"observation\":";
    write_float_array(out, features);
    out << ",\"candidates\":[";
    for (std::size_t i = 0; i < example.search.candidates.size(); ++i) {
        if (i != 0) {
            out << ',';
        }
        write_candidate(out, example.search.candidates.at(i));
    }
    out << "]}\n";
}

Options parse_args(int argc, char** argv) {
    Options options;
    options.search.seed = 1;
    options.search.candidate_limit = 20;
    options.search.exchange_candidate_limit = 128;
    options.search.simulations = 200;
    options.search.rollout_plies = 4;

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
            options.out_path = need_value(arg);
        } else if (arg == "--games") {
            options.games = std::stoi(need_value(arg));
        } else if (arg == "--base-seed") {
            options.base_seed = static_cast<std::uint32_t>(std::stoul(need_value(arg)));
        } else if (arg == "--max-turns") {
            options.max_turns = std::stoi(need_value(arg));
        } else if (arg == "--progress-every") {
            options.progress_every = std::stoi(need_value(arg));
        } else if (arg == "--threads") {
            options.move_threads = static_cast<std::size_t>(std::stoul(need_value(arg)));
        } else if (arg == "--candidates") {
            options.search.candidate_limit = static_cast<std::size_t>(std::stoul(need_value(arg)));
        } else if (arg == "--exchanges") {
            options.search.exchange_candidate_limit = static_cast<std::size_t>(std::stoul(need_value(arg)));
        } else if (arg == "--sims") {
            options.search.simulations = static_cast<std::size_t>(std::stoul(need_value(arg)));
        } else if (arg == "--rollout-plies") {
            options.search.rollout_plies = static_cast<std::size_t>(std::stoul(need_value(arg)));
        } else if (arg == "--search-seed") {
            options.search.seed = static_cast<std::uint32_t>(std::stoul(need_value(arg)));
        } else if (arg == "--help" || arg == "-h") {
            std::cout
                << "Usage: self_play_data [options]\n\n"
                << "Generates JSONL self-play examples with public observations, legal candidates,\n"
                << "MCTS visit targets, and final score-spread value targets.\n\n"
                << "Options:\n"
                << "  --lexicon PATH       Newline-delimited word list (default data/lexicons/en.txt)\n"
                << "  --out PATH           JSONL output path (default training_runs/self_play/examples.jsonl)\n"
                << "  --games N            Number of self-play games (default 100)\n"
                << "  --base-seed N        First game seed (default 1)\n"
                << "  --max-turns N        Safety cap per game (default 500)\n"
                << "  --threads N          Move-generator threads for search (default 0)\n"
                << "  --candidates N       Root placement candidates (default 20)\n"
                << "  --exchanges N        Exchange candidates (default 128)\n"
                << "  --sims N             Stochastic simulations per move (default 200)\n"
                << "  --rollout-plies N    Greedy rollout plies per simulation (default 4)\n"
                << "  --search-seed N      Search seed mixed with observations (default 1)\n"
                << "  --progress-every N   Print progress every N games; 0 disables (default 1)\n";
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
    if (options.search.candidate_limit == 0) {
        throw std::invalid_argument("--candidates must be positive");
    }
    options.search.move_threads = options.move_threads;
    return options;
}

} // namespace

int main(int argc, char** argv) {
    try {
        const Options options = parse_args(argc, argv);
        const std::filesystem::path out_path(options.out_path);
        if (out_path.has_parent_path()) {
            std::filesystem::create_directories(out_path.parent_path());
        }

        std::cout << "Loading lexicon: " << options.lexicon_path << '\n';
        const scrabble::Lexicon lexicon = scrabble::Lexicon::load_from_file(options.lexicon_path);
        std::cout << "Loaded " << lexicon.size() << " words\n";
        std::cout << "Writing self-play examples to " << options.out_path << '\n';

        std::ofstream out(options.out_path);
        if (!out) {
            throw std::runtime_error("unable to open output path");
        }

        const scrabble::StochasticSearchBot bot(options.search);
        int total_examples = 0;
        for (int game_index = 0; game_index < options.games; ++game_index) {
            const std::uint32_t seed = options.base_seed + static_cast<std::uint32_t>(game_index);
            scrabble::GameConfig config;
            config.player_names = {"Self Play 1", "Self Play 2"};
            config.seed = seed;
            scrabble::Game game(lexicon, config);
            std::vector<PendingExample> pending;

            for (int turn_index = 0; turn_index < options.max_turns && !game.game_over(); ++turn_index) {
                PendingExample example;
                example.game_index = game_index;
                example.seed = seed;
                example.turn_index = turn_index;
                example.actor = game.current_player_index();
                example.search = bot.choose_move(game);
                const scrabble::MoveResult result = game.apply_move(example.search.best_move);
                if (!result.legal) {
                    throw std::runtime_error("self-play bot produced illegal move: " + result.message);
                }
                pending.push_back(std::move(example));
            }

            const int player0_score = game.players().at(0).score;
            const int player1_score = game.players().at(1).score;
            for (const auto& example : pending) {
                write_example(out, example, player0_score, player1_score);
                ++total_examples;
            }

            if (options.progress_every > 0 &&
                ((game_index + 1) % options.progress_every == 0 || game_index + 1 == options.games)) {
                std::cout << "game " << (game_index + 1) << "/" << options.games
                          << " examples=" << total_examples
                          << " latest_score=" << player0_score << "-" << player1_score << '\n';
            }
        }

        std::cout << "Wrote " << total_examples << " examples\n";
        return 0;
    } catch (const std::exception& ex) {
        std::cerr << "Error: " << ex.what() << '\n';
        return 1;
    }
}
