#include "scrabble/tile.hpp"

#include <algorithm>
#include <cctype>
#include <stdexcept>

namespace scrabble {

char normalize_letter(char c) {
    const auto uc = static_cast<unsigned char>(c);
    if (!std::isalpha(uc)) {
        return '\0';
    }
    return static_cast<char>(std::toupper(uc));
}

char normalize_tile(char c) {
    if (c == '?') {
        return '?';
    }
    return normalize_letter(c);
}

int tile_index(char tile) {
    const char normalized = normalize_tile(tile);
    if (normalized == '?') {
        return BlankTileIndex;
    }
    if (normalized >= 'A' && normalized <= 'Z') {
        return normalized - 'A';
    }
    return -1;
}

char tile_for_index(int index) {
    if (index == BlankTileIndex) {
        return '?';
    }
    if (index >= 0 && index < AlphabetSize) {
        return static_cast<char>('A' + index);
    }
    throw std::out_of_range("invalid tile index");
}

int letter_score(char letter) {
    static constexpr std::array<int, 26> scores = {
        1, 3, 3, 2, 1, 4, 2, 4, 1, 8, 5, 1, 3,
        1, 1, 3, 10, 1, 1, 1, 1, 4, 4, 8, 4, 10,
    };
    if (letter >= 'A' && letter <= 'Z') {
        return scores[static_cast<std::size_t>(letter - 'A')];
    }
    const int index = tile_index(letter);
    if (index < 0 || index >= AlphabetSize) {
        return 0;
    }
    return scores[static_cast<std::size_t>(index)];
}

std::array<int, 27> standard_tile_distribution() {
    std::array<int, 27> counts{};
    counts[0] = 9;   // A
    counts[1] = 2;   // B
    counts[2] = 2;   // C
    counts[3] = 4;   // D
    counts[4] = 12;  // E
    counts[5] = 2;   // F
    counts[6] = 3;   // G
    counts[7] = 2;   // H
    counts[8] = 9;   // I
    counts[9] = 1;   // J
    counts[10] = 1;  // K
    counts[11] = 4;  // L
    counts[12] = 2;  // M
    counts[13] = 6;  // N
    counts[14] = 8;  // O
    counts[15] = 2;  // P
    counts[16] = 1;  // Q
    counts[17] = 6;  // R
    counts[18] = 4;  // S
    counts[19] = 6;  // T
    counts[20] = 4;  // U
    counts[21] = 2;  // V
    counts[22] = 2;  // W
    counts[23] = 1;  // X
    counts[24] = 2;  // Y
    counts[25] = 1;  // Z
    counts[BlankTileIndex] = 2;
    return counts;
}

std::string normalize_tiles(std::string_view tiles) {
    std::string normalized;
    normalized.reserve(tiles.size());
    for (char tile : tiles) {
        const char value = normalize_tile(tile);
        if (value != '\0') {
            normalized.push_back(value);
        }
    }
    std::ranges::sort(normalized);
    return normalized;
}

} // namespace scrabble
