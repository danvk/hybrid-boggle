#ifndef DEDUP_INDEX_H
#define DEDUP_INDEX_H

#include <algorithm>
#include <array>
#include <bit>
#include <chrono>
#include <cstring>
#include <stdexcept>
#include <vector>

#include "arena.h"
#include "constants.h"
#include "eval_node.h"

using namespace std;

/**
 * Word paths that can be dropped once the first two cells in the split order are
 * forced.
 *
 * Once some cells are forced, a path B of a word can be dropped if another path A of
 * the same word uses a subset of B's remaining (cell, letter) pairs: any board with B
 * also has A, and the word only scores once. (If the remaining pairs are equal, one of
 * the two is kept.) Forcing doesn't drop these paths on its own, but building a tree
 * with those cells fixed and dedup=true does.
 *
 * The index is built once from the class's full list of word paths. Each entry says
 * "drop path B once these guard letters are forced." Subtract() removes the paths whose
 * guards have just been satisfied from a forced tree, without rebuilding it. The result
 * has the same bound as a tree built from scratch with dedup.
 *
 * The guard cells are the first two cells in the split order with more than one letter.
 * Subtract(tree, l0, -1) applies to the tree forced to cell0=l0. Subtract(tree, l0, l1)
 * applies to that result after it has been forced to cell1=l1.
 */
class DedupIndex {
 public:
  DedupIndex(int cell0, int num_letters0, int cell1, int num_letters1)
      : cells_{cell0, cell1},
        num_letters_{num_letters0, num_letters1},
        stamp_(0),
        build_s_(0),
        subtract_s_(0),
        num_subtracted_(0) {
    path_offsets_.push_back(0);
  }

  int Cell(int i) const { return cells_[i]; }
  uint64_t NumPaths() const { return points_.size(); }
  uint64_t NumEntries() const { return entry_paths_.size(); }
  uint64_t Bytes() const {
    return path_data_.capacity() + path_offsets_.capacity() * 4 +
           points_.capacity() * 2 + guard_letters_.capacity() * 2 +
           entry_offsets_.capacity() * 4 + entry_paths_.capacity() * 4 +
           mark_.capacity() * 4;
  }
  double BuildSecs() const { return build_s_; }
  double SubtractSecs() const { return subtract_s_; }
  uint64_t NumSubtracted() const { return num_subtracted_; }

  // l1 = -1 means only cell0 has been forced.
  const SumNode* Subtract(const SumNode* tree, int l0, int l1, EvalNodeArena& arena);

  // Building the index. Pairs are (cell + 1, letter + 1), in split order, with the
  // guard cells removed. b0 and b1 are the path's letters on the guard cells, or -1.
  uint32_t AddPath(const uint8_t* core, int core_pairs, int b0, int b1, int points);
  void AddEntry(uint32_t path, int g0, int g1);
  void Finalize(double build_s);

 private:
  int cells_[2];
  int num_letters_[2];

  // For each path: its core pairs, points and letters on the guard cells (+1, 0=none).
  vector<uint8_t> path_data_;
  vector<uint32_t> path_offsets_;
  vector<uint16_t> points_;
  vector<array<uint8_t, 2>> guard_letters_;

  // Entries, grouped by guard: entry_paths_[entry_offsets_[k]:entry_offsets_[k+1]]
  // are the paths that can be dropped once the guard with key k is forced.
  vector<pair<uint32_t, uint32_t>> pending_;  // (key, path), only while building
  vector<uint32_t> entry_offsets_;
  vector<uint32_t> entry_paths_;

  vector<uint32_t> mark_;
  uint32_t stamp_;

  double build_s_;
  double subtract_s_;
  uint64_t num_subtracted_;

  int Key(int g0, int g1) const { return (g0 + 1) * (num_letters_[1] + 1) + (g1 + 1); }
  void NextStamp();

  struct Drop {
    array<uint8_t, 2 * MAX_CELLS + 2> path;
    uint16_t points;
  };
  SumNode* SubtractSum(
      const SumNode* t, const Drop* begin, const Drop* end, int depth, EvalNodeArena& a
  );
  ChoiceNode* SubtractChoice(
      const ChoiceNode* c,
      const Drop* begin,
      const Drop* end,
      int depth,
      EvalNodeArena& a
  );
};

inline uint32_t DedupIndex::AddPath(
    const uint8_t* core, int core_pairs, int b0, int b1, int points
) {
  path_data_.insert(path_data_.end(), core, core + 2 * core_pairs);
  path_offsets_.push_back(path_data_.size());
  points_.push_back(points);
  guard_letters_.push_back({(uint8_t)(b0 + 1), (uint8_t)(b1 + 1)});
  return points_.size() - 1;
}

inline void DedupIndex::AddEntry(uint32_t path, int g0, int g1) {
  pending_.emplace_back(Key(g0, g1), path);
}

inline void DedupIndex::Finalize(double build_s) {
  int num_keys = (num_letters_[0] + 1) * (num_letters_[1] + 1);
  entry_offsets_.assign(num_keys + 1, 0);
  for (const auto& [key, path] : pending_) {
    entry_offsets_[key + 1]++;
  }
  for (int k = 0; k < num_keys; k++) {
    entry_offsets_[k + 1] += entry_offsets_[k];
  }
  entry_paths_.resize(pending_.size());
  vector<uint32_t> pos(entry_offsets_.begin(), entry_offsets_.end() - 1);
  for (const auto& [key, path] : pending_) {
    entry_paths_[pos[key]++] = path;
  }
  pending_.clear();
  pending_.shrink_to_fit();
  path_data_.shrink_to_fit();
  path_offsets_.shrink_to_fit();
  points_.shrink_to_fit();
  guard_letters_.shrink_to_fit();
  mark_.assign(points_.size(), 0);
  build_s_ = build_s;
}

inline void DedupIndex::NextStamp() {
  if (++stamp_ == 0) {
    fill(mark_.begin(), mark_.end(), 0);
    stamp_ = 1;
  }
}

inline const SumNode* DedupIndex::Subtract(
    const SumNode* tree, int l0, int l1, EvalNodeArena& arena
) {
  auto start = chrono::high_resolution_clock::now();
  NextStamp();
  vector<uint32_t> drops;
  // Marks paths whose guard is satisfied; collects them if collect is set.
  auto visit = [&](int g0, int g1, bool collect) {
    int key = Key(g0, g1);
    for (uint32_t i = entry_offsets_[key]; i < entry_offsets_[key + 1]; i++) {
      uint32_t p = entry_paths_[i];
      if (mark_[p] == stamp_) {
        continue;
      }
      const auto& b = guard_letters_[p];
      if ((b[0] && b[0] != l0 + 1) || (l1 >= 0 && b[1] && b[1] != l1 + 1)) {
        continue;
      }
      mark_[p] = stamp_;
      if (collect) {
        drops.push_back(p);
      }
    }
  };
  // Depth 1 drops paths whose guard only involves cell0. At depth 2, those have already
  // been dropped, so only paths with a guard on cell1 are new.
  bool depth2 = l1 >= 0;
  visit(l0, -1, !depth2);
  visit(-1, -1, !depth2);
  if (depth2) {
    visit(-1, l1, true);
    visit(l0, l1, true);
  }
  if (drops.empty()) {
    return tree;
  }

  vector<Drop> paths(drops.size());
  for (size_t i = 0; i < drops.size(); i++) {
    uint32_t p = drops[i];
    auto& d = paths[i];
    d.path.fill(0);
    int k = 0;
    // The pair for cell1 comes before all others in split order.
    if (!depth2 && guard_letters_[p][1]) {
      d.path[k++] = cells_[1] + 1;
      d.path[k++] = guard_letters_[p][1];
    }
    memcpy(
        &d.path[k],
        &path_data_[path_offsets_[p]],
        path_offsets_[p + 1] - path_offsets_[p]
    );
    d.points = points_[p];
  }
  sort(paths.begin(), paths.end(), [](const Drop& a, const Drop& b) {
    return memcmp(a.path.data(), b.path.data(), a.path.size()) < 0;
  });
  num_subtracted_ += paths.size();

  const SumNode* result =
      SubtractSum(tree, paths.data(), paths.data() + paths.size(), 0, arena);
  subtract_s_ +=
      chrono::duration<double>(chrono::high_resolution_clock::now() - start).count();
  return result;
}

inline SumNode* DedupIndex::SubtractSum(
    const SumNode* t,
    const Drop* begin,
    const Drop* end,
    int depth,
    EvalNodeArena& arena
) {
  const int idx = 2 * depth;
  int points = t->points_;
  while (begin < end && begin->path[idx] == 0) {
    points -= begin->points;
    begin++;
  }
  if (points < 0) {
    throw runtime_error("DedupIndex: subtracted more points than a node has");
  }

  int num_children = t->NumChildren();
  ChoiceNode* children[MAX_CELLS];
  memcpy(children, t->children_, num_children * sizeof(ChoiceNode*));
  uint32_t child_cells = t->child_cells_;
  for (const Drop* range_start = begin; range_start < end;) {
    int cell = range_start->path[idx] - 1;
    const Drop* range_end = range_start + 1;
    while (range_end < end && range_end->path[idx] == cell + 1) {
      range_end++;
    }
    if (!(t->child_cells_ & (1u << cell))) {
      throw runtime_error("DedupIndex: path not found in tree");
    }
    int i = popcount(t->child_cells_ & ((1u << cell) - 1));
    children[i] = SubtractChoice(t->children_[i], range_start, range_end, depth, arena);
    if (!children[i]) {
      child_cells &= ~(1u << cell);
    }
    range_start = range_end;
  }

  int num_out = popcount(child_cells);
  if (num_out == 0) {
    if (points == 0) {
      return nullptr;
    }
    if (points <= NUM_INTERNED) {
      return arena.GetCanonicalNode(points);
    }
  }
  auto n = arena.NewSumNodeWithCapacity(num_out);
  n->points_ = points;
  n->child_cells_ = child_cells;
  uint32_t bound = points;
  int out = 0;
  for (int i = 0; i < num_children; i++) {
    if (children[i]) {
      n->children_[out++] = children[i];
      bound += children[i]->bound_;
    }
  }
  n->bound_ = bound;
  return n;
}

inline ChoiceNode* DedupIndex::SubtractChoice(
    const ChoiceNode* c,
    const Drop* begin,
    const Drop* end,
    int depth,
    EvalNodeArena& arena
) {
  const int idx = 2 * depth + 1;
  int num_children = c->NumChildren();
  SumNode* children[32];
  memcpy(children, c->children_, num_children * sizeof(SumNode*));
  uint32_t child_letters = c->child_letters_;
  for (const Drop* range_start = begin; range_start < end;) {
    int letter = range_start->path[idx] - 1;
    const Drop* range_end = range_start + 1;
    while (range_end < end && range_end->path[idx] == letter + 1) {
      range_end++;
    }
    if (!(c->child_letters_ & (1u << letter))) {
      throw runtime_error("DedupIndex: path not found in tree");
    }
    int i = popcount(c->child_letters_ & ((1u << letter) - 1));
    children[i] =
        SubtractSum(c->children_[i], range_start, range_end, depth + 1, arena);
    if (!children[i]) {
      child_letters &= ~(1u << letter);
    }
    range_start = range_end;
  }

  int num_out = popcount(child_letters);
  if (num_out == 0) {
    return nullptr;
  }
  auto n = arena.NewChoiceNodeWithCapacity(num_out);
  n->child_letters_ = child_letters;
  uint32_t bound = 0;
  int out = 0;
  for (int i = 0; i < num_children; i++) {
    if (children[i]) {
      n->children_[out++] = children[i];
      bound = max(bound, (uint32_t)children[i]->bound_);
    }
  }
  n->bound_ = bound;
  return n;
}

#endif  // DEDUP_INDEX_H
