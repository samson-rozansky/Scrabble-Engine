#include "scrabble/tile_bag.hpp"

#include <algorithm>
#include <numeric>
#include <stdexcept>

namespace scrabble {

int TileRack::count(char tile) const {
    const int index = tile_index(tile);
    if (index < 0) {
        return 0;
    }
    return count_index(index);
}

int TileRack::count_index(int index) const {
    if (index < 0 || index > BlankTileIndex) {
        return 0;
    }
    return counts_[static_cast<std::size_t>(index)];
}

bool TileRack::contains_tiles(std::string_view tiles) const {
    std::array<int, 27> needed{};
    for (char tile : tiles) {
        const int index = tile_index(tile);
        if (index < 0) {
            return false;
        }
        ++needed.at(static_cast<std::size_t>(index));
    }
    for (std::size_t i = 0; i < needed.size(); ++i) {
        if (needed.at(i) > counts_.at(i)) {
            return false;
        }
    }
    return true;
}

std::string TileRack::to_string() const {
    std::string tiles;
    tiles.reserve(static_cast<std::size_t>(size_));
    for (int i = 0; i <= BlankTileIndex; ++i) {
        tiles.append(static_cast<std::size_t>(counts_.at(static_cast<std::size_t>(i))), tile_for_index(i));
    }
    return tiles;
}

int TileRack::remaining_score() const {
    int total = 0;
    for (int i = 0; i < AlphabetSize; ++i) {
        total += counts_.at(static_cast<std::size_t>(i)) * letter_score(tile_for_index(i));
    }
    return total;
}

bool TileRack::remove(char tile) {
    const int index = tile_index(tile);
    return remove_index(index);
}

bool TileRack::remove_index(int index) {
    if (index < 0 || index > BlankTileIndex || counts_[static_cast<std::size_t>(index)] == 0) {
        return false;
    }
    --counts_[static_cast<std::size_t>(index)];
    --size_;
    return true;
}

bool TileRack::remove_tiles(std::string_view tiles) {
    if (!contains_tiles(tiles)) {
        return false;
    }
    for (char tile : tiles) {
        remove(tile);
    }
    return true;
}

void TileRack::add(char tile) {
    const int index = tile_index(tile);
    if (index < 0 || index > BlankTileIndex) {
        throw std::invalid_argument("invalid tile");
    }
    ++counts_.at(static_cast<std::size_t>(index));
    ++size_;
}

void TileRack::add_tiles(std::string_view tiles) {
    for (char tile : tiles) {
        add(tile);
    }
}

TileBag::TileBag(std::uint32_t seed)
    : counts_(standard_tile_distribution()), rng_(seed) {
    remaining_ = std::accumulate(counts_.begin(), counts_.end(), 0);
}

TileBag::TileBag(std::array<int, 27> counts, std::uint32_t seed)
    : counts_(counts), rng_(seed) {
    for (int count : counts_) {
        if (count < 0) {
            throw std::invalid_argument("tile bag counts cannot be negative");
        }
    }
    remaining_ = std::accumulate(counts_.begin(), counts_.end(), 0);
}

int TileBag::count(char tile) const {
    const int index = tile_index(tile);
    if (index < 0) {
        return 0;
    }
    return counts_.at(static_cast<std::size_t>(index));
}

std::string TileBag::draw(int count) {
    std::string drawn;
    drawn.reserve(static_cast<std::size_t>(std::max(count, 0)));
    for (int i = 0; i < count && remaining_ > 0; ++i) {
        std::uniform_int_distribution<int> dist(1, remaining_);
        int target = dist(rng_);
        for (int tile = 0; tile <= BlankTileIndex; ++tile) {
            target -= counts_.at(static_cast<std::size_t>(tile));
            if (target <= 0) {
                --counts_.at(static_cast<std::size_t>(tile));
                --remaining_;
                drawn.push_back(tile_for_index(tile));
                break;
            }
        }
    }
    return drawn;
}

bool TileBag::remove(char tile) {
    const int index = tile_index(tile);
    if (index < 0 || counts_.at(static_cast<std::size_t>(index)) == 0) {
        return false;
    }
    --counts_.at(static_cast<std::size_t>(index));
    --remaining_;
    return true;
}

bool TileBag::remove_tiles(std::string_view tiles) {
    std::array<int, 27> needed{};
    for (char tile : tiles) {
        const int index = tile_index(tile);
        if (index < 0) {
            return false;
        }
        ++needed.at(static_cast<std::size_t>(index));
    }
    for (std::size_t i = 0; i < needed.size(); ++i) {
        if (needed.at(i) > counts_.at(i)) {
            return false;
        }
    }
    for (char tile : tiles) {
        remove(tile);
    }
    return true;
}

void TileBag::add_tiles(std::string_view tiles) {
    for (char tile : tiles) {
        const int index = tile_index(tile);
        if (index < 0) {
            throw std::invalid_argument("invalid tile returned to bag");
        }
        ++counts_.at(static_cast<std::size_t>(index));
        ++remaining_;
    }
}

} // namespace scrabble
