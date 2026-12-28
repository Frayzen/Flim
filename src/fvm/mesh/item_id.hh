#pragma once

#include <cstdint>
#include <limits>

namespace fvm {

enum class ItemId {
  node = 0,
  edge = 1,
  face = 2,
  cell = 3,

  boundary_node = 4,
  boundary_edge = 5,
  boundary_face = 6,
  boundary_cell = 7,
};

using ItemIdBaseType = uint32_t;

// Strongly typed index: a CellId cannot be silently used as a FaceId.
template <ItemId item_type> class ItemIdT {
public:
  using base_type = ItemIdBaseType;

private:
  base_type m_id;

public:
  constexpr ItemIdT() = default;
  constexpr ItemIdT(base_type id) : m_id{id} {}
  constexpr ItemIdT(const ItemIdT &) = default;
  constexpr ItemIdT(ItemIdT &&) = default;
  constexpr ItemIdT &operator=(const ItemIdT &) = default;
  constexpr ItemIdT &operator=(ItemIdT &&) = default;
  ~ItemIdT() = default;

  // Converting between item kinds is a compile error.
  template <ItemId other_item_type>
  ItemIdT(const ItemIdT<other_item_type> &) = delete;
  template <ItemId other_item_type>
  ItemIdT &operator=(const ItemIdT<other_item_type> &) = delete;

  constexpr operator const base_type &() const { return m_id; }

  constexpr ItemIdT &operator=(base_type id) {
    m_id = id;
    return *this;
  }

  constexpr ItemIdT operator++(int) { return ItemIdT{m_id++}; }
  constexpr ItemIdT &operator++() {
    ++m_id;
    return *this;
  }
};

using NodeId = ItemIdT<ItemId::node>;
using EdgeId = ItemIdT<ItemId::edge>;
using FaceId = ItemIdT<ItemId::face>;
using CellId = ItemIdT<ItemId::cell>;

using BoundNodeId = ItemIdT<ItemId::boundary_node>;
using BoundEdgeId = ItemIdT<ItemId::boundary_edge>;
using BoundFaceId = ItemIdT<ItemId::boundary_face>;
using BoundCellId = ItemIdT<ItemId::boundary_cell>;

constexpr auto EmptyItem = std::numeric_limits<ItemIdBaseType>::max();

} // namespace fvm
