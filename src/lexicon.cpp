#include "scrabble/lexicon.hpp"

#include "scrabble/tile.hpp"

#include <algorithm>
#include <fstream>
#include <stdexcept>
#include <unordered_set>

namespace scrabble {

Lexicon::TrieNode::TrieNode() {
    child.fill(-1);
}

Lexicon::Lexicon() {
    nodes_.emplace_back();
}

void Lexicon::insert(std::string_view word) {
    const std::string normalized = normalize_word(word);
    if (normalized.empty()) {
        return;
    }

    int node = 0;
    for (char letter : normalized) {
        const int edge = letter - 'A';
        int next = nodes_.at(static_cast<std::size_t>(node)).child.at(static_cast<std::size_t>(edge));
        if (next == -1) {
            next = static_cast<int>(nodes_.size());
            nodes_.at(static_cast<std::size_t>(node)).child.at(static_cast<std::size_t>(edge)) = next;
            nodes_.at(static_cast<std::size_t>(node)).children_mask |= 1u << static_cast<unsigned>(edge);
            nodes_.emplace_back();
        }
        node = next;
    }

    auto& terminal = nodes_.at(static_cast<std::size_t>(node)).terminal;
    if (!terminal) {
        terminal = true;
        words_.push_back(normalized);
    }
}

bool Lexicon::contains(std::string_view word) const {
    const std::string normalized = normalize_word(word);
    if (normalized.empty()) {
        return false;
    }

    int node = 0;
    for (char letter : normalized) {
        const int edge = letter - 'A';
        node = nodes_.at(static_cast<std::size_t>(node)).child.at(static_cast<std::size_t>(edge));
        if (node == -1) {
            return false;
        }
    }
    return nodes_.at(static_cast<std::size_t>(node)).terminal;
}

bool Lexicon::has_prefix(std::string_view prefix) const {
    const std::string normalized = normalize_word(prefix);
    if (normalized.empty()) {
        return true;
    }

    int node = 0;
    for (char letter : normalized) {
        const int edge = letter - 'A';
        node = nodes_.at(static_cast<std::size_t>(node)).child.at(static_cast<std::size_t>(edge));
        if (node == -1) {
            return false;
        }
    }
    return true;
}

int Lexicon::next_node(int node, char letter) const {
    const int edge = normalize_letter(letter) - 'A';
    return next_node_index(node, edge);
}

int Lexicon::next_node_index(int node, int letter_index) const {
    if (node < 0 || node >= static_cast<int>(nodes_.size()) || letter_index < 0 || letter_index >= AlphabetSize) {
        return -1;
    }
    return nodes_.at(static_cast<std::size_t>(node)).child.at(static_cast<std::size_t>(letter_index));
}

bool Lexicon::is_terminal_node(int node) const {
    if (node < 0 || node >= static_cast<int>(nodes_.size())) {
        return false;
    }
    return nodes_.at(static_cast<std::size_t>(node)).terminal;
}

std::uint32_t Lexicon::child_mask(int node) const {
    if (node < 0 || node >= static_cast<int>(nodes_.size())) {
        return 0;
    }
    return nodes_.at(static_cast<std::size_t>(node)).children_mask;
}

Lexicon Lexicon::load_from_file(const std::string& path) {
    std::ifstream input(path);
    if (!input) {
        throw std::runtime_error("unable to open lexicon file: " + path);
    }

    Lexicon lexicon;
    std::string line;
    while (std::getline(input, line)) {
        lexicon.insert(line);
    }
    std::ranges::sort(lexicon.words_);
    return lexicon;
}

std::string Lexicon::normalize_word(std::string_view raw) {
    std::string normalized;
    normalized.reserve(raw.size());
    for (char c : raw) {
        const char letter = normalize_letter(c);
        if (letter == '\0') {
            if (c == '\r' || c == '\n' || c == ' ' || c == '\t') {
                continue;
            }
            return {};
        }
        normalized.push_back(letter);
    }
    return normalized;
}

} // namespace scrabble
