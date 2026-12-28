#pragma once

#include "api/parameters/render_params.hh"
#include "api/render/mesh.hh"
#include "fvm/expr/evaluator.hh"
#include "fvm/mesh/mesh.hh"
#include <Kokkos_Core.hpp>
#include <optional>

namespace Flim {

class Scene;

struct FieldDisplaySettings {
  int component = 0; // vectors: 0 = norm, 1/2/3 = x/y/z
  bool autoRange = true;
  float rangeMin = 0.0f, rangeMax = 1.0f;
  // Automatic range over every time step (the caller fills timeMin/Max):
  // colors then keep their meaning through time
  bool rangeOverTime = true;
  bool timeRangeValid = false;
  double timeMin = 0, timeMax = 0;
  int colormap = 0; // 0 viridis, 1 blue-white-red, 2 grayscale
  bool showEdges = true;

  // Keep the cells on one side of an axis aligned plane
  bool clip = false;
  int clipAxis = 0;
  float clipPosition = 0.0f;
  bool clipFlip = false;

  // Keep the cells whose value is in range (cell results only)
  bool threshold = false;
  float thresholdMin = 0.0f, thresholdMax = 1.0f;

  bool showArrows = true; // vector results
  float arrowScale = 1.0f;

  float edgeWidth = 1.0f; // edge results: tube radius, relative
};

// Displays the result of a function evaluated on a 3D fvm::Mesh:
//  - the faces separating a visible cell from an invisible one (or from the
//    outside) are drawn, colored by the cell, face or node value,
//  - vector results also get one arrow per element,
//  - edge results are drawn as tubes along the edges of the drawn faces.
//
// Data path (no Vulkan/Kokkos interop yet): Kokkos kernels fill views in the
// default memory space, they are deep-copied to host mirrors, and the vertex
// attributes copy the mirrors into the mapped Vulkan buffers each frame.
class FieldView {
public:
  // Must be constructed before FlimAPI::setupGraphics()
  FieldView(Scene &scene, const fvm::Mesh &mesh, const fvm::DeviceMesh &dmesh);
  // Unregisters its renderers (they reference the params owned here)
  ~FieldView();
  FieldView(const FieldView &) = delete;
  FieldView &operator=(const FieldView &) = delete;

  void setResult(const fvm::EvalResult &result);
  void clearResult();
  bool hasResult() const { return result.has_value(); }
  const std::optional<fvm::EvalResult> &getResult() const { return result; }

  // Recomputes what is displayed (call after changing the result or settings)
  void refresh();

  // Of the displayed quantity (see settings.component)
  const fvm::Stats &stats() const { return displayedStats; }

  FieldDisplaySettings settings;

private:
  struct alignas(16) FieldUniform {
    float vmin = 0.0f;
    float vmax = 1.0f;
    int colormap = 0;
    int showEdges = 1;
    int hasField = 0;
    int pad[3] = {};
  };
  struct ArrowInstance {
    float posLength[4];
    float dirValue[4];
  };
  struct EdgeInstance {
    float posLength[4]; // first node, length (0: hidden)
    float dirValue[4];  // unit tangent, value
    float radius[4];
  };

  Scene &scene;
  fvm::DeviceMesh dmesh;
  std::optional<fvm::EvalResult> result;
  fvm::Stats displayedStats;
  double cellSize = 1.0;
  // 2D mesh: the drawn polygons are the cells (in the z = 0 plane), faces and
  // edges (the same items) are drawn as segments
  bool planar = false;
  int amountArrows = 0;

  Mesh faceMesh;
  Mesh arrowMesh;
  Mesh edgeMesh;
  RenderParams faceParams;
  RenderParams arrowParams;
  RenderParams edgeParams;
  FieldUniform uniform;     // edges
  // Arrows: colored by value, or plain (hasField == 2) on 2D meshes, where
  // they lie on cells of the same color
  FieldUniform arrowUniform;
  FieldUniform faceUniform; // neutral when the result is on edges

  // render vertex -> (face, node) of the fvm mesh
  Kokkos::View<int *, fvm::MemSpace> vertexFace, vertexNode;
  Kokkos::View<int *, fvm::MemSpace> cellVisible;
  Kokkos::View<int *, fvm::MemSpace> faceShown;
  Kokkos::View<int *[2], fvm::MemSpace> edgeNodes;
  Kokkos::View<float *[12], fvm::MemSpace> edgeData;
  Kokkos::View<float *[12], fvm::MemSpace>::host_mirror_type hostEdgeData;
  Kokkos::View<float *[2], fvm::MemSpace> vertexData; // value, visible
  Kokkos::View<float *[2], fvm::MemSpace>::host_mirror_type hostVertexData;
  Kokkos::View<float *[8], fvm::MemSpace> arrowData;
  Kokkos::View<float *[8], fvm::MemSpace>::host_mirror_type hostArrowData;

  void buildFaceMesh(const fvm::Mesh &mesh);
  void buildCellMesh(const fvm::Mesh &mesh); // 2D meshes
};

} // namespace Flim
