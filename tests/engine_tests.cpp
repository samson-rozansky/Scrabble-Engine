#include "scrabble/game.hpp"
#include "scrabble/move_generator.hpp"
#include "scrabble/stochastic_bot.hpp"

#include <array>
#include <cstdlib>
#include <iostream>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

void check(bool condition, const char* expression, const char* file, int line) {
    if (!condition) {
        std::ostringstream out;
        out << file << ':' << line << " check failed: " << expression;
        throw std::runtime_error(out.str());
    }
}

template <typename L, typename R>
void check_eq(const L& lhs, const R& rhs, const char* lhs_expr, const char* rhs_expr, const char* file, int line) {
    if (!(lhs == rhs)) {
        std::ostringstream out;
        out << file << ':' << line << " check failed: " << lhs_expr << " == " << rhs_expr
            << " (" << lhs << " vs " << rhs << ')';
        throw std::runtime_error(out.str());
    }
}

#define CHECK(expr) check((expr), #expr, __FILE__, __LINE__)
#define CHECK_EQ(lhs, rhs) check_eq((lhs), (rhs), #lhs, #rhs, __FILE__, __LINE__)

scrabble::Lexicon make_lexicon() {
    scrabble::Lexicon lexicon;
    for (const std::string& word : {"AH", "AX", "AEIRSTU", "HELLO", "HI", "OX", "QI", "XE"}) {
        lexicon.insert(word);
    }
    return lexicon;
}

scrabble::Game make_game(const scrabble::Lexicon& lexicon, std::vector<std::string> racks) {
    scrabble::GameConfig config;
    config.player_names = {"P1", "P2"};
    config.initial_racks = std::move(racks);
    config.seed = 7;
    return scrabble::Game(lexicon, config);
}

bool same_legal_move(const scrabble::LegalMove& lhs, const scrabble::LegalMove& rhs) {
    return lhs.score == rhs.score &&
           lhs.move.type == rhs.move.type &&
           lhs.move.row == rhs.move.row &&
           lhs.move.col == rhs.move.col &&
           lhs.move.direction == rhs.move.direction &&
           lhs.move.word == rhs.move.word &&
           lhs.move.blank_positions == rhs.move.blank_positions &&
           lhs.leave == rhs.leave &&
           lhs.words_formed == rhs.words_formed &&
           lhs.bingo == rhs.bingo;
}

int count_sum(const std::array<int, 27>& counts) {
    int total = 0;
    for (int count : counts) {
        total += count;
    }
    return total;
}

void test_board_premiums() {
    CHECK(scrabble::standard_premium_at(7, 7) == scrabble::Premium::DoubleWord);
    CHECK(scrabble::standard_premium_at(0, 0) == scrabble::Premium::TripleWord);
    CHECK(scrabble::standard_premium_at(1, 5) == scrabble::Premium::TripleLetter);
    CHECK(scrabble::standard_premium_at(0, 3) == scrabble::Premium::DoubleLetter);
    CHECK(scrabble::standard_premium_at(7, 8) == scrabble::Premium::Normal);
}

void test_tile_bag_distribution_and_rack() {
    scrabble::TileBag bag(1);
    CHECK_EQ(bag.remaining(), 100);
    CHECK_EQ(bag.count('E'), 12);
    CHECK_EQ(bag.count('?'), 2);

    const std::string all_tiles = bag.draw(100);
    CHECK_EQ(static_cast<int>(all_tiles.size()), 100);
    CHECK_EQ(bag.remaining(), 0);

    scrabble::TileRack rack;
    rack.add_tiles("AE?");
    CHECK(rack.contains_tiles("EA?"));
    CHECK(!rack.contains_tiles("AA"));
    CHECK_EQ(rack.remaining_score(), 2);
    CHECK(rack.remove_tiles("A?"));
    CHECK_EQ(rack.to_string(), "E");

    std::array<int, 27> counts{};
    counts.at(0) = 2;
    scrabble::TileBag sampled_bag(counts, 3);
    CHECK_EQ(sampled_bag.remaining(), 2);
    CHECK_EQ(sampled_bag.count('A'), 2);
    CHECK_EQ(sampled_bag.draw(2), std::string("AA"));
}

void test_lexicon_loading() {
    const std::string path = std::string(TEST_FIXTURE_DIR) + "/tiny_lexicon.txt";
    const scrabble::Lexicon lexicon = scrabble::Lexicon::load_from_file(path);
    CHECK(lexicon.contains("hello"));
    CHECK(lexicon.contains("XE"));
    CHECK(!lexicon.contains("ZZZ"));
    CHECK(lexicon.has_prefix("HE"));
}

void test_first_move_scoring_and_refill() {
    const auto lexicon = make_lexicon();
    auto game = make_game(lexicon, {"HELLOAB", "AXCDEFG"});

    const auto result = game.apply_move(scrabble::Move::place(7, 7, scrabble::Direction::Across, "HELLO"));
    CHECK(result.legal);
    CHECK_EQ(result.score_delta, 18);
    CHECK_EQ(game.players().at(0).score, 18);
    CHECK_EQ(game.players().at(0).rack.size(), scrabble::RackSize);
    CHECK_EQ(game.bag().remaining(), 81);
    CHECK_EQ(game.board().at(7, 7).letter, 'H');
    CHECK_EQ(game.current_player_index(), 1);
}

void test_blank_scoring() {
    const auto lexicon = make_lexicon();
    auto game = make_game(lexicon, {"?HELLAB", "AXCDEFG"});

    const auto result = game.apply_move(scrabble::Move::place(7, 7, scrabble::Direction::Across, "HELLO", {4}));
    CHECK(result.legal);
    CHECK_EQ(result.score_delta, 14);
    CHECK(game.board().at(7, 11).blank);
    CHECK_EQ(game.board().at(7, 11).letter, 'O');
}

void test_invalid_move_paths() {
    const auto lexicon = make_lexicon();
    auto game = make_game(lexicon, {"HELLOAB", "AXCDEFG"});

    CHECK(!game.preview_move(scrabble::Move::place(0, 0, scrabble::Direction::Across, "HELLO")).legal);
    CHECK(!game.preview_move(scrabble::Move::place(7, 7, scrabble::Direction::Across, "ZZ")).legal);

    CHECK(game.apply_move(scrabble::Move::place(7, 7, scrabble::Direction::Across, "HELLO")).legal);
    CHECK(!game.preview_move(scrabble::Move::place(0, 0, scrabble::Direction::Across, "AX")).legal);
    CHECK(!game.preview_move(scrabble::Move::place(7, 7, scrabble::Direction::Down, "AX")).legal);
}

void test_cross_word_scoring() {
    const auto lexicon = make_lexicon();
    auto game = make_game(lexicon, {"HELLOAB", "AXCDEFG"});

    CHECK(game.apply_move(scrabble::Move::place(7, 7, scrabble::Direction::Across, "HELLO")).legal);
    const auto result = game.apply_move(scrabble::Move::place(6, 7, scrabble::Direction::Across, "AX"));
    CHECK(result.legal);
    CHECK_EQ(result.score_delta, 39);
    CHECK_EQ(result.words_formed.size(), static_cast<std::size_t>(3));
    CHECK_EQ(game.players().at(1).score, 39);
}

void test_exchange_and_scoreless_end() {
    const auto lexicon = make_lexicon();
    auto exchange_game = make_game(lexicon, {"HELLOAB", "AXCDEFG"});
    const int bag_before = exchange_game.bag().remaining();
    const auto exchange = exchange_game.apply_move(scrabble::Move::exchange("AB"));
    CHECK(exchange.legal);
    CHECK_EQ(exchange_game.players().at(0).rack.size(), scrabble::RackSize);
    CHECK_EQ(exchange_game.bag().remaining(), bag_before);
    CHECK_EQ(exchange_game.consecutive_scoreless_turns(), 1);

    auto pass_game = make_game(lexicon, {"Q", "AZ"});
    for (int i = 0; i < 6; ++i) {
        CHECK(pass_game.apply_move(scrabble::Move::pass()).legal);
    }
    CHECK(pass_game.game_over());
    CHECK_EQ(pass_game.players().at(0).score, -10);
    CHECK_EQ(pass_game.players().at(1).score, -11);
}

void test_bingo_scoring() {
    const auto lexicon = make_lexicon();
    auto game = make_game(lexicon, {"AEIRSTU", "AXCDEFG"});
    const auto result = game.apply_move(scrabble::Move::place(7, 3, scrabble::Direction::Across, "AEIRSTU"));
    CHECK(result.legal);
    CHECK(result.bingo);
    CHECK_EQ(result.score_delta, 66);
}

void test_game_snapshot_round_trip() {
    const auto lexicon = make_lexicon();
    auto game = make_game(lexicon, {"HELLOAB", "AXCDEFG"});
    auto clone = scrabble::Game(lexicon, game.snapshot());

    const auto original_result = game.apply_move(scrabble::Move::place(7, 7, scrabble::Direction::Across, "HELLO"));
    const auto clone_result = clone.apply_move(scrabble::Move::place(7, 7, scrabble::Direction::Across, "HELLO"));
    CHECK(original_result.legal);
    CHECK(clone_result.legal);
    CHECK_EQ(game.players().at(0).score, clone.players().at(0).score);
    CHECK_EQ(game.players().at(0).rack.to_string(), clone.players().at(0).rack.to_string());
    CHECK_EQ(game.bag().remaining(), clone.bag().remaining());
    CHECK_EQ(game.board().rows_string(), clone.board().rows_string());
}

void test_public_observation_and_encoding() {
    const auto lexicon = make_lexicon();
    auto game = make_game(lexicon, {"HELLOAB", "AXCDEFG"});

    const auto observation = scrabble::make_public_observation(game);
    CHECK_EQ(observation.own_rack.to_string(), std::string("ABEHLLO"));
    CHECK_EQ(observation.bag_remaining, game.bag().remaining());
    CHECK_EQ(observation.opponent_rack_size, scrabble::RackSize);
    CHECK_EQ(count_sum(observation.unseen_tile_counts),
             observation.bag_remaining + observation.opponent_rack_size);
    CHECK_EQ(observation.unseen_tile_counts.at(0), 8);

    const auto encoded = scrabble::encode_observation(observation);
    CHECK_EQ(encoded.size(), scrabble::observation_feature_count());
}

void test_stochastic_bot_returns_legal_move() {
    const auto lexicon = make_lexicon();
    auto game = make_game(lexicon, {"AEIRSTU", "AXCDEFG"});
    scrabble::StochasticSearchConfig config;
    config.seed = 11;
    config.candidate_limit = 4;
    config.exchange_candidate_limit = 0;
    config.simulations = 8;
    config.rollout_plies = 1;
    scrabble::StochasticSearchBot bot(config);

    const auto result = bot.choose_move(game);
    CHECK(result.has_place_move);
    CHECK(result.best_move.type == scrabble::MoveType::Place);
    CHECK(game.preview_move(result.best_move).legal);
    CHECK(result.simulations_run >= config.simulations);

    int visits = 0;
    for (const auto& candidate : result.candidates) {
        visits += candidate.visits;
    }
    CHECK_EQ(static_cast<std::size_t>(visits), result.simulations_run);
}

void test_stochastic_bot_includes_exchange_candidates() {
    const auto lexicon = make_lexicon();
    auto game = make_game(lexicon, {"BCDFGHJ", "AEIRSTU"});
    scrabble::StochasticSearchConfig config;
    config.seed = 12;
    config.candidate_limit = 4;
    config.exchange_candidate_limit = 8;
    config.simulations = 4;
    config.rollout_plies = 0;
    scrabble::StochasticSearchBot bot(config);

    const auto result = bot.choose_move(game);
    CHECK(!result.has_place_move);

    bool found_exchange = false;
    bool found_pass = false;
    for (const auto& candidate : result.candidates) {
        if (candidate.legal_move.move.type == scrabble::MoveType::Exchange) {
            found_exchange = true;
            CHECK(game.preview_move(candidate.legal_move.move).legal);
        }
        if (candidate.legal_move.move.type == scrabble::MoveType::Pass) {
            found_pass = true;
        }
    }
    CHECK(found_exchange);
    CHECK(found_pass);
}

void test_move_generator_helpers_and_output() {
    const auto lexicon = make_lexicon();
    auto game = make_game(lexicon, {"HELLOAB", "AXCDEFG"});
    scrabble::MoveGenerator generator;

    const auto empty_anchors = generator.anchor_squares(game.board());
    CHECK_EQ(empty_anchors.size(), static_cast<std::size_t>(1));
    CHECK_EQ(empty_anchors.front().first, scrabble::CenterSquare);
    CHECK_EQ(empty_anchors.front().second, scrabble::CenterSquare);

    CHECK(game.apply_move(scrabble::Move::place(7, 7, scrabble::Direction::Across, "HELLO")).legal);
    const auto anchors = generator.anchor_squares(game.board());
    CHECK(!anchors.empty());

    const std::uint32_t mask = generator.cross_check_mask(game.board(), lexicon, 6, 7, scrabble::Direction::Across);
    CHECK((mask & (1u << ('A' - 'A'))) != 0);
    CHECK((mask & (1u << ('B' - 'A'))) == 0);

    const auto moves = generator.generate(game, 20);
    const auto best_only = generator.generate_ranked(game, 1, false);
    CHECK_EQ(best_only.moves.size(), static_cast<std::size_t>(1));
    CHECK(best_only.legal_count >= moves.size());
    CHECK_EQ(best_only.moves.front().score, moves.front().score);
    CHECK_EQ(best_only.moves.front().move.word, moves.front().move.word);
    CHECK(best_only.moves.front().leave.empty());

    const auto serial_all = generator.generate_ranked(game, 0, true, 1);
    const auto parallel_all = generator.generate_ranked(game, 0, true, 4);
    CHECK_EQ(serial_all.legal_count, serial_all.moves.size());
    CHECK_EQ(parallel_all.legal_count, serial_all.legal_count);
    CHECK_EQ(parallel_all.moves.size(), serial_all.moves.size());
    CHECK_EQ(parallel_all.legal_count, parallel_all.moves.size());
    for (std::size_t i = 0; i < serial_all.moves.size(); ++i) {
        CHECK(same_legal_move(parallel_all.moves.at(i), serial_all.moves.at(i)));
    }

    const auto serial_top = generator.generate_ranked(game, 20, true, 1);
    const auto parallel_top = generator.generate_ranked(game, 20, true, 4);
    CHECK_EQ(parallel_top.legal_count, serial_top.legal_count);
    CHECK_EQ(parallel_top.moves.size(), serial_top.moves.size());
    for (std::size_t i = 0; i < serial_top.moves.size(); ++i) {
        CHECK(same_legal_move(parallel_top.moves.at(i), serial_top.moves.at(i)));
    }

    bool found_ax = false;
    for (const auto& move : moves) {
        if (move.move.word == "AX" && move.move.row == 6 && move.move.col == 7 &&
            move.move.direction == scrabble::Direction::Across && move.score == 39) {
            found_ax = true;
        }
    }
    CHECK(found_ax);
}

void test_move_generator_one_tile_cross_play() {
    const auto lexicon = make_lexicon();
    auto game = make_game(lexicon, {"HELLOAB", "AXCDEFG"});
    scrabble::MoveGenerator generator;

    CHECK(game.apply_move(scrabble::Move::place(7, 7, scrabble::Direction::Across, "HELLO")).legal);

    const auto moves = generator.generate(game, 0);
    bool found_single_a = false;
    for (const auto& move : moves) {
        if (move.move.word == "A" && move.move.row == 6 && move.move.col == 7 &&
            move.move.direction == scrabble::Direction::Across && move.score == 5) {
            found_single_a = true;
        }
    }
    CHECK(found_single_a);
}

void test_move_generator_rejects_truncated_single_tile_main_word() {
    const auto lexicon = make_lexicon();
    auto game = make_game(lexicon, {"HIAAAAA", "QBCDEFG"});
    scrabble::MoveGenerator generator;

    CHECK(game.apply_move(scrabble::Move::place(7, 7, scrabble::Direction::Across, "HI")).legal);
    CHECK(game.apply_move(scrabble::Move::place(6, 8, scrabble::Direction::Down, "QI")).legal);

    const auto moves = generator.generate(game, 0);
    for (const auto& move : moves) {
        CHECK(game.preview_move(move.move).legal);
        CHECK(!(move.move.word == "A" && move.move.row == 6 && move.move.col == 7 &&
                move.move.direction == scrabble::Direction::Across));
    }
}

void test_move_generator_blank_variants() {
    scrabble::Lexicon lexicon;
    lexicon.insert("AAAAA");
    auto game = make_game(lexicon, {"AAAA?BC", "DEFGHIJ"});
    scrabble::MoveGenerator generator;

    const auto moves = generator.generate(game, 0);
    bool found_blank_on_double_letter = false;
    bool found_blank_away_from_double_letter = false;
    for (const auto& move : moves) {
        if (move.move.word == "AAAAA" && move.move.row == 7 && move.move.col == 3 &&
            move.move.direction == scrabble::Direction::Across) {
            if (move.move.blank_positions == std::vector<int>{0} && move.score == 8) {
                found_blank_on_double_letter = true;
            }
            if (move.move.blank_positions == std::vector<int>{4} && move.score == 10) {
                found_blank_away_from_double_letter = true;
            }
        }
    }
    CHECK(found_blank_on_double_letter);
    CHECK(found_blank_away_from_double_letter);
}

} // namespace

int main() {
    const std::vector<std::pair<std::string, void (*)()>> tests = {
        {"board premiums", test_board_premiums},
        {"tile bag and rack", test_tile_bag_distribution_and_rack},
        {"lexicon loading", test_lexicon_loading},
        {"first move scoring and refill", test_first_move_scoring_and_refill},
        {"blank scoring", test_blank_scoring},
        {"invalid move paths", test_invalid_move_paths},
        {"cross word scoring", test_cross_word_scoring},
        {"exchange and scoreless end", test_exchange_and_scoreless_end},
        {"bingo scoring", test_bingo_scoring},
        {"game snapshot round trip", test_game_snapshot_round_trip},
        {"public observation and encoding", test_public_observation_and_encoding},
        {"stochastic bot returns legal move", test_stochastic_bot_returns_legal_move},
        {"stochastic bot includes exchange candidates", test_stochastic_bot_includes_exchange_candidates},
        {"move generator", test_move_generator_helpers_and_output},
        {"move generator one tile cross play", test_move_generator_one_tile_cross_play},
        {"move generator rejects truncated single tile main word",
         test_move_generator_rejects_truncated_single_tile_main_word},
        {"move generator blank variants", test_move_generator_blank_variants},
    };

    for (const auto& test : tests) {
        try {
            test.second();
        } catch (const std::exception& ex) {
            std::cerr << "Test failed [" << test.first << "]: " << ex.what() << '\n';
            return EXIT_FAILURE;
        }
    }

    std::cout << tests.size() << " tests passed\n";
    return EXIT_SUCCESS;
}
