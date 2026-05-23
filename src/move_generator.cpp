#include "scrabble/move_generator.hpp"

#include "scrabble/tile.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cstdint>
#include <string>
#include <unordered_set>

namespace scrabble {

namespace {

struct Step {
    int row_delta = 0;
    int col_delta = 0;
};

Step step_for(Direction direction) {
    return direction == Direction::Across ? Step{0, 1} : Step{1, 0};
}

Direction perpendicular(Direction direction) {
    return direction == Direction::Across ? Direction::Down : Direction::Across;
}

int direction_index(Direction direction) {
    return direction == Direction::Across ? 0 : 1;
}

int square_index(int row, int col) {
    return row * BoardSize + col;
}

bool has_occupied_neighbor(const Board& board, int row, int col) {
    static constexpr std::array<Step, 4> neighbors = {{{-1, 0}, {1, 0}, {0, -1}, {0, 1}}};
    for (const auto& step : neighbors) {
        const int nr = row + step.row_delta;
        const int nc = col + step.col_delta;
        if (Board::in_bounds(nr, nc) && board.at(nr, nc).occupied()) {
            return true;
        }
    }
    return false;
}

bool has_cross_neighbor(const Board& board, int row, int col, Direction main_direction) {
    const Step cross = step_for(perpendicular(main_direction));
    const int before_row = row - cross.row_delta;
    const int before_col = col - cross.col_delta;
    const int after_row = row + cross.row_delta;
    const int after_col = col + cross.col_delta;
    return (Board::in_bounds(before_row, before_col) && board.at(before_row, before_col).occupied()) ||
           (Board::in_bounds(after_row, after_col) && board.at(after_row, after_col).occupied());
}

std::string move_key(const Move& move) {
    std::string key;
    key.reserve(move.word.size() + move.blank_positions.size() * 3 + 24);
    key.append(std::to_string(move.row));
    key.push_back(':');
    key.append(std::to_string(move.col));
    key.push_back(':');
    key.push_back(move.direction == Direction::Across ? 'A' : 'D');
    key.push_back(':');
    key.append(move.word);
    key.push_back(':');
    for (int blank : move.blank_positions) {
        key.append(std::to_string(blank));
        key.push_back(',');
    }
    return key;
}

Move generated_place(int row, int col, Direction direction, const std::string& word,
                     const std::vector<int>& blank_positions = {}) {
    Move move;
    move.type = MoveType::Place;
    move.row = row;
    move.col = col;
    move.direction = direction;
    move.word = word;
    move.blank_positions = blank_positions;
    return move;
}

bool better_move(const LegalMove& lhs, const LegalMove& rhs) {
    if (lhs.score != rhs.score) {
        return lhs.score > rhs.score;
    }
    if (lhs.move.word != rhs.move.word) {
        return lhs.move.word < rhs.move.word;
    }
    if (lhs.move.row != rhs.move.row) {
        return lhs.move.row < rhs.move.row;
    }
    if (lhs.move.col != rhs.move.col) {
        return lhs.move.col < rhs.move.col;
    }
    if (lhs.move.direction != rhs.move.direction) {
        return static_cast<int>(lhs.move.direction) < static_cast<int>(rhs.move.direction);
    }
    return std::ranges::lexicographical_compare(lhs.move.blank_positions, rhs.move.blank_positions);
}

} // namespace

std::vector<LegalMove> MoveGenerator::generate(const Game& game, std::size_t limit) const {
    return generate_ranked(game, limit, true).moves;
}

MoveSearchResult MoveGenerator::generate_ranked(const Game& game, std::size_t limit,
                                                bool compute_leaves) const {
    MoveSearchResult search;
    auto& moves = search.moves;
    const auto& board = game.board();
    const auto& lexicon = game.lexicon();
    const TileRack rack = game.current_player().rack;
    std::unordered_set<std::string> seen;
    const int blank_count = rack.count_index(BlankTileIndex);
    seen.reserve(blank_count == 0 ? 4096u : (blank_count == 1 ? 32768u : 131072u));
    moves.reserve(limit == 0 ? 2048u : limit);

    std::array<std::array<std::uint32_t, BoardSize * BoardSize>, 2> cross_masks{};
    for (Direction direction : {Direction::Across, Direction::Down}) {
        for (int row = 0; row < BoardSize; ++row) {
            for (int col = 0; col < BoardSize; ++col) {
                cross_masks.at(static_cast<std::size_t>(direction_index(direction)))
                    .at(static_cast<std::size_t>(square_index(row, col))) =
                    cross_check_mask(board, lexicon, row, col, direction);
            }
        }
    }

    auto add_candidate = [&](Move move) {
        if (!seen.insert(move_key(move)).second) {
            return;
        }

        MoveResult result = game.preview_move(move);
        if (!result.legal) {
            return;
        }
        ++search.legal_count;

        LegalMove legal;
        legal.move = std::move(move);
        legal.score = result.score_delta;
        legal.words_formed = std::move(result.words_formed);
        legal.bingo = result.bingo;
        if (limit == 0 || moves.size() < limit) {
            moves.push_back(std::move(legal));
            return;
        }

        auto worst = std::ranges::max_element(moves, better_move);
        if (worst != moves.end() && better_move(legal, *worst)) {
            *worst = std::move(legal);
        }
    };

    const auto anchors = anchor_squares(board);

    for (const auto& [anchor_row, anchor_col] : anchors) {
        for (Direction direction : {Direction::Across, Direction::Down}) {
            if (has_cross_neighbor(board, anchor_row, anchor_col, direction)) {
                const auto mask = cross_masks.at(static_cast<std::size_t>(direction_index(direction)))
                                      .at(static_cast<std::size_t>(square_index(anchor_row, anchor_col)));
                std::uint32_t letters = mask;
                while (letters != 0) {
                    const int letter_index = std::countr_zero(letters);
                    letters &= letters - 1u;
                    const std::string word(1, static_cast<char>('A' + letter_index));
                    if (rack.count_index(letter_index) > 0) {
                        add_candidate(generated_place(anchor_row, anchor_col, direction, word));
                    }
                    if (rack.count_index(BlankTileIndex) > 0) {
                        add_candidate(generated_place(anchor_row, anchor_col, direction, word, {0}));
                    }
                }
            }

            const Step step = step_for(direction);
            for (int offset = 0; offset < BoardSize; ++offset) {
                const int start_row = anchor_row - step.row_delta * offset;
                const int start_col = anchor_col - step.col_delta * offset;
                if (!Board::in_bounds(start_row, start_col)) {
                    break;
                }

                const int before_row = start_row - step.row_delta;
                const int before_col = start_col - step.col_delta;
                if (Board::in_bounds(before_row, before_col) && board.at(before_row, before_col).occupied()) {
                    continue;
                }

                int empty_squares_to_anchor = 0;
                for (int r = start_row, c = start_col; r != anchor_row || c != anchor_col;
                     r += step.row_delta, c += step.col_delta) {
                    if (!board.at(r, c).occupied()) {
                        ++empty_squares_to_anchor;
                    }
                }
                if (!board.at(anchor_row, anchor_col).occupied()) {
                    ++empty_squares_to_anchor;
                }
                if (empty_squares_to_anchor > rack.size()) {
                    break;
                }

                std::string word;
                std::vector<int> blank_positions;

                auto extend = [&](auto&& self, int row, int col, int node, TileRack remaining_rack,
                                  int placed_tiles, bool passed_anchor) -> void {
                    const bool in_bounds = Board::in_bounds(row, col);
                    const bool can_end_here = !in_bounds || !board.at(row, col).occupied();
                    if (!word.empty() && passed_anchor && placed_tiles > 0 && lexicon.is_terminal_node(node) &&
                        can_end_here) {
                        add_candidate(generated_place(start_row, start_col, direction, word, blank_positions));
                    }

                    if (!in_bounds || static_cast<int>(word.size()) >= BoardSize) {
                        return;
                    }

                    const bool current_is_anchor = row == anchor_row && col == anchor_col;
                    const auto& square = board.at(row, col);
                    const int next_row = row + step.row_delta;
                    const int next_col = col + step.col_delta;
                    if (square.occupied()) {
                        const int next = lexicon.next_node_index(node, square.letter - 'A');
                        if (next == -1) {
                            return;
                        }
                        word.push_back(square.letter);
                        self(self, next_row, next_col, next, remaining_rack, placed_tiles,
                             passed_anchor || current_is_anchor);
                        word.pop_back();
                        return;
                    }

                    if (remaining_rack.empty()) {
                        return;
                    }

                    const auto mask = lexicon.child_mask(node) &
                                      cross_masks.at(static_cast<std::size_t>(direction_index(direction)))
                                          .at(static_cast<std::size_t>(square_index(row, col)));
                    if (mask == 0) {
                        return;
                    }

                    std::uint32_t letters = mask;
                    while (letters != 0) {
                        const int letter_index = std::countr_zero(letters);
                        letters &= letters - 1u;
                        const char letter = static_cast<char>('A' + letter_index);
                        const int next = lexicon.next_node_index(node, letter_index);

                        if (remaining_rack.count_index(letter_index) > 0) {
                            TileRack next_rack = remaining_rack;
                            next_rack.remove_index(letter_index);
                            word.push_back(letter);
                            self(self, next_row, next_col, next, next_rack,
                                 placed_tiles + 1, passed_anchor || current_is_anchor);
                            word.pop_back();
                        }

                        if (remaining_rack.count_index(BlankTileIndex) > 0) {
                            TileRack next_rack = remaining_rack;
                            next_rack.remove_index(BlankTileIndex);
                            const int blank_position = static_cast<int>(word.size());
                            word.push_back(letter);
                            blank_positions.push_back(blank_position);
                            self(self, next_row, next_col, next, next_rack,
                                 placed_tiles + 1, passed_anchor || current_is_anchor);
                            blank_positions.pop_back();
                            word.pop_back();
                        }
                    }
                };

                extend(extend, start_row, start_col, lexicon.root_node(), rack, 0, false);
            }
        }
    }

    std::ranges::sort(moves, better_move);
    if (compute_leaves) {
        for (auto& move : moves) {
            move.leave = leave_after(rack, move.move, board);
        }
    }
    return search;
}

std::vector<std::pair<int, int>> MoveGenerator::anchor_squares(const Board& board) const {
    if (board.empty()) {
        return {{CenterSquare, CenterSquare}};
    }

    std::vector<std::pair<int, int>> anchors;
    for (int row = 0; row < BoardSize; ++row) {
        for (int col = 0; col < BoardSize; ++col) {
            if (!board.at(row, col).occupied() && has_occupied_neighbor(board, row, col)) {
                anchors.emplace_back(row, col);
            }
        }
    }
    return anchors;
}

std::uint32_t MoveGenerator::cross_check_mask(const Board& board, const Lexicon& lexicon,
                                              int row, int col, Direction main_direction) const {
    if (!Board::in_bounds(row, col) || board.at(row, col).occupied()) {
        return 0;
    }

    const Step cross = step_for(perpendicular(main_direction));
    std::string prefix;
    int r = row - cross.row_delta;
    int c = col - cross.col_delta;
    while (Board::in_bounds(r, c) && board.at(r, c).occupied()) {
        prefix.push_back(board.at(r, c).letter);
        r -= cross.row_delta;
        c -= cross.col_delta;
    }
    std::ranges::reverse(prefix);

    std::string suffix;
    r = row + cross.row_delta;
    c = col + cross.col_delta;
    while (Board::in_bounds(r, c) && board.at(r, c).occupied()) {
        suffix.push_back(board.at(r, c).letter);
        r += cross.row_delta;
        c += cross.col_delta;
    }

    if (prefix.empty() && suffix.empty()) {
        return (1u << AlphabetSize) - 1u;
    }

    std::uint32_t mask = 0;
    for (char letter = 'A'; letter <= 'Z'; ++letter) {
        const std::string word = prefix + letter + suffix;
        if (lexicon.contains(word)) {
            mask |= 1u << static_cast<unsigned>(letter - 'A');
        }
    }
    return mask;
}

std::string MoveGenerator::leave_after(const TileRack& rack, const Move& move,
                                       const Board& board) const {
    TileRack leave = rack;
    const Step step = step_for(move.direction);
    for (int i = 0; i < static_cast<int>(move.word.size()); ++i) {
        const int row = move.row + step.row_delta * i;
        const int col = move.col + step.col_delta * i;
        if (board.at(row, col).occupied()) {
            continue;
        }
        if (std::ranges::find(move.blank_positions, i) != move.blank_positions.end()) {
            leave.remove_index(BlankTileIndex);
        } else {
            leave.remove_index(move.word.at(static_cast<std::size_t>(i)) - 'A');
        }
    }
    return leave.to_string();
}

} // namespace scrabble
