#ifndef EVAL_NODE_H
#define EVAL_NODE_H

#include <limits.h>

#include <cassert>
#include <iostream>
#include <map>
#include <memory>
#include <span>
#include <unordered_map>
#include <variant>
#include <vector>

#include "arena.h"
#include "constants.h"
#include "node_ref.h"
#include "word_sets.h"

using namespace std;

class EvalNodeArena;

// Nodes are an 8-byte header followed by 4-byte child links, so they can only be
// aligned to 4 bytes.
#pragma pack(push, 4)

constexpr int BOUND_BITS = 19;
constexpr uint32_t MAX_BOUND = (1 << BOUND_BITS) - 1;

class SumNode {
 public:
  SumNode() : words_(0), bound_(0), child_cells_(0) {}
  ~SumNode() {}

  // The words that end at _this_ node, not its children. If the arena uses word sets,
  // this is the number of a set. Otherwise it's just their points.
  uint64_t words_ : WORD_SET_BITS;
  uint64_t bound_ : BOUND_BITS;
  uint64_t child_cells_ : MAX_CELLS;
  NodeRef<ChoiceNode> children_[];

  void PrintJSON(int cell, int letter) const;

  // Shallow copy -- excludes children
  void CopyFrom(SumNode& other);

  // Must have forces.size() == M * N; set forces[i] = -1 to not force a cell.
  unsigned int ScoreWithForces(const vector<int>& forces) const;

  void SetChildren(uint32_t child_cells, std::span<ChoiceNode* const> children);

  int NodeCount() const;
  int WordCount() const;
  uint32_t Bound() const { return bound_; }
  uint32_t Points() const {
    const WordSets* word_sets = EvalNodeArena::WordSetsForNode(this);
    return word_sets ? word_sets->Points(words_) : words_;
  }
  uint32_t ChildCells() const { return child_cells_; }
  int NumChildren() const { return std::popcount(child_cells_); }

  vector<pair<int, string>> OrderlyBound(
      int cutoff,
      const vector<string>& cells,
      const vector<int>& split_order,
      const vector<pair<int, int>>& preset_cells
  ) const;

  const SumNode* OrderlyForceCell(int cell, int letter, EvalNodeArena& arena) const;

  /**
   * Force a cell, and leave out words that this makes redundant. This gives a lower
   * bound than OrderlyForceCell, but takes longer. The tree has to use word sets.
   *
   * A word only scores once. So if it has two paths, and one of them needs everything
   * that the other does and more, then we can drop the longer one: any board that has
   * it also has the shorter one. Two facts make these cheap to find while merging:
   *
   * - Only paths through the cell that was just forced can make another path redundant
   *   that wasn't already. Those are one side of the merge.
   * - A word's paths all use the same letters. So if one needs an extra cell, that cell
   *   has to have a letter that's already been forced.
   *
   * This only looks for paths that need one extra cell, which is nearly all of them.
   *
   * split_order has the cells that come after this one. preset_cells has the cells that
   * have already been forced.
   */
  const SumNode* DedupForceCell(
      int cell,
      int letter,
      const vector<string>& cells,
      const vector<int>& split_order,
      const vector<pair<int, int>>& preset_cells,
      EvalNodeArena& arena
  ) const;

  vector<ChoiceNode*> GetChildren();
  map<int, ChoiceNode*> GetChildrenMap();
  void SetBoundsForTesting();

 private:
};

class ChoiceNode {
 public:
  ChoiceNode() : bound_(0), child_letters_(0) {}
  ~ChoiceNode() {}

  uint32_t bound_;
  uint32_t child_letters_;
  NodeRef<SumNode> children_[];

  int NumChildren() const { return std::popcount(child_letters_); }
  uint32_t Bound() const { return bound_; }
  uint32_t ChildLetters() const { return child_letters_; }

  void PrintJSON(int cell) const;

  // Shallow copy -- excludes children
  void CopyFrom(ChoiceNode& other);

  unsigned int ScoreWithForces(int cell, const vector<int>& forces) const;

  int NodeCount() const;
  int WordCount() const;
  vector<SumNode*> GetChildren();

  // Find child SumNode for given letter using popcount on child_letters_ bitmask
  SumNode* GetChildForLetter(int letter) const;
  void SetBoundsForTesting();

 private:
};

#pragma pack(pop)

static_assert(sizeof(SumNode) == 8 && alignof(SumNode) == 4);
static_assert(sizeof(ChoiceNode) == 8 && alignof(ChoiceNode) == 4);

#endif  // EVAL_NODE_H
