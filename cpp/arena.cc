#include "arena.h"

#include <sys/mman.h>

#include <new>
#include <stdexcept>

#include "eval_node.h"
#include "release_pages.h"

// Address ranges from arenas that are gone. Under QEMU, every new reservation of this
// size leaks tens of megabytes, so they're reused.
static vector<char*> spare_ranges;

static char* TakeAddressRange() {
  if (!spare_ranges.empty()) {
    char* range = spare_ranges.back();
    spare_ranges.pop_back();
    return range;
  }
  void* range = mmap(
      nullptr,
      EVAL_NODE_ARENA_SIZE,
      PROT_READ | PROT_WRITE,
      MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE,
      -1,
      0
  );
  if (range == MAP_FAILED) {
    throw bad_alloc();
  }
  return static_cast<char*>(range);
}

EvalNodeArena::EvalNodeArena()
    : base_(TakeAddressRange()), num_nodes_(0), tip_(0), allocated_(0) {
  canonical_nodes_.resize(NUM_INTERNED);
  for (int i = 0; i < NUM_INTERNED; i++) {
    canonical_nodes_[i] = NewSumNodeWithCapacity(0);
    canonical_nodes_[i]->points_ = i + 1;
    canonical_nodes_[i]->bound_ = i + 1;
  }
}

EvalNodeArena::~EvalNodeArena() {
  ReleasePages(base_, base_ + allocated_);
  spare_ranges.push_back(base_);
}

unique_ptr<EvalNodeArena> create_eval_node_arena() {
  return unique_ptr<EvalNodeArena>(new EvalNodeArena);
}

void EvalNodeArena::Grow() {
  if (tip_ > EVAL_NODE_ARENA_SIZE) {
    throw runtime_error("EvalNodeArena: out of address space");
  }
  while (allocated_ < tip_) {
    allocated_ += EVAL_NODE_ARENA_CHUNK;
  }
}

SumNode* EvalNodeArena::NewSumNodeWithCapacity(uint8_t capacity) {
  return NewNodeWithCapacity<SumNode>(capacity);
}

ChoiceNode* EvalNodeArena::NewChoiceNodeWithCapacity(uint8_t capacity) {
  return NewNodeWithCapacity<ChoiceNode>(capacity);
}

SumNode* EvalNodeArena::NewRootNodeWithCapacity(uint8_t capacity) {
  auto root = NewSumNodeWithCapacity(capacity);
  root->points_ = 0;
  root->bound_ = 0;
  return root;
}
