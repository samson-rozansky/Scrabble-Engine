#pragma once

#include <array>
#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

namespace scrabble {

class Lexicon {
public:
    Lexicon();

    void insert(std::string_view word);
    [[nodiscard]] bool contains(std::string_view word) const;
    [[nodiscard]] bool has_prefix(std::string_view prefix) const;
    [[nodiscard]] std::size_t size() const { return words_.size(); }
    [[nodiscard]] const std::vector<std::string>& words() const { return words_; }

    [[nodiscard]] static Lexicon load_from_file(const std::string& path);
    [[nodiscard]] static std::string normalize_word(std::string_view raw);

private:
    struct TrieNode {
        std::array<int, 26> child{};
        bool terminal = false;

        TrieNode();
    };

    std::vector<TrieNode> nodes_;
    std::vector<std::string> words_;
};

} // namespace scrabble

