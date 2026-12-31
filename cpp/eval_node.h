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

using namespace std;

class EvalNodeArena;

// Everything here is made of 4-byte fields and only gets 4-byte alignment.
#pragma pack(push, 4)

// The children of a SumNode.
class SumChildren {
 public:
  uint32_t child_cells_ = 0;
  NodeRef<ChoiceNode> children_[];
  int Count() const { return std::popcount(child_cells_); }
};

// The contents of a SumNode, for use outside of an arena.
struct SumValue {
  const SumChildren* kids;
  uint32_t bound;
};

// SumNodes are stored inside their parent ChoiceNode, so reading one's bound doesn't
// take another cache miss. Its points are what's left of the bound after subtracting
// its children's bounds.
class SumNode {
 public:
  NodeRef<SumChildren> kids_;
  uint32_t bound_;

  SumNode& operator=(const SumNode&) = default;
  SumNode& operator=(SumValue v) {
    kids_ = v.kids;
    bound_ = v.bound;
    return *this;
  }
  SumValue Value() const { return {kids_, bound_}; }
  // EvalNodeArena starts with an empty SumChildren, which every leaf uses.
  bool IsLeaf() const { return kids_.IsFirst(); }

  void PrintJSON(int cell, int letter) const;
  // Must have forces.size() == M * N; set forces[i] = -1 to not force a cell.
  unsigned int ScoreWithForces(const vector<int>& forces) const;
  int NodeCount() const;
  int WordCount() const;
  uint32_t Bound() const { return bound_; }
  uint32_t Points() const;
  uint32_t ChildCells() const { return kids_->child_cells_; }
  int NumChildren() const { return kids_->Count(); }

  vector<pair<int, string>> OrderlyBound(
      int cutoff,
      const vector<string>& cells,
      const vector<int>& split_order,
      const vector<pair<int, int>>& preset_cells
  ) const;

  const SumNode* OrderlyForceCell(int cell, int letter, EvalNodeArena& arena) const;
  map<int, ChoiceNode*> GetChildrenMap() const;
};

class ChoiceNode {
 public:
  uint32_t bound_ = 0;
  uint32_t child_letters_ = 0;
  SumNode children_[];

  int NumChildren() const { return std::popcount(child_letters_); }
  uint32_t Bound() const { return bound_; }
  uint32_t ChildLetters() const { return child_letters_; }
  void PrintJSON(int cell) const;
  unsigned int ScoreWithForces(int cell, const vector<int>& forces) const;
  int NodeCount() const;
  int WordCount() const;
  vector<const SumNode*> GetChildren() const;
  const SumNode* GetChildForLetter(int letter) const {
    const uint32_t bit = 1u << letter;
    if (!(child_letters_ & bit)) return nullptr;
    return &children_[std::popcount(child_letters_ & (bit - 1))];
  }
};

#pragma pack(pop)

static_assert(sizeof(SumChildren) == 4);
static_assert(sizeof(SumNode) == 8 && alignof(SumNode) == 4);
static_assert(sizeof(ChoiceNode) == 8 && alignof(ChoiceNode) == 4);

#endif  // EVAL_NODE_H
