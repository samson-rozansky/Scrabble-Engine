#include "scrabble/game.hpp"

#include "scrabble/tile.hpp"

#include <algorithm>
#include <array>
#include <set>
#include <sstream>
#include <stdexcept>
#include <utility>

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

bool is_blank_position(const std::set<int>& blank_positions, int index) {
    return blank_positions.find(index) != blank_positions.end();
}

std::set<int> validate_blank_positions(const Move& move, MoveResult& result) {
    std::set<int> blanks;
    for (int position : move.blank_positions) {
        if (position < 0 || position >= static_cast<int>(move.word.size())) {
            result.message = "blank position is outside the word";
            return {};
        }
        if (!blanks.insert(position).second) {
            result.message = "blank positions contain a duplicate";
            return {};
        }
    }
    return blanks;
}

int square_score(const Board& board, int row, int col, char new_letter, bool new_blank, bool is_new_tile,
                 int& word_mult) {
    if (!is_new_tile) {
        const auto& square = board.at(row, col);
        return square.blank ? 0 : letter_score(square.letter);
    }

    const auto premium = board.at(row, col).premium;
    word_mult *= word_multiplier(premium);
    const int base = new_blank ? 0 : letter_score(new_letter);
    return base * letter_multiplier(premium);
}

std::string coordinate_name(int row, int col) {
    std::ostringstream out;
    out << static_cast<char>('A' + col) << (row + 1);
    return out.str();
}

} // namespace

Game::Game(const Lexicon& lexicon, GameConfig config)
    : lexicon_(&lexicon), board_(Board::standard()), bag_(config.seed) {
    if (config.player_names.empty()) {
        config.player_names = {"Player 1", "Player 2"};
    }
    if (!config.initial_racks.empty() && config.initial_racks.size() != config.player_names.size()) {
        throw std::invalid_argument("initial rack count must match player count");
    }
    players_.reserve(config.player_names.size());
    for (std::size_t i = 0; i < config.player_names.size(); ++i) {
        Player player;
        player.name = config.player_names.at(i);
        if (config.initial_racks.empty()) {
            player.rack.add_tiles(bag_.draw(RackSize));
        } else {
            const std::string rack = normalize_tiles(config.initial_racks.at(i));
            if (static_cast<int>(rack.size()) > RackSize || !bag_.remove_tiles(rack)) {
                throw std::invalid_argument("initial rack cannot be removed from standard bag");
            }
            player.rack.add_tiles(rack);
        }
        players_.push_back(player);
    }
}

Game::Game(const Lexicon& lexicon, GameState state)
    : lexicon_(&lexicon),
      board_(std::move(state.board)),
      bag_(std::move(state.bag)),
      players_(std::move(state.players)),
      current_player_(state.current_player),
      consecutive_scoreless_turns_(state.consecutive_scoreless_turns),
      game_over_(state.game_over) {
    if (players_.empty()) {
        throw std::invalid_argument("game state must contain at least one player");
    }
    if (current_player_ < 0 || current_player_ >= static_cast<int>(players_.size())) {
        throw std::invalid_argument("current player is outside player list");
    }
}

GameState Game::snapshot() const {
    GameState state;
    state.board = board_;
    state.bag = bag_;
    state.players = players_;
    state.current_player = current_player_;
    state.consecutive_scoreless_turns = consecutive_scoreless_turns_;
    state.game_over = game_over_;
    return state;
}

MoveResult Game::preview_move(const Move& move) const {
    if (game_over_) {
        MoveResult result;
        result.message = "game is already over";
        return result;
    }

    switch (move.type) {
    case MoveType::Place:
        return preview_place(move);
    case MoveType::Exchange:
        return preview_exchange(move);
    case MoveType::Pass:
        return preview_pass();
    }
    MoveResult result;
    result.message = "unknown move type";
    return result;
}

MoveResult Game::apply_move(const Move& move) {
    MoveResult result = preview_move(move);
    if (!result.legal) {
        return result;
    }

    const int acting_player = current_player_;
    switch (move.type) {
    case MoveType::Place:
        apply_place(move, result);
        break;
    case MoveType::Exchange:
        apply_exchange(move);
        break;
    case MoveType::Pass:
        break;
    }

    players_.at(static_cast<std::size_t>(acting_player)).score += result.score_delta;

    const bool player_went_out = players_.at(static_cast<std::size_t>(acting_player)).rack.empty() && bag_.empty();
    if (player_went_out) {
        finish_game(acting_player);
    } else {
        advance_turn(result.score_delta);
    }

    result.resulting_player_score = players_.at(static_cast<std::size_t>(acting_player)).score;
    result.game_over = game_over_;
    return result;
}

MoveResult Game::preview_place(const Move& move) const {
    MoveResult result;
    result.message = "illegal play";

    const std::string word = Lexicon::normalize_word(move.word);
    if (word.empty()) {
        result.message = "play word must contain only letters";
        return result;
    }

    Move normalized_move = move;
    normalized_move.word = word;
    const std::set<int> blank_positions = validate_blank_positions(normalized_move, result);
    if (!result.message.empty() && result.message != "illegal play") {
        return result;
    }

    const Step step = step_for(move.direction);
    const int end_row = move.row + step.row_delta * (static_cast<int>(word.size()) - 1);
    const int end_col = move.col + step.col_delta * (static_cast<int>(word.size()) - 1);
    if (!Board::in_bounds(move.row, move.col) || !Board::in_bounds(end_row, end_col)) {
        result.message = "word does not fit on the board";
        return result;
    }

    const int before_row = move.row - step.row_delta;
    const int before_col = move.col - step.col_delta;
    const int after_row = end_row + step.row_delta;
    const int after_col = end_col + step.col_delta;
    if ((Board::in_bounds(before_row, before_col) && board_.at(before_row, before_col).occupied()) ||
        (Board::in_bounds(after_row, after_col) && board_.at(after_row, after_col).occupied())) {
        result.message = "move must include the full contiguous main word";
        return result;
    }

    std::string rack_tiles_needed;
    std::vector<int> newly_played_indexes;
    bool touches_existing_tile = false;
    bool covers_center = false;

    for (int i = 0; i < static_cast<int>(word.size()); ++i) {
        const int row = move.row + step.row_delta * i;
        const int col = move.col + step.col_delta * i;
        const auto& square = board_.at(row, col);
        if (square.occupied()) {
            if (square.letter != word.at(static_cast<std::size_t>(i))) {
                result.message = "word conflicts with existing tile at " + coordinate_name(row, col);
                return result;
            }
            if (is_blank_position(blank_positions, i)) {
                result.message = "blank marker cannot refer to an existing tile";
                return result;
            }
            touches_existing_tile = true;
            continue;
        }

        newly_played_indexes.push_back(i);
        covers_center = covers_center || (row == CenterSquare && col == CenterSquare);
        rack_tiles_needed.push_back(is_blank_position(blank_positions, i) ? '?' : word.at(static_cast<std::size_t>(i)));

        static constexpr std::array<Step, 4> neighbors = {{{-1, 0}, {1, 0}, {0, -1}, {0, 1}}};
        for (const auto& neighbor : neighbors) {
            const int nr = row + neighbor.row_delta;
            const int nc = col + neighbor.col_delta;
            if (Board::in_bounds(nr, nc) && board_.at(nr, nc).occupied()) {
                touches_existing_tile = true;
            }
        }
    }

    if (newly_played_indexes.empty()) {
        result.message = "move must place at least one tile";
        return result;
    }

    if (board_.empty()) {
        if (!covers_center) {
            result.message = "first move must cover the center square";
            return result;
        }
    } else if (!touches_existing_tile) {
        result.message = "move must connect to existing tiles";
        return result;
    }

    if (!players_.at(static_cast<std::size_t>(current_player_)).rack.contains_tiles(rack_tiles_needed)) {
        result.message = "rack does not contain the required tiles";
        return result;
    }

    if (word.size() > 1 && !lexicon_->contains(word)) {
        result.message = "main word is not in the lexicon: " + word;
        return result;
    }

    int total_score = 0;
    bool formed_counting_word = false;
    if (word.size() > 1) {
        int main_sum = 0;
        int main_multiplier = 1;
        for (int i = 0; i < static_cast<int>(word.size()); ++i) {
            const int row = move.row + step.row_delta * i;
            const int col = move.col + step.col_delta * i;
            const bool new_tile = !board_.at(row, col).occupied();
            main_sum += square_score(board_, row, col, word.at(static_cast<std::size_t>(i)),
                                     is_blank_position(blank_positions, i), new_tile, main_multiplier);
        }
        total_score += main_sum * main_multiplier;
        result.words_formed.push_back(word);
        formed_counting_word = true;
    }

    const Step cross_step = step_for(perpendicular(move.direction));
    for (int word_index : newly_played_indexes) {
        const int row = move.row + step.row_delta * word_index;
        const int col = move.col + step.col_delta * word_index;

        int start_row = row;
        int start_col = col;
        while (Board::in_bounds(start_row - cross_step.row_delta, start_col - cross_step.col_delta) &&
               board_.at(start_row - cross_step.row_delta, start_col - cross_step.col_delta).occupied()) {
            start_row -= cross_step.row_delta;
            start_col -= cross_step.col_delta;
        }

        std::string cross_word;
        int cross_sum = 0;
        int cross_multiplier = 1;
        for (int r = start_row, c = start_col; Board::in_bounds(r, c); r += cross_step.row_delta, c += cross_step.col_delta) {
            const bool is_new_square = (r == row && c == col);
            if (!is_new_square && !board_.at(r, c).occupied()) {
                break;
            }
            const char letter = is_new_square ? word.at(static_cast<std::size_t>(word_index)) : board_.at(r, c).letter;
            cross_word.push_back(letter);
            cross_sum += square_score(board_, r, c, letter, is_blank_position(blank_positions, word_index),
                                      is_new_square, cross_multiplier);
        }

        if (cross_word.size() > 1) {
            if (!lexicon_->contains(cross_word)) {
                result.message = "cross word is not in the lexicon: " + cross_word;
                return result;
            }
            total_score += cross_sum * cross_multiplier;
            result.words_formed.push_back(cross_word);
            formed_counting_word = true;
        }
    }

    if (!formed_counting_word) {
        result.message = "move must form a word of length at least two";
        return result;
    }

    result.bingo = newly_played_indexes.size() == RackSize;
    if (result.bingo) {
        total_score += 50;
    }

    result.legal = true;
    result.message = "ok";
    result.score_delta = total_score;
    result.resulting_player_score = players_.at(static_cast<std::size_t>(current_player_)).score + total_score;
    const int post_draw_rack_size = players_.at(static_cast<std::size_t>(current_player_)).rack.size() -
                                    static_cast<int>(newly_played_indexes.size()) +
                                    std::min(static_cast<int>(newly_played_indexes.size()), bag_.remaining());
    result.game_over = post_draw_rack_size == 0;
    return result;
}

MoveResult Game::preview_exchange(const Move& move) const {
    MoveResult result;
    const std::string tiles = normalize_tiles(move.exchange_tiles);
    if (tiles.empty()) {
        result.message = "exchange must name at least one tile";
        return result;
    }
    if (bag_.remaining() < RackSize) {
        result.message = "exchanges require at least seven tiles in the bag";
        return result;
    }
    if (!players_.at(static_cast<std::size_t>(current_player_)).rack.contains_tiles(tiles)) {
        result.message = "rack does not contain exchange tiles";
        return result;
    }
    result.legal = true;
    result.message = "ok";
    result.resulting_player_score = players_.at(static_cast<std::size_t>(current_player_)).score;
    return result;
}

MoveResult Game::preview_pass() const {
    MoveResult result;
    result.legal = true;
    result.message = "ok";
    result.resulting_player_score = players_.at(static_cast<std::size_t>(current_player_)).score;
    result.game_over = consecutive_scoreless_turns_ + 1 >= 6;
    return result;
}

void Game::apply_place(const Move& move, const MoveResult&) {
    const std::set<int> blank_positions(move.blank_positions.begin(), move.blank_positions.end());
    const std::string word = Lexicon::normalize_word(move.word);
    const Step step = step_for(move.direction);
    auto& player = players_.at(static_cast<std::size_t>(current_player_));

    int placed = 0;
    for (int i = 0; i < static_cast<int>(word.size()); ++i) {
        const int row = move.row + step.row_delta * i;
        const int col = move.col + step.col_delta * i;
        if (board_.at(row, col).occupied()) {
            continue;
        }
        const bool blank = is_blank_position(blank_positions, i);
        const char letter = word.at(static_cast<std::size_t>(i));
        player.rack.remove(blank ? '?' : letter);
        board_.place_tile(row, col, letter, blank);
        ++placed;
    }
    player.rack.add_tiles(bag_.draw(placed));
}

void Game::apply_exchange(const Move& move) {
    const std::string tiles = normalize_tiles(move.exchange_tiles);
    auto& player = players_.at(static_cast<std::size_t>(current_player_));
    player.rack.remove_tiles(tiles);
    const std::string drawn = bag_.draw(static_cast<int>(tiles.size()));
    bag_.add_tiles(tiles);
    player.rack.add_tiles(drawn);
}

void Game::advance_turn(int score_delta) {
    if (score_delta == 0) {
        ++consecutive_scoreless_turns_;
        if (consecutive_scoreless_turns_ >= 6) {
            finish_game(-1);
        }
    } else {
        consecutive_scoreless_turns_ = 0;
    }

    if (!game_over_) {
        current_player_ = (current_player_ + 1) % static_cast<int>(players_.size());
    }
}

void Game::finish_game(int player_who_went_out) {
    if (game_over_) {
        return;
    }

    int bonus = 0;
    for (int i = 0; i < static_cast<int>(players_.size()); ++i) {
        const int leftover = players_.at(static_cast<std::size_t>(i)).rack.remaining_score();
        players_.at(static_cast<std::size_t>(i)).score -= leftover;
        if (i != player_who_went_out) {
            bonus += leftover;
        }
    }
    if (player_who_went_out >= 0 && player_who_went_out < static_cast<int>(players_.size())) {
        players_.at(static_cast<std::size_t>(player_who_went_out)).score += bonus;
    }
    game_over_ = true;
}

} // namespace scrabble
