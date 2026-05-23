#pragma once

#include "scrabble/game.hpp"
#include "scrabble/move_generator.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace scrabble {

struct PublicObservation {
    Board board = Board::standard();
    TileRack own_rack;
    int current_player_index = 0;
    int own_score = 0;
    int opponent_score = 0;
    int bag_remaining = 0;
    int opponent_rack_size = 0;
    int consecutive_scoreless_turns = 0;
    std::array<int, 27> unseen_tile_counts{};
};

[[nodiscard]] PublicObservation make_public_observation(const Game& game);
[[nodiscard]] std::size_t observation_feature_count();
[[nodiscard]] std::vector<float> encode_observation(const PublicObservation& observation);

struct StochasticSearchConfig {
    std::uint32_t seed = 1;
    std::size_t candidate_limit = 20;
    std::size_t exchange_candidate_limit = 128;
    std::size_t simulations = 200;
    std::size_t rollout_plies = 4;
    std::size_t move_threads = 0;
    double cpuct = 1.25;
    double score_value_scale = 50.0;
};

struct CandidateSearchStats {
    LegalMove legal_move;
    int visits = 0;
    double total_value = 0.0;
    double mean_value = 0.0;
    double prior = 0.0;
};

struct StochasticSearchResult {
    PublicObservation observation;
    std::vector<CandidateSearchStats> candidates;
    Move best_move = Move::pass();
    std::size_t legal_count = 0;
    std::size_t simulations_run = 0;
    bool has_place_move = false;
};

class StochasticSearchBot {
public:
    explicit StochasticSearchBot(StochasticSearchConfig config = {});

    [[nodiscard]] const StochasticSearchConfig& config() const { return config_; }
    [[nodiscard]] StochasticSearchResult choose_move(const Game& game) const;

private:
    StochasticSearchConfig config_;
    MoveGenerator generator_;
};

} // namespace scrabble
