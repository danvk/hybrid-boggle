#include "arena.h"

#include <sys/mman.h>

#include <new>
#include <stdexcept>

#include "eval_node.h"
#include "release_pages.h"

// Address ranges from arenas that are gone. They're reused because, under QEMU, every
// call to mmap in TakeAddressRange leaks about 200 MB.
static vector<char*> spare_ranges;
// Likewise, though these are only worth keeping because they're large.
static vector<unique_ptr<WordSets>> spare_word_sets;

constexpr uint64_t FIRST_LEAF = sizeof(WordSets*);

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
  tip_ = FIRST_LEAF + MAX_WORD_SETS * sizeof(SumNode);
  Grow();
  SetWordSets(nullptr);
}

EvalNodeArena::~EvalNodeArena() {
  ReleasePages(base_, base_ + allocated_);
  spare_ranges.push_back(base_);
  if (word_sets_) {
    spare_word_sets.push_back(std::move(word_sets_));
  }
}

void EvalNodeArena::SetWordSets(unique_ptr<WordSets> word_sets) {
  word_sets_ = std::move(word_sets);
  *reinterpret_cast<WordSets**>(base_) = word_sets_.get();
}

WordSets& EvalNodeArena::UseWordSets() {
  if (num_nodes_ || word_sets_) {
    throw runtime_error("EvalNodeArena: UseWordSets needs a new arena");
  }
  if (spare_word_sets.empty()) {
    SetWordSets(make_unique<WordSets>());
  } else {
    SetWordSets(std::move(spare_word_sets.back()));
    spare_word_sets.pop_back();
    word_sets_->Clear();
  }
  return *word_sets_;
}

SumNode* EvalNodeArena::GetLeaf(uint32_t words) {
  assert(words < MAX_WORD_SETS);
  auto leaf = reinterpret_cast<SumNode*>(base_ + FIRST_LEAF + words * sizeof(SumNode));
  const uint32_t points = word_sets_ ? word_sets_->Points(words) : words;
  // A set's number can be used again, so a leaf that was here before may be out of
  // date.
  if (leaf->words_ != words || leaf->bound_ != points) {
    new (leaf) SumNode;
    leaf->words_ = words;
    leaf->bound_ = points;
  }
  return leaf;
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
  root->words_ = 0;
  root->bound_ = 0;
  return root;
}
