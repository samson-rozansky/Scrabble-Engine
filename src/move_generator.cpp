#include "scrabble/move_generator.hpp"

#include "scrabble/tile.hpp"

#include <algorithm>
#include <array>
#include <set>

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

} // namespace

std::vector<LegalMove> MoveGenerator::generate(const Game& game, std::size_t limit) const {
    std::vector<LegalMove> moves;
    const auto& board = game.board();

    for (const auto& word : game.lexicon().words()) {
        if (word.size() > BoardSize) {
            continue;
        }
        for (Direction direction : {Direction::Across, Direction::Down}) {
            const Step step = step_for(direction);
            for (int row = 0; row < BoardSize; ++row) {
                for (int col = 0; col < BoardSize; ++col) {
                    const int end_row = row + step.row_delta * (static_cast<int>(word.size()) - 1);
                    const int end_col = col + step.col_delta * (static_cast<int>(word.size()) - 1);
                    if (!Board::in_bounds(end_row, end_col)) {
                        continue;
                    }
                    if (!touches_anchor_or_tile(board, row, col, direction, static_cast<int>(word.size()))) {
                        continue;
                    }

                    std::vector<int> blank_positions = infer_blank_positions(game, row, col, direction, word);
                    if (blank_positions.size() == 1 && blank_positions.front() == -1) {
                        continue;
                    }

                    Move move = Move::place(row, col, direction, word, blank_positions);
                    MoveResult result = game.preview_move(move);
                    if (!result.legal) {
                        continue;
                    }
                    LegalMove legal;
                    legal.move = std::move(move);
                    legal.score = result.score_delta;
                    legal.leave = leave_after(game.current_player().rack, legal.move, board);
                    legal.words_formed = std::move(result.words_formed);
                    legal.bingo = result.bingo;
                    moves.push_back(std::move(legal));
                }
            }
        }
    }

    std::ranges::sort(moves, [](const LegalMove& lhs, const LegalMove& rhs) {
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
        return static_cast<int>(lhs.move.direction) < static_cast<int>(rhs.move.direction);
    });

    if (limit > 0 && moves.size() > limit) {
        moves.resize(limit);
    }
    return moves;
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

bool MoveGenerator::touches_anchor_or_tile(const Board& board, int row, int col,
                                           Direction direction, int word_length) const {
    const Step step = step_for(direction);
    bool places_tile = false;
    bool touches = false;

    for (int i = 0; i < word_length; ++i) {
        const int r = row + step.row_delta * i;
        const int c = col + step.col_delta * i;
        const auto& square = board.at(r, c);
        if (square.occupied()) {
            touches = true;
        } else {
            places_tile = true;
            if (board.empty()) {
                touches = touches || (r == CenterSquare && c == CenterSquare);
            } else {
                touches = touches || has_occupied_neighbor(board, r, c);
            }
        }
    }
    return places_tile && touches;
}

std::vector<int> MoveGenerator::infer_blank_positions(const Game& game, int row, int col,
                                                      Direction direction,
                                                      const std::string& word) const {
    TileRack rack = game.current_player().rack;
    const Board& board = game.board();
    const Step step = step_for(direction);
    std::vector<int> blank_positions;

    for (int i = 0; i < static_cast<int>(word.size()); ++i) {
        const int r = row + step.row_delta * i;
        const int c = col + step.col_delta * i;
        if (board.at(r, c).occupied()) {
            if (board.at(r, c).letter != word.at(static_cast<std::size_t>(i))) {
                return {-1};
            }
            continue;
        }

        const char letter = word.at(static_cast<std::size_t>(i));
        if (rack.remove(letter)) {
            continue;
        }
        if (rack.remove('?')) {
            blank_positions.push_back(i);
            continue;
        }
        return {-1};
    }

    return blank_positions;
}

std::string MoveGenerator::leave_after(const TileRack& rack, const Move& move,
                                       const Board& board) const {
    TileRack leave = rack;
    const Step step = step_for(move.direction);
    const std::set<int> blanks(move.blank_positions.begin(), move.blank_positions.end());
    for (int i = 0; i < static_cast<int>(move.word.size()); ++i) {
        const int row = move.row + step.row_delta * i;
        const int col = move.col + step.col_delta * i;
        if (board.at(row, col).occupied()) {
            continue;
        }
        if (blanks.find(i) != blanks.end()) {
            leave.remove('?');
        } else {
            leave.remove(move.word.at(static_cast<std::size_t>(i)));
        }
    }
    return leave.to_string();
}

} // namespace scrabble

