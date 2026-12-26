#ifndef NODE_REF_H
#define NODE_REF_H

#include <cstdint>

/**
 * A 4-byte link from a node to one of its children, stored as the distance from the
 * link itself, in units of 4 bytes. It acts like a T*, but is half the size, and most
 * of a tree's memory is links.
 *
 * This reaches 8 GB in either direction, so both ends must be in the same
 * EvalNodeArena, which is one address range of at most that size. A link is only
 * meaningful at its own address: copy it by assignment, never with memcpy.
 */
template <typename T>
class NodeRef {
 public:
  NodeRef() = default;
  NodeRef(const NodeRef&) = delete;
  NodeRef& operator=(const NodeRef& other) { return *this = other.get(); }
  NodeRef& operator=(const T* node) {
    offset_ = (reinterpret_cast<intptr_t>(node) - Address()) / 4;
    return *this;
  }

  T* get() const { return reinterpret_cast<T*>(Address() + 4 * intptr_t{offset_}); }
  operator T*() const { return get(); }
  T* operator->() const { return get(); }

 private:
  intptr_t Address() const { return reinterpret_cast<intptr_t>(this); }

  int32_t offset_;
};

#endif  // NODE_REF_H
