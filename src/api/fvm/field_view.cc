#include "field_view.hh"

#include "api/render/mesh_utils.hh"
#include "api/scene.hh"
#include "api/tree/instance.hh"
#include "utils/checks.hh"
#include "vulkan/context.hh"
#include "vulkan/buffers/params_utils.hh"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <vector>

namespace Flim {

#define BINDING_FIELD_UNIFORM 1
#define BINDING_FIELD_ATTRIBUTE 7
#define BINDING_ARROW_INSTANCE 3

namespace {
// Open cylinder of radius 1 along +Y, from y = 0 to y = 1
Mesh createTube(int segments) {
  std::vector<Vertex> vertices;
  std::vector<Triangle> triangles;
  for (int i = 0; i < segments; i++) {
    const float a = 2.0f * M_PI * i / segments;
    const Vector3f radial(std::cos(a), 0.0f, std::sin(a));
    for (int end = 0; end < 2; end++) {
      Vertex v{};
      v.pos = radial + Vector3f(0, float(end), 0);
      v.normal = radial;
      vertices.push_back(v);
    }
  }
  for (int i = 0; i < segments; i++) {
    const uint32_t a = 2 * i, b = 2 * ((i + 1) % segments);
    triangles.push_back(Triangle(a, b, a + 1));
    triangles.push_back(Triangle(b, b + 1, a + 1));
  }
  return MeshUtils::createFromData(std::move(vertices), std::move(triangles));
}

// The Vulkan buffer of an attribute written by kernels, as rows of N floats
template <int N>
Kokkos::View<float *[N], Kokkos::LayoutRight, fvm::MemSpace,
             Kokkos::MemoryTraits<Kokkos::Unmanaged>>
kernelView(const RenderParams &params, int binding, size_t rows) {
  const Buffer &buffer =
      params.getAttributeDescriptors().at(binding)->getKernelBuffer();
  CHECK(size_t(buffer.getSize()) == rows * N * sizeof(float),
        "unexpected size of a kernel written attribute");
  return Kokkos::View<float *[N], Kokkos::LayoutRight, fvm::MemSpace,
                      Kokkos::MemoryTraits<Kokkos::Unmanaged>>(
      static_cast<float *>(buffer.getKernelPtr()), rows);
}
} // namespace

FieldView::FieldView(Scene &scene, const fvm::Mesh &mesh,
                     const fvm::DeviceMesh &dmesh)
    : scene(scene), dmesh(dmesh), faceMesh(MeshUtils::createNodalMesh()),
      arrowMesh(MeshUtils::createArrow()), edgeMesh(createTube(6)),
      faceParams("Field faces"), arrowParams("Field arrows"),
      edgeParams("Field edges") {
  CHECK(mesh.dimension() == fvm::Dimension::three ||
            mesh.dimension() == fvm::Dimension::two,
        "FieldView only displays 2D and 3D meshes");
  planar = mesh.dimension() == fvm::Dimension::two;
  if (planar)
    buildCellMesh(mesh);
  else
    buildFaceMesh(mesh);

  const auto &volumes = mesh.cellVolumes(); // areas in 2D
  double totalVolume = 0;
  for (double v : volumes)
    totalVolume += v;
  const double mean = totalVolume / mesh.topology.numCells();
  cellSize = planar ? std::sqrt(mean) : std::cbrt(mean);

  amountArrows = std::max({dmesh.count[fvm::LocationCell],
                           dmesh.count[fvm::LocationFace],
                           dmesh.count[fvm::LocationNode],
                           dmesh.count[fvm::LocationEdge]});
  const int amountEdges = dmesh.count[fvm::LocationEdge];
  faceShown = Kokkos::View<int *, fvm::MemSpace>("face_shown",
                                                 dmesh.count[fvm::LocationFace]);
  {
    edgeNodes = Kokkos::View<int *[2], fvm::MemSpace>("edge_nodes", amountEdges);
    auto nodes = Kokkos::create_mirror_view(edgeNodes);
    const auto &conn = mesh.topology.edgeToNodes();
    for (fvm::EdgeId e : mesh.topology.edges())
      for (int k = 0; k < 2; k++)
        nodes(static_cast<size_t>(e), k) = static_cast<int>(conn[e][k]);
    Kokkos::deep_copy(edgeNodes, nodes);
  }

  cellVisible = Kokkos::View<int *, fvm::MemSpace>(
      "cell_visible", dmesh.count[fvm::LocationCell]);

  // Faces
  ParamsUtils::createViewMatrixUniform(faceParams, BINDING_DEFAULT_VIEWS_UNIFORM,
                                       faceMesh, scene.camera);
  faceParams.setUniform(BINDING_FIELD_UNIFORM, FRAGMENT_SHADER_STAGE)
      .attachObj(faceUniform);
  ParamsUtils::createVerticesAttribute(faceParams,
                                       BINDING_DEFAULT_VERTICES_ATTRIBUTES);
  ParamsUtils::createInstanceMatrixAttribute(faceParams,
                                             BINDING_DEFAULT_INSTANCES_ATTRIBUTE);
  faceParams.setAttribute(BINDING_FIELD_ATTRIBUTE)
      .attach<Vector2f>()
      .kernelWritten()
      .add(0, VK_FORMAT_R32G32_SFLOAT);
  faceParams.vertexShader = Shader("shaders/field.vert.spv");
  faceParams.fragmentShader = Shader("shaders/field.frag.spv");
  faceParams.useBackfaceCulling = false;
  scene.registerMesh(faceMesh, faceParams);
  scene.instantiate(faceMesh);

  // Arrows: one instance per element, hidden ones get a zero length
  ParamsUtils::createViewMatrixUniform(
      arrowParams, BINDING_DEFAULT_VIEWS_UNIFORM, arrowMesh, scene.camera);
  arrowParams.setUniform(BINDING_FIELD_UNIFORM, FRAGMENT_SHADER_STAGE)
      .attachObj(arrowUniform);
  ParamsUtils::createVerticesAttribute(arrowParams,
                                       BINDING_DEFAULT_VERTICES_ATTRIBUTES);
  arrowParams.setAttribute(BINDING_ARROW_INSTANCE, AttributeRate::INSTANCE)
      .attach<ArrowInstance>()
      .kernelWritten()
      .add(offsetof(ArrowInstance, posLength), VK_FORMAT_R32G32B32A32_SFLOAT)
      .add(offsetof(ArrowInstance, dirValue), VK_FORMAT_R32G32B32A32_SFLOAT);
  arrowParams.vertexShader = Shader("shaders/arrow.vert.spv");
  arrowParams.fragmentShader = Shader("shaders/arrow.frag.spv");
  arrowParams.useBackfaceCulling = false;
  scene.registerMesh(arrowMesh, arrowParams);
  for (int i = 0; i < amountArrows; i++)
    scene.instantiate(arrowMesh);

  // Edges: one tube per edge, hidden ones get a zero length
  ParamsUtils::createViewMatrixUniform(edgeParams, BINDING_DEFAULT_VIEWS_UNIFORM,
                                       edgeMesh, scene.camera);
  edgeParams.setUniform(BINDING_FIELD_UNIFORM, FRAGMENT_SHADER_STAGE)
      .attachObj(uniform);
  ParamsUtils::createVerticesAttribute(edgeParams,
                                       BINDING_DEFAULT_VERTICES_ATTRIBUTES);
  edgeParams.setAttribute(BINDING_ARROW_INSTANCE, AttributeRate::INSTANCE)
      .attach<EdgeInstance>()
      .kernelWritten()
      .add(offsetof(EdgeInstance, posLength), VK_FORMAT_R32G32B32A32_SFLOAT)
      .add(offsetof(EdgeInstance, dirValue), VK_FORMAT_R32G32B32A32_SFLOAT)
      .add(offsetof(EdgeInstance, radius), VK_FORMAT_R32G32B32A32_SFLOAT);
  edgeParams.vertexShader = Shader("shaders/edge.vert.spv");
  edgeParams.fragmentShader = Shader("shaders/arrow.frag.spv");
  edgeParams.useBackfaceCulling = false;
  scene.registerMesh(edgeMesh, edgeParams);
  for (int i = 0; i < amountEdges; i++)
    scene.instantiate(edgeMesh);

  // Create the Vulkan buffers now: the kernels write into them
  for (const Mesh *m : {&faceMesh, &arrowMesh, &edgeMesh})
    scene.renderers.at(m->id)->setup();
  vertexData = kernelView<2>(faceParams, BINDING_FIELD_ATTRIBUTE,
                             faceMesh.vertices.size());
  arrowData = kernelView<8>(arrowParams, BINDING_ARROW_INSTANCE, amountArrows);
  edgeData = kernelView<12>(edgeParams, BINDING_ARROW_INSTANCE, amountEdges);

  refresh();
}

FieldView::~FieldView() {
  Kokkos::fence("field_view_destroy"); // no kernel may still use the buffers
  vkDeviceWaitIdle(context.device);
  scene.renderers.erase(faceMesh.id);
  scene.renderers.erase(arrowMesh.id);
  scene.renderers.erase(edgeMesh.id);
}

void FieldView::buildCellMesh(const fvm::Mesh &mesh) {
  // 2D: one polygon per cell, its nodes sorted by angle around the
  // barycenter (cells are convex, their node lists are not ordered)
  std::vector<Vertex> vertices;
  std::vector<Triangle> triangles;
  std::vector<int> vCell, vNode;
  const auto &centers = mesh.cellBarycenters();
  auto coord = [&](fvm::NodeId n, int d) { return mesh.geometry(n, d); };
  for (fvm::CellId c : mesh.topology.cells()) {
    auto cellNodes = mesh.topology.getCellNodes(c);
    std::vector<fvm::NodeId> nodes(cellNodes.begin(), cellNodes.end());
    const double cx = centers(c, 0), cy = centers(c, 1);
    std::sort(nodes.begin(), nodes.end(), [&](fvm::NodeId a, fvm::NodeId b) {
      return std::atan2(coord(a, 1) - cy, coord(a, 0) - cx) <
             std::atan2(coord(b, 1) - cy, coord(b, 0) - cx);
    });
    const uint32_t first = vertices.size();
    for (size_t i = 0; i < nodes.size(); i++) {
      Vertex v{};
      v.pos = Vector3f(coord(nodes[i], 0), coord(nodes[i], 1), 0);
      v.normal = Vector3f(0, 0, 1);
      // same edge drawing uvs as the faces of 3D meshes
      if (nodes.size() == 3) {
        static const float uv[3][2] = {{1, 0}, {0, 1}, {0, 0}};
        v.uv = Vector2f(uv[i][0], uv[i][1]);
      } else if (nodes.size() == 4) {
        static const float uv[4][2] = {{0, 0}, {1, 0}, {1, 1}, {0, 1}};
        v.uv = Vector2f(2 + uv[i][0], 2 + uv[i][1]);
      } else
        v.uv = Vector2f(-1, -1);
      vertices.push_back(v);
      vCell.push_back(static_cast<int>(c));
      vNode.push_back(static_cast<int>(nodes[i]));
    }
    for (size_t i = 1; i + 1 < nodes.size(); i++)
      triangles.push_back(Triangle(first, first + i, first + i + 1));
  }
  faceMesh = MeshUtils::createFromData(std::move(vertices), std::move(triangles));

  auto upload = [](const std::vector<int> &src, const std::string &name) {
    Kokkos::View<int *, Kokkos::HostSpace> host(name, src.size());
    std::memcpy(host.data(), src.data(), src.size() * sizeof(int));
    return Kokkos::create_mirror_view_and_copy(fvm::MemSpace(), host);
  };
  vertexFace = upload(vCell, "vertex_cell"); // a cell id in 2D
  vertexNode = upload(vNode, "vertex_node");
}

void FieldView::buildFaceMesh(const fvm::Mesh &mesh) {
  // Every face gets its own vertices: flat normals and per face values
  std::vector<Vertex> vertices;
  std::vector<Triangle> triangles;
  std::vector<int> vFace, vNode;
  const auto normals = mesh.faceUndirectionnedNormals();
  for (fvm::FaceId f : mesh.topology.faces()) {
    auto nodes = mesh.topology.getUnorderedFaceNodes(f);
    const uint32_t first = vertices.size();
    for (size_t i = 0; i < nodes.size; i++) {
      fvm::Coord p = mesh.geometry.coord(nodes[i]);
      Vertex v{};
      v.pos = Vector3f(p.data[0], p.data[1], p.data[2]);
      v.normal = Vector3f(normals(f, 0), normals(f, 1), normals(f, 2));
      // uvs used by the shader to draw the face edges: barycentric for
      // triangles, corners shifted to [2, 3] for quads, none (-1) for larger
      // polygons (their fan triangulation would show inner edges)
      if (nodes.size == 3) {
        static const float uv[3][2] = {{1, 0}, {0, 1}, {0, 0}};
        v.uv = Vector2f(uv[i][0], uv[i][1]);
      } else if (nodes.size == 4) {
        static const float uv[4][2] = {{0, 0}, {1, 0}, {1, 1}, {0, 1}};
        v.uv = Vector2f(2 + uv[i][0], 2 + uv[i][1]);
      } else
        v.uv = Vector2f(-1, -1);
      vertices.push_back(v);
      vFace.push_back(static_cast<int>(f));
      vNode.push_back(static_cast<int>(nodes[i]));
    }
    for (size_t i = 1; i + 1 < nodes.size; i++)
      triangles.push_back(Triangle(first, first + i, first + i + 1));
  }
  faceMesh = MeshUtils::createFromData(std::move(vertices), std::move(triangles));

  auto upload = [](const std::vector<int> &src, const std::string &name) {
    Kokkos::View<int *, Kokkos::HostSpace> host(name, src.size());
    std::memcpy(host.data(), src.data(), src.size() * sizeof(int));
    return Kokkos::create_mirror_view_and_copy(fvm::MemSpace(), host);
  };
  vertexFace = upload(vFace, "vertex_face");
  vertexNode = upload(vNode, "vertex_node");
}

void FieldView::setResult(const fvm::EvalResult &r) { result = r; }

void FieldView::clearResult() { result.reset(); }

void FieldView::refresh() {
  using fvm::LocationCell;
  using fvm::LocationEdge;
  using fvm::LocationFace;
  using fvm::LocationNode;
  using Policy = Kokkos::RangePolicy<fvm::ExecSpace>;

  const bool has = result.has_value();
  const bool vector = has && result->type == fvm::ValueType::Vector;
  const int loc = has && result->location ? *result->location : -1;
  const int component = vector ? settings.component : 0;
  Kokkos::View<const fvm::Val *, fvm::MemSpace> values;
  if (has && loc >= 0)
    values = result->values;

  // Range of the displayed quantity
  displayedStats = fvm::Stats{};
  double maxNorm = 0;
  if (has && loc >= 0) {
    displayedStats = fvm::Evaluator::stats(*result, component);
    maxNorm = vector ? fvm::Evaluator::stats(*result, 0).max : 0;
  }
  if (settings.autoRange) {
    double lo = displayedStats.min, hi = displayedStats.max;
    if (settings.rangeOverTime && settings.timeRangeValid) {
      lo = std::min(lo, settings.timeMin); // the scan may not be complete yet
      hi = std::max(hi, settings.timeMax);
    }
    settings.rangeMin = static_cast<float>(lo);
    settings.rangeMax = static_cast<float>(hi);
  }
  uniform.vmin = settings.rangeMin;
  uniform.vmax = settings.rangeMax;
  uniform.colormap = settings.colormap;
  uniform.showEdges = settings.showEdges;
  uniform.hasField = has && loc >= 0;
  faceUniform = uniform;
  // Results on segments (edges, and faces in 2D) are drawn as tubes
  const bool onSegments = loc == LocationEdge || (planar && loc == LocationFace);
  faceUniform.hasField = uniform.hasField && !onSegments;
  arrowUniform = uniform;
  if (planar && uniform.hasField)
    arrowUniform.hasField = 2;

  const fvm::DeviceMesh dm = dmesh;
  const auto s = settings;

  // 1. Cell visibility
  auto visible = cellVisible;
  const bool thresholdCells = s.threshold && loc == LocationCell;
  Kokkos::parallel_for(
      "field_cell_visibility", Policy(0, dm.count[LocationCell]),
      KOKKOS_LAMBDA(const int c) {
        bool vis = true;
        if (s.clip) {
          const double p = dm.position[LocationCell](c, s.clipAxis);
          vis = s.clipFlip ? p >= s.clipPosition : p <= s.clipPosition;
        }
        if (thresholdCells) {
          const double v = fvm::project(values(c), vector, component);
          vis = vis && v >= s.thresholdMin && v <= s.thresholdMax;
        }
        visible(c) = vis;
      });

  // 2. A face is drawn when exactly one side is visible
  auto shown = faceShown;
  Kokkos::parallel_for(
      "field_faces", Policy(0, dm.count[LocationFace]), KOKKOS_LAMBDA(const int f) {
        const int c1 = dm.faceCells(f, 1);
        shown(f) = visible(dm.faceCells(f, 0)) != (c1 >= 0 && visible(c1));
      });
  auto vFace = vertexFace, vNode = vertexNode;
  auto out = vertexData;
  if (planar) // vertices of cell polygons
    Kokkos::parallel_for(
        "field_vertices_2d", Policy(0, out.extent(0)), KOKKOS_LAMBDA(const int v) {
          const int c = vFace(v);
          double value = 0.0;
          if (loc == LocationCell)
            value = fvm::project(values(c), vector, component);
          else if (loc == LocationNode)
            value = fvm::project(values(vNode(v)), vector, component);
          out(v, 0) = static_cast<float>(value);
          out(v, 1) = visible(c) ? 1.0f : 0.0f;
        });
  else
  Kokkos::parallel_for(
      "field_vertices", Policy(0, out.extent(0)), KOKKOS_LAMBDA(const int v) {
        const int f = vFace(v);
        const int c0 = dm.faceCells(f, 0), c1 = dm.faceCells(f, 1);
        const bool v0 = visible(c0);
        const bool v1 = c1 >= 0 && visible(c1);
        double value = 0.0;
        if (loc == LocationCell)
          value = fvm::project(values(v0 || !v1 ? c0 : c1), vector, component);
        else if (loc == LocationFace)
          value = fvm::project(values(f), vector, component);
        else if (loc == LocationNode)
          value = fvm::project(values(vNode(v)), vector, component);
        out(v, 0) = static_cast<float>(value);
        out(v, 1) = v0 != v1 ? 1.0f : 0.0f;
      });

  // Edges of the drawn faces (2D: of the visible cells)
  const bool isPlanar = planar;
  auto edgeShown = [=] KOKKOS_FUNCTION(int e) {
    if (isPlanar) {
      const auto &adj = dm.adjacency[LocationEdge][LocationCell];
      for (int p = adj.offsets(e); p < adj.offsets(e + 1); p++)
        if (visible(adj.list(p)))
          return true;
      return false;
    }
    const auto &adj = dm.adjacency[LocationEdge][LocationFace];
    for (int p = adj.offsets(e); p < adj.offsets(e + 1); p++)
      if (shown(adj.list(p)))
        return true;
    return false;
  };
  auto edges = edgeData;
  auto eNodes = edgeNodes;
  const float radius = 0.04f * s.edgeWidth * cellSize;
  Kokkos::parallel_for(
      "field_edges", Policy(0, edges.extent(0)), KOKKOS_LAMBDA(const int e) {
        for (int k = 0; k < 12; k++)
          edges(e, k) = 0.0f;
        if (!onSegments || !edgeShown(e))
          return;
        const auto &p = dm.position[LocationNode];
        const int a = eNodes(e, 0);
        for (int d = 0; d < 3; d++) {
          edges(e, d) = static_cast<float>(p(a, d));
          edges(e, 4 + d) = static_cast<float>(dm.edgeTangent(e, d));
        }
        edges(e, 3) = static_cast<float>(dm.edgeLength(e));
        edges(e, 7) = static_cast<float>(fvm::project(values(e), vector, component));
        edges(e, 8) = radius;
      });

  // 3. Arrows
  auto arrows = arrowData;
  const bool showArrows = vector && s.showArrows && maxNorm > 0;
  const int amount = loc >= 0 ? dm.count[loc] : 0;
  const double scale = s.arrowScale * cellSize / (maxNorm > 0 ? maxNorm : 1);
  const float lift = static_cast<float>(0.1 * cellSize);
  Kokkos::parallel_for(
      "field_arrows", Policy(0, arrows.extent(0)), KOKKOS_LAMBDA(const int i) {
        for (int k = 0; k < 8; k++)
          arrows(i, k) = 0.0f;
        if (!showArrows || i >= amount)
          return;
        bool vis = false;
        if (loc == LocationCell)
          vis = visible(i);
        else if (loc == LocationEdge)
          vis = edgeShown(i);
        else if (loc == LocationFace) {
          const int c1 = dm.faceCells(i, 1);
          vis = visible(dm.faceCells(i, 0)) || (c1 >= 0 && visible(c1));
        } else {
          const auto &adj = dm.adjacency[LocationNode][LocationCell];
          for (int p = adj.offsets(i); p < adj.offsets(i + 1) && !vis; p++)
            vis = visible(adj.list(p));
        }
        const fvm::Val v = values(i);
        const double n = Kokkos::sqrt(v.x * v.x + v.y * v.y + v.z * v.z);
        if (!vis || n == 0.0)
          return;
        for (int d = 0; d < 3; d++)
          arrows(i, d) = static_cast<float>(dm.position[loc](i, d));
        if (isPlanar) // above the cells (2D meshes lie in z = 0)
          arrows(i, 2) = lift;
        arrows(i, 3) = static_cast<float>(scale * n);
        arrows(i, 4) = static_cast<float>(v.x / n);
        arrows(i, 5) = static_cast<float>(v.y / n);
        arrows(i, 6) = static_cast<float>(v.z / n);
        arrows(i, 7) = static_cast<float>(fvm::project(v, true, component));
      });

  // Vulkan reads these buffers in the frame submitted next
  Kokkos::fence("field_view_refresh");
}

} // namespace Flim
