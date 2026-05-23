#include "scrabble/move_generator.hpp"

#include "scrabble/tile.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <cstdint>
#include <string>
#include <string_view>
#include <thread>
#include <unordered_set>
#include <utility>
#include <vector>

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

int direction_index(Direction direction) {
    return direction == Direction::Across ? 0 : 1;
}

int square_index(int row, int col) {
    return row * BoardSize + col;
}

using BoardSquares = std::array<Square, BoardSize * BoardSize>;

const Square& cached_square(const BoardSquares& squares, int row, int col) {
    return squares[static_cast<std::size_t>(square_index(row, col))];
}

bool has_occupied_neighbor(const Board& board, int row, int col) {
    static constexpr std::array<Step, 4> neighbors = {{{-1, 0}, {1, 0}, {0, -1}, {0, 1}}};
    for (const auto& step : neighbors) {
        const int nr = row + step.row_delta;
        const int nc = col + step.col_delta;
        if (Board::in_bounds(nr, nc) && board.at(nr, nc).occupied()) {
            return true;
        }
    }
    return false;
}

struct MoveKey {
    std::uint64_t low = 0;
    std::uint64_t high = 0;

    friend bool operator==(const MoveKey&, const MoveKey&) = default;
};

struct MoveKeyHash {
    std::size_t operator()(const MoveKey& key) const noexcept {
        std::uint64_t x = key.low ^ (key.high + 0x9e3779b97f4a7c15ull + (key.low << 6u) + (key.low >> 2u));
        x ^= x >> 33u;
        x *= 0xff51afd7ed558ccdull;
        x ^= x >> 33u;
        x *= 0xc4ceb9fe1a85ec53ull;
        x ^= x >> 33u;
        return static_cast<std::size_t>(x);
    }
};

MoveKey move_key(const Move& move) {
    std::uint32_t blank_mask = 0;
    for (int blank : move.blank_positions) {
        if (blank >= 0 && blank < BoardSize) {
            blank_mask |= 1u << static_cast<unsigned>(blank);
        }
    }

    MoveKey key;
    const auto word_size = static_cast<std::uint64_t>(std::min<std::size_t>(move.word.size(), BoardSize));
    key.low = static_cast<std::uint64_t>(move.row) |
              (static_cast<std::uint64_t>(move.col) << 4u) |
              ((move.direction == Direction::Across ? 0ull : 1ull) << 8u) |
              (word_size << 9u) |
              (static_cast<std::uint64_t>(blank_mask) << 13u);

    int bit_offset = 13 + BoardSize;
    for (std::size_t i = 0; i < move.word.size() && i < static_cast<std::size_t>(BoardSize); ++i) {
        const auto letter_bits = static_cast<std::uint64_t>(move.word[i] - 'A');
        if (bit_offset <= 59) {
            key.low |= letter_bits << bit_offset;
        } else if (bit_offset < 64) {
            const int low_bits = 64 - bit_offset;
            key.low |= letter_bits << bit_offset;
            key.high |= letter_bits >> low_bits;
        } else {
            key.high |= letter_bits << (bit_offset - 64);
        }
        bit_offset += 5;
    }
    return key;
}

Move generated_place(int row, int col, Direction direction, const std::string& word,
                     const std::vector<int>& blank_positions = {}) {
    Move move;
    move.type = MoveType::Place;
    move.row = row;
    move.col = col;
    move.direction = direction;
    move.word = word;
    move.blank_positions = blank_positions;
    return move;
}

bool better_move(const LegalMove& lhs, const LegalMove& rhs) {
    if (lhs.score != rhs.score) {
        return lhs.score > rhs.score;
    }
    if (lhs.move.word != rhs.move.word) {
        return lhs.move.word < rhs.move.word;
    }
    if (lhs.move.row != rhs.move.row) {
        return lhs.move.row < rhs.move.row;
    }
    if (lhs.move.col != rhs.move.col) {
        return lhs.move.col < rhs.move.col;
    }
    if (lhs.move.direction != rhs.move.direction) {
        return static_cast<int>(lhs.move.direction) < static_cast<int>(rhs.move.direction);
    }
    return std::ranges::lexicographical_compare(lhs.move.blank_positions, rhs.move.blank_positions);
}

struct SearchJob {
    int anchor_row = 0;
    int anchor_col = 0;
    Direction direction = Direction::Across;
};

struct GeneratedMove {
    LegalMove legal;
};

struct SearchPartition {
    std::vector<GeneratedMove> retained_moves;
    std::unordered_set<MoveKey, MoveKeyHash> seen;
    std::size_t legal_count = 0;
};

struct RackState {
    std::array<std::uint8_t, 27> counts{};
    std::uint8_t size = 0;

    [[nodiscard]] bool empty() const {
        return size == 0;
    }

    [[nodiscard]] int count_index(int index) const {
        if (index < 0 || index > BlankTileIndex) {
            return 0;
        }
        return counts[static_cast<std::size_t>(index)];
    }

    void remove_index(int index) {
        --counts[static_cast<std::size_t>(index)];
        --size;
    }
};

RackState rack_state_for(const TileRack& rack) {
    RackState state;
    state.size = static_cast<std::uint8_t>(rack.size());
    for (int index = 0; index <= BlankTileIndex; ++index) {
        state.counts[static_cast<std::size_t>(index)] = static_cast<std::uint8_t>(rack.count_index(index));
    }
    return state;
}

struct CrossInfo {
    std::uint32_t mask = 0;
    int existing_score = 0;
    bool has_cross = false;
    std::string prefix;
    std::string suffix;
};

using CrossInfoTable = std::array<std::array<CrossInfo, BoardSize * BoardSize>, 2>;

int follow_letters(const Lexicon& lexicon, int node, std::string_view letters) {
    for (char letter : letters) {
        node = lexicon.next_node_index(node, letter - 'A');
        if (node == -1) {
            return -1;
        }
    }
    return node;
}

template <typename SquareAt>
CrossInfo build_cross_info(const Lexicon& lexicon, int row, int col, Direction main_direction,
                           const SquareAt& square_at) {
    CrossInfo info;
    if (!Board::in_bounds(row, col) || square_at(row, col).occupied()) {
        return info;
    }

    const Step cross = step_for(perpendicular(main_direction));
    int r = row - cross.row_delta;
    int c = col - cross.col_delta;
    while (Board::in_bounds(r, c) && square_at(r, c).occupied()) {
        const auto& square = square_at(r, c);
        info.prefix.push_back(square.letter);
        info.existing_score += square.blank ? 0 : letter_score(square.letter);
        r -= cross.row_delta;
        c -= cross.col_delta;
    }
    std::ranges::reverse(info.prefix);

    r = row + cross.row_delta;
    c = col + cross.col_delta;
    while (Board::in_bounds(r, c) && square_at(r, c).occupied()) {
        const auto& square = square_at(r, c);
        info.suffix.push_back(square.letter);
        info.existing_score += square.blank ? 0 : letter_score(square.letter);
        r += cross.row_delta;
        c += cross.col_delta;
    }

    info.has_cross = !info.prefix.empty() || !info.suffix.empty();
    if (!info.has_cross) {
        info.mask = (1u << AlphabetSize) - 1u;
        return info;
    }

    const int prefix_node = follow_letters(lexicon, lexicon.root_node(), info.prefix);
    if (prefix_node == -1) {
        return info;
    }

    std::uint32_t letters = lexicon.child_mask(prefix_node);
    while (letters != 0) {
        const int letter_index = std::countr_zero(letters);
        letters &= letters - 1u;
        const int next = lexicon.next_node_index(prefix_node, letter_index);
        const int suffix_node = follow_letters(lexicon, next, info.suffix);
        if (suffix_node != -1 && lexicon.is_terminal_node(suffix_node)) {
            info.mask |= 1u << static_cast<unsigned>(letter_index);
        }
    }
    return info;
}

std::uint32_t blank_mask_for(const Move& move) {
    std::uint32_t mask = 0;
    for (int blank : move.blank_positions) {
        if (blank >= 0 && blank < BoardSize) {
            mask |= 1u << static_cast<unsigned>(blank);
        }
    }
    return mask;
}

bool is_blank_position(std::uint32_t blank_mask, int index) {
    return (blank_mask & (1u << static_cast<unsigned>(index))) != 0;
}

int score_existing_square(const Square& square) {
    return square.blank ? 0 : letter_score(square.letter);
}

int score_new_square(const Square& square, char letter, bool blank, int& word_multiplier_accumulator) {
    word_multiplier_accumulator *= word_multiplier(square.premium);
    return (blank ? 0 : letter_score(letter)) * letter_multiplier(square.premium);
}

struct ScoreSummary {
    bool legal = false;
    int score = 0;
    bool bingo = false;
};

ScoreSummary score_generated_move(const Move& move, const BoardSquares& board_squares,
                                  const CrossInfoTable& cross_infos) {
    ScoreSummary summary;
    const Step step = step_for(move.direction);
    const std::uint32_t blank_mask = blank_mask_for(move);
    const int direction_slot = direction_index(move.direction);
    const int word_length = static_cast<int>(move.word.size());
    if (word_length == 0) {
        return summary;
    }

    const int end_row = move.row + step.row_delta * (word_length - 1);
    const int end_col = move.col + step.col_delta * (word_length - 1);
    if (!Board::in_bounds(move.row, move.col) || !Board::in_bounds(end_row, end_col)) {
        return summary;
    }

    const int before_row = move.row - step.row_delta;
    const int before_col = move.col - step.col_delta;
    const int after_row = end_row + step.row_delta;
    const int after_col = end_col + step.col_delta;
    if ((Board::in_bounds(before_row, before_col) && cached_square(board_squares, before_row, before_col).occupied()) ||
        (Board::in_bounds(after_row, after_col) && cached_square(board_squares, after_row, after_col).occupied())) {
        return summary;
    }

    int main_sum = 0;
    int main_multiplier = 1;
    int placed_tiles = 0;
    bool formed_counting_word = false;
    std::array<int, BoardSize> newly_played_indexes{};

    for (int i = 0; i < word_length; ++i) {
        const int row = move.row + step.row_delta * i;
        const int col = move.col + step.col_delta * i;
        const auto& square = cached_square(board_squares, row, col);
        if (square.occupied()) {
            if (square.letter != move.word[static_cast<std::size_t>(i)] || is_blank_position(blank_mask, i)) {
                return ScoreSummary{};
            }
            main_sum += score_existing_square(square);
            continue;
        }

        newly_played_indexes[static_cast<std::size_t>(placed_tiles)] = i;
        ++placed_tiles;
        main_sum += score_new_square(square, move.word[static_cast<std::size_t>(i)],
                                     is_blank_position(blank_mask, i), main_multiplier);
    }

    if (placed_tiles == 0) {
        return summary;
    }

    if (move.word.size() > 1) {
        summary.score += main_sum * main_multiplier;
        formed_counting_word = true;
    }

    for (int new_index = 0; new_index < placed_tiles; ++new_index) {
        const int word_index = newly_played_indexes[static_cast<std::size_t>(new_index)];
        const int row = move.row + step.row_delta * word_index;
        const int col = move.col + step.col_delta * word_index;
        const auto& square = cached_square(board_squares, row, col);
        const auto& cross_info = cross_infos[static_cast<std::size_t>(direction_slot)]
                                            [static_cast<std::size_t>(square_index(row, col))];
        if (!cross_info.has_cross) {
            continue;
        }

        const int letter_index = move.word[static_cast<std::size_t>(word_index)] - 'A';
        if ((cross_info.mask & (1u << static_cast<unsigned>(letter_index))) == 0) {
            return ScoreSummary{};
        }

        int cross_multiplier = 1;
        const int cross_sum = cross_info.existing_score +
                              score_new_square(square, move.word[static_cast<std::size_t>(word_index)],
                                               is_blank_position(blank_mask, word_index), cross_multiplier);
        summary.score += cross_sum * cross_multiplier;
        formed_counting_word = true;
    }

    if (!formed_counting_word) {
        return summary;
    }

    summary.legal = true;
    summary.bingo = placed_tiles == RackSize;
    if (summary.bingo) {
        summary.score += 50;
    }
    return summary;
}

std::vector<std::string> words_formed_by(const Move& move, const BoardSquares& board_squares,
                                         const CrossInfoTable& cross_infos) {
    std::vector<std::string> words;
    if (move.word.size() > 1) {
        words.push_back(move.word);
    }

    const Step step = step_for(move.direction);
    const int direction_slot = direction_index(move.direction);
    for (int i = 0; i < static_cast<int>(move.word.size()); ++i) {
        const int row = move.row + step.row_delta * i;
        const int col = move.col + step.col_delta * i;
        if (cached_square(board_squares, row, col).occupied()) {
            continue;
        }

        const auto& cross_info = cross_infos[static_cast<std::size_t>(direction_slot)]
                                            [static_cast<std::size_t>(square_index(row, col))];
        if (!cross_info.has_cross) {
            continue;
        }

        std::string cross_word;
        cross_word.reserve(cross_info.prefix.size() + 1 + cross_info.suffix.size());
        cross_word.append(cross_info.prefix);
        cross_word.push_back(move.word[static_cast<std::size_t>(i)]);
        cross_word.append(cross_info.suffix);
        words.push_back(std::move(cross_word));
    }
    return words;
}

bool uses_canonical_anchor(const Move& move, const BoardSquares& board_squares,
                           const std::array<bool, BoardSize * BoardSize>& anchor_mask,
                           int job_anchor_index) {
    const Step step = step_for(move.direction);
    int canonical = BoardSize * BoardSize;
    for (int i = 0; i < static_cast<int>(move.word.size()); ++i) {
        const int row = move.row + step.row_delta * i;
        const int col = move.col + step.col_delta * i;
        const int index = square_index(row, col);
        if (!cached_square(board_squares, row, col).occupied() &&
            anchor_mask[static_cast<std::size_t>(index)] && index < canonical) {
            canonical = index;
        }
    }
    return canonical == job_anchor_index;
}

constexpr std::size_t MaxThreadCount = 4;

} // namespace

std::vector<LegalMove> MoveGenerator::generate(const Game& game, std::size_t limit,
                                               std::size_t thread_count) const {
    return generate_ranked(game, limit, true, thread_count).moves;
}

MoveSearchResult MoveGenerator::generate_ranked(const Game& game, std::size_t limit,
                                                bool compute_leaves, std::size_t thread_count) const {
    MoveSearchResult search;
    auto& moves = search.moves;
    if (game.game_over()) {
        return search;
    }

    const auto& board = game.board();
    const auto& lexicon = game.lexicon();
    const TileRack rack = game.current_player().rack;
    const RackState rack_state = rack_state_for(rack);
    const int blank_count = rack.count_index(BlankTileIndex);
    const std::size_t seen_reserve = blank_count == 0 ? 4096u : (blank_count == 1 ? 32768u : 131072u);

    BoardSquares board_squares{};
    for (int row = 0; row < BoardSize; ++row) {
        for (int col = 0; col < BoardSize; ++col) {
            board_squares[static_cast<std::size_t>(square_index(row, col))] = board.at(row, col);
        }
    }

    const auto square_at = [&](int row, int col) -> const Square& {
        return cached_square(board_squares, row, col);
    };
    CrossInfoTable cross_infos{};
    for (Direction direction : {Direction::Across, Direction::Down}) {
        for (int row = 0; row < BoardSize; ++row) {
            for (int col = 0; col < BoardSize; ++col) {
                cross_infos[static_cast<std::size_t>(direction_index(direction))]
                           [static_cast<std::size_t>(square_index(row, col))] =
                    build_cross_info(lexicon, row, col, direction, square_at);
            }
        }
    }

    const auto anchors = anchor_squares(board);
    std::array<bool, BoardSize * BoardSize> anchor_mask{};
    std::vector<SearchJob> jobs;
    jobs.reserve(anchors.size() * 2);
    for (const auto& [anchor_row, anchor_col] : anchors) {
        anchor_mask[static_cast<std::size_t>(square_index(anchor_row, anchor_col))] = true;
        for (Direction direction : {Direction::Across, Direction::Down}) {
            jobs.push_back(SearchJob{anchor_row, anchor_col, direction});
        }
    }

    if (jobs.empty()) {
        return search;
    }

    std::size_t requested_workers = thread_count;
    if (requested_workers == 0) {
        requested_workers = std::max<std::size_t>(1, std::thread::hardware_concurrency());
    }
    const std::size_t worker_count = std::min<std::size_t>({MaxThreadCount, requested_workers, jobs.size()});
    const std::size_t local_seen_reserve = std::max<std::size_t>(1024, seen_reserve / worker_count);

    std::vector<SearchPartition> partitions(worker_count);
    for (auto& partition : partitions) {
        partition.retained_moves.reserve(limit == 0 ? 2048u : limit);
        partition.seen.reserve(local_seen_reserve);
    }

    auto add_candidate = [&](SearchPartition& partition, int job_anchor_index, Move move) {
        if (!uses_canonical_anchor(move, board_squares, anchor_mask, job_anchor_index)) {
            return;
        }
        const MoveKey key = move_key(move);
        if (!partition.seen.insert(key).second) {
            return;
        }

        const ScoreSummary score = score_generated_move(move, board_squares, cross_infos);
        if (!score.legal) {
            return;
        }
        ++partition.legal_count;

        LegalMove legal;
        legal.move = std::move(move);
        legal.score = score.score;
        legal.bingo = score.bingo;
        if (limit == 0 || partition.retained_moves.size() < limit) {
            partition.retained_moves.push_back(GeneratedMove{std::move(legal)});
            return;
        }

        auto worst = std::ranges::max_element(partition.retained_moves,
                                              [](const GeneratedMove& lhs, const GeneratedMove& rhs) {
                                                  return better_move(lhs.legal, rhs.legal);
                                              });
        if (worst != partition.retained_moves.end() && better_move(legal, worst->legal)) {
            *worst = GeneratedMove{std::move(legal)};
        }
    };

    auto search_job = [&](SearchPartition& partition, const SearchJob& job) {
        const int anchor_row = job.anchor_row;
        const int anchor_col = job.anchor_col;
        const Direction direction = job.direction;
        const int job_anchor_index = square_index(anchor_row, anchor_col);
        const auto& anchor_cross = cross_infos[static_cast<std::size_t>(direction_index(direction))]
                                              [static_cast<std::size_t>(job_anchor_index)];
        if (anchor_cross.has_cross) {
            std::uint32_t letters = anchor_cross.mask;
            while (letters != 0) {
                const int letter_index = std::countr_zero(letters);
                letters &= letters - 1u;
                const std::string word(1, static_cast<char>('A' + letter_index));
                if (rack_state.count_index(letter_index) > 0) {
                    add_candidate(partition, job_anchor_index,
                                  generated_place(anchor_row, anchor_col, direction, word));
                }
                if (rack_state.count_index(BlankTileIndex) > 0) {
                    add_candidate(partition, job_anchor_index,
                                  generated_place(anchor_row, anchor_col, direction, word, {0}));
                }
            }
        }

        const Step step = step_for(direction);
        for (int offset = 0; offset < BoardSize; ++offset) {
            const int start_row = anchor_row - step.row_delta * offset;
            const int start_col = anchor_col - step.col_delta * offset;
            if (!Board::in_bounds(start_row, start_col)) {
                break;
            }

            const int before_row = start_row - step.row_delta;
            const int before_col = start_col - step.col_delta;
            if (Board::in_bounds(before_row, before_col) && square_at(before_row, before_col).occupied()) {
                continue;
            }

            int empty_squares_to_anchor = 0;
            for (int r = start_row, c = start_col; r != anchor_row || c != anchor_col;
                 r += step.row_delta, c += step.col_delta) {
                if (!square_at(r, c).occupied()) {
                    ++empty_squares_to_anchor;
                }
            }
            if (!square_at(anchor_row, anchor_col).occupied()) {
                ++empty_squares_to_anchor;
            }
            if (empty_squares_to_anchor > rack.size()) {
                break;
            }

            std::string word;
            std::vector<int> blank_positions;

            auto extend = [&](auto&& self, int row, int col, int node, RackState remaining_rack,
                              int placed_tiles, bool passed_anchor) -> void {
                const bool in_bounds = Board::in_bounds(row, col);
                const bool can_end_here = !in_bounds || !square_at(row, col).occupied();
                if (!word.empty() && passed_anchor && placed_tiles > 0 && lexicon.is_terminal_node(node) &&
                    can_end_here) {
                    add_candidate(partition, job_anchor_index,
                                  generated_place(start_row, start_col, direction, word, blank_positions));
                }

                if (!in_bounds || static_cast<int>(word.size()) >= BoardSize) {
                    return;
                }

                const bool current_is_anchor = row == anchor_row && col == anchor_col;
                const auto& square = square_at(row, col);
                const int next_row = row + step.row_delta;
                const int next_col = col + step.col_delta;
                if (square.occupied()) {
                    const int next = lexicon.next_node_index(node, square.letter - 'A');
                    if (next == -1) {
                        return;
                    }
                    word.push_back(square.letter);
                    self(self, next_row, next_col, next, remaining_rack, placed_tiles,
                         passed_anchor || current_is_anchor);
                    word.pop_back();
                    return;
                }

                if (remaining_rack.empty()) {
                    return;
                }

                const auto mask = lexicon.child_mask(node) &
                                  cross_infos[static_cast<std::size_t>(direction_index(direction))]
                                             [static_cast<std::size_t>(square_index(row, col))]
                                                 .mask;
                if (mask == 0) {
                    return;
                }

                std::uint32_t letters = mask;
                while (letters != 0) {
                    const int letter_index = std::countr_zero(letters);
                    letters &= letters - 1u;
                    const char letter = static_cast<char>('A' + letter_index);
                    const int next = lexicon.next_node_index(node, letter_index);

                    if (remaining_rack.count_index(letter_index) > 0) {
                        RackState next_rack = remaining_rack;
                        next_rack.remove_index(letter_index);
                        word.push_back(letter);
                        self(self, next_row, next_col, next, next_rack, placed_tiles + 1,
                             passed_anchor || current_is_anchor);
                        word.pop_back();
                    }

                    if (remaining_rack.count_index(BlankTileIndex) > 0) {
                        RackState next_rack = remaining_rack;
                        next_rack.remove_index(BlankTileIndex);
                        const int blank_position = static_cast<int>(word.size());
                        word.push_back(letter);
                        blank_positions.push_back(blank_position);
                        self(self, next_row, next_col, next, next_rack, placed_tiles + 1,
                             passed_anchor || current_is_anchor);
                        blank_positions.pop_back();
                        word.pop_back();
                    }
                }
            };

            extend(extend, start_row, start_col, lexicon.root_node(), rack_state, 0, false);
        }
    };

    if (worker_count == 1) {
        for (const auto& job : jobs) {
            search_job(partitions.front(), job);
        }
    } else {
        std::atomic<std::size_t> next_job = 0;
        auto search_worker = [&](std::size_t worker_index) {
            auto& partition = partitions[worker_index];
            while (true) {
                const std::size_t job_index = next_job.fetch_add(1, std::memory_order_relaxed);
                if (job_index >= jobs.size()) {
                    break;
                }
                search_job(partition, jobs[job_index]);
            }
        };

        std::vector<std::thread> threads;
        threads.reserve(worker_count - 1);
        for (std::size_t worker_index = 1; worker_index < worker_count; ++worker_index) {
            threads.emplace_back(search_worker, worker_index);
        }
        search_worker(0);
        for (auto& thread : threads) {
            thread.join();
        }
    }

    std::size_t retained_count = 0;
    for (const auto& partition : partitions) {
        search.legal_count += partition.legal_count;
        retained_count += partition.retained_moves.size();
    }

    moves.reserve(limit == 0 ? retained_count : std::min<std::size_t>(limit, retained_count));
    for (auto& partition : partitions) {
        for (auto& generated : partition.retained_moves) {
            if (limit == 0 || moves.size() < limit) {
                moves.push_back(std::move(generated.legal));
                continue;
            }

            auto worst = std::ranges::max_element(moves, better_move);
            if (worst != moves.end() && better_move(generated.legal, *worst)) {
                *worst = std::move(generated.legal);
            }
        }
    }

    std::ranges::sort(moves, better_move);
    if (limit > 0 && moves.size() > limit) {
        moves.resize(limit);
    }
    for (auto& move : moves) {
        move.words_formed = words_formed_by(move.move, board_squares, cross_infos);
        if (compute_leaves) {
            move.leave = leave_after(rack, move.move, board);
        }
    }
    return search;
}

std::vector<std::pair<int, int>> MoveGenerator::anchor_squares(const Board& board) const {
    if (board.empty()) {
        return {{CenterSquare, CenterSquare}};
    }

    std::vector<std::pair<int, int>> anchors;
    for (int row = 0; row < BoardSize; ++row) {
        for (int col = 0; col < BoardSize; ++col) {
            if (!board.at(row, col).occupied() && has_occupied_neighbor(board, row, col)) {
                anchors.emplace_back(row, col);
            }
        }
    }
    return anchors;
}

std::uint32_t MoveGenerator::cross_check_mask(const Board& board, const Lexicon& lexicon,
                                              int row, int col, Direction main_direction) const {
    const auto square_at = [&](int square_row, int square_col) -> const Square& {
        return board.at(square_row, square_col);
    };
    return build_cross_info(lexicon, row, col, main_direction, square_at).mask;
}

std::string MoveGenerator::leave_after(const TileRack& rack, const Move& move,
                                       const Board& board) const {
    TileRack leave = rack;
    const Step step = step_for(move.direction);
    const std::uint32_t blank_mask = blank_mask_for(move);
    for (int i = 0; i < static_cast<int>(move.word.size()); ++i) {
        const int row = move.row + step.row_delta * i;
        const int col = move.col + step.col_delta * i;
        if (board.at(row, col).occupied()) {
            continue;
        }
        if (is_blank_position(blank_mask, i)) {
            leave.remove_index(BlankTileIndex);
        } else {
            leave.remove_index(move.word.at(static_cast<std::size_t>(i)) - 'A');
        }
    }
    return leave.to_string();
}

} // namespace scrabble
