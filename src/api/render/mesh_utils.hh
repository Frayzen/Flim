#pragma once
#include "api/render/mesh.hh"
#include <fwd.hh>

namespace Flim {

class MeshUtils {
public:
  static Mesh createGrid(float length, int amount_widht, int amount_height);
  static Mesh createCube(float side_length = 1.0f);
  static Mesh createSphere(float radius = 1.0f, int n_slices = 10,
                           int n_stacks = 10);
  static Mesh loadFromFile(const char *path, bool smoothNormals = true);
  static Mesh createNodalMesh();
  static Mesh createFromData(std::vector<Vertex> vertices,
                             std::vector<Triangle> triangles);
  // Arrow of length 1 along +Y starting at the origin
  static Mesh createArrow(int segments = 8, float shaftRadius = 0.04f,
                          float headRadius = 0.1f, float headLength = 0.3f);
};

} // namespace Flim
