#pragma once

#include "fvm/mesh/mesh.hh"
#include <array>
#include <functional>
#include <string>
#include <vector>

namespace fvm {

enum class CellShape { Tetrahedron, Hexahedron, Prism, Pyramid };

// Corner nodes of a 3D cell, in Gmsh / VTK order:
//  - tetrahedron: 0-3
//  - hexahedron: 0-3 bottom (counterclockwise), 4-7 top
//  - prism: 0-2 bottom triangle, 3-5 top triangle
//  - pyramid: 0-3 base, 4 apex
struct CellDescription {
  CellShape shape;
  std::array<size_t, 8> nodes;
};

size_t amountCorners(CellShape shape);

// Builds a 3D mesh from cells: faces are shared between cells with the same
// node set and nodes used by no cell are dropped. Throws std::runtime_error on
// non-conforming input (a face shared by more than two cells).
Mesh buildVolumeMesh(const std::vector<std::array<double, 3>> &nodes,
                     const std::vector<CellDescription> &cells);

// Gmsh .msh, ASCII format 2.2 or 4.1. Only the 3D elements (tetrahedra,
// hexahedra, prisms, pyramids, possibly high order) are kept.
Mesh readGmsh(const std::string &path);
Mesh parseGmsh(const std::string &content);

// Regular hexahedral grid keeping only the cells for which keep(i, j, k).
Mesh createMaskedGrid(std::array<double, 3> from, std::array<double, 3> to,
                      std::array<size_t, 3> amountCells,
                      const std::function<bool(size_t, size_t, size_t)> &keep);

struct SurfaceTriangle {
  std::array<double, 3> p[3];
};

// Hexahedral mesh of the inside of a closed triangulated surface. The grid
// spans the surface bounding box with `resolution` cells along its longest
// axis (cubic cells); a cell is kept when its center is inside the surface
// (ray parity). Throws if no cell is inside.
Mesh voxelizeSurface(const std::vector<SurfaceTriangle> &triangles,
                     size_t resolution);

} // namespace fvm
