#ifndef ORDERLY_TREE_BUILDER_H
#define ORDERLY_TREE_BUILDER_H

#include <algorithm>
#include <array>
#include <iomanip>
#include <numeric>
#include <stdexcept>

#include "constants.h"
#include "dedup_index.h"
#include "equal_ranges.h"
#include "eval_node.h"
#include "ibuckets.h"
#include "release_pages.h"

using namespace std;

struct TreeBuilderStats {
  float collect_s;
  float sort_s;
  // float uniq_s; -- too fast, not worth tracking
  float build_s;
  float dedup_s;
  uint32_t n_paths;
  uint32_t n_uniq;
  uint32_t n_dedup;
};

template <int M, int N>
class OrderlyTreeBuilder : public BoardClassBoggler<M, N> {
 public:
  OrderlyTreeBuilder(Trie* t) : BoardClassBoggler<M, N>(t) {
    const auto& split_order = BucketBoggler<M, N>::SPLIT_ORDER;
    SetSplitOrder({std::begin(split_order), std::end(split_order)});
    used_ordered_ = 0;
  }

  // Set the order in which cells are split, for trees built after this call.
  void SetSplitOrder(const vector<int>& split_order) {
    vector<int> cells(M * N);
    std::iota(cells.begin(), cells.end(), 0);
    if (!std::is_permutation(
            split_order.begin(), split_order.end(), cells.begin(), cells.end()
        )) {
      throw invalid_argument("split order must be a permutation of the cells");
    }
    for (int i = 0; i < M * N; i++) {
      split_order_[i] = split_order[i];
      cell_to_order_[split_order[i]] = i;
    }
  }

  virtual ~OrderlyTreeBuilder() {}

  // These are "dependent names", see
  // https://stackoverflow.com/a/1528010/388951.
  using BoardClassBoggler<M, N>::dict_;
  using BoardClassBoggler<M, N>::bd_;
  using BoardClassBoggler<M, N>::used_;

  /**
   * Build an EvalTree for the current board.
   *
   * Cells with a single letter are left out of the paths. With one such cell, this
   * builds the same tree as forcing that cell, without materializing the larger tree.
   * With more, it can be tighter: paths of the same word that only differ in those
   * cells collapse into one.
   *
   * If dedup is set, a path is dropped when another path of the same word uses a strict
   * subset of its (cell, letter) pairs. Any board with the longer path also has the
   * shorter one, and a word only scores once, so the tree is still an upper bound. This
   * only drops paths when some cells have a single letter.
   *
   * If index_min_paths > 0 and the board has at least that many word paths, this also
   * builds a DedupIndex for the first two cells in the split order, provided every cell
   * has more than one letter. Retrieve it with TakeDedupIndex().
   */
  const SumNode* BuildTree(
      EvalNodeArena& arena, bool dedup = false, uint64_t index_min_paths = 0
  );

  // The index from the last call to BuildTree, if it built one.
  unique_ptr<DedupIndex> TakeDedupIndex() { return std::move(index_); }

  unique_ptr<EvalNodeArena> CreateArena() { return create_eval_node_arena(); }

  struct WordPath {
    array<uint8_t, 2 * M * N> path;
    uint32_t word_id;
    uint32_t points;  // Summed over distinct words with the same path.
  };

  TreeBuilderStats GetStats() const { return stats_; }

 private:
  SumNode* root_;
  int split_order_[M * N];
  int cell_to_order_[M * N];
  unsigned int used_ordered_;  // used cells mapped to their split order
  int choices_[M * N];         // cell order -> letter index
  int num_paths_;
  vector<WordPath> words_;
  TreeBuilderStats stats_;
  unique_ptr<DedupIndex> index_;

  void DoAllDescents(int cell, int n, int length, Trie* t, EvalNodeArena& arena);
  void DoDFS(int cell, int n, int length, Trie* t, EvalNodeArena& arena);
  void AddWord(int* choices, unsigned int used_ordered, uint32_t word_id, int length);

  static bool WordComparator(const WordPath& a, const WordPath& b);
  static void UniqueWordList(vector<WordPath>& words);
  static uint32_t DropDominatedPaths(vector<WordPath>& words);
  unique_ptr<DedupIndex> BuildDedupIndex(const vector<WordPath>& words);

  // TODO: doesn't C++ have a range API now?
  SumNode* RangeToSumNode(
      const vector<WordPath>& words,
      pair<int, int> range,
      int depth,
      EvalNodeArena& arena
  );
  ChoiceNode* RangeToChoiceNode(
      int cell,
      const vector<WordPath>& words,
      pair<int, int> range,
      int depth,
      EvalNodeArena& arena
  );

  // The tree is built from words_ strictly in order, so once the subtree for a range is
  // done, nothing before its end is read again. Freeing the list as the tree grows
  // keeps the two from both being in memory in full.
  void ReleaseWordsBefore(int end) {
    release_tip_ =
        ReleasePages(release_tip_, reinterpret_cast<char*>(words_.data() + end));
    released_to_ = end;
  }

  static constexpr size_t kReservePaths = 128'000'000;
#ifdef RELEASE_POISON
  static constexpr int kReleaseChunk = 1;
#else
  // Small enough that the integration test releases some of its list.
  static constexpr int kReleaseChunk = 100'000;
#endif
  int released_to_;
  char* release_tip_;

  void PrintWordList();
};

template <int M, int N>
const SumNode* OrderlyTreeBuilder<M, N>::BuildTree(
    EvalNodeArena& arena, bool dedup, uint64_t index_min_paths
) {
  TreeBuilderStats stats{};
  index_.reset();
  auto start = chrono::high_resolution_clock::now();
  if (M * N > kCellBits) {
    throw runtime_error("Trees for this board size don't work with -DWIDE_POINTS");
  }
  // cout << "alignment_of<EvalNode>=" << alignment_of<EvalNode>() << endl;
  // cout << "sizeof<WordPath>=" << sizeof(WordPath) << endl;
  // cout << "sizeof(WordPath.data)=" << sizeof(words_[0].path.data()) << endl;
  // cout << "alignment_of<WordPath>=" << alignment_of<WordPath>() << endl;

  // This allows perfect sizing of words_, but is almost as slow as building the list.
  // int count = CountPaths();
  // auto end0 = chrono::high_resolution_clock::now();
  // auto duration = chrono::duration_cast<chrono::milliseconds>(end0 - start).count();
  // cout << "Count paths: " << duration << " ms" << endl;

  // Growing the vector would briefly need room for two copies of the list, so reserve
  // more than any board is likely to need. Unused capacity is only address space.
  words_.clear();
  words_.reserve(kReservePaths);

  for (int cell = 0; cell < M * N; cell++) {
    DoAllDescents(cell, 0, 0, dict_, arena);
  }
  auto end1 = chrono::high_resolution_clock::now();
  auto duration = chrono::duration_cast<chrono::milliseconds>(end1 - start).count();
  stats.collect_s = duration / 1000.0;

  if (words_.empty()) {
    // UniqueWordList and RangeToSumNode assume a non-empty word list.
    stats_ = stats;
    auto root = arena.NewSumNodeWithCapacity(0);
    return root;
  }

  stats.n_paths = words_.size();
  bool has_fixed_cell = false;
  for (int cell = 0; cell < M * N; cell++) {
    has_fixed_cell |= bd_[cell][0] != '\0' && bd_[cell][1] == '\0';
  }
  if (dedup && has_fixed_cell) {
    stats.n_dedup = DropDominatedPaths(words_);
    auto end_dedup = chrono::high_resolution_clock::now();
    duration = chrono::duration_cast<chrono::milliseconds>(end_dedup - end1).count();
    stats.dedup_s = duration / 1000.0;
    end1 = end_dedup;
  }
  if (index_min_paths && words_.size() >= index_min_paths) {
    index_ = BuildDedupIndex(words_);
    end1 = chrono::high_resolution_clock::now();
  }

  sort(words_.begin(), words_.end(), WordComparator);
  auto end2 = chrono::high_resolution_clock::now();
  duration = chrono::duration_cast<chrono::milliseconds>(end2 - end1).count();
  stats.sort_s = duration / 1000.0;
  // PrintWordList();

  UniqueWordList(words_);
  auto end3 = chrono::high_resolution_clock::now();
  duration = chrono::duration_cast<chrono::milliseconds>(end3 - end2).count();
  // stats.uniq_secs = duration / 1000.0;
  stats.n_uniq = words_.size();
  // UniqueWordList leaves stale entries past the end.
  ReleasePages(
      reinterpret_cast<char*>(words_.data() + words_.size()),
      reinterpret_cast<char*>(words_.data() + stats.n_paths)
  );
  released_to_ = 0;
  release_tip_ = reinterpret_cast<char*>(words_.data());
  // PrintWordList();

  auto root = RangeToSumNode(words_, {0, words_.size()}, 0, arena);
  // Forcing adds up nodes' points, but no node ever has more points than the root's
  // bound. With standard scoring, points are always far below that bound.
  if (*max_element(begin(gWordScores), end(gWordScores)) > kMaxStandardScore &&
      root->bound_ > kMaxPoints) {
    throw runtime_error(
        "Points could overflow with this scoring. Rebuild with ./build.sh -DWIDE_POINTS"
    );
  }

  auto end4 = chrono::high_resolution_clock::now();
  duration = chrono::duration_cast<chrono::milliseconds>(end4 - end3).count();
  stats.build_s = duration / 1000.0;

  // Give back the rest of the memory now, but keep the address range for the next
  // build. Under QEMU, every new reservation of this size leaks about 20MB.
  ReleaseWordsBefore(words_.size());
  words_.clear();
  stats_ = stats;

  // arena.PrintStats();

  // This can be used to investigate the layout of EvalNode.
  /*
  cout << "sizeof(SumNode) = " << sizeof(SumNode) << endl;
  cout << "sizeof(ChoiceNode) = " << sizeof(ChoiceNode) << endl;
  cout << "root: " << (uintptr_t)root << endl;
  auto r = (uintptr_t)root;
  cout << "root->letter_: " << (uintptr_t)(&root->letter_) - r << endl;
  cout << "root->cell_: " << (uintptr_t)&root->cell_ - r << endl;
  cout << "root->points_: " << (uintptr_t)&root->points_ - r << endl;
  cout << "root->num_children_: " << (uintptr_t)&root->num_children_ - r << endl;
  cout << "root->capacity_: " << (uintptr_t)&root->capacity_ - r << endl;
  cout << "root->bound_: " << (uintptr_t)&root->bound_ - r << endl;
  cout << "root->children_: " << (uintptr_t)&root->children_ - r << endl;
  */
  return root;
}

template <int M, int N>
void OrderlyTreeBuilder<M, N>::DoAllDescents(
    int cell, int n, int length, Trie* t, EvalNodeArena& arena
) {
  char* c = &bd_[cell][0];
  int j = 0;
  while (*c) {
    auto cc = *c - 'a';
    if (t->StartsWord(cc)) {
      int cell_order = cell_to_order_[cell];
      choices_[cell_order] = j;
      used_ ^= (1 << cell);
      used_ordered_ ^= (1 << cell_order);

      DoDFS(cell, n + 1, length + (cc == kQ ? 2 : 1), t->Descend(cc), arena);

      used_ordered_ ^= (1 << cell_order);
      used_ ^= (1 << cell);
    }
    c++;
    j++;
  }
}

#define REC(idx)                               \
  do {                                         \
    if ((used_ & (1 << idx)) == 0) {           \
      DoAllDescents(idx, n, length, t, arena); \
    }                                          \
  } while (0)

#define REC3(a, b, c) \
  REC(a);             \
  REC(b);             \
  REC(c)

#define REC5(a, b, c, d, e) \
  REC3(a, b, c);            \
  REC(d);                   \
  REC(e)

#define REC8(a, b, c, d, e, f, g, h) \
  REC5(a, b, c, d, e);               \
  REC3(f, g, h)

// clang-format off

/*[[[cog
from boggle.neighbors import NEIGHBORS

for (w, h), neighbors in NEIGHBORS.items():
    print(f"""
// {w}x{h}
template<>
void OrderlyTreeBuilder<{w}, {h}>::DoDFS(
    int i, int n, int length, Trie* t, EvalNodeArena& arena
) {{
  if (t->IsWord()) {{
    AddWord(choices_, used_ordered_, t->WordId(), length);
  }}
  switch(i) {{""")
    for i, ns in enumerate(neighbors):
        csv = ", ".join(str(n) for n in ns)
        print(f"    case {i}: REC{len(ns)}({csv}); break;")

    print("""  }
}""")
]]]*/

// 2x2
template<>
void OrderlyTreeBuilder<2, 2>::DoDFS(
    int i, int n, int length, Trie* t, EvalNodeArena& arena
) {
  if (t->IsWord()) {
    AddWord(choices_, used_ordered_, t->WordId(), length);
  }
  switch(i) {
    case 0: REC3(1, 2, 3); break;
    case 1: REC3(0, 2, 3); break;
    case 2: REC3(0, 1, 3); break;
    case 3: REC3(0, 1, 2); break;
  }
}

// 2x3
template<>
void OrderlyTreeBuilder<2, 3>::DoDFS(
    int i, int n, int length, Trie* t, EvalNodeArena& arena
) {
  if (t->IsWord()) {
    AddWord(choices_, used_ordered_, t->WordId(), length);
  }
  switch(i) {
    case 0: REC3(1, 3, 4); break;
    case 1: REC5(0, 2, 3, 4, 5); break;
    case 2: REC3(1, 4, 5); break;
    case 3: REC3(0, 1, 4); break;
    case 4: REC5(0, 1, 2, 3, 5); break;
    case 5: REC3(1, 2, 4); break;
  }
}

// 3x3
template<>
void OrderlyTreeBuilder<3, 3>::DoDFS(
    int i, int n, int length, Trie* t, EvalNodeArena& arena
) {
  if (t->IsWord()) {
    AddWord(choices_, used_ordered_, t->WordId(), length);
  }
  switch(i) {
    case 0: REC3(1, 3, 4); break;
    case 1: REC5(0, 2, 3, 4, 5); break;
    case 2: REC3(1, 4, 5); break;
    case 3: REC5(0, 1, 4, 6, 7); break;
    case 4: REC8(0, 1, 2, 3, 5, 6, 7, 8); break;
    case 5: REC5(1, 2, 4, 7, 8); break;
    case 6: REC3(3, 4, 7); break;
    case 7: REC5(3, 4, 5, 6, 8); break;
    case 8: REC3(4, 5, 7); break;
  }
}

// 3x4
template<>
void OrderlyTreeBuilder<3, 4>::DoDFS(
    int i, int n, int length, Trie* t, EvalNodeArena& arena
) {
  if (t->IsWord()) {
    AddWord(choices_, used_ordered_, t->WordId(), length);
  }
  switch(i) {
    case 0: REC3(1, 4, 5); break;
    case 1: REC5(0, 2, 4, 5, 6); break;
    case 2: REC5(1, 3, 5, 6, 7); break;
    case 3: REC3(2, 6, 7); break;
    case 4: REC5(0, 1, 5, 8, 9); break;
    case 5: REC8(0, 1, 2, 4, 6, 8, 9, 10); break;
    case 6: REC8(1, 2, 3, 5, 7, 9, 10, 11); break;
    case 7: REC5(2, 3, 6, 10, 11); break;
    case 8: REC3(4, 5, 9); break;
    case 9: REC5(4, 5, 6, 8, 10); break;
    case 10: REC5(5, 6, 7, 9, 11); break;
    case 11: REC3(6, 7, 10); break;
  }
}

// 4x4
template<>
void OrderlyTreeBuilder<4, 4>::DoDFS(
    int i, int n, int length, Trie* t, EvalNodeArena& arena
) {
  if (t->IsWord()) {
    AddWord(choices_, used_ordered_, t->WordId(), length);
  }
  switch(i) {
    case 0: REC3(1, 4, 5); break;
    case 1: REC5(0, 2, 4, 5, 6); break;
    case 2: REC5(1, 3, 5, 6, 7); break;
    case 3: REC3(2, 6, 7); break;
    case 4: REC5(0, 1, 5, 8, 9); break;
    case 5: REC8(0, 1, 2, 4, 6, 8, 9, 10); break;
    case 6: REC8(1, 2, 3, 5, 7, 9, 10, 11); break;
    case 7: REC5(2, 3, 6, 10, 11); break;
    case 8: REC5(4, 5, 9, 12, 13); break;
    case 9: REC8(4, 5, 6, 8, 10, 12, 13, 14); break;
    case 10: REC8(5, 6, 7, 9, 11, 13, 14, 15); break;
    case 11: REC5(6, 7, 10, 14, 15); break;
    case 12: REC3(8, 9, 13); break;
    case 13: REC5(8, 9, 10, 12, 14); break;
    case 14: REC5(9, 10, 11, 13, 15); break;
    case 15: REC3(10, 11, 14); break;
  }
}

// 4x5
template<>
void OrderlyTreeBuilder<4, 5>::DoDFS(
    int i, int n, int length, Trie* t, EvalNodeArena& arena
) {
  if (t->IsWord()) {
    AddWord(choices_, used_ordered_, t->WordId(), length);
  }
  switch(i) {
    case 0: REC3(1, 5, 6); break;
    case 1: REC5(0, 2, 5, 6, 7); break;
    case 2: REC5(1, 3, 6, 7, 8); break;
    case 3: REC5(2, 4, 7, 8, 9); break;
    case 4: REC3(3, 8, 9); break;
    case 5: REC5(0, 1, 6, 10, 11); break;
    case 6: REC8(0, 1, 2, 5, 7, 10, 11, 12); break;
    case 7: REC8(1, 2, 3, 6, 8, 11, 12, 13); break;
    case 8: REC8(2, 3, 4, 7, 9, 12, 13, 14); break;
    case 9: REC5(3, 4, 8, 13, 14); break;
    case 10: REC5(5, 6, 11, 15, 16); break;
    case 11: REC8(5, 6, 7, 10, 12, 15, 16, 17); break;
    case 12: REC8(6, 7, 8, 11, 13, 16, 17, 18); break;
    case 13: REC8(7, 8, 9, 12, 14, 17, 18, 19); break;
    case 14: REC5(8, 9, 13, 18, 19); break;
    case 15: REC3(10, 11, 16); break;
    case 16: REC5(10, 11, 12, 15, 17); break;
    case 17: REC5(11, 12, 13, 16, 18); break;
    case 18: REC5(12, 13, 14, 17, 19); break;
    case 19: REC3(13, 14, 18); break;
  }
}

// 5x5
template<>
void OrderlyTreeBuilder<5, 5>::DoDFS(
    int i, int n, int length, Trie* t, EvalNodeArena& arena
) {
  if (t->IsWord()) {
    AddWord(choices_, used_ordered_, t->WordId(), length);
  }
  switch(i) {
    case 0: REC3(1, 5, 6); break;
    case 1: REC5(0, 2, 5, 6, 7); break;
    case 2: REC5(1, 3, 6, 7, 8); break;
    case 3: REC5(2, 4, 7, 8, 9); break;
    case 4: REC3(3, 8, 9); break;
    case 5: REC5(0, 1, 6, 10, 11); break;
    case 6: REC8(0, 1, 2, 5, 7, 10, 11, 12); break;
    case 7: REC8(1, 2, 3, 6, 8, 11, 12, 13); break;
    case 8: REC8(2, 3, 4, 7, 9, 12, 13, 14); break;
    case 9: REC5(3, 4, 8, 13, 14); break;
    case 10: REC5(5, 6, 11, 15, 16); break;
    case 11: REC8(5, 6, 7, 10, 12, 15, 16, 17); break;
    case 12: REC8(6, 7, 8, 11, 13, 16, 17, 18); break;
    case 13: REC8(7, 8, 9, 12, 14, 17, 18, 19); break;
    case 14: REC5(8, 9, 13, 18, 19); break;
    case 15: REC5(10, 11, 16, 20, 21); break;
    case 16: REC8(10, 11, 12, 15, 17, 20, 21, 22); break;
    case 17: REC8(11, 12, 13, 16, 18, 21, 22, 23); break;
    case 18: REC8(12, 13, 14, 17, 19, 22, 23, 24); break;
    case 19: REC5(13, 14, 18, 23, 24); break;
    case 20: REC3(15, 16, 21); break;
    case 21: REC5(15, 16, 17, 20, 22); break;
    case 22: REC5(16, 17, 18, 21, 23); break;
    case 23: REC5(17, 18, 19, 22, 24); break;
    case 24: REC3(18, 19, 23); break;
  }
}
// [[[end]]]
// clang-format on
#undef REC
#undef REC3
#undef REC5
#undef REC8

template <int M, int N>
void OrderlyTreeBuilder<M, N>::AddWord(
    int* choices, unsigned int used_ordered, uint32_t word_id, int length
) {
  words_.emplace_back(WordPath());
  WordPath& word = *words_.rbegin();

  int idx = 0;
  word.path.fill('\0');
  while (used_ordered) {
    int order_index = std::countr_zero(used_ordered);
    int cell = split_order_[order_index];
    int letter = choices[order_index];
    if (bd_[cell][1] == '\0') {
      used_ordered &= used_ordered - 1;
      continue;
    }
#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wstringop-overflow"
#endif
    // The +1s here preserve null as end-of-word.
    word.path[idx++] = 1 + cell;
    word.path[idx++] = 1 + letter;
#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC diagnostic pop
#endif
    used_ordered &= used_ordered - 1;
  }
  word.points = gWordScores[length];
  word.word_id = word_id;
}

template <int M, int N>
bool OrderlyTreeBuilder<M, N>::WordComparator(const WordPath& a, const WordPath& b) {
  const auto& ap = a.path;
  const auto& bp = b.path;
  auto result = memcmp(ap.data(), bp.data(), 2 * M * N);
  if (result != 0) {
    return result < 0;
  }

  return a.word_id < b.word_id;
}

template <int M, int N>
void OrderlyTreeBuilder<M, N>::UniqueWordList(vector<WordPath>& words) {
  int write_idx = 1;
  WordPath last = words[0];  // TODO: use a reference or pointer here

  auto n = words.size();
  for (int i = 1; i < n; i++) {
    const auto& w = words[i];
    int result = memcmp(w.path.data(), last.path.data(), 2 * M * N);
    if (result != 0) {
      if (i != write_idx) {
        // cout << "uniq move " << i << " -> " << write_idx << endl;
        words[write_idx] = w;
      }
      last = words[write_idx];
      write_idx++;
    } else if (w.word_id != last.word_id) {
      words[write_idx - 1].points += w.points;
      last.word_id = w.word_id;
    }
    // otherwise: drop it
  }
  words.erase(words.begin() + write_idx, words.end());
}

template <unsigned long N>
int PathLength(const array<uint8_t, N>& a) {
  int len = 0;
  for (int i = 0; i < N; i += 2, len++) {
    if (a[i] == '\0') break;
  }
  return len;
}

template <int M, int N>
uint32_t OrderlyTreeBuilder<M, N>::DropDominatedPaths(vector<WordPath>& words) {
  constexpr int kPathBytes = 2 * M * N;
  // Looking for subsets with up to this many fewer pairs keeps the search cheap. A
  // path dominated by a much shorter one is kept, which is safe.
  constexpr int kMaxRemoved = 3;
  sort(words.begin(), words.end(), [](const WordPath& a, const WordPath& b) {
    if (a.word_id != b.word_id) {
      return a.word_id < b.word_id;
    }
    return memcmp(a.path.data(), b.path.data(), kPathBytes) < 0;
  });

  auto path_less = [](const WordPath& w, const array<uint8_t, kPathBytes>& p) {
    return memcmp(w.path.data(), p.data(), kPathBytes) < 0;
  };

  size_t n = words.size();
  size_t write_idx = 0;
  uint32_t num_dropped = 0;
  vector<int> lens;
  vector<bool> drop;
  array<uint8_t, kPathBytes> sub;
  for (size_t g0 = 0; g0 < n;) {
    size_t g1 = g0 + 1;
    while (g1 < n && words[g1].word_id == words[g0].word_id) {
      g1++;
    }
    size_t group_size = g1 - g0;
    lens.resize(group_size);
    drop.assign(group_size, false);
    uint32_t lens_present = 0;
    for (size_t i = 0; i < group_size; i++) {
      lens[i] = PathLength(words[g0 + i].path);
      lens_present |= 1u << lens[i];
    }

    if (std::popcount(lens_present) > 1) {
      int min_len = std::countr_zero(lens_present);
      auto begin = words.begin() + g0;
      auto end = words.begin() + g1;
      for (size_t i = 0; i < group_size; i++) {
        const auto& path = words[g0 + i].path;
        int len = lens[i];
        for (int r = 1; r <= min(len - min_len, kMaxRemoved) && !drop[i]; r++) {
          if (!(lens_present & (1u << (len - r)))) {
            continue;
          }
          // Visit each set of r pairs to remove (Gosper's hack).
          for (uint32_t mask = (1u << r) - 1; mask < (1u << len);) {
            sub.fill(0);
            for (int j = 0, k = 0; j < len; j++) {
              if (!(mask & (1u << j))) {
                sub[2 * k] = path[2 * j];
                sub[2 * k + 1] = path[2 * j + 1];
                k++;
              }
            }
            auto it = lower_bound(begin, end, sub, path_less);
            if (it != end && memcmp(it->path.data(), sub.data(), kPathBytes) == 0) {
              drop[i] = true;
              break;
            }
            uint32_t c = mask & -mask;
            uint32_t next = mask + c;
            mask = (((next ^ mask) >> 2) / c) | next;
          }
        }
      }
    }

    for (size_t i = 0; i < group_size; i++) {
      if (drop[i]) {
        num_dropped++;
      } else {
        if (write_idx != g0 + i) {
          words[write_idx] = words[g0 + i];
        }
        write_idx++;
      }
    }
    g0 = g1;
  }
  words.resize(write_idx);
  return num_dropped;
}

template <int M, int N>
unique_ptr<DedupIndex> OrderlyTreeBuilder<M, N>::BuildDedupIndex(
    const vector<WordPath>& words
) {
  auto start = chrono::high_resolution_clock::now();
  constexpr int kPathBytes = 2 * M * N;
  // With a single-letter cell, a word's paths can have different lengths, and the
  // search for A below would miss some.
  for (int cell = 0; cell < M * N; cell++) {
    if (bd_[cell][0] == '\0' || bd_[cell][1] == '\0') {
      return nullptr;
    }
  }
  const int guard[2] = {split_order_[0], split_order_[1]};
  auto index = make_unique<DedupIndex>(
      guard[0], strlen(bd_[guard[0]]), guard[1], strlen(bd_[guard[1]])
  );

  // Group the paths by word with a counting sort.
  uint32_t max_id = 0;
  for (const auto& w : words) {
    max_id = max(max_id, w.word_id);
  }
  vector<uint32_t> word_start(max_id + 2, 0);
  for (const auto& w : words) {
    word_start[w.word_id + 1]++;
  }
  for (uint32_t id = 0; id <= max_id; id++) {
    word_start[id + 1] += word_start[id];
  }
  vector<uint32_t> by_word(words.size());
  {
    vector<uint32_t> pos(word_start.begin(), word_start.end() - 1);
    for (uint32_t i = 0; i < words.size(); i++) {
      by_word[pos[words[i].word_id]++] = i;
    }
  }

  // A path's core is its pairs without the guard cells. Path A lets B be dropped if
  // A's core is a subset of B's and they agree on any guard cell they both use. Once
  // both guard cells are forced to letters compatible with A and B, A's remaining pairs
  // are a subset of B's. If the cores are equal, the remaining pairs are equal too;
  // then the earlier path is kept. The guard for the entry is A's letters on the guard
  // cells B doesn't use.
  struct Core {
    array<uint8_t, kPathBytes> core;
    uint32_t i;
    int8_t f[2];
    uint8_t len;
  };
  auto core_less = [](const Core& a, const Core& b) {
    int c = memcmp(a.core.data(), b.core.data(), kPathBytes);
    if (c) return c < 0;
    if (a.f[0] != b.f[0]) return a.f[0] < b.f[0];
    if (a.f[1] != b.f[1]) return a.f[1] < b.f[1];
    return a.i < b.i;
  };
  auto core_key_less = [](const Core& a, const array<uint8_t, kPathBytes>& k) {
    return memcmp(a.core.data(), k.data(), kPathBytes) < 0;
  };

  vector<Core> group;
  vector<pair<int8_t, int8_t>> guards;
  array<uint8_t, kPathBytes> key;
  for (uint32_t id = 0; id <= max_id; id++) {
    uint32_t g0 = word_start[id], g1 = word_start[id + 1];
    if (g1 - g0 < 2) {
      continue;
    }
    group.clear();
    bool any_guard = false;
    int word_len = -1;
    for (uint32_t k = g0; k < g1; k++) {
      uint32_t i = by_word[k];
      const auto& p = words[i].path;
      Core c;
      c.core.fill(0);
      c.i = i;
      c.f[0] = c.f[1] = -1;
      int n = 0, full = 0;
      for (int j = 0; j < kPathBytes && p[j]; j += 2, full++) {
        int cell = p[j] - 1;
        if (cell == guard[0]) {
          c.f[0] = p[j + 1] - 1;
        } else if (cell == guard[1]) {
          c.f[1] = p[j + 1] - 1;
        } else {
          c.core[2 * n] = p[j];
          c.core[2 * n + 1] = p[j + 1];
          n++;
        }
      }
      if (word_len >= 0 && full != word_len) {
        throw logic_error("BuildDedupIndex: paths of one word have different lengths");
      }
      word_len = full;
      c.len = n;
      any_guard |= c.f[0] >= 0 || c.f[1] >= 0;
      group.push_back(c);
    }
    if (!any_guard) {
      continue;
    }
    sort(group.begin(), group.end(), core_less);
    // The same path can be found more than once (by visiting its cells in another
    // order). The tree only counts it once.
    group.erase(
        unique(
            group.begin(),
            group.end(),
            [](const Core& a, const Core& b) {
              return a.f[0] == b.f[0] && a.f[1] == b.f[1] && a.core == b.core;
            }
        ),
        group.end()
    );
    // All paths have the same number of cells, so A's core is smaller than B's by r,
    // the number of guard cells A uses and B doesn't. If B uses no guard cell, A and B
    // with equal cores would be the same path.
    for (const Core& b : group) {
      int fb = (b.f[0] >= 0) + (b.f[1] >= 0);
      int max_r = min<int>(b.len, 2 - fb);
      int min_r = fb == 0 ? 1 : 0;
      guards.clear();
      for (int r = min_r; r <= max_r; r++) {
        // Visit each set of r core pairs to remove (Gosper's hack).
        for (uint32_t mask = (1u << r) - 1; mask < (1u << b.len);) {
          key.fill(0);
          for (int j = 0, k = 0; j < b.len; j++) {
            if (!(mask & (1u << j))) {
              key[2 * k] = b.core[2 * j];
              key[2 * k + 1] = b.core[2 * j + 1];
              k++;
            }
          }
          auto it = lower_bound(group.begin(), group.end(), key, core_key_less);
          for (; it != group.end() && it->core == key; ++it) {
            const Core& a = *it;
            if (r == 0 && a.i >= b.i) {
              continue;
            }
            if ((a.f[0] >= 0 && b.f[0] >= 0 && a.f[0] != b.f[0]) ||
                (a.f[1] >= 0 && b.f[1] >= 0 && a.f[1] != b.f[1])) {
              continue;
            }
            pair<int8_t, int8_t> g{
                (int8_t)(b.f[0] >= 0 ? -1 : a.f[0]), (int8_t)(b.f[1] >= 0 ? -1 : a.f[1])
            };
            if (find(guards.begin(), guards.end(), g) == guards.end()) {
              guards.push_back(g);
            }
          }
          if (r == 0) {
            break;
          }
          uint32_t c = mask & -mask;
          uint32_t next = mask + c;
          mask = (((next ^ mask) >> 2) / c) | next;
        }
      }
      if (!guards.empty()) {
        uint32_t path =
            index->AddPath(b.core.data(), b.len, b.f[0], b.f[1], words[b.i].points);
        for (const auto& [x, y] : guards) {
          index->AddEntry(path, x, y);
        }
      }
    }
  }
  index->Finalize(
      chrono::duration<double>(chrono::high_resolution_clock::now() - start).count()
  );
  return index;
}

// Endpoints are _inclusive_; equal ends = 1-element list
template <int M, int N>
SumNode* OrderlyTreeBuilder<M, N>::RangeToSumNode(
    const vector<WordPath>& words, pair<int, int> range, int depth, EvalNodeArena& arena
) {
  int start = range.first;
  int end = range.second;
  int points = 0;
  if (PathLength(words[start].path) == depth) {
    points = words[start].points;
    if (points > kMaxPoints) {
      throw runtime_error("A path has more points than fit in a SumNode");
    }
    ++start;
  }

  size_t range_size = end - start;
  if (range_size == 0 && points <= NUM_INTERNED) {
    return arena.GetCanonicalNode(points);
  }

  const int idx = 2 * depth;
  EqualRange ranges[32];
  const int num_ranges = equal_ranges_into(words, idx, start, end, ranges, 32);

  auto node = arena.NewSumNodeWithCapacity(num_ranges);
  node->bound_ = node->points_ = points;

  uint32_t child_cells = 0;
  for (int i = 0; i < num_ranges; i++) {
    const auto& [cell, range_start, range_end] = ranges[i];
    child_cells |= (1 << (cell - 1));

    auto child =
        RangeToChoiceNode(cell - 1, words, {range_start, range_end}, depth, arena);
    node->children_[i] = child;
    node->bound_ += child->bound_;
  }
  node->child_cells_ = child_cells;
  return node;
}

template <int M, int N>
ChoiceNode* OrderlyTreeBuilder<M, N>::RangeToChoiceNode(
    int cell,
    const vector<WordPath>& words,
    pair<int, int> range,
    int depth,
    EvalNodeArena& arena
) {
  int start = range.first;
  int end = range.second;

  const auto idx = 2 * depth + 1;
  EqualRange ranges[32];
  const int num_ranges = equal_ranges_into(words, idx, start, end, ranges, 32);

  auto node = arena.NewChoiceNodeWithCapacity(num_ranges);
  node->bound_ = 0;
  uint32_t letter_mask = 0;
  for (int i = 0; i < num_ranges; i++) {
    const auto& [letter, range_start, range_end] = ranges[i];
    letter_mask |= (1 << (letter - 1));
    auto child = RangeToSumNode(words, {range_start, range_end}, depth + 1, arena);
    node->children_[i] = child;
    node->bound_ = max(node->bound_, (uint32_t)child->bound_);
    if (range_end - released_to_ >= kReleaseChunk) {
      ReleaseWordsBefore(range_end);
    }
  }
  node->child_letters_ = letter_mask;
  return node;
}

template <int M, int N>
void OrderlyTreeBuilder<M, N>::PrintWordList() {
  int i = 0;
  for (const auto& w : words_) {
    cout << std::setw(3) << (i++) << " [";
    for (int k = 0; k < 2 * M * N; k += 2) {
      if (w.path[k] == '\0') {
        break;
      }
      if (k) cout << ", ";
      cout << "(" << (int)(w.path[k] - 1) << ", " << (int)(w.path[k + 1] - 1) << ")";
    }
    cout << "] (" << (int)w.points << ") ";
    auto t = dict_->FindWordId(w.word_id);
    cout << "(" << Trie::ReverseLookup(dict_, t) << ")" << endl;
  }
}

#endif  // ORDERLY_TREE_BUILDER_H
