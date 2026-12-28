#pragma once

#include "fvm/mesh/mesh.hh"
#include <Kokkos_Core.hpp>
#include <string>

namespace fvm {

// Kind of mesh element an index refers to (same naming as FVMcpp)
enum Location : int {
  LocationNode = 0,
  LocationFace = 1,
  LocationCell = 2,
  LocationEdge = 3, // 2D: same items as the faces, 1D: same as the cells
};
constexpr int AmountLocations = 4;

inline const char *locationName(Location loc) {
  switch (loc) {
  case LocationNode:
    return "node";
  case LocationFace:
    return "face";
  case LocationCell:
    return "cell";
  case LocationEdge:
    return "edge";
  }
  return "?";
}

using ExecSpace = Kokkos::DefaultExecutionSpace;
using MemSpace = ExecSpace::memory_space;

// CSR list of the `to` elements adjacent to each `from` element
struct Adjacency {
  Kokkos::View<const int *, MemSpace> offsets;
  Kokkos::View<const int *, MemSpace> list;
  bool valid = false;
};

// Flat, kernel-friendly copy of a Mesh living in the default memory space.
// All coordinates are padded to 3 components (unused ones are 0).
struct DeviceMesh {
  int dimension = 3;
  int count[AmountLocations] = {0, 0, 0, 0};

  // Node coordinates, face / cell / edge barycenters (indexed by Location)
  Kokkos::View<const double *[3], MemSpace> position[AmountLocations];
  Kokkos::View<const double *, MemSpace> cellVolume;
  Kokkos::View<const double *, MemSpace> faceArea;
  // Unit normal pointing out of faceCells(f, 0)
  Kokkos::View<const double *[3], MemSpace> faceNormal;
  Kokkos::View<const double *, MemSpace> edgeLength;
  // Unit vector from the first to the second node of each edge
  Kokkos::View<const double *[3], MemSpace> edgeTangent;
  // The one or two cells of each face, -1 when the face is on the boundary
  Kokkos::View<const int *[2], MemSpace> faceCells;

  // adjacency[from][to]. Cell->cell: neighbours through faces. Face->face,
  // edge->edge and node->node are not defined (valid == false).
  Adjacency adjacency[AmountLocations][AmountLocations];

  static DeviceMesh build(const Mesh &mesh);
};

} // namespace fvm
