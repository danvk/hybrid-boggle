#ifndef ARENA_H
#define ARENA_H

#include <limits.h>

#include <cassert>
#include <iostream>
#include <map>
#include <memory>
#include <unordered_map>
#include <variant>
#include <vector>

#include "node_ref.h"

using namespace std;

class ChoiceNode;
class SumNode;

// Address space for each arena. Only the part that's been written takes up memory.
const uint64_t EVAL_NODE_ARENA_SIZE = NODE_REF_RANGE;
// Granularity of BytesAllocated().
const uint64_t EVAL_NODE_ARENA_CHUNK = 64 << 20;

constexpr int NUM_INTERNED = 128;

// Nodes live in a single address range because that's what NodeRef needs. This limits a
// tree, along with everything that's forced from it, to 16 GB.
class EvalNodeArena {
 public:
  EvalNodeArena();
  ~EvalNodeArena();
  EvalNodeArena(const EvalNodeArena&) = delete;
  EvalNodeArena& operator=(const EvalNodeArena&) = delete;

  uint64_t NumNodes() { return num_nodes_; }
  uint64_t BytesAllocated() { return allocated_; }

  uint64_t SaveLevel() { return tip_; }
  void ResetLevel(uint64_t level) {
    assert(level <= tip_);
    tip_ = level;
  }

  template <typename T>
  T* NewNodeWithCapacity(uint8_t capacity);

  SumNode* NewSumNodeWithCapacity(uint8_t capacity);
  ChoiceNode* NewChoiceNodeWithCapacity(uint8_t capacity);

  SumNode* GetCanonicalNode(int points) {
    assert(points >= 1 && points <= NUM_INTERNED);
    return canonical_nodes_[points - 1];
  }

  // For testing
  SumNode* NewRootNodeWithCapacity(uint8_t capacity);

 private:
  void Grow();
  char* base_;
  uint64_t num_nodes_;
  uint64_t tip_;
  uint64_t allocated_;  // the highest that tip_ has been, rounded up to a whole chunk
  vector<SumNode*> canonical_nodes_;
};

unique_ptr<EvalNodeArena> create_eval_node_arena();

template <typename T>
T* EvalNodeArena::NewNodeWithCapacity(uint8_t capacity) {
  num_nodes_++;
  char* buf = base_ + tip_;
  tip_ += sizeof(T) + capacity * sizeof(T::children_[0]);
  if (tip_ > allocated_) {
    Grow();
  }
  return new (buf) T;
}

#endif
