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

void SumNode::CopyFrom(SumNode& other) {
  points_ = other.points_;
  bound_ = other.bound_;
}

void ChoiceNode::CopyFrom(ChoiceNode& other) {
  bound_ = other.bound_;
  child_letters_ = other.child_letters_;
}

SumNode* ChoiceNode::GetChildForLetter(int letter) const {
  assert(letter >= 0 && letter < 32);
  if (!(child_letters_ & (1 << letter))) {
    return nullptr;
  }
  uint32_t mask = (1 << letter) - 1;
  int index = std::popcount(child_letters_ & mask);
  return children_[index];
}

vector<ChoiceNode*> SumNode::GetChildren() {
  vector<ChoiceNode*> out;
  int num_children = NumChildren();
  out.reserve(num_children);
  for (int i = 0; i < num_children; i++) {
    out.push_back(children_[i]);
  }
  return out;
}

vector<SumNode*> ChoiceNode::GetChildren() {
  vector<SumNode*> out;
  int n_children = NumChildren();
  out.reserve(n_children);
  for (int i = 0; i < n_children; i++) {
    out.push_back(children_[i]);
  }
  return out;
}

map<int, ChoiceNode*> SumNode::GetChildrenMap() {
  map<int, ChoiceNode*> out;
  uint32_t remaining_mask = child_cells_;
  int i = 0;
  while (remaining_mask) {
    int cell = std::countr_zero(remaining_mask);
    out[cell] = children_[i++];
    remaining_mask &= remaining_mask - 1;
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
      const auto& c = n.children_[i++];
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
      if (c) {
        if (!has_commad) {
          has_commad = true;
        } else {
          cout << ", ";
        }
        c->PrintJSON(-1, letter);
      }
      remaining_bits &= remaining_bits - 1;
    }
    cout << "]";
  }
}

void SumNode::PrintJSON(int cell, int letter) const {
  cout << "{\"type\": \"SUM\"";
  cout << ", \"bound\": " << Bound();
  if (points_) {
    cout << ", \"points\": " << (int)points_;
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
  for (int i = 0; i < NumChildren(); i++) {
    const auto& c = children_[i];
    if (c) count += c->NodeCount();
  }
  return count;
}

int ChoiceNode::NodeCount() const {
  int count = 1;
  int n_children = NumChildren();
  for (int i = 0; i < n_children; i++) {
    const auto& c = children_[i];
    if (c) count += c->NodeCount();
  }
  return count;
}

int SumNode::WordCount() const {
  int count = (points_ > 0) ? 1 : 0;
  for (int i = 0; i < NumChildren(); i++) {
    const auto& c = children_[i];
    if (c) count += c->WordCount();
  }
  return count;
}

int ChoiceNode::WordCount() const {
  int count = 0;
  int n_children = NumChildren();
  for (int i = 0; i < n_children; i++) {
    const auto& c = children_[i];
    if (c) count += c->WordCount();
  }
  return count;
}

unsigned int SumNode::ScoreWithForces(const vector<int>& forces) const {
  unsigned int score = points_;
  uint32_t remaining_mask = child_cells_;
  int i = 0;
  while (remaining_mask) {
    int cell = std::countr_zero(remaining_mask);
    const auto& child = children_[i++];
    if (child) {
      score += child->ScoreWithForces(cell, forces);
    }
    remaining_mask &= remaining_mask - 1;
  }
  return score;
}

unsigned int ChoiceNode::ScoreWithForces(int cell, const vector<int>& forces) const {
  // If this cell is forced, apply the force.
  auto force = forces[cell];
  if (force >= 0) {
    auto child = GetChildForLetter(force);
    if (child) {
      return child->ScoreWithForces(forces);
    }
    return 0;
  }

  // Otherwise, this is the same as regular scoring.
  unsigned int score = 0;
  int n_children = NumChildren();
  for (int i = 0; i < n_children; i++) {
    const auto& child = children_[i];
    if (child) {
      score = std::max(score, child->ScoreWithForces(forces));
    }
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

  auto push_children = [&](const SumNode* node, int* level_sums) {
    uint32_t remaining_mask = node->ChildCells();
    int i = 0;
    while (remaining_mask) {
      int cell = std::countr_zero(remaining_mask);
      const ChoiceNode* choice = node->children_[i++];
      auto n = stack_sizes[cell]++;
      assert(n < MAX_STACK_DEPTH);
      stacks[cell][n] = choice;

      int* cell_sums = level_sums + offsets[cell];
      uint32_t letters = choice->child_letters_;
      const auto* child = &choice->children_[0];
      while (letters) {
        const SumNode* c = *child++;
        if (c) {
          cell_sums[std::countr_zero(letters)] += c->bound_;
        }
        letters &= letters - 1;
      }
      remaining_mask &= remaining_mask - 1;
    }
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
          next_points += node->points_;
          unpushed_bound -= node->bound_;
          push_children(node, next_sums);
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

  push_children(this, sums[0]);
  // The root has at most one ChoiceNode per cell, so its bound is already consistent.
  if (bound_ >= cutoff) {
    rec(rec, points_, bound_, 0);
  }
  return failures;
}

SumNode* merge_orderly_tree(const SumNode* a, const SumNode* b, EvalNodeArena& arena);

ChoiceNode* merge_orderly_choice_children(
    const ChoiceNode* a, const ChoiceNode* b, EvalNodeArena& arena
) {
  const uint32_t a_letters = a->ChildLetters();
  const uint32_t b_letters = b->ChildLetters();
  const uint32_t merged_letters = a_letters | b_letters;
  int num_children = std::popcount(merged_letters);

  auto n = arena.NewNodeWithCapacity<ChoiceNode>(num_children);
  n->child_letters_ = merged_letters;

  uint32_t bound = 0;
  int out_i = 0;
  const NodeRef<SumNode>* a_child = a->children_;
  const NodeRef<SumNode>* b_child = b->children_;
  uint32_t remaining_bits = merged_letters;
  while (remaining_bits) {
    uint32_t bit = remaining_bits & -remaining_bits;
    SumNode* result_child;
    if ((a_letters & bit) && (b_letters & bit)) {
      result_child = merge_orderly_tree(*a_child++, *b_child++, arena);
    } else if (a_letters & bit) {
      result_child = *a_child++;
    } else {
      result_child = *b_child++;
    }

    n->children_[out_i++] = result_child;
    bound = max(bound, result_child->Bound());
    remaining_bits &= remaining_bits - 1;
  }
  assert(out_i == num_children);
  n->bound_ = bound;

  return n;
}

// b_bound is b_points plus the bounds of the bc children. The merged node's bound is
// computed from a's and b's bounds, so children taken from only one side are never
// read. ChildPtr points to either ChoiceNode*s or the links in another node.
template <typename ChildPtr>
SumNode* merge_orderly_tree_children(
    const SumNode* a,
    uint32_t b_child_cells,
    ChildPtr bc,
    int b_points,
    int b_bound,
    EvalNodeArena& arena
) {
  const uint32_t a_child_cells = a->ChildCells();
  uint32_t merged_child_cells = a_child_cells | b_child_cells;
  int num_children = std::popcount(merged_child_cells);

  auto new_points = a->points_ + b_points;
  if (num_children == 0 && new_points >= 1 && new_points <= NUM_INTERNED) {
    return arena.GetCanonicalNode(new_points);
  }

  auto n = arena.NewNodeWithCapacity<SumNode>(num_children);
  n->points_ = new_points;
  n->child_cells_ = merged_child_cells;

  int bound = a->bound_ + b_bound;
  int out_i = 0;
  const NodeRef<ChoiceNode>* ac = a->children_;
  uint32_t remaining_bits = merged_child_cells;
  while (remaining_bits) {
    uint32_t bit = remaining_bits & -remaining_bits;
    ChoiceNode* merged;
    if ((a_child_cells & bit) && (b_child_cells & bit)) {
      const ChoiceNode* a_choice = *ac++;
      const ChoiceNode* b_choice = *bc++;
      merged = merge_orderly_choice_children(a_choice, b_choice, arena);
      bound += merged->bound_ - a_choice->bound_ - b_choice->bound_;
    } else if (a_child_cells & bit) {
      merged = *ac++;
    } else {
      merged = *bc++;
    }
    n->children_[out_i++] = merged;
    remaining_bits &= remaining_bits - 1;
  }
  assert(out_i == num_children);
  n->bound_ = bound;

  return n;
}

SumNode* merge_orderly_tree(const SumNode* a, const SumNode* b, EvalNodeArena& arena) {
  return merge_orderly_tree_children(
      a, b->ChildCells(), b->children_, b->points_, b->bound_, arena
  );
}

void SumNode::SetChildren(uint32_t child_cells, std::span<ChoiceNode* const> children) {
  child_cells_ = child_cells;
  int num_children = NumChildren();
  assert(children.size() == num_children);
  std::copy(children.begin(), children.end(), children_);
}

const SumNode* SumNode::OrderlyForceCell(
    int cell, int letter, EvalNodeArena& arena
) const {
  if (NumChildren() == 0) {
    throw runtime_error("tried to force empty cell");
  }

  uint32_t non_cell_child_cells = child_cells_ & (~(1u << cell));
  ChoiceNode* non_cell_children[MAX_CELLS];
  int non_cell_children_count = 0;

  const ChoiceNode* top_choice = NULL;
  uint32_t remaining_mask = child_cells_;
  int child_idx = 0;
  while (remaining_mask) {
    int child_cell = std::countr_zero(remaining_mask);
    ChoiceNode* child = children_[child_idx++];
    if (child_cell == cell) {
      top_choice = child;
    } else {
      non_cell_children[non_cell_children_count++] = child;
    }
    remaining_mask &= remaining_mask - 1;
  }

  if (!top_choice) {
    return this;
  }

  auto child = top_choice->GetChildForLetter(letter);
  if (child) {
    return merge_orderly_tree_children(
        child,
        non_cell_child_cells,
        non_cell_children,
        points_,
        bound_ - top_choice->bound_,
        arena
    );
  }

  // This letter has no words through this cell, but other cells can still score.
  int other_bound = 0;
  for (int i = 0; i < non_cell_children_count; ++i) {
    auto c = non_cell_children[i];
    if (c) {
      other_bound += c->Bound();
    }
  }
  if (other_bound > 0 || points_ > 0) {
    auto point_node = arena.NewSumNodeWithCapacity(non_cell_children_count);
    point_node->points_ = points_;
    point_node->bound_ = points_ + other_bound;
    vector<ChoiceNode*> tmp(
        non_cell_children, non_cell_children + non_cell_children_count
    );
    point_node->SetChildren(non_cell_child_cells, tmp);
    return point_node;
  }
  return nullptr;
}

void SumNode::SetBoundsForTesting() {
  bound_ = points_;
  for (int i = 0; i < NumChildren(); i++) {
    auto& c = children_[i];
    c->SetBoundsForTesting();
    bound_ += c->Bound();
  }
}

void ChoiceNode::SetBoundsForTesting() {
  bound_ = 0;
  auto children = GetChildren();
  for (auto& c : children) {
    c->SetBoundsForTesting();
    bound_ = max(bound_, c->Bound());
  }
}
