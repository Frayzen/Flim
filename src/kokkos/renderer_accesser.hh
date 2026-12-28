#pragma once
#include "vulkan/buffers/buffer_utils.hh"
#include "vulkan/rendering/renderer.hh"
#include <cstdint>
#define CUR_FRAME -1

#include <Kokkos_Core.hpp>

namespace Flim {

template <typename Type, int rows, int cols> struct FlimMatrixWrapper {

  Type vec[rows * cols];

  KOKKOS_INLINE_FUNCTION
  auto get() { return Eigen::Map<Eigen::Matrix<Type, rows, cols>>(vec); };
};

using Vector3fW = FlimMatrixWrapper<float, 3, 1>;
using Vector2fW = FlimMatrixWrapper<float, 2, 1>;
using Vector3uW = FlimMatrixWrapper<uint32_t, 3, 1>;

struct VertexW {
  Vector3fW pos;
  Vector3fW normal;
  Vector2fW uv;
};

template <typename Type>
Kokkos::View<Type *, Kokkos::DefaultExecutionSpace>
getBufferView(const Buffer &buffer) {
  // Check if the DefaultExecutionSpace can access a device memory space
  using HostMemSpace = typename Kokkos::HostSpace::memory_space;
  static_assert(!Kokkos::SpaceAccessibility<Kokkos::DefaultExecutionSpace,
                                            HostMemSpace>::accessible);
  assert(buffer.getSize() % sizeof(Type) == 0);
  return Kokkos::View<Type *, Kokkos::DefaultExecutionSpace>(
      static_cast<Type *>(buffer.getExternalPtr()), buffer.getSize() / sizeof(Type));
}

template <typename Type>
Kokkos::View<Type *, Kokkos::DefaultExecutionSpace>
getAttributeBufferView(const Renderer &r, int binding,
                       ssize_t frame = CUR_FRAME) {
  for (auto &attr : r.params.getAttributeDescriptors()) {
    if (attr.second->getBinding() == binding)
      return getBufferView<Type>(*(attr.second->getBuffer(frame)));
  }
  throw std::runtime_error("Invalid binding");
};

inline Kokkos::View<Vector3uW *, Kokkos::DefaultExecutionSpace>
getIndexBufferView(const Renderer &r) {
  return getBufferView<Vector3uW>(r.indexBuffer);
}

}; // namespace Flim
