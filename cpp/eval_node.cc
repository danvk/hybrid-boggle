#include "eval_node.h"

#include <algorithm>
#include <bit>
#include <cstring>
#include <functional>
#include <limits>
#include <new>
#include <span>
#include <variant>
#include <vector>

#include "constants.h"

using namespace std;

uint32_t SumNode::Points() const {
  uint32_t points = bound_;
  for (int i = 0; i < NumChildren(); i++) points -= kids_->children_[i]->bound_;
  return points;
}

vector<const SumNode*> ChoiceNode::GetChildren() const {
  vector<const SumNode*> out;
  for (int i = 0; i < NumChildren(); i++) out.push_back(&children_[i]);
  return out;
}

map<int, ChoiceNode*> SumNode::GetChildrenMap() const {
  map<int, ChoiceNode*> out;
  int i = 0;
  for (uint32_t m = ChildCells(); m; m &= m - 1) {
    out[std::countr_zero(m)] = kids_->children_[i++];
  }
  return out;
}

void PrintJSONChildren(const SumNode& n) {
  if (n.NumChildren() > 0) {
    cout << ", \"children\": [";
    uint32_t remaining_mask = n.ChildCells();
    int i = 0;
    bool has_commad = false;
    while (remaining_mask) {
      int cell = std::countr_zero(remaining_mask);
      const auto& c = n.kids_->children_[i++];
      if (c) {
        if (!has_commad) {
          has_commad = true;
        } else {
          cout << ", ";
        }
        c->PrintJSON(cell);
      }
      remaining_mask &= remaining_mask - 1;
    }
    cout << "]";
  }
}

void PrintJSONChildren(const ChoiceNode& n) {
  int n_children = n.NumChildren();
  if (n_children) {
    cout << ", \"children\": [";
    bool has_commad = false;
    uint32_t remaining_bits = n.ChildLetters();
    int i = 0;
    while (remaining_bits) {
      int letter = std::countr_zero(remaining_bits);
      const auto& c = n.children_[i++];
      {
        if (!has_commad) {
          has_commad = true;
        } else {
          cout << ", ";
        }
        c.PrintJSON(-1, letter);
      }
      remaining_bits &= remaining_bits - 1;
    }
    cout << "]";
  }
}

void SumNode::PrintJSON(int cell, int letter) const {
  cout << "{\"type\": \"SUM\"";
  cout << ", \"bound\": " << Bound();
  if (Points()) {
    cout << ", \"points\": " << Points();
  }
  if (cell != -1) {
    cout << ", \"cell\": " << cell;
  }
  if (letter != -1) {
    cout << ", \"letter\": " << letter;
  }
  PrintJSONChildren(*this);
  cout << "}";
}

void ChoiceNode::PrintJSON(int cell) const {
  cout << "{\"type\": \"CHOICE\", \"cell\": " << cell;
  cout << ", \"bound\": " << Bound();
  cout << ", \"child_letters\": " << ChildLetters();
  PrintJSONChildren(*this);
  cout << "}";
}

int SumNode::NodeCount() const {
  int count = 1;
  for (int i = 0; i < NumChildren(); i++) count += kids_->children_[i]->NodeCount();
  return count;
}

int ChoiceNode::NodeCount() const {
  int count = 1;
  for (int i = 0; i < NumChildren(); i++) count += children_[i].NodeCount();
  return count;
}

int SumNode::WordCount() const {
  int count = Points() > 0;
  for (int i = 0; i < NumChildren(); i++) count += kids_->children_[i]->WordCount();
  return count;
}

int ChoiceNode::WordCount() const {
  int count = 0;
  for (int i = 0; i < NumChildren(); i++) count += children_[i].WordCount();
  return count;
}

unsigned int SumNode::ScoreWithForces(const vector<int>& forces) const {
  unsigned int score = Points();
  int i = 0;
  for (uint32_t m = ChildCells(); m; m &= m - 1) {
    score += kids_->children_[i++]->ScoreWithForces(std::countr_zero(m), forces);
  }
  return score;
}

unsigned int ChoiceNode::ScoreWithForces(int cell, const vector<int>& forces) const {
  if (forces[cell] >= 0) {
    auto child = GetChildForLetter(forces[cell]);
    return child ? child->ScoreWithForces(forces) : 0;
  }
  unsigned int score = 0;
  for (int i = 0; i < NumChildren(); i++) {
    score = std::max(score, children_[i].ScoreWithForces(forces));
  }
  return score;
}

// How many nodes OrderlyBound pushes between checks of the bound.
const int kPushBlock = 4;

vector<pair<int, string>> SumNode::OrderlyBound(
    int cutoff,
    const vector<string>& cells,
    const vector<int>& split_order,
    const vector<pair<int, int>>& preset_cells
) const {
  const int num_to_split = split_order.size();
  const ChoiceNode* stacks[MAX_CELLS][MAX_STACK_DEPTH];
  int stack_sizes[MAX_CELLS] = {};

  // sums[level][offsets[cell] + letter] is the total bound of the ChoiceNodes on the
  // cell's stack if they all use that letter. A cell can only have one letter, so its
  // largest sum bounds what it can add. This is tighter than adding up the ChoiceNodes'
  // bounds, since those can each use a different letter.
  //
  // The last cells to be split come first, so the cells that haven't been split yet are
  // always a prefix: sums[level][0..ends[level]).
  int sums[MAX_CELLS + 1][MAX_CELLS * 26];
  int offsets[MAX_CELLS] = {};
  int ends[MAX_CELLS + 1];
  ends[num_to_split] = 0;
  for (int i = num_to_split - 1; i >= 0; i--) {
    offsets[split_order[i]] = ends[i + 1];
    ends[i] = ends[i + 1] + cells[split_order[i]].size();
  }
  memset(sums[0], 0, ends[0] * sizeof(int));

  vector<pair<int, int>> choices;
  vector<pair<int, string>> failures;

  auto record_failure = [&](int bound) {
    string board(cells.size(), '.');
    for (const auto& choice : preset_cells) {
      board[choice.first] = cells[choice.first][choice.second];
    }
    for (const auto& choice : choices) {
      board[choice.first] = cells[choice.first][choice.second];
    }
    failures.push_back({bound, board});
  };

  // Returns the total bound of the node's children.
  auto push_children = [&](const SumChildren* node, int* level_sums) -> int {
    int children_bound = 0;
    uint32_t remaining_mask = node->child_cells_;
    int i = 0;
    while (remaining_mask) {
      int cell = std::countr_zero(remaining_mask);
      const ChoiceNode* choice = node->children_[i++];
      auto n = stack_sizes[cell]++;
      assert(n < MAX_STACK_DEPTH);
      stacks[cell][n] = choice;
      children_bound += choice->bound_;

      int* cell_sums = level_sums + offsets[cell];
      uint32_t letters = choice->child_letters_;
      const auto* child = &choice->children_[0];
      while (letters) {
        cell_sums[std::countr_zero(letters)] += (child++)->bound_;
        letters &= letters - 1;
      }
      remaining_mask &= remaining_mask - 1;
    }
    return children_bound;
  };

  auto max_for_cell = [&](int level, int i) {
    return *std::max_element(sums[level] + ends[i + 1], sums[level] + ends[i]);
  };

  // Callers only recurse when bound >= cutoff.
  auto rec = [&](auto&& self, int points, int bound, int level) -> void {
    if (level == num_to_split) {
      record_failure(bound);
      return;
    }

    const int cell = split_order[level];
    const int stack_size = stack_sizes[cell];
    const int num_open = ends[level + 1];
    const int* letter_bounds = sums[level] + num_open;
    const int base_bound = bound - max_for_cell(level, level);

    int base_stack_sizes[MAX_CELLS];
    memcpy(base_stack_sizes, stack_sizes, sizeof(base_stack_sizes));
    int* next_sums = sums[level + 1];
    const int num_letters = cells[cell].size();
    for (int letter = 0; letter < num_letters; ++letter) {
      if (base_bound + letter_bounds[letter] < cutoff) {
        continue;
      }
      memcpy(stack_sizes, base_stack_sizes, sizeof(base_stack_sizes));
      memcpy(next_sums, sums[level], num_open * sizeof(int));
      int next_points = points;

      // Most letters turn out to be below the cutoff once their nodes are pushed. To
      // find out sooner, push the nodes with large bounds first and check after each
      // block.
      const SumNode* nodes[MAX_STACK_DEPTH];
      int num_large = 0;
      int small_start = MAX_STACK_DEPTH;
      const int large_bound = 2 * letter_bounds[letter] / std::max(stack_size, 1);
      for (int i = 0; i < stack_size; i++) {
        const SumNode* child = stacks[cell][i]->GetChildForLetter(letter);
        if (child) {
          nodes[child->bound_ >= large_bound ? num_large++ : --small_start] = child;
        }
      }
      const int num_nodes = num_large + MAX_STACK_DEPTH - small_start;
      std::copy(nodes + small_start, nodes + MAX_STACK_DEPTH, nodes + num_large);

      int unpushed_bound = letter_bounds[letter];
      int next_bound = 0;
      int num_pushed = 0;
      do {
        const int block_end = std::min(num_pushed + kPushBlock, num_nodes);
        for (; num_pushed < block_end; num_pushed++) {
          const SumNode* node = nodes[num_pushed];
          unpushed_bound -= node->bound_;
          next_points += node->bound_ - push_children(node->kids_, next_sums);
        }
        next_bound = next_points + unpushed_bound;
        for (int i = level + 1; i < num_to_split; i++) {
          next_bound += max_for_cell(level + 1, i);
        }
      } while (next_bound >= cutoff && num_pushed < num_nodes);
      if (next_bound >= cutoff) {
        choices.emplace_back(cell, letter);
        self(self, next_points, next_bound, level + 1);
        choices.pop_back();
      }
    }
  };

  const int points = bound_ - push_children(kids_, sums[0]);
  // The root has at most one ChoiceNode per cell, so its bound is already consistent.
  if (bound_ >= cutoff) {
    rec(rec, points, bound_, 0);
  }
  return failures;
}

static ChoiceNode* MergeChoices(
    const ChoiceNode* a, const ChoiceNode* b, EvalNodeArena& arena
);

// b_bound is b's points plus the bounds of its children, bc. ChildPtr points to either
// ChoiceNode*s or the links in another node.
template <typename ChildPtr>
static SumValue MergeSumChildren(
    SumValue a, uint32_t b_cells, ChildPtr bc, uint32_t b_bound, EvalNodeArena& arena
) {
  const uint32_t a_cells = a.kids->child_cells_;
  const uint32_t merged_cells = a_cells | b_cells;
  uint32_t bound = a.bound + b_bound;
  if (!merged_cells) {
    return {arena.NoChildren(), bound};
  }
  auto n = arena.NewNodeWithCapacity<SumChildren>(std::popcount(merged_cells));
  n->child_cells_ = merged_cells;

  int out_i = 0;
  const NodeRef<ChoiceNode>* ac = a.kids->children_;
  uint32_t remaining_bits = merged_cells;
  while (remaining_bits) {
    uint32_t bit = remaining_bits & -remaining_bits;
    const ChoiceNode* merged;
    if ((a_cells & bit) && (b_cells & bit)) {
      const ChoiceNode* a_choice = *ac++;
      const ChoiceNode* b_choice = *bc++;
      merged = MergeChoices(a_choice, b_choice, arena);
      bound += merged->bound_ - a_choice->bound_ - b_choice->bound_;
    } else if (a_cells & bit) {
      merged = *ac++;
    } else {
      merged = *bc++;
    }
    n->children_[out_i++] = merged;
    remaining_bits &= remaining_bits - 1;
  }
  return {n, bound};
}

static SumValue MergeSums(const SumNode& a, const SumNode& b, EvalNodeArena& arena) {
  // A leaf only adds points, so the merged node can share the other one's children.
  if (a.IsLeaf()) return {b.kids_, a.bound_ + b.bound_};
  if (b.IsLeaf()) return {a.kids_, a.bound_ + b.bound_};
  const SumChildren* bk = b.kids_;
  return MergeSumChildren(a.Value(), bk->child_cells_, bk->children_, b.bound_, arena);
}

static ChoiceNode* MergeChoices(
    const ChoiceNode* a, const ChoiceNode* b, EvalNodeArena& arena
) {
  const uint32_t a_letters = a->child_letters_;
  const uint32_t b_letters = b->child_letters_;
  const uint32_t merged_letters = a_letters | b_letters;
  auto n = arena.NewNodeWithCapacity<ChoiceNode>(std::popcount(merged_letters));
  n->child_letters_ = merged_letters;

  uint32_t bound = 0;
  const SumNode* a_child = a->children_;
  const SumNode* b_child = b->children_;
  SumNode* out = n->children_;
  uint32_t remaining_bits = merged_letters;
  while (remaining_bits) {
    uint32_t bit = remaining_bits & -remaining_bits;
    if ((a_letters & bit) && (b_letters & bit)) {
      *out = MergeSums(*a_child++, *b_child++, arena);
    } else if (a_letters & bit) {
      *out = *a_child++;
    } else {
      *out = *b_child++;
    }
    bound = max(bound, out->bound_);
    out++;
    remaining_bits &= remaining_bits - 1;
  }
  n->bound_ = bound;
  return n;
}

const SumNode* SumNode::OrderlyForceCell(
    int cell, int letter, EvalNodeArena& arena
) const {
  if (IsLeaf()) {
    throw runtime_error("tried to force empty cell");
  }
  const uint32_t child_cells = ChildCells();
  const uint32_t other_cells = child_cells & ~(1u << cell);
  const ChoiceNode* others[MAX_CELLS];
  int num_others = 0;
  const ChoiceNode* top_choice = nullptr;
  int i = 0;
  for (uint32_t m = child_cells; m; m &= m - 1) {
    const ChoiceNode* child = kids_->children_[i++];
    if (std::countr_zero(m) == cell) {
      top_choice = child;
    } else {
      others[num_others++] = child;
    }
  }
  if (!top_choice) {
    return this;
  }
  const uint32_t other_bound = bound_ - top_choice->bound_;
  auto child = top_choice->GetChildForLetter(letter);
  if (!child && !other_bound) {
    return nullptr;
  }
  // Without a child, this letter has no words through this cell, but other cells can
  // still score.
  const SumValue value = child ? child->Value() : SumValue{arena.NoChildren(), 0};
  return arena.NewRoot(
      MergeSumChildren(value, other_cells, others, other_bound, arena)
  );
}
