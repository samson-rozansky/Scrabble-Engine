#pragma once

#include <array>
#include <string>
#include <string_view>

namespace scrabble {

constexpr int AlphabetSize = 26;
constexpr int BlankTileIndex = 26;
constexpr int RackSize = 7;

[[nodiscard]] char normalize_letter(char c);
[[nodiscard]] char normalize_tile(char c);
[[nodiscard]] int tile_index(char tile);
[[nodiscard]] char tile_for_index(int index);
[[nodiscard]] int letter_score(char letter);
[[nodiscard]] std::array<int, 27> standard_tile_distribution();
[[nodiscard]] std::string normalize_tiles(std::string_view tiles);

} // namespace scrabble

