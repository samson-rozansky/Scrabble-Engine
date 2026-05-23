#pragma once

#include <string>
#include <vector>

namespace scrabble {

enum class Direction {
    Across,
    Down,
};

enum class MoveType {
    Place,
    Exchange,
    Pass,
};

struct Move {
    MoveType type = MoveType::Pass;
    int row = -1;
    int col = -1;
    Direction direction = Direction::Across;
    std::string word;
    std::vector<int> blank_positions;
    std::string exchange_tiles;

    [[nodiscard]] static Move place(int row, int col, Direction direction, std::string word,
                                    std::vector<int> blank_positions = {});
    [[nodiscard]] static Move exchange(std::string tiles);
    [[nodiscard]] static Move pass();
};

struct MoveResult {
    bool legal = false;
    std::string message;
    int score_delta = 0;
    int resulting_player_score = 0;
    std::vector<std::string> words_formed;
    bool bingo = false;
    bool game_over = false;
};

struct LegalMove {
    Move move;
    int score = 0;
    std::string leave;
    std::vector<std::string> words_formed;
    bool bingo = false;
};

[[nodiscard]] std::string to_string(Direction direction);
[[nodiscard]] std::string to_string(MoveType type);

} // namespace scrabble

