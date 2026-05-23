#include "scrabble/c_api.h"

#include "scrabble/game.hpp"
#include "scrabble/move_generator.hpp"

#include <algorithm>
#include <chrono>
#include <cctype>
#include <cstring>
#include <iomanip>
#include <iostream>
#include <memory>
#include <sstream>
#include <string>
#include <unordered_set>
#include <utility>
#include <vector>

struct ScrabbleGameHandle {
    scrabble::Lexicon lexicon;
    std::unique_ptr<scrabble::Game> game;
    scrabble::MoveGenerator generator;
};

namespace {

void copy_text(const std::string& text, char* out, int out_len) {
    if (out == nullptr || out_len <= 0) {
        return;
    }
    const auto count = static_cast<std::size_t>(out_len - 1);
    std::strncpy(out, text.c_str(), count);
    out[count] = '\0';
}

std::string result_text(const scrabble::MoveResult& result) {
    if (!result.legal) {
        return "Illegal: " + result.message;
    }

    std::ostringstream out;
    out << "OK";
    if (result.score_delta != 0) {
        out << " +" << result.score_delta;
    }
    if (result.bingo) {
        out << " bingo";
    }
    if (!result.words_formed.empty()) {
        out << " words=";
        for (std::size_t i = 0; i < result.words_formed.size(); ++i) {
            if (i != 0) {
                out << ',';
            }
            out << result.words_formed.at(i);
        }
    }
    if (result.game_over) {
        out << " game-over";
    }
    return out.str();
}

scrabble::Move parse_play(int row, int col, int direction, const char* raw_word) {
    std::string word;
    std::vector<int> blanks;
    if (raw_word != nullptr) {
        for (const char* it = raw_word; *it != '\0'; ++it) {
            const unsigned char c = static_cast<unsigned char>(*it);
            if (std::isalpha(c)) {
                if (std::islower(c)) {
                    blanks.push_back(static_cast<int>(word.size()));
                }
                word.push_back(static_cast<char>(std::toupper(c)));
            }
        }
    }
    return scrabble::Move::place(row, col,
                                 direction == 0 ? scrabble::Direction::Across : scrabble::Direction::Down,
                                 word, blanks);
}

std::string display_word(const scrabble::Move& move) {
    std::unordered_set<int> blanks(move.blank_positions.begin(), move.blank_positions.end());
    std::string word = move.word;
    for (int blank_position : blanks) {
        if (blank_position >= 0 && blank_position < static_cast<int>(word.size())) {
            word.at(static_cast<std::size_t>(blank_position)) =
                static_cast<char>(std::tolower(static_cast<unsigned char>(word.at(static_cast<std::size_t>(blank_position)))));
        }
    }
    return word;
}

void serialize_moves(const std::vector<scrabble::LegalMove>& moves, std::size_t limit, std::ostringstream& text) {
    const std::size_t count = limit == 0 ? moves.size() : std::min(limit, moves.size());
    for (std::size_t i = 0; i < count; ++i) {
        const auto& move = moves.at(i);
        text << static_cast<char>('A' + move.move.col) << (move.move.row + 1)
             << '|' << scrabble::to_string(move.move.direction)
             << '|' << display_word(move.move)
             << '|' << move.score
             << '|' << move.leave
             << '\n';
    }
}

void print_bot_thinking(const std::vector<scrabble::LegalMove>& moves, std::size_t display_limit,
                        double elapsed_ms, std::size_t legal_count) {
    const double seconds = elapsed_ms / 1000.0;
    const double moves_per_second = seconds > 0.0 ? static_cast<double>(legal_count) / seconds : 0.0;
    const std::size_t count = std::min(display_limit, moves.size());

    std::cout << "\n[bot-think] generated " << legal_count << " legal moves in "
              << std::fixed << std::setprecision(2) << elapsed_ms << " ms"
              << " (" << std::setprecision(1) << moves_per_second << " moves/sec)\n";

    if (legal_count == 0) {
        std::cout << "[bot-think] no legal moves; passing\n" << std::flush;
        return;
    }

    std::cout << "[bot-think] top " << count << " candidates:\n";
    for (std::size_t i = 0; i < count; ++i) {
        const auto& move = moves.at(i);
        std::cout << "  #" << (i + 1)
                  << " " << static_cast<char>('A' + move.move.col) << (move.move.row + 1)
                  << " " << scrabble::to_string(move.move.direction)
                  << " " << display_word(move.move)
                  << " score=" << move.score
                  << " leave=" << move.leave << '\n';
    }

    const auto& best = moves.front();
    std::cout << "[bot-think] choosing "
              << static_cast<char>('A' + best.move.col) << (best.move.row + 1)
              << " " << scrabble::to_string(best.move.direction)
              << " " << display_word(best.move)
              << " for " << best.score << "\n" << std::flush;
}

} // namespace

extern "C" {

ScrabbleGameHandle* scrabble_create_game(const char* lexicon_path, unsigned int seed,
                                         char* error_out, int error_out_len) {
    try {
        if (lexicon_path == nullptr || std::strlen(lexicon_path) == 0) {
            copy_text("lexicon path is required", error_out, error_out_len);
            return nullptr;
        }

        auto handle = std::make_unique<ScrabbleGameHandle>();
        handle->lexicon = scrabble::Lexicon::load_from_file(lexicon_path);
        scrabble::GameConfig config;
        config.player_names = {"Player 1", "Player 2"};
        config.seed = seed;
        handle->game = std::make_unique<scrabble::Game>(handle->lexicon, config);
        copy_text("", error_out, error_out_len);
        return handle.release();
    } catch (const std::exception& ex) {
        copy_text(ex.what(), error_out, error_out_len);
        return nullptr;
    }
}

void scrabble_destroy_game(ScrabbleGameHandle* handle) {
    delete handle;
}

int scrabble_current_player(const ScrabbleGameHandle* handle) {
    return handle == nullptr ? -1 : handle->game->current_player_index();
}

int scrabble_game_over(const ScrabbleGameHandle* handle) {
    return handle == nullptr ? 1 : (handle->game->game_over() ? 1 : 0);
}

int scrabble_bag_remaining(const ScrabbleGameHandle* handle) {
    return handle == nullptr ? -1 : handle->game->bag().remaining();
}

int scrabble_player_score(const ScrabbleGameHandle* handle, int player_index) {
    if (handle == nullptr || player_index < 0 || player_index >= static_cast<int>(handle->game->players().size())) {
        return 0;
    }
    return handle->game->players().at(static_cast<std::size_t>(player_index)).score;
}

int scrabble_player_rack(const ScrabbleGameHandle* handle, int player_index, char* out, int out_len) {
    if (handle == nullptr || player_index < 0 || player_index >= static_cast<int>(handle->game->players().size())) {
        copy_text("", out, out_len);
        return 0;
    }
    const std::string rack = handle->game->players().at(static_cast<std::size_t>(player_index)).rack.to_string();
    copy_text(rack, out, out_len);
    return static_cast<int>(rack.size());
}

int scrabble_board_letter(const ScrabbleGameHandle* handle, int row, int col) {
    if (handle == nullptr || !scrabble::Board::in_bounds(row, col)) {
        return 0;
    }
    return handle->game->board().at(row, col).letter;
}

int scrabble_board_blank(const ScrabbleGameHandle* handle, int row, int col) {
    if (handle == nullptr || !scrabble::Board::in_bounds(row, col)) {
        return 0;
    }
    return handle->game->board().at(row, col).blank ? 1 : 0;
}

int scrabble_board_premium(const ScrabbleGameHandle* handle, int row, int col) {
    if (handle == nullptr || !scrabble::Board::in_bounds(row, col)) {
        return 0;
    }
    return static_cast<int>(handle->game->board().at(row, col).premium);
}

int scrabble_apply_play(ScrabbleGameHandle* handle, int row, int col, int direction,
                        const char* word, char* result_out, int result_out_len) {
    if (handle == nullptr) {
        copy_text("Illegal: no game loaded", result_out, result_out_len);
        return 0;
    }
    const auto result = handle->game->apply_move(parse_play(row, col, direction, word));
    copy_text(result_text(result), result_out, result_out_len);
    return result.legal ? 1 : 0;
}

int scrabble_apply_exchange(ScrabbleGameHandle* handle, const char* tiles,
                            char* result_out, int result_out_len) {
    if (handle == nullptr) {
        copy_text("Illegal: no game loaded", result_out, result_out_len);
        return 0;
    }
    const auto result = handle->game->apply_move(scrabble::Move::exchange(tiles == nullptr ? "" : tiles));
    copy_text(result_text(result), result_out, result_out_len);
    return result.legal ? 1 : 0;
}

int scrabble_apply_pass(ScrabbleGameHandle* handle, char* result_out, int result_out_len) {
    if (handle == nullptr) {
        copy_text("Illegal: no game loaded", result_out, result_out_len);
        return 0;
    }
    const auto result = handle->game->apply_move(scrabble::Move::pass());
    copy_text(result_text(result), result_out, result_out_len);
    return result.legal ? 1 : 0;
}

int scrabble_apply_best_move(ScrabbleGameHandle* handle, int* score_out, char* result_out, int result_out_len) {
    if (score_out != nullptr) {
        *score_out = 0;
    }
    if (handle == nullptr) {
        copy_text("Illegal: no game loaded", result_out, result_out_len);
        return 0;
    }

    const auto started = std::chrono::steady_clock::now();
    const auto search = handle->generator.generate_ranked(*handle->game, 50, true);
    const auto finished = std::chrono::steady_clock::now();
    const auto elapsed_ms = std::chrono::duration<double, std::milli>(finished - started).count();
    const auto& moves = search.moves;
    print_bot_thinking(moves, 50, elapsed_ms, search.legal_count);
    if (search.legal_count == 0) {
        const auto result = handle->game->apply_move(scrabble::Move::pass());
        copy_text("Bot passed: no legal moves", result_out, result_out_len);
        return result.legal ? 1 : 0;
    }

    const auto& best = moves.front();
    const auto result = handle->game->apply_move(best.move);
    if (score_out != nullptr) {
        *score_out = result.score_delta;
    }

    std::ostringstream text;
    text << "Bot played " << static_cast<char>('A' + best.move.col) << (best.move.row + 1)
         << ' ' << scrabble::to_string(best.move.direction)
         << ' ' << display_word(best.move)
         << " for " << result.score_delta;
    if (!result.legal) {
        text.str("");
        text << result_text(result);
    }
    copy_text(text.str(), result_out, result_out_len);
    return result.legal ? 1 : 0;
}

int scrabble_apply_best_move_with_candidates(ScrabbleGameHandle* handle, int display_limit,
                                             int* score_out, int* candidate_count_out,
                                             char* result_out, int result_out_len,
                                             char* candidates_out, int candidates_out_len) {
    if (score_out != nullptr) {
        *score_out = 0;
    }
    if (candidate_count_out != nullptr) {
        *candidate_count_out = 0;
    }
    if (handle == nullptr) {
        copy_text("Illegal: no game loaded", result_out, result_out_len);
        copy_text("", candidates_out, candidates_out_len);
        return 0;
    }

    const auto started = std::chrono::steady_clock::now();
    const auto display_count = display_limit <= 0 ? 50u : static_cast<std::size_t>(display_limit);
    const auto search = handle->generator.generate_ranked(*handle->game, display_count, true);
    const auto finished = std::chrono::steady_clock::now();
    const auto elapsed_ms = std::chrono::duration<double, std::milli>(finished - started).count();
    const auto& moves = search.moves;
    print_bot_thinking(moves, display_count, elapsed_ms, search.legal_count);
    if (candidate_count_out != nullptr) {
        *candidate_count_out = static_cast<int>(search.legal_count);
    }

    std::ostringstream serialized;
    serialize_moves(moves, display_count, serialized);
    copy_text(serialized.str(), candidates_out, candidates_out_len);

    if (search.legal_count == 0) {
        const auto result = handle->game->apply_move(scrabble::Move::pass());
        copy_text("Bot passed: no legal moves", result_out, result_out_len);
        return result.legal ? 1 : 0;
    }

    const auto& best = moves.front();
    const auto result = handle->game->apply_move(best.move);
    if (score_out != nullptr) {
        *score_out = result.score_delta;
    }

    std::ostringstream text;
    text << "Bot played " << static_cast<char>('A' + best.move.col) << (best.move.row + 1)
         << ' ' << scrabble::to_string(best.move.direction)
         << ' ' << display_word(best.move)
         << " for " << result.score_delta;
    if (!result.legal) {
        text.str("");
        text << result_text(result);
    }
    copy_text(text.str(), result_out, result_out_len);
    return result.legal ? 1 : 0;
}

int scrabble_generate_moves(const ScrabbleGameHandle* handle, int limit, char* out, int out_len) {
    if (handle == nullptr) {
        copy_text("", out, out_len);
        return 0;
    }

    const auto moves = handle->generator.generate(*handle->game, limit <= 0 ? 20 : static_cast<std::size_t>(limit));
    std::ostringstream text;
    serialize_moves(moves, 0, text);
    const std::string serialized = text.str();
    copy_text(serialized, out, out_len);
    return static_cast<int>(moves.size());
}

} // extern "C"
