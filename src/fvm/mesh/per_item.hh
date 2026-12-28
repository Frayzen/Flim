#pragma once

#include "fvm/mesh/item_id.hh"
#include "fvm/mesh/item_values.hh"
#include <Kokkos_Core.hpp>
#include <cassert>
#include <type_traits>
#include <vector>

namespace fvm {

// Fixed amount of values per item: (amountItems x arraySize)
template <ItemId itemType, typename DataType> class PerItemArray {
public:
  using value_type = std::remove_const_t<DataType>;
  static constexpr ItemId type{itemType};
  HostView2<value_type> data;

  PerItemArray() = default;
  explicit PerItemArray(HostView2<value_type> view) : data(view) {}
  PerItemArray(size_t amountItems, size_t arraySize)
      : data("per_item_array", amountItems, arraySize) {}

  size_t size() const { return data.extent(0); }
  size_t getItemSize() const { return data.extent(1); }

  ItemValues<value_type> operator[](ItemIdT<itemType> i) const {
    assert(static_cast<size_t>(i) < size());
    return ItemValues<value_type>(
        Kokkos::subview(data, static_cast<size_t>(i), Kokkos::ALL));
  }

  value_type &operator()(ItemIdT<itemType> i, size_t j) const {
    return data(static_cast<size_t>(i), j);
  }

  value_type *begin() const { return data.data(); }
  value_type *end() const { return data.data() + data.size(); }
};

// Exactly one value per item.
template <ItemId itemType, typename DataType>
class PerItemValue : public PerItemArray<itemType, DataType> {
public:
  using value_type = std::remove_const_t<DataType>;
  PerItemValue() = default;
  explicit PerItemValue(size_t size)
      : PerItemArray<itemType, DataType>(size, 1) {}

  value_type &operator[](ItemIdT<itemType> i) const {
    assert(static_cast<size_t>(i) < this->size());
    return this->data(static_cast<size_t>(i), 0);
  }
};

// Variable amount of values per item, stored as CSR (offsets + data).
template <ItemId itemType, typename DataType> class PerItemVector {
public:
  using value_type = std::remove_const_t<DataType>;

  PerItemVector() = default;
  PerItemVector(const std::vector<size_t> &offsets_vec,
                const std::vector<value_type> &data_vec)
      : offsets("per_item_vector_offsets", offsets_vec.size()),
        data("per_item_vector_data", data_vec.size()) {
    for (size_t i = 0; i < offsets_vec.size(); i++)
      offsets(i) = offsets_vec[i];
    for (size_t i = 0; i < data_vec.size(); i++)
      data(i) = data_vec[i];
  }

  HostView1<size_t> offsets;
  HostView1<value_type> data;

  size_t size() const {
    return offsets.extent(0) == 0 ? 0 : offsets.extent(0) - 1;
  }

  size_t rowSize(ItemIdT<itemType> row) const {
    const size_t r = static_cast<size_t>(row);
    return offsets(r + 1) - offsets(r);
  }

  ItemValues<value_type> operator[](ItemIdT<itemType> row) const {
    assert(static_cast<size_t>(row) < size());
    const size_t r = static_cast<size_t>(row);
    size_t from = offsets(r);
    size_t to = offsets(r + 1);
    return ItemValues<value_type>(
        Kokkos::subview(data, Kokkos::make_pair(from, to)));
  }
};

template <ItemId itemType, typename DataType> class PerItemVectorBuilder {
public:
  using value_type = std::remove_const_t<DataType>;
  std::vector<size_t> offsets;
  std::vector<value_type> data;

  void appendRow(const std::vector<value_type> &row) {
    if (offsets.empty())
      offsets.push_back(0);
    data.insert(data.end(), row.begin(), row.end());
    offsets.push_back(data.size());
  }

  size_t size() const { return offsets.empty() ? 0 : offsets.size() - 1; }

  PerItemVector<itemType, DataType> build() const {
    return PerItemVector<itemType, DataType>(offsets, data);
  }
};

// Inverts a connectivity: e.g. (cell -> nodes) becomes (node -> cells).
template <ItemId From, ItemId To>
PerItemVector<To, ItemIdT<From>>
invertConnectivity(const PerItemVector<From, ItemIdT<To>> &conn,
                   size_t amountTo) {
  std::vector<std::vector<ItemIdT<From>>> rows(amountTo);
  for (size_t i = 0; i < conn.size(); i++) {
    ItemIdT<From> from(static_cast<ItemIdBaseType>(i));
    for (auto to : conn[from])
      rows[to].push_back(from);
  }
  PerItemVectorBuilder<To, ItemIdT<From>> builder;
  for (auto &row : rows)
    builder.appendRow(row);
  return builder.build();
}

template <typename T> using CellArray = PerItemArray<ItemId::cell, T>;
template <typename T> using FaceArray = PerItemArray<ItemId::face, T>;
template <typename T> using NodeArray = PerItemArray<ItemId::node, T>;
template <typename T> using EdgeArray = PerItemArray<ItemId::edge, T>;

template <typename T> using CellValue = PerItemValue<ItemId::cell, T>;
template <typename T> using FaceValue = PerItemValue<ItemId::face, T>;
template <typename T> using NodeValue = PerItemValue<ItemId::node, T>;
template <typename T> using EdgeValue = PerItemValue<ItemId::edge, T>;
template <typename T>
using BoundFaceValue = PerItemValue<ItemId::boundary_face, T>;

template <typename T> using CellVector = PerItemVector<ItemId::cell, T>;
template <typename T> using FaceVector = PerItemVector<ItemId::face, T>;
template <typename T> using NodeVector = PerItemVector<ItemId::node, T>;
template <typename T> using EdgeVector = PerItemVector<ItemId::edge, T>;

template <typename T>
using CellVectorBuilder = PerItemVectorBuilder<ItemId::cell, T>;
template <typename T>
using FaceVectorBuilder = PerItemVectorBuilder<ItemId::face, T>;
template <typename T>
using NodeVectorBuilder = PerItemVectorBuilder<ItemId::node, T>;
template <typename T>
using EdgeVectorBuilder = PerItemVectorBuilder<ItemId::edge, T>;

} // namespace fvm
