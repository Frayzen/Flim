#pragma once

#include "fvm/mesh/mesh.hh"
#include <string>
#include <vector>

namespace Flim {

// Loads a volume mesh for the fvm tools:
//  - .msh (Gmsh ASCII 2.2 / 4.1), .vtk (legacy) and .vtu (XML): read as is,
//  - any surface format assimp can read (obj, stl, ply, fbx, gltf...): the
//    inside of the (closed) surface is voxelized into hexahedra, with
//    `voxelResolution` cells along the longest axis.
// Throws std::runtime_error with a readable message on failure.
fvm::Mesh loadVolumeMesh(const std::string &path, size_t voxelResolution);

bool isVolumeMeshFile(const std::string &path);

// Lowercase extensions with the dot (".msh", ".obj", ...)
const std::vector<std::string> &loadableExtensions();

} // namespace Flim
