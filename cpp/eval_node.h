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

// Nodes are an 8-byte header followed by 4-byte child links, so they can only be
// aligned to 4 bytes.
#pragma pack(push, 4)

class SumNode {
 public:
  SumNode() : points_(0), bound_(0), child_cells_(0) {}
  ~SumNode() {}

  uint64_t points_ : kPointsBits;
  uint64_t bound_ : kBoundBits;
  uint64_t child_cells_ : kCellBits;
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
  uint32_t Points() const { return points_; }
  uint32_t ChildCells() const { return child_cells_; }
  int NumChildren() const { return std::popcount(child_cells_); }

  vector<pair<int, string>> OrderlyBound(
      int cutoff,
      const vector<string>& cells,
      const vector<int>& split_order,
      const vector<pair<int, int>>& preset_cells
  ) const;

  const SumNode* OrderlyForceCell(int cell, int letter, EvalNodeArena& arena) const;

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
