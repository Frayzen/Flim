#pragma once

#include "fvm/mesh/mesh.hh"
#include <string>

namespace fvm {

// VTK files. Only 3D cells are kept (tetra, hexahedron, voxel, wedge,
// pyramid, and their quadratic versions reduced to their corners).
//
// Legacy (.vtk), ASCII or BINARY:
//   UNSTRUCTURED_GRID (classic CELLS or 5.1 OFFSETS / CONNECTIVITY layout),
//   STRUCTURED_POINTS, STRUCTURED_GRID, RECTILINEAR_GRID.
// XML (.vtu), UnstructuredGrid: ascii, binary (base64) or appended (raw or
//   base64) arrays, UInt32 / UInt64 headers, both byte orders, and zlib
//   compression when built with zlib.
//
// Throws std::runtime_error with a readable message on failure.
Mesh readVtk(const std::string &path); // dispatches on the extension
Mesh parseVtkLegacy(const std::string &content);
Mesh parseVtu(const std::string &content);

bool vtkHasZlib();

} // namespace fvm
