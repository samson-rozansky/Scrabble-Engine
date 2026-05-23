#pragma once

#include "scrabble/board.hpp"
#include "scrabble/lexicon.hpp"
#include "scrabble/move.hpp"
#include "scrabble/tile_bag.hpp"

#include <cstdint>
#include <string>
#include <vector>

namespace scrabble {

struct Player {
    std::string name;
    TileRack rack;
    int score = 0;
};

struct GameState {
    Board board = Board::standard();
    TileBag bag;
    std::vector<Player> players;
    int current_player = 0;
    int consecutive_scoreless_turns = 0;
    bool game_over = false;
};

struct GameConfig {
    std::vector<std::string> player_names = {"Player 1", "Player 2"};
    std::vector<std::string> initial_racks;
    std::uint32_t seed = 1;
};

class Game {
public:
    explicit Game(const Lexicon& lexicon, GameConfig config = {});
    explicit Game(const Lexicon& lexicon, GameState state);

    [[nodiscard]] const Board& board() const { return board_; }
    [[nodiscard]] const TileBag& bag() const { return bag_; }
    [[nodiscard]] const Lexicon& lexicon() const { return *lexicon_; }
    [[nodiscard]] const std::vector<Player>& players() const { return players_; }
    [[nodiscard]] const Player& current_player() const { return players_.at(current_player_); }
    [[nodiscard]] int current_player_index() const { return current_player_; }
    [[nodiscard]] bool game_over() const { return game_over_; }
    [[nodiscard]] int consecutive_scoreless_turns() const { return consecutive_scoreless_turns_; }

    [[nodiscard]] GameState snapshot() const;
    [[nodiscard]] MoveResult preview_move(const Move& move) const;
    MoveResult apply_move(const Move& move);

private:
    const Lexicon* lexicon_;
    Board board_;
    TileBag bag_;
    std::vector<Player> players_;
    int current_player_ = 0;
    int consecutive_scoreless_turns_ = 0;
    bool game_over_ = false;

    [[nodiscard]] MoveResult preview_place(const Move& move) const;
    [[nodiscard]] MoveResult preview_exchange(const Move& move) const;
    [[nodiscard]] MoveResult preview_pass() const;

    void apply_place(const Move& move, const MoveResult& result);
    void apply_exchange(const Move& move);
    void advance_turn(int score_delta);
    void finish_game(int player_who_went_out);
};

} // namespace scrabble
