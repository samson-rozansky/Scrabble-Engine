#pragma once

#include "scrabble/game.hpp"

#include <cstdint>
#include <vector>

namespace scrabble {

class MoveGenerator {
public:
    [[nodiscard]] std::vector<LegalMove> generate(const Game& game, std::size_t limit = 0) const;

    [[nodiscard]] std::vector<std::pair<int, int>> anchor_squares(const Board& board) const;
    [[nodiscard]] std::uint32_t cross_check_mask(const Board& board, const Lexicon& lexicon,
                                                 int row, int col, Direction main_direction) const;

private:
    [[nodiscard]] std::string leave_after(const TileRack& rack, const Move& move,
                                          const Board& board) const;
};

} // namespace scrabble
