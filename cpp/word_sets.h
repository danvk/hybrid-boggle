#ifndef WORD_SETS_H
#define WORD_SETS_H

#include <algorithm>
#include <cstdint>
#include <initializer_list>
#include <stdexcept>
#include <unordered_map>
#include <vector>

using namespace std;

// SumNode::words_ has this many bits.
constexpr int WORD_SET_BITS = 20;
constexpr uint32_t MAX_WORD_SETS = 1 << WORD_SET_BITS;

/**
 * Sets of word IDs, identified by consecutive numbers. Set 0 is empty.
 *
 * Nodes in a tree store a set's number to say which words end there. That way, merging
 * two nodes can count a word that they have in common just once.
 *
 * Sets are freed in bulk by going back to an earlier Level, just like the nodes in an
 * EvalNodeArena. Their numbers are then used again.
 *
 * Two equal sets can have different numbers, except for sets with one word, which are
 * by far the most common.
 */
class WordSets {
 public:
  struct Level {
    size_t num_sets;
    size_t num_differences;
  };

  WordSets()
      : words_(1 << 20),
        points_(MAX_WORD_SETS),
        union_of_(MAX_WORD_SETS),
        unions_(1 << kUnionBits),
        differences_(1 << kDifferenceBits) {
    Clear();
  }

  void Clear() {
    UndoDifferences(0);
    starts_.assign(2, 0);
    singles_.clear();
    word_points_.clear();
    by_hash_.clear();
    max_count_ = 0;
  }

  uint32_t Count() const { return starts_.size() - 1; }
  // The most sets that have existed at once.
  uint32_t MaxCount() const { return max(max_count_, Count()); }
  uint32_t Points(uint32_t set) const { return points_[set]; }

  Level SaveLevel() const { return {starts_.size(), difference_log_.size()}; }
  void ResetLevel(const Level& level) {
    max_count_ = MaxCount();
    starts_.resize(level.num_sets);
    UndoDifferences(level.num_differences);
  }

  // The set with just this word. Every word has to be added here before it's used
  // below.
  uint32_t AddWord(uint32_t word_id, uint32_t points) {
    if (word_id >= singles_.size()) {
      singles_.resize(word_id + 1);
      word_points_.resize(word_id + 1);
    }
    uint32_t& single = singles_[word_id];
    if (!single) {
      word_points_[word_id] = points;
      single = Append({word_id}, points);
    }
    return single;
  }

  // The set with these words, which are sorted and distinct. Until FinishAdding, adding
  // the same words again gives the same set.
  uint32_t Add(const vector<uint32_t>& words) {
    if (words.size() == 1) {
      return singles_[words[0]];
    }
    uint64_t hash = 0;
    uint32_t points = 0;
    for (uint32_t w : words) {
      hash = (hash ^ w) * kMix;
      hash ^= hash >> 29;
      points += word_points_[w];
    }
    auto [it, end] = by_hash_.equal_range(hash);
    for (; it != end; ++it) {
      const uint32_t s = it->second;
      if (Size(s) == words.size() &&
          equal(words.begin(), words.end(), words_.begin() + starts_[s])) {
        return s;
      }
    }
    const uint32_t set = Append(words, points);
    by_hash_.emplace(hash, set);
    return set;
  }

  void FinishAdding() { by_hash_ = {}; }

  // The words in either set.
  uint32_t Union(uint32_t a, uint32_t b) {
    if (!a || a == b) return b;
    if (!b) return a;
    if (a > b) swap(a, b);
    const uint64_t pair = uint64_t{a} << 32 | b;
    // This cache isn't cleared by ResetLevel. Instead, an entry only counts if its set
    // still exists and is still labeled as the union of this pair. A union is newer
    // than the pair it came from, so then the pair hasn't changed either.
    uint32_t& cached = unions_[(pair * kMix) >> (64 - kUnionBits)];
    if (cached < Count() && union_of_[cached] == pair) {
      return cached;
    }
    const uint32_t new_set = Count();
    const uint32_t set = Combine<true>(a, b);
    if (set == new_set) {
      union_of_[set] = pair;
      cached = set;
    }
    return set;
  }

  // The words in a that aren't in b.
  uint32_t Difference(uint32_t a, uint32_t b) {
    if (!a || !b) return a;
    if (a == b) return 0;
    if (Size(a) == 1 && Size(b) == 1) return a;
    const uint64_t pair = uint64_t{a} << 32 | b;
    const uint32_t mask = differences_.size() - 1;
    uint32_t i = (pair * kMix) >> (64 - kDifferenceBits);
    for (; differences_[i].pair; i = (i + 1) & mask) {
      if (differences_[i].pair == pair) {
        return differences_[i].set;
      }
    }
    const uint32_t set = Combine<false>(a, b);
    if (difference_log_.size() < differences_.size() / 2) {
      differences_[i] = {pair, set};
      difference_log_.push_back(i);
    }
    return set;
  }

 private:
  static constexpr uint64_t kMix = 0x9E3779B97F4A7C15;
  static constexpr int kUnionBits = 17;
  static constexpr int kDifferenceBits = 21;

  struct DifferenceEntry {
    uint64_t pair;
    uint32_t set;
  };

  uint32_t Size(uint32_t set) const { return starts_[set + 1] - starts_[set]; }

  // Removing entries in reverse order leaves the hash table as it was before them.
  void UndoDifferences(size_t num) {
    while (difference_log_.size() > num) {
      differences_[difference_log_.back()].pair = 0;
      difference_log_.pop_back();
    }
  }

  void ReserveWords(size_t num) {
    if (starts_.back() + num > words_.size()) {
      words_.resize(max(2 * words_.size(), starts_.back() + num));
    }
  }

  template <typename Words>
  uint32_t AppendCopy(const Words& words, uint32_t points) {
    ReserveWords(words.size());
    copy(words.begin(), words.end(), words_.begin() + starts_.back());
    return FinishSet(starts_.back() + words.size(), points);
  }
  uint32_t Append(const vector<uint32_t>& words, uint32_t points) {
    return AppendCopy(words, points);
  }
  uint32_t Append(initializer_list<uint32_t> words, uint32_t points) {
    return AppendCopy(words, points);
  }

  // Make a set from the words up to `end` that aren't in a set yet.
  uint32_t FinishSet(uint32_t end, uint32_t points) {
    const uint32_t set = Count();
    if (set >= MAX_WORD_SETS) {
      throw runtime_error("WordSets: too many sets");
    }
    starts_.push_back(end);
    points_[set] = points;
    // The number may have belonged to a union before.
    union_of_[set] = 0;
    return set;
  }

  // Neither set may be empty.
  template <bool kIsUnion>
  uint32_t Combine(uint32_t a, uint32_t b) {
    ReserveWords(Size(a) + Size(b));
    uint32_t i = starts_[a], j = starts_[b];
    const uint32_t a_end = starts_[a + 1], b_end = starts_[b + 1];
    const uint32_t start = starts_.back();
    uint32_t end = start;
    uint32_t points = 0;
    auto add = [&](uint32_t word_id) {
      words_[end++] = word_id;
      points += word_points_[word_id];
    };
    while (i < a_end && j < b_end) {
      const uint32_t x = words_[i], y = words_[j];
      if (kIsUnion || x < y) {
        add(min(x, y));
      }
      i += x <= y;
      j += y <= x;
    }
    while (i < a_end) add(words_[i++]);
    while (kIsUnion && j < b_end) add(words_[j++]);

    const uint32_t size = end - start;
    if (size == 0) return 0;
    if (size == 1) return singles_[words_[start]];
    if (size == Size(a)) return a;
    if (kIsUnion && size == Size(b)) return b;
    return FinishSet(end, points);
  }

  // Set s is words_[starts_[s]:starts_[s + 1]], in order.
  vector<uint32_t> words_;
  vector<uint32_t> starts_;
  vector<uint32_t> points_;
  uint32_t max_count_;

  // By word ID.
  vector<uint32_t> singles_;
  vector<uint32_t> word_points_;

  // For sets made by Union, the pair it was called with. Otherwise zero.
  vector<uint64_t> union_of_;
  vector<uint32_t> unions_;

  // Open addressing, with the slots in the order that they were filled.
  vector<DifferenceEntry> differences_;
  vector<uint32_t> difference_log_;

  unordered_multimap<uint64_t, uint32_t> by_hash_;
};

#endif  // WORD_SETS_H
