// Solver for MxN Boggle
#ifndef BOGGLER_4
#define BOGGLER_4

#ifdef __ARM_NEON
#include <arm_neon.h>
#endif

#include <cstring>
#include <optional>
#include <unordered_set>

#include "board_class_boggler.h"
#include "compact_trie.h"
#include "constants.h"
#include "trie.h"

template <int M, int N>
class Boggler {
 public:
  Boggler(Trie* t) : dict_(t), runs_(0) {
    static_assert(
        sizeof(gWordScores) / sizeof(gWordScores[0]) - 1 >= M * N,
        "gWordScores must have at least M * N + 1 elements"
    );
  }

  // The first call makes a compact copy of the Trie, so words that are added to the
  // Trie after that aren't counted.
  int Score(const char* lets);

  unsigned int NumCells() { return M * N; }

  // Set a cell on the current board. Must have 0 <= x < M, 0 <= y < N and 0 <=
  // c < 26. These constraints are NOT checked.
  void SetCell(int x, int y, unsigned int c);
  unsigned int Cell(int x, int y) const;

  // This is used by the web Boggle UI
  vector<vector<int>> FindWords(const string& lets, bool multiboggle);

 private:
  // Four 32-bit lanes. GCC and Clang compile this to NEON, SSE or scalar code.
  typedef uint32_t Vec __attribute__((vector_size(16)));

  // A path through the board that spells the start of a word.
  struct Path {
    uint32_t node;
    uint32_t unused;  // mask of cells that aren't on the path
    uint32_t cell;
  };

  static uint32_t Union(Vec v);
  uint32_t NextCells(uint32_t letters, int cell) const;
  void SetUpNeighbors();
  void FindWordsDFS(
      unsigned int i, Trie* t, bool multiboggle, vector<vector<int>>& out
  );
  unsigned int InternalScore();
  bool ParseBoard(const char* bd);

  Trie* dict_;
  unsigned int used_;
  int bd_[M * N];
  unsigned int runs_;
  vector<int> seq_;
  unordered_set<uint64_t> found_words_;

  optional<CompactTrie> compact_dict_;
  vector<Path> paths_, next_paths_;
  // For each cell, a one-bit mask for each of its neighbors (zero if it has fewer than
  // eight), and a one-bit mask for the letter on that neighbor.
  Vec neighbor_cells_[M * N][2];
  Vec neighbor_letters_[M * N][2];
  uint32_t letters_below_[M * N];
};

template <int M, int N>
void Boggler<M, N>::SetCell(int x, int y, unsigned int c) {
  bd_[(x * N) + y] = c;
}

template <int M, int N>
unsigned int Boggler<M, N>::Cell(int x, int y) const {
  return bd_[(x * N) + y];
}

template <int M, int N>
int Boggler<M, N>::Score(const char* lets) {
  if (!ParseBoard(lets)) {
    return -1;
  }
  return InternalScore();
}

template <int M, int N>
bool Boggler<M, N>::ParseBoard(const char* bd) {
  unsigned int expected_len = M * N;
  if (strlen(bd) != expected_len) {
    fprintf(
        stderr,
        "Board strings must contain %d characters, got %zu ('%s')\n",
        expected_len,
        strlen(bd),
        bd
    );
    return false;
  }

  for (unsigned int i = 0; i < expected_len; i++) {
    if (bd[i] == '.') {
      bd_[i] = -1;  // explicit "do not go here"; only supported by FindWords()
      continue;
    }
    if (bd[i] >= 'A' && bd[i] <= 'Z') {
      fprintf(stderr, "Found uppercase letter '%c'\n", bd[i]);
      return false;
    } else if (bd[i] < 'a' || bd[i] > 'z') {
      fprintf(stderr, "Found unexpected letter: '%c'\n", bd[i]);
      return false;
    }
    bd_[i] = bd[i] - 'a';
  }
  return true;
}

template <int M, int N>
inline uint32_t Boggler<M, N>::Union(Vec v) {
#ifdef __aarch64__
  // The lanes never have a bit in common, so adding them is the same as OR.
  return vaddvq_u32((uint32x4_t)v);
#else
  return v[0] | v[1] | v[2] | v[3];
#endif
}

// Returns a mask of the cells next to this one that have one of the letters.
template <int M, int N>
inline uint32_t Boggler<M, N>::NextCells(uint32_t letters, int cell) const {
  const Vec all = {letters, letters, letters, letters};
  const Vec* lets = neighbor_letters_[cell];
  const Vec* cells = neighbor_cells_[cell];
  return Union(
      ((Vec)((all & lets[0]) != 0) & cells[0]) |
      ((Vec)((all & lets[1]) != 0) & cells[1])
  );
}

template <int M, int N>
void Boggler<M, N>::SetUpNeighbors() {
  for (int i = 0; i < M * N; i++) {
    // A cell with "." has no letter, so no path ever gets to it.
    letters_below_[i] = bd_[i] == -1 ? 0 : (1u << bd_[i]) - 1;

    auto& neighbors = BoardClassBoggler<M, N>::NEIGHBORS[i];
    uint32_t cells[8] = {}, letters[8] = {};
    for (int j = 0; j < neighbors[0]; j++) {
      int cell = neighbors[j + 1];
      cells[j] = 1u << cell;
      letters[j] = bd_[cell] == -1 ? 0 : 1u << bd_[cell];
    }
    memcpy(neighbor_cells_[i], cells, sizeof(cells));
    memcpy(neighbor_letters_[i], letters, sizeof(letters));
  }
}

// This is a breadth-first search: it extends all the paths of one length before moving
// on to the next. On high-scoring boards it's over 2.5x faster than a recursive search,
// mostly because it avoids branches that the CPU can't predict: whether a neighbor
// continues a word, whether a path is a word, and whether we've already found that
// word.
template <int M, int N>
unsigned int Boggler<M, N>::InternalScore() {
  // Always writing this many extensions is faster than checking how many there are.
  // Most paths have two or fewer.
  constexpr int kMinWrites = 2;
  constexpr int kMaxNeighbors = 8;

  if (!compact_dict_) compact_dict_.emplace(dict_);
  SetUpNeighbors();
  const auto* nodes = compact_dict_->Nodes();
  uint8_t* marks = compact_dict_->Marks();
  const uint8_t run = compact_dict_->StartRun();

  // These vectors only grow, since resizing clears the new elements.
  if (paths_.size() < M * N) paths_.resize(M * N);
  size_t num_paths = 0;
  for (uint32_t i = 0; i < M * N; i++) {
    if (bd_[i] != -1 && nodes[0].HasChild(bd_[i])) {
      paths_[num_paths++] = {nodes[0].Child(letters_below_[i]), ~(1u << i), i};
    }
  }

  unsigned int score = 0;
  while (num_paths) {
    size_t max_next = num_paths * kMaxNeighbors + kMinWrites;
    if (next_paths_.size() < max_next) next_paths_.resize(2 * max_next);

    const Path* paths = paths_.data();
    Path* next = next_paths_.data();
    for (size_t i = 0; i < num_paths; i++) {
      const Path path = paths[i];
      const auto node = nodes[path.node];

      // A node that isn't a word has length zero, which is worth no points.
      score += marks[path.node] == run ? 0 : gWordScores[node.WordLength()];
      marks[path.node] = run;

      uint32_t cells = NextCells(node.bits, path.cell) & path.unused;
      Path* out = next;
      next += std::popcount(cells);
      auto write_next = [&]() {
        // If there are no cells left then this writes junk past the end of the list.
        uint32_t cell = std::countr_zero(cells) % 32;
        *out++ = {node.Child(letters_below_[cell]), path.unused & ~(1u << cell), cell};
        cells &= cells - 1;
      };
      for (int j = 0; j < kMinWrites; j++) write_next();
      while (cells) write_next();
    }
    num_paths = next - next_paths_.data();
    swap(paths_, next_paths_);
  }
  return score;
}

template <int M, int N>
vector<vector<int>> Boggler<M, N>::FindWords(const string& lets, bool multiboggle) {
  found_words_.clear();
  seq_.clear();
  seq_.reserve(M * N);
  vector<vector<int>> out;
  if (!ParseBoard(lets.c_str())) {
    out.push_back({-1});
    return out;
  }

  runs_ = dict_->Mark() + 1;
  dict_->Mark(runs_);
  used_ = 0;
  for (int i = 0; i < M * N; i++) {
    int c = bd_[i];
    if (c != -1 && dict_->StartsWord(c)) {
      FindWordsDFS(i, dict_->Descend(c), multiboggle, out);
    }
  }
  return out;
}

// This is a simple recursive search since it's not as performance-sensitive as Score().
template <int M, int N>
void Boggler<M, N>::FindWordsDFS(
    unsigned int i, Trie* t, bool multiboggle, vector<vector<int>>& out
) {
  used_ ^= (1 << i);
  seq_.push_back(i);
  if (t->IsWord()) {
    bool should_count;
    if (multiboggle) {
      uint64_t key = (((uint64_t)t->WordId()) << 32) + used_;
      auto result = found_words_.emplace(key);
      should_count = result.second;
    } else {
      should_count = (t->Mark() != runs_);
    }
    if (should_count) {
      t->Mark(runs_);
      out.push_back(seq_);
    }
  }

  auto& neighbors = BoardClassBoggler<M, N>::NEIGHBORS[i];
  auto n_neighbors = neighbors[0];
  for (int j = 1; j <= n_neighbors; j++) {
    auto idx = neighbors[j];
    if ((used_ & (1 << idx)) == 0) {
      int cc = bd_[idx];
      if (cc != -1 && t->StartsWord(cc)) {
        FindWordsDFS(idx, t->Descend(cc), multiboggle, out);
      }
    }
  }

  used_ ^= (1 << i);
  seq_.pop_back();
}

#endif  // BOGGLER_4
