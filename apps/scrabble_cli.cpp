#include "scrabble/game.hpp"
#include "scrabble/move_generator.hpp"

#include <cctype>
#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <optional>
#include <sstream>
#include <string>

namespace {

struct CliOptions {
    std::string lexicon_path;
    std::uint32_t seed = 1;
};

std::optional<std::string> default_lexicon_path() {
    for (const auto& candidate : {
             "data/lexicons/en.txt",
             "../data/lexicons/en.txt",
             "tests/fixtures/tiny_lexicon.txt",
             "../tests/fixtures/tiny_lexicon.txt",
         }) {
        if (std::filesystem::exists(candidate)) {
            return std::string(candidate);
        }
    }
    return std::nullopt;
}

void print_usage(const char* argv0) {
    std::cerr << "Usage: " << argv0 << " [--lexicon path/to/words.txt] [--seed 123]\n";
    std::cerr << "Default lexicon: data/lexicons/en.txt if present\n";
}

std::optional<CliOptions> parse_options(int argc, char** argv) {
    CliOptions options;
    for (int i = 1; i < argc; ++i) {
        const std::string arg = argv[i];
        if (arg == "--lexicon" && i + 1 < argc) {
            options.lexicon_path = argv[++i];
        } else if (arg == "--seed" && i + 1 < argc) {
            options.seed = static_cast<std::uint32_t>(std::stoul(argv[++i]));
        } else if (arg == "--help" || arg == "-h") {
            return std::nullopt;
        } else {
            return std::nullopt;
        }
    }
    if (options.lexicon_path.empty()) {
        const auto default_path = default_lexicon_path();
        if (default_path) {
            options.lexicon_path = *default_path;
        }
    }
    if (options.lexicon_path.empty()) {
        return std::nullopt;
    }
    return options;
}

std::optional<std::pair<int, int>> parse_coordinate(const std::string& token) {
    if (token.size() < 2) {
        return std::nullopt;
    }
    const char col_char = static_cast<char>(std::toupper(static_cast<unsigned char>(token.front())));
    if (col_char < 'A' || col_char > 'O') {
        return std::nullopt;
    }
    const std::string row_text = token.substr(1);
    if (row_text.empty()) {
        return std::nullopt;
    }
    for (char c : row_text) {
        if (!std::isdigit(static_cast<unsigned char>(c))) {
            return std::nullopt;
        }
    }
    const int row = std::stoi(row_text) - 1;
    const int col = col_char - 'A';
    if (!scrabble::Board::in_bounds(row, col)) {
        return std::nullopt;
    }
    return std::make_pair(row, col);
}

std::optional<scrabble::Direction> parse_direction(const std::string& token) {
    std::string value;
    for (char c : token) {
        value.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
    }
    if (value == "a" || value == "across" || value == "h") {
        return scrabble::Direction::Across;
    }
    if (value == "d" || value == "down" || value == "v") {
        return scrabble::Direction::Down;
    }
    return std::nullopt;
}

scrabble::Move parse_play(int row, int col, scrabble::Direction direction, const std::string& raw_word) {
    std::string word;
    std::vector<int> blanks;
    word.reserve(raw_word.size());
    for (int i = 0; i < static_cast<int>(raw_word.size()); ++i) {
        const char c = raw_word.at(static_cast<std::size_t>(i));
        if (std::islower(static_cast<unsigned char>(c))) {
            blanks.push_back(static_cast<int>(word.size()));
        }
        if (std::isalpha(static_cast<unsigned char>(c))) {
            word.push_back(static_cast<char>(std::toupper(static_cast<unsigned char>(c))));
        }
    }
    return scrabble::Move::place(row, col, direction, word, blanks);
}

void print_help() {
    std::cout
        << "Commands:\n"
        << "  board                       Show the board\n"
        << "  scores                      Show scores and bag count\n"
        << "  rack                        Show current player's rack\n"
        << "  play H8 across HELLO        Play a word; lowercase letters use blanks\n"
        << "  exchange AE?                Exchange tiles, if at least 7 remain in bag\n"
        << "  pass                        Pass the turn\n"
        << "  moves [n]                   Show top generated legal moves\n"
        << "  help                        Show this help\n"
        << "  quit                        Exit\n";
}

void print_scores(const scrabble::Game& game) {
    for (const auto& player : game.players()) {
        std::cout << player.name << ": " << player.score << "  rack=" << player.rack.to_string() << '\n';
    }
    std::cout << "Bag: " << game.bag().remaining() << " tiles\n";
}

void print_move_result(const scrabble::MoveResult& result) {
    if (!result.legal) {
        std::cout << "Illegal: " << result.message << '\n';
        return;
    }
    std::cout << "OK";
    if (result.score_delta != 0) {
        std::cout << " +" << result.score_delta;
    }
    if (result.bingo) {
        std::cout << " bingo";
    }
    if (!result.words_formed.empty()) {
        std::cout << " words=";
        for (std::size_t i = 0; i < result.words_formed.size(); ++i) {
            if (i != 0) {
                std::cout << ',';
            }
            std::cout << result.words_formed.at(i);
        }
    }
    std::cout << '\n';
}

} // namespace

int main(int argc, char** argv) {
    const auto options = parse_options(argc, argv);
    if (!options) {
        print_usage(argv[0]);
        return 2;
    }

    try {
        const scrabble::Lexicon lexicon = scrabble::Lexicon::load_from_file(options->lexicon_path);
        scrabble::GameConfig config;
        config.player_names = {"Player 1", "Player 2"};
        config.seed = options->seed;
        scrabble::Game game(lexicon, config);
        scrabble::MoveGenerator generator;

        std::cout << "Loaded " << lexicon.size() << " words. Type 'help' for commands.\n";
        std::cout << game.board().rows_string();
        print_scores(game);

        std::string line;
        while (!game.game_over()) {
            std::cout << "\n" << game.current_player().name << " [" << game.current_player().rack.to_string() << "]> ";
            if (!std::getline(std::cin, line)) {
                break;
            }

            std::istringstream input(line);
            std::string command;
            input >> command;
            if (command.empty()) {
                continue;
            }
            for (char& c : command) {
                c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            }

            if (command == "quit" || command == "exit") {
                break;
            }
            if (command == "help") {
                print_help();
                continue;
            }
            if (command == "board") {
                std::cout << game.board().rows_string();
                continue;
            }
            if (command == "scores") {
                print_scores(game);
                continue;
            }
            if (command == "rack") {
                std::cout << game.current_player().rack.to_string() << '\n';
                continue;
            }
            if (command == "pass") {
                print_move_result(game.apply_move(scrabble::Move::pass()));
                continue;
            }
            if (command == "exchange") {
                std::string tiles;
                input >> tiles;
                print_move_result(game.apply_move(scrabble::Move::exchange(tiles)));
                continue;
            }
            if (command == "play") {
                std::string coord_token;
                std::string direction_token;
                std::string word;
                input >> coord_token >> direction_token >> word;
                const auto coord = parse_coordinate(coord_token);
                const auto direction = parse_direction(direction_token);
                if (!coord || !direction || word.empty()) {
                    std::cout << "Usage: play H8 across HELLO\n";
                    continue;
                }
                print_move_result(game.apply_move(parse_play(coord->first, coord->second, *direction, word)));
                continue;
            }
            if (command == "moves") {
                std::size_t limit = 10;
                input >> limit;
                const auto moves = generator.generate(game, limit);
                for (const auto& move : moves) {
                    std::cout << static_cast<char>('A' + move.move.col) << (move.move.row + 1)
                              << ' ' << scrabble::to_string(move.move.direction)
                              << ' ' << move.move.word
                              << " score=" << move.score
                              << " leave=" << move.leave << '\n';
                }
                if (moves.empty()) {
                    std::cout << "No generated legal plays.\n";
                }
                continue;
            }

            std::cout << "Unknown command. Type 'help'.\n";
        }

        if (game.game_over()) {
            std::cout << "\nGame over.\n";
            print_scores(game);
        }
        return 0;
    } catch (const std::exception& ex) {
        std::cerr << "Error: " << ex.what() << '\n';
        return 1;
    }
}
