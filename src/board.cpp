#include "scrabble/board.hpp"

#include <sstream>
#include <stdexcept>

namespace scrabble {

namespace {

bool is_one_of(int row, int col, std::initializer_list<std::pair<int, int>> squares) {
    for (const auto& square : squares) {
        if (square.first == row && square.second == col) {
            return true;
        }
    }
    return false;
}

} // namespace

Board::Board() {
    for (int row = 0; row < BoardSize; ++row) {
        for (int col = 0; col < BoardSize; ++col) {
            at(row, col).premium = standard_premium_at(row, col);
        }
    }
}

Board Board::standard() {
    return Board{};
}

bool Board::in_bounds(int row, int col) {
    return row >= 0 && row < BoardSize && col >= 0 && col < BoardSize;
}

const Square& Board::at(int row, int col) const {
    if (!in_bounds(row, col)) {
        throw std::out_of_range("board coordinate out of bounds");
    }
    return squares_.at(static_cast<std::size_t>(index(row, col)));
}

Square& Board::at(int row, int col) {
    if (!in_bounds(row, col)) {
        throw std::out_of_range("board coordinate out of bounds");
    }
    return squares_.at(static_cast<std::size_t>(index(row, col)));
}

bool Board::empty() const {
    return occupied_count_ == 0;
}

int Board::occupied_count() const {
    return occupied_count_;
}

std::string Board::rows_string() const {
    std::ostringstream out;
    out << "    A B C D E F G H I J K L M N O\n";
    for (int row = 0; row < BoardSize; ++row) {
        out.width(2);
        out << row + 1 << "  ";
        for (int col = 0; col < BoardSize; ++col) {
            const auto& square = at(row, col);
            out << (square.occupied() ? square.letter : premium_marker(square.premium));
            if (col + 1 < BoardSize) {
                out << ' ';
            }
        }
        out << '\n';
    }
    return out.str();
}

void Board::place_tile(int row, int col, char letter, bool blank) {
    auto& square = at(row, col);
    if (!square.occupied()) {
        ++occupied_count_;
    }
    square.letter = letter;
    square.blank = blank;
}

void Board::clear() {
    occupied_count_ = 0;
    for (int row = 0; row < BoardSize; ++row) {
        for (int col = 0; col < BoardSize; ++col) {
            auto& square = at(row, col);
            square.letter = '\0';
            square.blank = false;
            square.premium = standard_premium_at(row, col);
        }
    }
}

int Board::index(int row, int col) {
    return row * BoardSize + col;
}

Premium standard_premium_at(int row, int col) {
    if (is_one_of(row, col, {{0, 0}, {0, 7}, {0, 14}, {7, 0}, {7, 14}, {14, 0}, {14, 7}, {14, 14}})) {
        return Premium::TripleWord;
    }
    if (is_one_of(row, col, {{1, 1}, {2, 2}, {3, 3}, {4, 4}, {10, 10}, {11, 11}, {12, 12}, {13, 13},
                             {1, 13}, {2, 12}, {3, 11}, {4, 10}, {10, 4}, {11, 3}, {12, 2}, {13, 1},
                             {7, 7}})) {
        return Premium::DoubleWord;
    }
    if (is_one_of(row, col, {{1, 5}, {1, 9}, {5, 1}, {5, 5}, {5, 9}, {5, 13},
                             {9, 1}, {9, 5}, {9, 9}, {9, 13}, {13, 5}, {13, 9}})) {
        return Premium::TripleLetter;
    }
    if (is_one_of(row, col, {{0, 3}, {0, 11}, {2, 6}, {2, 8}, {3, 0}, {3, 7}, {3, 14},
                             {6, 2}, {6, 6}, {6, 8}, {6, 12}, {7, 3}, {7, 11},
                             {8, 2}, {8, 6}, {8, 8}, {8, 12}, {11, 0}, {11, 7}, {11, 14},
                             {12, 6}, {12, 8}, {14, 3}, {14, 11}})) {
        return Premium::DoubleLetter;
    }
    return Premium::Normal;
}

int letter_multiplier(Premium premium) {
    switch (premium) {
    case Premium::DoubleLetter:
        return 2;
    case Premium::TripleLetter:
        return 3;
    default:
        return 1;
    }
}

int word_multiplier(Premium premium) {
    switch (premium) {
    case Premium::DoubleWord:
        return 2;
    case Premium::TripleWord:
        return 3;
    default:
        return 1;
    }
}

char premium_marker(Premium premium) {
    switch (premium) {
    case Premium::DoubleLetter:
        return '2';
    case Premium::TripleLetter:
        return '3';
    case Premium::DoubleWord:
        return '*';
    case Premium::TripleWord:
        return '#';
    case Premium::Normal:
        return '.';
    }
    return '.';
}

} // namespace scrabble

