#include "scrabble/stochastic_bot.hpp"

#include "scrabble/tile.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <numeric>
#include <random>
#include <stdexcept>
#include <string>
#include <utility>

namespace scrabble {

namespace {

constexpr double PriorTemperature = 12.0;

int other_player(int player_index) {
    return player_index == 0 ? 1 : 0;
}

int premium_index(Premium premium) {
    switch (premium) {
    case Premium::Normal:
        return 0;
    case Premium::DoubleLetter:
        return 1;
    case Premium::TripleLetter:
        return 2;
    case Premium::DoubleWord:
        return 3;
    case Premium::TripleWord:
        return 4;
    }
    return 0;
}

int sum_counts(const std::array<int, 27>& counts) {
    return std::accumulate(counts.begin(), counts.end(), 0);
}

void remove_tile_count(std::array<int, 27>& counts, int index) {
    if (index < 0 || index > BlankTileIndex || counts.at(static_cast<std::size_t>(index)) <= 0) {
        throw std::invalid_argument("public observation cannot be built from an impossible tile state");
    }
    --counts.at(static_cast<std::size_t>(index));
}

std::string sample_tiles(std::array<int, 27>& counts, int requested, std::mt19937& rng) {
    std::string tiles;
    const int available = sum_counts(counts);
    const int draw_count = std::max(0, std::min(requested, available));
    tiles.reserve(static_cast<std::size_t>(draw_count));
    for (int i = 0; i < draw_count; ++i) {
        std::uniform_int_distribution<int> dist(1, sum_counts(counts));
        int target = dist(rng);
        for (int tile = 0; tile <= BlankTileIndex; ++tile) {
            target -= counts.at(static_cast<std::size_t>(tile));
            if (target <= 0) {
                --counts.at(static_cast<std::size_t>(tile));
                tiles.push_back(tile_for_index(tile));
                break;
            }
        }
    }
    return tiles;
}

std::array<int, 27> counts_for_tiles(const std::string& tiles) {
    std::array<int, 27> counts{};
    for (char tile : tiles) {
        const int index = tile_index(tile);
        if (index < 0 || index > BlankTileIndex) {
            throw std::invalid_argument("invalid tile while sampling hidden state");
        }
        ++counts.at(static_cast<std::size_t>(index));
    }
    return counts;
}

std::uint32_t mix_seed(std::uint32_t seed, std::uint32_t value) {
    seed ^= value + 0x9e3779b9u + (seed << 6u) + (seed >> 2u);
    return seed;
}

std::uint32_t observation_seed(const PublicObservation& observation, std::uint32_t base_seed) {
    std::uint32_t seed = base_seed;
    seed = mix_seed(seed, static_cast<std::uint32_t>(observation.current_player_index));
    seed = mix_seed(seed, static_cast<std::uint32_t>(observation.own_score));
    seed = mix_seed(seed, static_cast<std::uint32_t>(observation.opponent_score));
    seed = mix_seed(seed, static_cast<std::uint32_t>(observation.bag_remaining));
    seed = mix_seed(seed, static_cast<std::uint32_t>(observation.own_rack.size()));
    for (int index = 0; index <= BlankTileIndex; ++index) {
        seed = mix_seed(seed, static_cast<std::uint32_t>(observation.own_rack.count_index(index) + 17 * index));
        seed = mix_seed(seed, static_cast<std::uint32_t>(observation.unseen_tile_counts.at(static_cast<std::size_t>(index)) + 31 * index));
    }
    for (int row = 0; row < BoardSize; ++row) {
        for (int col = 0; col < BoardSize; ++col) {
            const Square& square = observation.board.at(row, col);
            if (square.occupied()) {
                seed = mix_seed(seed, static_cast<std::uint32_t>((row * BoardSize + col + 1) * 37));
                seed = mix_seed(seed, static_cast<std::uint32_t>(square.blank ? BlankTileIndex : tile_index(square.letter)));
            }
        }
    }
    return seed;
}

Game sampled_hidden_game(const Game& public_game, const PublicObservation& observation, std::mt19937& rng) {
    if (public_game.players().size() != 2) {
        throw std::invalid_argument("stochastic bot currently supports two-player games");
    }

    const int root_player = observation.current_player_index;
    const int opponent = other_player(root_player);
    std::array<int, 27> hidden_pool = observation.unseen_tile_counts;

    const std::string opponent_tiles = sample_tiles(hidden_pool, observation.opponent_rack_size, rng);
    const int remaining_hidden = sum_counts(hidden_pool);
    const std::string bag_tiles = sample_tiles(hidden_pool, std::min(observation.bag_remaining, remaining_hidden), rng);

    GameState state;
    state.board = observation.board;
    state.bag = TileBag(counts_for_tiles(bag_tiles), rng());
    state.current_player = root_player;
    state.consecutive_scoreless_turns = observation.consecutive_scoreless_turns;
    state.game_over = false;
    state.players.resize(2);
    for (int i = 0; i < 2; ++i) {
        state.players.at(static_cast<std::size_t>(i)).name = public_game.players().at(static_cast<std::size_t>(i)).name;
        state.players.at(static_cast<std::size_t>(i)).score =
            i == root_player ? observation.own_score : observation.opponent_score;
    }
    state.players.at(static_cast<std::size_t>(root_player)).rack = observation.own_rack;
    state.players.at(static_cast<std::size_t>(opponent)).rack.add_tiles(opponent_tiles);
    return Game(public_game.lexicon(), std::move(state));
}

bool ranked_tie_break(const CandidateSearchStats& lhs, const CandidateSearchStats& rhs) {
    if (lhs.visits != rhs.visits) {
        return lhs.visits < rhs.visits;
    }
    if (lhs.mean_value != rhs.mean_value) {
        return lhs.mean_value < rhs.mean_value;
    }
    return lhs.legal_move.score < rhs.legal_move.score;
}

double evaluate_for_player(const Game& game, int root_player) {
    const int opponent = other_player(root_player);
    const auto& players = game.players();
    double value = static_cast<double>(players.at(static_cast<std::size_t>(root_player)).score -
                                       players.at(static_cast<std::size_t>(opponent)).score);
    if (!game.game_over()) {
        value += 0.25 * static_cast<double>(players.at(static_cast<std::size_t>(opponent)).rack.remaining_score() -
                                            players.at(static_cast<std::size_t>(root_player)).rack.remaining_score());
    }
    return value;
}

void rollout(Game& game, const MoveGenerator& generator, std::size_t plies, std::size_t move_threads) {
    for (std::size_t ply = 0; ply < plies && !game.game_over(); ++ply) {
        const MoveSearchResult search = generator.generate_ranked(game, 1, false, move_threads);
        MoveResult result;
        if (search.legal_count == 0) {
            result = game.apply_move(Move::pass());
        } else {
            result = game.apply_move(search.moves.front().move);
        }
        if (!result.legal) {
            throw std::runtime_error("rollout produced an illegal move: " + result.message);
        }
    }
}

std::size_t select_candidate(const std::vector<CandidateSearchStats>& candidates,
                             std::size_t total_visits,
                             const StochasticSearchConfig& config) {
    double best_unvisited_prior = -1.0;
    std::size_t best_unvisited_index = candidates.size();
    for (std::size_t i = 0; i < candidates.size(); ++i) {
        if (candidates.at(i).visits == 0 && candidates.at(i).prior > best_unvisited_prior) {
            best_unvisited_prior = candidates.at(i).prior;
            best_unvisited_index = i;
        }
    }
    if (best_unvisited_index < candidates.size()) {
        return best_unvisited_index;
    }

    const double parent = std::sqrt(static_cast<double>(total_visits + 1));
    double best_score = -std::numeric_limits<double>::infinity();
    std::size_t best_index = 0;
    for (std::size_t i = 0; i < candidates.size(); ++i) {
        const auto& candidate = candidates.at(i);
        const double q = candidate.mean_value / std::max(1.0, config.score_value_scale);
        const double u = config.cpuct * candidate.prior * parent / static_cast<double>(candidate.visits + 1);
        const double score = q + u;
        if (score > best_score) {
            best_score = score;
            best_index = i;
        }
    }
    return best_index;
}

void assign_score_priors(std::vector<CandidateSearchStats>& candidates) {
    if (candidates.empty()) {
        return;
    }
    int best_score = candidates.front().legal_move.score;
    for (const auto& candidate : candidates) {
        best_score = std::max(best_score, candidate.legal_move.score);
    }

    double total = 0.0;
    for (auto& candidate : candidates) {
        candidate.prior = std::exp(static_cast<double>(candidate.legal_move.score - best_score) / PriorTemperature);
        total += candidate.prior;
    }
    if (total <= 0.0) {
        const double uniform = 1.0 / static_cast<double>(candidates.size());
        for (auto& candidate : candidates) {
            candidate.prior = uniform;
        }
        return;
    }
    for (auto& candidate : candidates) {
        candidate.prior /= total;
    }
}

void collect_exchange_tiles(const TileRack& rack, int tile_index_value, std::string& current,
                            std::vector<std::string>& exchanges, std::size_t limit) {
    if (exchanges.size() >= limit) {
        return;
    }
    if (tile_index_value > BlankTileIndex) {
        if (!current.empty()) {
            exchanges.push_back(current);
        }
        return;
    }

    const int available = rack.count_index(tile_index_value);
    const std::size_t original_size = current.size();
    collect_exchange_tiles(rack, tile_index_value + 1, current, exchanges, limit);
    for (int count = 1; count <= available && exchanges.size() < limit; ++count) {
        current.push_back(tile_for_index(tile_index_value));
        collect_exchange_tiles(rack, tile_index_value + 1, current, exchanges, limit);
    }
    current.resize(original_size);
}

std::size_t append_exchange_candidates(const Game& game, std::vector<CandidateSearchStats>& candidates,
                                       std::size_t limit) {
    if (limit == 0 || game.bag().remaining() < RackSize) {
        return 0;
    }

    std::vector<std::string> exchanges;
    std::string current;
    collect_exchange_tiles(game.current_player().rack, 0, current, exchanges, limit);
    for (const auto& tiles : exchanges) {
        CandidateSearchStats stats;
        stats.legal_move.move = Move::exchange(tiles);
        stats.legal_move.score = 0;
        candidates.push_back(std::move(stats));
    }
    return exchanges.size();
}

void append_pass_candidate(std::vector<CandidateSearchStats>& candidates) {
    CandidateSearchStats stats;
    stats.legal_move.move = Move::pass();
    stats.legal_move.score = 0;
    candidates.push_back(std::move(stats));
}

} // namespace

PublicObservation make_public_observation(const Game& game) {
    if (game.players().size() != 2) {
        throw std::invalid_argument("public observation currently supports two-player games");
    }

    const int current = game.current_player_index();
    const int opponent = other_player(current);
    PublicObservation observation;
    observation.board = game.board();
    observation.own_rack = game.players().at(static_cast<std::size_t>(current)).rack;
    observation.current_player_index = current;
    observation.own_score = game.players().at(static_cast<std::size_t>(current)).score;
    observation.opponent_score = game.players().at(static_cast<std::size_t>(opponent)).score;
    observation.bag_remaining = game.bag().remaining();
    observation.opponent_rack_size = game.players().at(static_cast<std::size_t>(opponent)).rack.size();
    observation.consecutive_scoreless_turns = game.consecutive_scoreless_turns();
    observation.unseen_tile_counts = standard_tile_distribution();

    for (int row = 0; row < BoardSize; ++row) {
        for (int col = 0; col < BoardSize; ++col) {
            const Square& square = observation.board.at(row, col);
            if (square.occupied()) {
                remove_tile_count(observation.unseen_tile_counts,
                                  square.blank ? BlankTileIndex : tile_index(square.letter));
            }
        }
    }
    for (int index = 0; index <= BlankTileIndex; ++index) {
        for (int count = 0; count < observation.own_rack.count_index(index); ++count) {
            remove_tile_count(observation.unseen_tile_counts, index);
        }
    }
    return observation;
}

std::size_t observation_feature_count() {
    constexpr std::size_t board_features = BoardSize * BoardSize * (AlphabetSize + 1 + 5);
    constexpr std::size_t rack_features = 27;
    constexpr std::size_t unseen_features = 27;
    constexpr std::size_t scalar_features = 6;
    return board_features + rack_features + unseen_features + scalar_features;
}

std::vector<float> encode_observation(const PublicObservation& observation) {
    std::vector<float> features;
    features.reserve(observation_feature_count());

    for (int row = 0; row < BoardSize; ++row) {
        for (int col = 0; col < BoardSize; ++col) {
            const Square& square = observation.board.at(row, col);
            for (int letter = 0; letter < AlphabetSize; ++letter) {
                features.push_back(square.occupied() && square.letter == tile_for_index(letter) ? 1.0f : 0.0f);
            }
            features.push_back(square.occupied() && square.blank ? 1.0f : 0.0f);
            const int premium = premium_index(square.premium);
            for (int i = 0; i < 5; ++i) {
                features.push_back(i == premium ? 1.0f : 0.0f);
            }
        }
    }

    for (int index = 0; index <= BlankTileIndex; ++index) {
        features.push_back(static_cast<float>(observation.own_rack.count_index(index)) /
                           static_cast<float>(RackSize));
    }

    const std::array<int, 27> standard_counts = standard_tile_distribution();
    for (int index = 0; index <= BlankTileIndex; ++index) {
        const int denominator = std::max(1, standard_counts.at(static_cast<std::size_t>(index)));
        features.push_back(static_cast<float>(observation.unseen_tile_counts.at(static_cast<std::size_t>(index))) /
                           static_cast<float>(denominator));
    }

    features.push_back(static_cast<float>(observation.own_score) / 500.0f);
    features.push_back(static_cast<float>(observation.opponent_score) / 500.0f);
    features.push_back(static_cast<float>(observation.own_score - observation.opponent_score) / 500.0f);
    features.push_back(static_cast<float>(observation.bag_remaining) / 100.0f);
    features.push_back(static_cast<float>(observation.opponent_rack_size) / static_cast<float>(RackSize));
    features.push_back(static_cast<float>(observation.consecutive_scoreless_turns) / 6.0f);
    return features;
}

StochasticSearchBot::StochasticSearchBot(StochasticSearchConfig config)
    : config_(config) {
    if (config_.candidate_limit == 0) {
        config_.candidate_limit = 20;
    }
    if (config_.score_value_scale <= 0.0) {
        config_.score_value_scale = 50.0;
    }
}

StochasticSearchResult StochasticSearchBot::choose_move(const Game& game) const {
    StochasticSearchResult result;
    result.observation = make_public_observation(game);

    const MoveSearchResult search = generator_.generate_ranked(game, config_.candidate_limit, true,
                                                               config_.move_threads);
    result.legal_count = search.legal_count;
    result.candidates.reserve(search.moves.size());
    for (const auto& move : search.moves) {
        CandidateSearchStats stats;
        stats.legal_move = move;
        result.candidates.push_back(std::move(stats));
    }
    result.has_place_move = search.legal_count > 0;
    const std::size_t exchange_count = append_exchange_candidates(game, result.candidates,
                                                                  config_.exchange_candidate_limit);
    append_pass_candidate(result.candidates);
    result.legal_count += exchange_count + 1;
    assign_score_priors(result.candidates);

    const int root_player = result.observation.current_player_index;
    const std::size_t simulation_budget = std::max<std::size_t>(1, config_.simulations);
    std::mt19937 rng(observation_seed(result.observation, config_.seed));
    std::size_t total_visits = 0;

    for (std::size_t simulation = 0; simulation < simulation_budget; ++simulation) {
        const std::size_t candidate_index = select_candidate(result.candidates, total_visits, config_);
        auto& candidate = result.candidates.at(candidate_index);
        Game world = sampled_hidden_game(game, result.observation, rng);
        const MoveResult applied = world.apply_move(candidate.legal_move.move);
        if (!applied.legal) {
            throw std::runtime_error("root search candidate became illegal in sampled world: " + applied.message);
        }
        rollout(world, generator_, config_.rollout_plies, config_.move_threads);
        const double value = evaluate_for_player(world, root_player);
        ++candidate.visits;
        ++total_visits;
        ++result.simulations_run;
        candidate.total_value += value;
        candidate.mean_value = candidate.total_value / static_cast<double>(candidate.visits);
    }

    const auto best = std::max_element(result.candidates.begin(), result.candidates.end(), ranked_tie_break);
    if (best != result.candidates.end()) {
        result.best_move = best->legal_move.move;
    }
    return result;
}

} // namespace scrabble
