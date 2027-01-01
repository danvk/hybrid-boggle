// Scores a board and everything that's one change away from it in one go.
#ifndef VARIANT_BOGGLER_H
#define VARIANT_BOGGLER_H

#ifdef __ARM_NEON
#include <arm_neon.h>
#endif

#include <cstring>
#include <string>
#include <utility>
#include <vector>

#include "board_class_boggler.h"
#include "compact_trie.h"
#include "constants.h"

// A variant either has a different letter on one cell or has two cells swapped.
//
// Most of a variant's words don't use the cells that changed, so they're also on the
// original board. We find them all with one search of the original board, which records
// the cells that every path for a word uses. A variant keeps a word unless all of its
// paths use a cell that changed. After that, each variant only needs to search for
// paths that do use a changed cell. Those begin with a path on the original board.
template <int M, int N>
class VariantBoggler {
 public:
  explicit VariantBoggler(const Trie* t) : dict_(t), words_by_node_(dict_.NumNodes()) {
    int pair = 0;
    for (int i = 0; i < kCells; i++) {
      for (int j = i + 1; j < kCells; j++, pair++) {
        pairs_[i][j] = pair;
        pairs_with_cell_[i].Set(pair);
        pairs_with_cell_[j].Set(pair);
      }
      auto& neighbors = BoardClassBoggler<M, N>::NEIGHBORS[i];
      uint32_t cells[8] = {};
      for (int j = 0; j < neighbors[0]; j++) {
        cells[j] = 1u << neighbors[j + 1];
        neighbor_mask_[i] |= cells[j];
      }
      memcpy(neighbor_cells_[i], cells, sizeof(cells));
    }
  }

  // Returns (score, board) for the board and each of its variants that scores at least
  // min_score. Only changes cells to one of the letters, but swaps any pair of cells.
  // The same board can't come up twice. Returns nothing if the board is invalid.
  vector<pair<unsigned int, string>> ScoreVariants(
      const string& board, unsigned int min_score, const string& letters
  );

 private:
  static constexpr int kCells = M * N;
  static constexpr int kPairs = kCells * (kCells - 1) / 2;
  static constexpr uint32_t kAllLetters = (1u << kNumLetters) - 1;
  typedef uint32_t Vec __attribute__((vector_size(16)));

  struct PairSet {
    static constexpr int kWords = (kPairs + 63) / 64;
    uint64_t bits[kWords] = {};

    static PairSet All() {
      PairSet all;
      fill(begin(all.bits), end(all.bits), ~0ull);
      return all;
    }
    void Set(int i) { bits[i / 64] |= 1ull << (i % 64); }
    bool Has(int i) const { return bits[i / 64] >> (i % 64) & 1; }
    void operator|=(const PairSet& o) {
      for (int i = 0; i < kWords; i++) bits[i] |= o.bits[i];
    }
    void operator&=(const PairSet& o) {
      for (int i = 0; i < kWords; i++) bits[i] &= o.bits[i];
    }
  };

  // A path through the board that spells the start of a word.
  struct Path {
    uint32_t node;
    uint32_t unused;  // mask of cells that aren't on the path
    uint32_t cell;
  };

  // A word on the original board.
  struct Word {
    unsigned int points;
    uint32_t cells;  // cells that are on all of its paths
    PairSet pairs;   // pairs of cells where all of its paths use at least one
  };

  void SetBoard(const string& board);
  void FindOriginalWords();
  void StartPaths(uint32_t letters);
  unsigned int NewPointsForLetter(int cell, int letter, bool save_paths);
  unsigned int NewPointsForSwap(int i, int j);

  uint32_t NextCells(uint32_t letters, int cell) const;

  // Extends the first num_paths paths in paths_ as far as they'll go, adding all the
  // longer paths to the end. Calls visit(path, node) for each one. Returns how many
  // there are in all.
  template <typename Visitor>
  size_t Search(size_t num_paths, Visitor visit);

  // Returns the points for this path if it's a new word.
  template <typename IsKept>
  unsigned int Count(
      const Path& path, CompactTrie::Node node, uint8_t run, IsKept kept
  ) {
    uint8_t& mark = dict_.Marks()[path.node];
    unsigned int points = mark == run ? 0 : gWordScores[node.WordLength()];
    mark = run;
    return kept(words_[words_by_node_[path.node]]) ? 0 : points;
  }

  CompactTrie dict_;
  int bd_[kCells];
  uint32_t letters_below_[kCells];
  Vec neighbor_cells_[kCells][2];
  Vec neighbor_letters_[kCells][2];
  uint32_t neighbor_mask_[kCells] = {};
  int pairs_[kCells][kCells];
  PairSet pairs_with_cell_[kCells];

  vector<Word> words_;              // words_[0] is a placeholder
  vector<uint16_t> words_by_node_;  // index in words_, or zero
  vector<uint32_t> nodes_for_words_;
  vector<Path> original_paths_;

  // Paths that have just reached a cell with a new letter.
  vector<Path> starts_[kCells][kNumLetters];
  // All the paths that use a cell with a new letter. Only for letters on the board.
  vector<Path> letter_paths_[kCells][kNumLetters];
  vector<Path> paths_;
};

template <int M, int N>
inline uint32_t VariantBoggler<M, N>::NextCells(uint32_t letters, int cell) const {
  const Vec all = {letters, letters, letters, letters};
  const Vec* lets = neighbor_letters_[cell];
  const Vec* cells = neighbor_cells_[cell];
  Vec v = ((Vec)((all & lets[0]) != 0) & cells[0]) |
          ((Vec)((all & lets[1]) != 0) & cells[1]);
#ifdef __aarch64__
  return vaddvq_u32((uint32x4_t)v);
#else
  return v[0] | v[1] | v[2] | v[3];
#endif
}

template <int M, int N>
template <typename Visitor>
size_t VariantBoggler<M, N>::Search(size_t num_paths, Visitor visit) {
  constexpr size_t kMaxNeighbors = 8;
  const auto* nodes = dict_.Nodes();
  // Local copies, so that the compiler doesn't have to reload them after every write.
  Path* paths = paths_.data();
  size_t limit = paths_.size();
  for (size_t i = 0; i < num_paths; i++) {
    if (num_paths + kMaxNeighbors > limit) {
      paths_.resize(2 * (num_paths + kMaxNeighbors));
      paths = paths_.data();
      limit = paths_.size();
    }
    const Path path = paths[i];
    const auto node = nodes[path.node];
    visit(path, node);

    uint32_t cells = NextCells(node.bits, path.cell) & path.unused;
    Path* out = paths + num_paths;
    num_paths += std::popcount(cells);
    auto write_next = [&]() {
      uint32_t cell = std::countr_zero(cells) % 32;
      *out++ = {node.Child(letters_below_[cell]), path.unused & ~(1u << cell), cell};
      cells &= cells - 1;
    };
    // See Boggler::InternalScore.
    write_next();
    write_next();
    while (cells) write_next();
  }
  return num_paths;
}

template <int M, int N>
void VariantBoggler<M, N>::SetBoard(const string& board) {
  for (int i = 0; i < kCells; i++) {
    bd_[i] = board[i] - 'a';
    letters_below_[i] = (1u << bd_[i]) - 1;
  }
  for (int i = 0; i < kCells; i++) {
    auto& neighbors = BoardClassBoggler<M, N>::NEIGHBORS[i];
    uint32_t letters[8] = {};
    for (int j = 0; j < neighbors[0]; j++) letters[j] = 1u << bd_[neighbors[j + 1]];
    memcpy(neighbor_letters_[i], letters, sizeof(letters));
  }
}

template <int M, int N>
void VariantBoggler<M, N>::FindOriginalWords() {
  for (auto node : nodes_for_words_) words_by_node_[node] = 0;
  nodes_for_words_.clear();
  // No variant keeps this placeholder, so words that aren't on the original board are
  // new.
  words_.assign(1, {0, ~0u, PairSet::All()});

  const auto& root = dict_.Nodes()[0];
  size_t num_paths = 0;
  for (uint32_t i = 0; i < kCells; i++) {
    if (root.HasChild(bd_[i])) {
      paths_[num_paths++] = {root.Child(letters_below_[i]), ~(1u << i), i};
    }
  }
  num_paths = Search(num_paths, [&](const Path& path, CompactTrie::Node node) {
    if (!node.WordLength()) return;
    const uint32_t used = ~path.unused;
    PairSet pairs;
    for (uint32_t m = used; m; m &= m - 1) {
      pairs |= pairs_with_cell_[std::countr_zero(m)];
    }
    auto& index = words_by_node_[path.node];
    if (!index) {
      index = words_.size();
      nodes_for_words_.push_back(path.node);
      words_.push_back({gWordScores[node.WordLength()], used, pairs});
    } else {
      words_[index].cells &= used;
      words_[index].pairs &= pairs;
    }
  });
  original_paths_.assign(paths_.begin(), paths_.begin() + num_paths);
}

// Finds every way for a path to get to a cell with a new letter.
template <int M, int N>
void VariantBoggler<M, N>::StartPaths(uint32_t letters) {
  for (auto& by_letter : starts_) {
    for (auto& starts : by_letter) starts.clear();
  }

  const auto* nodes = dict_.Nodes();
  auto add_starts = [&](CompactTrie::Node node, uint32_t cells, uint32_t unused) {
    for (; cells; cells &= cells - 1) {
      uint32_t cell = std::countr_zero(cells);
      uint32_t child = node.first_child;
      for (uint32_t m = node.bits & kAllLetters; m; m &= m - 1, child++) {
        uint32_t letter = m & -m;
        if (letter & letters) {
          int c = std::countr_zero(letter);
          if (c != bd_[cell]) {
            starts_[cell][c].push_back({child, unused & ~(1u << cell), cell});
          }
        }
      }
    }
  };
  add_starts(nodes[0], (1u << kCells) - 1, ~0u);
  for (const auto& path : original_paths_) {
    add_starts(nodes[path.node], neighbor_mask_[path.cell] & path.unused, path.unused);
  }
}

template <int M, int N>
unsigned int VariantBoggler<M, N>::NewPointsForLetter(
    int cell, int letter, bool save_paths
) {
  const auto& starts = starts_[cell][letter];
  if (paths_.size() < starts.size()) paths_.resize(2 * starts.size());
  copy(starts.begin(), starts.end(), paths_.begin());

  const uint8_t run = dict_.StartRun();
  unsigned int points = 0;
  size_t num_paths =
      Search(starts.size(), [&](const Path& path, CompactTrie::Node node) {
        points += Count(path, node, run, [&](const Word& word) {
          return !(word.cells >> cell & 1);
        });
      });
  if (save_paths) {
    letter_paths_[cell][letter].assign(paths_.begin(), paths_.begin() + num_paths);
  }
  return points;
}

template <int M, int N>
unsigned int VariantBoggler<M, N>::NewPointsForSwap(int i, int j) {
  const auto* nodes = dict_.Nodes();
  const int pair = pairs_[i][j];
  const uint8_t run = dict_.StartRun();
  unsigned int points = 0;
  auto visit = [&](const Path& path, CompactTrie::Node node) {
    points +=
        Count(path, node, run, [&](const Word& word) { return !word.pairs.Has(pair); });
  };

  // First the paths that only use one of the cells, then the ones that go on to the
  // other.
  size_t num_both = 0;
  auto use_one = [&](int cell, int other) {
    const auto& paths = letter_paths_[cell][bd_[other]];
    if (paths_.size() < num_both + paths.size() + 1) {
      paths_.resize(2 * (num_both + paths.size() + 1));
    }
    const int letter = bd_[cell];
    for (const auto& path : paths) {
      if (!(path.unused >> other & 1)) continue;
      const auto node = nodes[path.node];
      visit(path, node);
      paths_[num_both] = {
          node.Child(letters_below_[cell]),
          path.unused & ~(1u << other),
          static_cast<uint32_t>(other)
      };
      num_both += (neighbor_mask_[other] >> path.cell) & (node.bits >> letter) & 1;
    }
  };
  use_one(i, j);
  use_one(j, i);
  Search(num_both, visit);
  return points;
}

template <int M, int N>
vector<pair<unsigned int, string>> VariantBoggler<M, N>::ScoreVariants(
    const string& board, unsigned int min_score, const string& letters
) {
  vector<pair<unsigned int, string>> out;
  auto is_letter = [](char c) { return c >= 'a' && c <= 'z'; };
  if (board.size() != kCells || !all_of(board.begin(), board.end(), is_letter) ||
      !all_of(letters.begin(), letters.end(), is_letter)) {
    fprintf(
        stderr, "Invalid board or letters: '%s' '%s'\n", board.c_str(), letters.c_str()
    );
    return out;
  }
  if (paths_.size() < kCells) paths_.resize(kCells);

  SetBoard(board);
  FindOriginalWords();

  unsigned int score = 0;
  unsigned int lost_by_cell[kCells] = {};
  unsigned int lost_by_pair[kPairs] = {};
  for (size_t w = 1; w < words_.size(); w++) {
    const auto& word = words_[w];
    score += word.points;
    for (uint32_t m = word.cells; m; m &= m - 1) {
      lost_by_cell[std::countr_zero(m)] += word.points;
    }
    for (int i = 0; i < PairSet::kWords; i++) {
      for (uint64_t m = word.pairs.bits[i]; m; m &= m - 1) {
        lost_by_pair[64 * i + std::countr_zero(m)] += word.points;
      }
    }
  }

  string variant = board;
  auto add = [&](unsigned int variant_score) {
    if (variant_score >= min_score) out.push_back({variant_score, variant});
  };
  add(score);

  uint32_t valid_letters = 0, letters_on_board = 0;
  for (char c : letters) valid_letters |= 1u << (c - 'a');
  for (int c : bd_) letters_on_board |= 1u << c;
  StartPaths(valid_letters | letters_on_board);

  for (int i = 0; i < kCells; i++) {
    for (int c = 0; c < kNumLetters; c++) {
      if (c == bd_[i] || !((valid_letters | letters_on_board) >> c & 1)) continue;
      // Swaps that put this letter here start from the same paths.
      unsigned int points = NewPointsForLetter(i, c, letters_on_board >> c & 1);
      if (valid_letters >> c & 1) {
        variant[i] = 'a' + c;
        add(score - lost_by_cell[i] + points);
      }
    }
    variant[i] = board[i];
  }

  for (int i = 0; i < kCells; i++) {
    for (int j = i + 1; j < kCells; j++) {
      if (bd_[i] == bd_[j]) continue;
      swap(variant[i], variant[j]);
      add(score - lost_by_pair[pairs_[i][j]] + NewPointsForSwap(i, j));
      swap(variant[i], variant[j]);
    }
  }
  return out;
}

#endif  // VARIANT_BOGGLER_H
