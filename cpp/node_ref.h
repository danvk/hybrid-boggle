#ifndef NODE_REF_H
#define NODE_REF_H

#include <cstdint>

// The most memory that NodeRefs can address: 2^32 units of 4 bytes.
constexpr uint64_t NODE_REF_RANGE = uint64_t{1} << 34;

/**
 * A 4-byte link from a node to one of its children. It acts like a T*, but is half the
 * size, and most of a tree's memory is links.
 *
 * It stores the low bits of the child's address, in units of 4 bytes. The high bits are
 * the same as in the link's own address, because an EvalNodeArena is a single range of
 * NODE_REF_RANGE bytes that starts at a multiple of its size. So links only work inside
 * an arena, between nodes of the same arena. In particular, a NodeRef can't be a local
 * variable; use a T* instead.
 *
 * There is no null link, since a node only has links for the children in its bitmask.
 */
template <typename T>
class NodeRef {
 public:
  NodeRef() = default;
  NodeRef(const NodeRef&) = delete;
  NodeRef& operator=(const NodeRef&) = default;
  NodeRef& operator=(const T* node) {
    low_bits_ = reinterpret_cast<uintptr_t>(node) >> 2;
    return *this;
  }

  T* get() const {
    uintptr_t arena = reinterpret_cast<uintptr_t>(this) & ~(NODE_REF_RANGE - 1);
    return reinterpret_cast<T*>(arena | (uintptr_t{low_bits_} << 2));
  }
  // Whether this points to the first thing in the arena.
  bool IsFirst() const { return low_bits_ == 0; }
  operator T*() const { return get(); }
  T* operator->() const { return get(); }

 private:
  uint32_t low_bits_;
};

#endif  // NODE_REF_H
