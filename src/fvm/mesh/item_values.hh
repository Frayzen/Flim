#pragma once

#include <Kokkos_Core.hpp>
#include <cassert>
#include <cstddef>
#include <iterator>
#include <type_traits>

namespace fvm {

// The mesh description (connectivity + geometry) is built and queried on the
// host. Kernels use the flattened copies of DeviceMesh (expr/device_mesh.hh).
using HostSpace = Kokkos::HostSpace;

template <typename T>
using HostView1 = Kokkos::View<T *, Kokkos::LayoutRight, HostSpace>;
template <typename T>
using HostView2 = Kokkos::View<T **, Kokkos::LayoutRight, HostSpace>;
template <typename T>
using StridedHostView = Kokkos::View<T *, Kokkos::LayoutStride, HostSpace>;

// Walks a strided range, forwards or backwards.
template <typename T> class ItemValuesIterator {
public:
  using iterator_category = std::forward_iterator_tag;
  using value_type = std::remove_cv_t<T>;
  using difference_type = std::ptrdiff_t;
  using pointer = T *;
  using reference = T &;

  ItemValuesIterator() = default;
  ItemValuesIterator(T *base, difference_type stride, difference_type pos)
      : base(base), stride(stride), pos(pos) {}

  reference operator*() const { return base[stride * pos]; }
  ItemValuesIterator &operator++() {
    ++pos;
    return *this;
  }
  ItemValuesIterator operator++(int) {
    auto tmp = *this;
    ++pos;
    return tmp;
  }
  bool operator==(const ItemValuesIterator &o) const { return pos == o.pos; }

private:
  T *base = nullptr;
  difference_type stride = 1;
  difference_type pos = 0;
};

// A non-owning list of values attached to one item (e.g. the faces of a cell).
template <typename DataType> class ItemValues {
public:
  using view_type = StridedHostView<DataType>;
  using iterator = ItemValuesIterator<DataType>;

  ItemValues() = default;
  ItemValues(view_type view) : view(view), size(view.extent(0)) {}
  ItemValues(view_type view, size_t size) : view(view), size(size) {
    assert(size <= view.extent(0));
  }

  view_type view;
  size_t size = 0;

  iterator begin() const { return {view.data(), stride(), 0}; }
  iterator end() const {
    return {view.data(), stride(), static_cast<std::ptrdiff_t>(size)};
  }

  DataType &operator[](size_t id) const {
    assert(id < size);
    return view(id);
  }

protected:
  std::ptrdiff_t stride() const {
    return size == 0 ? 1 : static_cast<std::ptrdiff_t>(view.stride(0));
  }
};

// Same as ItemValues, possibly read in reverse order (used to read the nodes of
// a face with the orientation seen from a given cell).
template <typename DataType>
class OrderedItemValues : public ItemValues<DataType> {
public:
  using iterator = ItemValuesIterator<DataType>;

  OrderedItemValues(const ItemValues<DataType> &array, bool reversed)
      : ItemValues<DataType>(array), reversed(reversed) {}

  iterator begin() const {
    if (reversed && this->size > 0)
      return {&this->view(this->size - 1), -this->stride(), 0};
    return ItemValues<DataType>::begin();
  }
  iterator end() const {
    if (reversed && this->size > 0)
      return {&this->view(this->size - 1), -this->stride(),
              static_cast<std::ptrdiff_t>(this->size)};
    return ItemValues<DataType>::end();
  }
  DataType &operator[](size_t id) const {
    assert(id < this->size);
    if (reversed)
      return this->view(this->size - id - 1);
    return this->view(id);
  }

  bool reversed;
};

} // namespace fvm
