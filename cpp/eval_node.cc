#include "eval_node.h"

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

// Push node's children onto the per-cell stacks. Reads only the node, not its children.
inline void push_children(
    const SumNode* node,
    const ChoiceNode* stacks[MAX_CELLS][MAX_STACK_DEPTH],
    int stack_sizes[MAX_CELLS]
) {
  uint32_t remaining_mask = node->ChildCells();
  int i = 0;
  while (remaining_mask) {
    int cell = std::countr_zero(remaining_mask);
    auto n = stack_sizes[cell]++;
    assert(n < MAX_STACK_DEPTH);
    stacks[cell][n] = node->children_[i++];
    remaining_mask &= remaining_mask - 1;
  }
}

vector<pair<int, string>> SumNode::OrderlyBound(
    int cutoff,
    const vector<string>& cells,
    const vector<int>& split_order,
    const vector<pair<int, int>>& preset_cells
) const {
  const ChoiceNode* stacks[MAX_CELLS][MAX_STACK_DEPTH];
  int stack_sizes[MAX_CELLS];
  for (int i = 0; i < MAX_CELLS; i++) {
    stack_sizes[i] = 0;
  }
  vector<pair<int, int>> choices;
  vector<pair<int, string>> failures;
  const int num_to_split = split_order.size();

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

  // `pending` is the sum of the bounds of every ChoiceNode on the stacks. Since a
  // SumNode's bound is its points plus its children's bounds, it can be updated from
  // the SumNode alone, without touching the ChoiceNodes until their cell is split.
  // Callers only recurse when points + pending >= cutoff.
  auto rec = [&](auto&& self, int points, int pending, int num_splits) -> void {
    if (num_splits == num_to_split) {
      record_failure(points + pending);
      return;
    }

    const int cell = split_order[num_splits];
    const ChoiceNode** stack = stacks[cell];
    const int stack_size = stack_sizes[cell];

    // One pass over every child gives each letter's points and bound, so letters
    // that can't reach the cutoff are skipped without pushing anything.
    int letter_points[32] = {};
    int letter_bounds[32] = {};
    int cell_bound = 0;
    for (int i = 0; i < stack_size; i++) {
      const ChoiceNode* choice = stack[i];
      cell_bound += choice->bound_;
      uint32_t letters = choice->child_letters_;
      const SumNode* const* child = &choice->children_[0];
      while (letters) {
        int letter = std::countr_zero(letters);
        const SumNode* c = *child++;
        if (c) {
          letter_points[letter] += c->points_;
          letter_bounds[letter] += c->bound_;
        }
        letters &= letters - 1;
      }
    }
    const int other_pending = pending - cell_bound;
    const int base_bound = points + other_pending;

    int base_stack_sizes[MAX_CELLS];
    bool saved = false;
    const int num_letters = cells[cell].size();
    for (int letter = 0; letter < num_letters; ++letter) {
      if (base_bound + letter_bounds[letter] < cutoff) {
        continue;
      }
      if (saved) {
        memcpy(stack_sizes, base_stack_sizes, sizeof(base_stack_sizes));
      } else {
        memcpy(base_stack_sizes, stack_sizes, sizeof(base_stack_sizes));
        saved = true;
      }
      choices.emplace_back(cell, letter);
      for (int i = 0; i < stack_size; i++) {
        auto child = stack[i]->GetChildForLetter(letter);
        if (child) {
          push_children(child, stacks, stack_sizes);
        }
      }
      self(
          self,
          points + letter_points[letter],
          other_pending + letter_bounds[letter] - letter_points[letter],
          num_splits + 1
      );
      choices.pop_back();
    }
  };

  if (bound_ >= cutoff) {
    push_children(this, stacks, stack_sizes);
    rec(rec, points_, bound_ - points_, 0);
  }
  return failures;
}

SumNode* merge_orderly_tree(const SumNode* a, const SumNode* b, EvalNodeArena& arena);
SumNode* merge_orderly_tree_children(
    const SumNode* a,
    uint32_t b_child_cells,
    ChoiceNode* const* bc,
    int b_points,
    int b_bound,
    EvalNodeArena& arena
);
ChoiceNode* merge_orderly_choice_children(
    const ChoiceNode* a, const ChoiceNode* b, EvalNodeArena& arena
);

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
  const SumNode* const* a_child = &a->children_[0];
  const SumNode* const* b_child = &b->children_[0];
  uint32_t remaining_bits = merged_letters;
  while (remaining_bits) {
    uint32_t bit = remaining_bits & -remaining_bits;
    SumNode* result_child;
    if ((a_letters & bit) && (b_letters & bit)) {
      const SumNode* ac = *a_child++;
      const SumNode* bc = *b_child++;
      result_child = (ac && bc) ? merge_orderly_tree(ac, bc, arena)
                                : const_cast<SumNode*>(ac ? ac : bc);
    } else if (a_letters & bit) {
      result_child = const_cast<SumNode*>(*a_child++);
    } else {
      result_child = const_cast<SumNode*>(*b_child++);
    }

    n->children_[out_i++] = result_child;
    if (result_child) {
      bound = max(bound, result_child->Bound());
    }
    remaining_bits &= remaining_bits - 1;
  }
  assert(out_i == num_children);
  n->bound_ = bound;

  return n;
}

// b_bound is b_points plus the bounds of the bc children. The merged node's bound is
// computed from a's and b's bounds, so children taken from only one side are never
// read.
SumNode* merge_orderly_tree_children(
    const SumNode* a,
    uint32_t b_child_cells,
    ChoiceNode* const* bc,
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
  ChoiceNode* const* ac = &a->children_[0];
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
      a, b->ChildCells(), &b->children_[0], b->points_, b->bound_, arena
  );
}

void SumNode::SetChildren(uint32_t child_cells, std::span<ChoiceNode* const> children) {
  child_cells_ = child_cells;
  int num_children = NumChildren();
  assert(children.size() == num_children);
  memcpy(&children_[0], children.data(), num_children * sizeof(ChoiceNode*));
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
    auto& child = children_[child_idx++];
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
