#include "arena.h"

#include <sys/mman.h>

#include <new>
#include <stdexcept>

#include "eval_node.h"
#include "release_pages.h"

// Address ranges from arenas that are gone. They're reused because, under QEMU, every
// call to mmap in TakeAddressRange leaks about 200 MB.
static vector<char*> spare_ranges;

// Returns EVAL_NODE_ARENA_SIZE bytes of address space, starting at a multiple of that.
static char* TakeAddressRange() {
  if (!spare_ranges.empty()) {
    char* range = spare_ranges.back();
    spare_ranges.pop_back();
    return range;
  }
  // mmap can't align this much, so reserve twice the size and trim both ends.
  void* mapped = mmap(
      nullptr,
      2 * EVAL_NODE_ARENA_SIZE,
      PROT_READ | PROT_WRITE,
      MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE,
      -1,
      0
  );
  if (mapped == MAP_FAILED) {
    throw bad_alloc();
  }
  char* start = static_cast<char*>(mapped);
  uint64_t before = -reinterpret_cast<uintptr_t>(start) % EVAL_NODE_ARENA_SIZE;
  char* range = start + before;
  if (before) {
    munmap(start, before);
  }
  munmap(range + EVAL_NODE_ARENA_SIZE, EVAL_NODE_ARENA_SIZE - before);
  return range;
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
    throw runtime_error("EvalNodeArena: tree is over the 16 GB limit");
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
