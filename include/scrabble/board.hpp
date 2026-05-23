#pragma once

#include <array>
#include <string>
#include <vector>

namespace scrabble {

constexpr int BoardSize = 15;
constexpr int CenterSquare = 7;

enum class Premium {
    Normal,
    DoubleLetter,
    TripleLetter,
    DoubleWord,
    TripleWord,
};

struct Square {
    char letter = '\0';
    bool blank = false;
    Premium premium = Premium::Normal;

    [[nodiscard]] bool occupied() const { return letter != '\0'; }
};

class Board {
public:
    Board();

    [[nodiscard]] static Board standard();
    [[nodiscard]] static bool in_bounds(int row, int col);
    [[nodiscard]] const Square& at(int row, int col) const;
    [[nodiscard]] Square& at(int row, int col);
    [[nodiscard]] bool empty() const;
    [[nodiscard]] int occupied_count() const;
    [[nodiscard]] std::string rows_string() const;

    void place_tile(int row, int col, char letter, bool blank);
    void clear();

private:
    std::array<Square, BoardSize * BoardSize> squares_{};
    int occupied_count_ = 0;

    [[nodiscard]] static int index(int row, int col);
};

[[nodiscard]] Premium standard_premium_at(int row, int col);
[[nodiscard]] int letter_multiplier(Premium premium);
[[nodiscard]] int word_multiplier(Premium premium);
[[nodiscard]] char premium_marker(Premium premium);

} // namespace scrabble

