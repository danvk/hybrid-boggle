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
#include "word_sets.h"

using namespace std;

class ChoiceNode;
class SumNode;

// Address space for each arena. Only the part that's been written takes up memory.
const uint64_t EVAL_NODE_ARENA_SIZE = NODE_REF_RANGE;
// Granularity of BytesAllocated().
const uint64_t EVAL_NODE_ARENA_CHUNK = 64 << 20;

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

  struct Level {
    uint64_t tip;
    WordSets::Level word_sets;
  };
  Level SaveLevel() const {
    return {tip_, word_sets_ ? word_sets_->SaveLevel() : WordSets::Level{}};
  }
  void ResetLevel(const Level& level) {
    assert(level.tip <= tip_);
    tip_ = level.tip;
    if (word_sets_) {
      word_sets_->ResetLevel(level.word_sets);
    }
  }

  // Make SumNodes in this arena store the number of a set of words, instead of a number
  // of points. This has to be called before there are any nodes.
  WordSets& UseWordSets();
  // Null if SumNodes store points.
  WordSets* GetWordSets() const { return word_sets_.get(); }
  bool HasWordSets() const { return word_sets_ != nullptr; }
  uint32_t MaxWordSets() const { return word_sets_ ? word_sets_->MaxCount() : 0; }
  // The WordSets of the arena that a node is in.
  static const WordSets* WordSetsForNode(const SumNode* node) {
    uintptr_t arena = reinterpret_cast<uintptr_t>(node) & ~(EVAL_NODE_ARENA_SIZE - 1);
    return *reinterpret_cast<const WordSets* const*>(arena);
  }

  template <typename T>
  T* NewNodeWithCapacity(uint8_t capacity);

  SumNode* NewSumNodeWithCapacity(uint8_t capacity);
  ChoiceNode* NewChoiceNodeWithCapacity(uint8_t capacity);

  // The node with these words_ and no children. There's only one for each value. It has
  // a place set aside for it, so this doesn't use any more memory.
  SumNode* GetLeaf(uint32_t words);

  // For testing
  SumNode* NewRootNodeWithCapacity(uint8_t capacity);

 private:
  void Grow();
  void SetWordSets(unique_ptr<WordSets> word_sets);
  // This starts with a pointer to word_sets_, followed by the leaves.
  char* base_;
  uint64_t num_nodes_;
  uint64_t tip_;
  uint64_t allocated_;  // the highest that tip_ has been, rounded up to a whole chunk
  unique_ptr<WordSets> word_sets_;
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
