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
  words_ = other.words_;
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
  if (words_) {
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
  int count = words_ ? 1 : 0;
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
  unsigned int score = Points();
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
  const WordSets* word_sets = EvalNodeArena::WordSetsForNode(this);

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
      const NodeRef<SumNode>* child = choice->children_;
      while (letters) {
        int letter = std::countr_zero(letters);
        const SumNode* c = *child++;
        letter_points[letter] += word_sets ? 0 : c->words_;
        letter_bounds[letter] += c->bound_;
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
          // Looking up a set's points is slow, so only do it for these letters.
          if (word_sets) {
            letter_points[letter] += word_sets->Points(child->words_);
          }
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
    rec(rec, Points(), bound_ - Points(), 0);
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

// b_bound is the points for b_words plus the bounds of the bc children. The merged
// node's bound is computed from a's and b's bounds, so children taken from only one
// side are never read. ChildPtr points to either ChoiceNode*s or the links in another
// node.
template <typename ChildPtr>
SumNode* merge_orderly_tree_children(
    const SumNode* a,
    uint32_t b_child_cells,
    ChildPtr bc,
    uint32_t b_words,
    int b_bound,
    EvalNodeArena& arena
) {
  const uint32_t a_child_cells = a->ChildCells();
  uint32_t merged_child_cells = a_child_cells | b_child_cells;
  int num_children = std::popcount(merged_child_cells);

  uint32_t words;
  int bound = a->bound_ + b_bound;
  WordSets* word_sets = arena.GetWordSets();
  if (!a->words_ || !b_words) {
    words = a->words_ | b_words;
  } else if (word_sets) {
    words = word_sets->Union(a->words_, b_words);
    bound += (int)word_sets->Points(words) - (int)word_sets->Points(a->words_) -
             (int)word_sets->Points(b_words);
  } else {
    words = a->words_ + b_words;
  }
  if (num_children == 0) {
    return arena.GetLeaf(words);
  }

  auto n = arena.NewNodeWithCapacity<SumNode>(num_children);
  n->words_ = words;
  n->child_cells_ = merged_child_cells;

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
      a, b->ChildCells(), b->children_, b->words_, b->bound_, arena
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
        words_,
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
  if (other_bound > 0 || words_) {
    auto point_node = arena.NewSumNodeWithCapacity(non_cell_children_count);
    point_node->words_ = words_;
    point_node->bound_ = Points() + other_bound;
    vector<ChoiceNode*> tmp(
        non_cell_children, non_cell_children + non_cell_children_count
    );
    point_node->SetChildren(non_cell_child_cells, tmp);
    return point_node;
  }
  return nullptr;
}

namespace {

// See DedupForceCell.
class DedupMerger {
 public:
  DedupMerger(EvalNodeArena& arena) : arena_(arena), sets_(*arena.GetWordSets()) {}

  // For each cell that hasn't been forced, the letters that have been forced elsewhere.
  uint32_t forced_letters[MAX_CELLS] = {};
  // For each cell that hasn't been forced, the cells that come after it.
  uint32_t later_cells[MAX_CELLS] = {};

  // Merge `forced`, the paths through the cell that was just forced, with `other`, the
  // rest of the tree. For `other`, only use the children in other_cells.
  const SumNode* Merge(
      const SumNode* forced, const SumNode* other, uint32_t other_cells
  ) {
    const uint32_t forced_cells = forced->child_cells_;
    const uint32_t words = sets_.Union(forced->words_, other->words_);
    uint32_t bound = sets_.Points(words);
    const ChoiceNode* children[MAX_CELLS];
    uint32_t child_cells = 0;
    int num_children = 0;
    for (uint32_t rest = forced_cells | other_cells; rest; rest &= rest - 1) {
      const int cell = std::countr_zero(rest);
      const uint32_t bit = 1u << cell;
      const ChoiceNode* choice = (forced_cells & bit) ? Child(forced, cell) : nullptr;
      if (other_cells & bit) {
        // The words in `forced` that could be redundant below this cell come after it.
        const bool may_drop = forced->words_ || (forced_cells & later_cells[cell]);
        choice = MergeChoice(
            forced, choice, Child(other, cell), may_drop ? forced_letters[cell] : 0
        );
      }
      if (choice) {
        children[num_children++] = choice;
        child_cells |= bit;
        bound += choice->bound_;
      }
    }
    return NewSumNode(words, bound, child_cells, children, num_children);
  }

 private:
  EvalNodeArena& arena_;
  WordSets& sets_;

  static const ChoiceNode* Child(const SumNode* n, int cell) {
    return n->children_[std::popcount(n->child_cells_ & ((1u << cell) - 1))];
  }

  // Merge the choices for one cell of `forced`, which might not have any, and `other`.
  // For a letter in drop_letters, a path in `other` that uses it is a path in `forced`
  // plus an extra cell if the two are otherwise the same. Returns null if nothing's
  // left.
  const ChoiceNode* MergeChoice(
      const SumNode* forced,
      const ChoiceNode* forced_choice,
      const ChoiceNode* other,
      uint32_t drop_letters
  ) {
    const uint32_t a_letters = forced_choice ? forced_choice->child_letters_ : 0;
    const uint32_t b_letters = other->child_letters_;
    drop_letters &= b_letters;
    if (!a_letters && !drop_letters) {
      return other;
    }
    const NodeRef<SumNode>* a_child =
        forced_choice ? forced_choice->children_ : nullptr;
    const NodeRef<SumNode>* b_child = other->children_;
    const SumNode* children[32];
    uint32_t letters = 0;
    int num_children = 0;
    bool changed = a_letters != 0;
    for (uint32_t rest = a_letters | b_letters; rest; rest &= rest - 1) {
      const uint32_t bit = rest & -rest;
      const SumNode* a = (a_letters & bit) ? (a_child++)->get() : nullptr;
      const SumNode* b = (b_letters & bit) ? (b_child++)->get() : nullptr;
      if (drop_letters & bit) {
        const SumNode* kept = Drop(b, forced);
        changed |= kept != b;
        b = kept;
      }
      const SumNode* child = !b ? a : !a ? b : Merge(a, b, b->child_cells_);
      if (child) {
        children[num_children++] = child;
        letters |= bit;
      }
    }
    return changed ? NewChoiceNode(letters, children, num_children) : other;
  }

  // Drop the words from `tree` that are at the same place in `redundant`. Returns
  // `tree` itself if there aren't any, or null if nothing's left.
  const SumNode* Drop(const SumNode* tree, const SumNode* redundant) {
    const uint32_t words = sets_.Difference(tree->words_, redundant->words_);
    const uint32_t tree_cells = tree->child_cells_;
    // This is by far the most common case, so check for it before looking up any
    // points.
    if (words == tree->words_ && !(tree_cells & redundant->child_cells_)) {
      return tree;
    }
    uint32_t bound = tree->bound_ - sets_.Points(tree->words_) + sets_.Points(words);
    // Usually nothing changes, so only look at the shared cells at first.
    const ChoiceNode* kept[MAX_CELLS];
    uint32_t changed_cells = 0;
    for (uint32_t rest = tree_cells & redundant->child_cells_; rest; rest &= rest - 1) {
      const int cell = std::countr_zero(rest);
      const ChoiceNode* choice = Child(tree, cell);
      kept[cell] = DropChoice(choice, Child(redundant, cell));
      if (kept[cell] != choice) {
        changed_cells |= 1u << cell;
        bound -= choice->bound_;
        bound += kept[cell] ? kept[cell]->bound_ : 0;
      }
    }
    if (!changed_cells && words == tree->words_) {
      return tree;
    }

    const ChoiceNode* children[MAX_CELLS];
    uint32_t child_cells = 0;
    int num_children = 0;
    const NodeRef<ChoiceNode>* child = tree->children_;
    for (uint32_t rest = tree_cells; rest; rest &= rest - 1, child++) {
      const uint32_t bit = rest & -rest;
      const ChoiceNode* choice =
          (changed_cells & bit) ? kept[std::countr_zero(rest)] : child->get();
      if (choice) {
        children[num_children++] = choice;
        child_cells |= bit;
      }
    }
    return NewSumNode(words, bound, child_cells, children, num_children);
  }

  const ChoiceNode* DropChoice(const ChoiceNode* tree, const ChoiceNode* redundant) {
    const uint32_t tree_letters = tree->child_letters_;
    const SumNode* kept[32];
    uint32_t changed_letters = 0;
    for (uint32_t rest = tree_letters & redundant->child_letters_; rest;
         rest &= rest - 1) {
      const int letter = std::countr_zero(rest);
      const SumNode* child = tree->GetChildForLetter(letter);
      kept[letter] = Drop(child, redundant->GetChildForLetter(letter));
      if (kept[letter] != child) {
        changed_letters |= 1u << letter;
      }
    }
    if (!changed_letters) {
      return tree;
    }

    const SumNode* children[32];
    uint32_t letters = 0;
    int num_children = 0;
    const NodeRef<SumNode>* child_ref = tree->children_;
    for (uint32_t rest = tree_letters; rest; rest &= rest - 1, child_ref++) {
      const uint32_t bit = rest & -rest;
      const SumNode* child =
          (changed_letters & bit) ? kept[std::countr_zero(rest)] : child_ref->get();
      if (child) {
        children[num_children++] = child;
        letters |= bit;
      }
    }
    return NewChoiceNode(letters, children, num_children);
  }

  const SumNode* NewSumNode(
      uint32_t words,
      uint32_t bound,
      uint32_t child_cells,
      const ChoiceNode* const* children,
      int num_children
  ) {
    if (!num_children) {
      return words ? arena_.GetLeaf(words) : nullptr;
    }
    auto n = arena_.NewNodeWithCapacity<SumNode>(num_children);
    n->words_ = words;
    n->bound_ = bound;
    n->child_cells_ = child_cells;
    for (int i = 0; i < num_children; i++) {
      n->children_[i] = children[i];
    }
    return n;
  }

  const ChoiceNode* NewChoiceNode(
      uint32_t letters, const SumNode* const* children, int num_children
  ) {
    if (!num_children) {
      return nullptr;
    }
    auto n = arena_.NewNodeWithCapacity<ChoiceNode>(num_children);
    n->child_letters_ = letters;
    uint32_t bound = 0;
    for (int i = 0; i < num_children; i++) {
      n->children_[i] = children[i];
      bound = max(bound, children[i]->Bound());
    }
    n->bound_ = bound;
    return n;
  }
};

}  // namespace

const SumNode* SumNode::DedupForceCell(
    int cell,
    int letter,
    const vector<string>& cells,
    const vector<int>& split_order,
    const vector<pair<int, int>>& preset_cells,
    EvalNodeArena& arena
) const {
  if (!arena.GetWordSets()) {
    throw invalid_argument("DedupForceCell needs a tree with word sets");
  }
  const uint32_t bit = 1u << cell;
  const SumNode* forced =
      (child_cells_ & bit)
          ? children_[std::popcount(child_cells_ & (bit - 1))]->GetChildForLetter(
                letter
            )
          : nullptr;
  if (!forced) {
    return OrderlyForceCell(cell, letter, arena);
  }

  DedupMerger merger(arena);
  string forced_chars(1, cells[cell][letter]);
  for (const auto& [c, l] : preset_cells) {
    forced_chars += cells[c][l];
  }
  uint32_t later = 0;
  for (int i = (int)split_order.size() - 1; i >= 0; i--) {
    const int c = split_order[i];
    merger.later_cells[c] = later;
    later |= 1u << c;
    for (int l = 0; l < cells[c].size(); l++) {
      if (forced_chars.find(cells[c][l]) != string::npos) {
        merger.forced_letters[c] |= 1u << l;
      }
    }
  }
  return merger.Merge(forced, this, child_cells_ & ~bit);
}

void SumNode::SetBoundsForTesting() {
  bound_ = Points();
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
