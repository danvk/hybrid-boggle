// Read-only copy of a Trie, laid out for scoring boards quickly.
#ifndef COMPACT_TRIE_H
#define COMPACT_TRIE_H

#include <algorithm>
#include <bit>
#include <cstdint>
#include <utility>
#include <vector>

#include "constants.h"
#include "trie.h"

// Siblings are stored next to each other in letter order, so a node only needs the
// index of its first child and a bitmask of which children it has.
class CompactTrie {
 public:
  struct Node {
    // The low 26 bits are the children. The rest is the length of the word that ends
    // here, counting "Qu" as two letters, or zero if there isn't one.
    uint32_t bits;
    uint32_t first_child;

    bool HasChild(int letter) const { return bits & (1u << letter); }

    // letters_below is a mask of all the letters before the child's.
    uint32_t Child(uint32_t letters_below) const {
      return first_child + std::popcount(bits & letters_below);
    }

    uint32_t WordLength() const { return bits >> kNumLetters; }
  };

  explicit CompactTrie(const Trie* root) {
    constexpr int kMaxLength = sizeof(gWordScores) / sizeof(gWordScores[0]) - 1;
    static_assert(kMaxLength < 1 << (32 - kNumLetters));

    vector<pair<const Trie*, int>> queue = {{root, 0}};
    for (size_t i = 0; i < queue.size(); i++) {
      auto [t, length] = queue[i];
      Node node = {0, static_cast<uint32_t>(queue.size())};
      if (t->IsWord()) node.bits = min(length, kMaxLength) << kNumLetters;
      for (int c = 0; c < kNumLetters; c++) {
        if (t->StartsWord(c)) {
          node.bits |= 1u << c;
          queue.push_back({t->Descend(c), length + (c == kQ ? 2 : 1)});
        }
      }
      nodes_.push_back(node);
    }
    nodes_.shrink_to_fit();
    marks_.resize(nodes_.size());
  }

  const Node* Nodes() const { return nodes_.data(); }
  size_t NumNodes() const { return nodes_.size(); }

  // One byte per node. StartRun returns a mark that isn't on any of them.
  uint8_t* Marks() { return marks_.data(); }
  uint8_t StartRun() {
    if (++run_ == 0) {
      fill(marks_.begin(), marks_.end(), 0);
      run_ = 1;
    }
    return run_;
  }

 private:
  vector<Node> nodes_;
  vector<uint8_t> marks_;
  uint8_t run_ = 0;
};

#endif  // COMPACT_TRIE_H
