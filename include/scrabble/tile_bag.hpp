#pragma once

#include "scrabble/tile.hpp"

#include <array>
#include <cstdint>
#include <random>
#include <string>
#include <string_view>

namespace scrabble {

class TileRack {
public:
    [[nodiscard]] int count(char tile) const;
    [[nodiscard]] int count_index(int index) const;
    [[nodiscard]] int size() const { return size_; }
    [[nodiscard]] bool empty() const { return size_ == 0; }
    [[nodiscard]] bool contains_tiles(std::string_view tiles) const;
    [[nodiscard]] std::string to_string() const;
    [[nodiscard]] int remaining_score() const;

    bool remove(char tile);
    bool remove_index(int index);
    bool remove_tiles(std::string_view tiles);
    void add(char tile);
    void add_tiles(std::string_view tiles);

private:
    std::array<int, 27> counts_{};
    int size_ = 0;
};

class TileBag {
public:
    explicit TileBag(std::uint32_t seed = 1);
    TileBag(std::array<int, 27> counts, std::uint32_t seed = 1);

    [[nodiscard]] int remaining() const { return remaining_; }
    [[nodiscard]] int count(char tile) const;
    [[nodiscard]] bool empty() const { return remaining_ == 0; }

    std::string draw(int count);
    bool remove(char tile);
    bool remove_tiles(std::string_view tiles);
    void add_tiles(std::string_view tiles);

private:
    std::array<int, 27> counts_{};
    int remaining_ = 0;
    std::mt19937 rng_;
};

} // namespace scrabble
