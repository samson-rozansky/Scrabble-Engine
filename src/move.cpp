#include "scrabble/move.hpp"

#include "scrabble/lexicon.hpp"

namespace scrabble {

Move Move::place(int row, int col, Direction direction, std::string word,
                 std::vector<int> blank_positions) {
    Move move;
    move.type = MoveType::Place;
    move.row = row;
    move.col = col;
    move.direction = direction;
    move.word = Lexicon::normalize_word(word);
    move.blank_positions = std::move(blank_positions);
    return move;
}

Move Move::exchange(std::string tiles) {
    Move move;
    move.type = MoveType::Exchange;
    move.exchange_tiles = std::move(tiles);
    return move;
}

Move Move::pass() {
    return {};
}

std::string to_string(Direction direction) {
    return direction == Direction::Across ? "across" : "down";
}

std::string to_string(MoveType type) {
    switch (type) {
    case MoveType::Place:
        return "place";
    case MoveType::Exchange:
        return "exchange";
    case MoveType::Pass:
        return "pass";
    }
    return "unknown";
}

} // namespace scrabble

