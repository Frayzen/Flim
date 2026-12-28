// Tests of the 3D mesh port and of the function language (no Vulkan needed).
#include "fvm/expr/compiler.hh"
#include "fvm/expr/evaluator.hh"
#include "fvm/expr/script.hh"
#include "fvm/mesh/mesh.hh"
#include "fvm/mesh/mesh_io.hh"
#include "fvm/mesh/vtk_io.hh"
#include "vtk_fixtures.hh"
#include <Kokkos_Core.hpp>
#include <algorithm>
#include <cmath>
#include <functional>
#include <iostream>
#include <set>
#include <string>
#include <vector>

using namespace fvm;

static int failures = 0;
static int checks = 0;

#define EXPECT(cond)                                                           \
  do {                                                                         \
    ++checks;                                                                  \
    if (!(cond)) {                                                             \
      ++failures;                                                              \
      std::cerr << "  FAILED " << __FILE__ << ":" << __LINE__ << ": " #cond    \
                << '\n';                                                       \
    }                                                                          \
  } while (0)

#define EXPECT_NEAR(a, b)                                                      \
  do {                                                                         \
    ++checks;                                                                  \
    const double va = (a), vb = (b);                                           \
    if (std::abs(va - vb) > 1e-9 * (1 + std::abs(vb))) {                       \
      ++failures;                                                              \
      std::cerr << "  FAILED " << __FILE__ << ":" << __LINE__ << ": " #a       \
                << " = " << va << ", expected " << vb << '\n';                 \
    }                                                                          \
  } while (0)

static void test(const char *name, const std::function<void()> &fn) {
  int before = failures;
  try {
    fn();
  } catch (const std::exception &e) {
    ++failures;
    std::cerr << "  EXCEPTION: " << e.what() << '\n';
  }
  std::cout << (failures == before ? "[ OK ] " : "[FAIL] ") << name << '\n';
}

// ----------------------------------------------------------------- mesh ----

static void mesh1D() {
  Mesh mesh = createCartesianGrid({0.0}, {2.0}, {4});
  EXPECT(mesh.dimension() == 1);
  EXPECT(mesh.topology.numCells() == 4);
  EXPECT(mesh.topology.numFaces() == 5);
  EXPECT_NEAR(mesh.geometry(3, 0), 1.5);
  auto bary = mesh.cellBarycenters();
  EXPECT_NEAR(bary(0, 0), 0.25);
  EXPECT_NEAR(bary(3, 0), 1.75);
  for (double v : mesh.cellVolumes())
    EXPECT_NEAR(v, 0.5);
  for (double s : mesh.faceSurfaces())
    EXPECT_NEAR(s, 1.0);
  // Outward normal of the right face of cell 0 points to +x
  EXPECT_NEAR(mesh.faceNormal(0, 1).x(), 1.0);
  EXPECT_NEAR(mesh.faceNormal(1, 1).x(), -1.0);
}

static void mesh2D() {
  Mesh mesh = createCartesianGrid({0.0, 0.0}, {3.0, 2.0}, {3, 2});
  const Topology &topo = mesh.topology;
  EXPECT(topo.numCells() == 6);
  EXPECT(topo.numFaces() == 3 * 3 + 4 * 2);
  EXPECT(topo.numBoundaryFaces() == 10);
  double total = 0;
  for (double v : mesh.cellVolumes()) {
    EXPECT_NEAR(v, 1.0);
    total += v;
  }
  EXPECT_NEAR(total, 6.0);
  for (CellId c : topo.cells()) {
    EXPECT(topo.getCellNodes(c).size == 4);
    // Closed cell: sum of area-weighted outward normals is 0
    Coord closure(Dimension::two);
    for (FaceId f : topo.getCellFaces(c))
      closure += mesh.faceNormal(c, f) * mesh.faceSurfaces()[f];
    EXPECT_NEAR(closure.length(), 0.0);
  }
}

static void mesh3D() {
  const size_t nx = 3, ny = 4, nz = 2;
  Mesh mesh = createCartesianGrid({0, 0, 0}, {3.0, 2.0, 1.0}, {nx, ny, nz});
  const Topology &topo = mesh.topology;
  const double hx = 1.0, hy = 0.5, hz = 0.5;

  EXPECT(mesh.dimension() == 3);
  EXPECT(topo.numCells() == nx * ny * nz);
  EXPECT(topo.numNodes() == (nx + 1) * (ny + 1) * (nz + 1));
  EXPECT(topo.numFaces() == (nx + 1) * ny * nz + nx * (ny + 1) * nz +
                                nx * ny * (nz + 1));
  EXPECT(topo.numBoundaryFaces() == 2 * (nx * ny + ny * nz + nx * nz));

  double total = 0;
  for (double v : mesh.cellVolumes()) {
    EXPECT_NEAR(v, hx * hy * hz);
    total += v;
  }
  EXPECT_NEAR(total, 6.0);

  std::set<double> areas;
  for (double a : mesh.faceSurfaces())
    areas.insert(std::round(a * 1e6) / 1e6);
  EXPECT(areas == (std::set<double>{hy * hz, hx * hz, hx * hy}));

  for (CellId c : topo.cells()) {
    EXPECT(topo.getCellNodes(c).size == 8);
    EXPECT(topo.getCellFaces(c).size == 6);
    Coord center = mesh.cellBarycenter(c);
    Coord closure(Dimension::three);
    for (FaceId f : topo.getCellFaces(c)) {
      Coord n = mesh.faceNormal(c, f);
      EXPECT_NEAR(n.length(), 1.0);
      EXPECT(dot(n, mesh.faceBarycenter(f) - center) > 0); // outward
      closure += n * mesh.faceSurfaces()[f];
    }
    EXPECT_NEAR(closure.length(), 0.0);
  }

  // nz = 2: every cell touches a z boundary -> at most 5 neighbours; corner 3
  size_t maxNb = 0, minNb = 100;
  for (CellId c : topo.cells()) {
    maxNb = std::max(maxNb, topo.amountCellNeighbour(c));
    minNb = std::min(minNb, topo.amountCellNeighbour(c));
  }
  EXPECT(maxNb == 5);
  EXPECT(minNb == 3);

  // Corner node belongs to 1 cell and 3 faces, interior node to 8 cells
  EXPECT(topo.getNodeCells(0).size == 1);
  EXPECT(topo.getNodeFaces(0).size == 3);
  size_t maxNodeCells = 0;
  for (NodeId n : topo.nodes())
    maxNodeCells = std::max(maxNodeCells, topo.getNodeCells(n).size);
  EXPECT(maxNodeCells == 8);
}

// ------------------------------------------------------------ mesh io ----

static double totalVolume(const Mesh &mesh) {
  double total = 0;
  for (double v : mesh.cellVolumes())
    total += v;
  return total;
}

// Sum of area-weighted outward normals of every cell is 0
static void expectClosedCells(const Mesh &mesh) {
  for (CellId c : mesh.topology.cells()) {
    Coord closure(Dimension::three);
    for (FaceId f : mesh.topology.getCellFaces(c))
      closure += mesh.faceNormal(c, f) * mesh.faceSurfaces()[f];
    EXPECT_NEAR(closure.length(), 0.0);
  }
}

static void meshGmsh() {
  // Two tetrahedra sharing the face (1, 2, 3), format 2.2 with tags
  Mesh tets = parseGmsh(R"($MeshFormat
2.2 0 8
$EndMeshFormat
$Nodes
5
1 0 0 0
2 1 0 0
3 0 1 0
4 0 0 1
5 1 1 1
$EndNodes
$Elements
3
1 2 2 0 1 1 2 3
2 4 2 0 1 1 2 3 4
3 4 2 0 1 2 3 4 5
$EndElements
)");
  EXPECT(tets.topology.numCells() == 2);
  EXPECT(tets.topology.numFaces() == 7);
  EXPECT(tets.topology.numNodes() == 5);
  EXPECT(tets.topology.numBoundaryFaces() == 6);
  EXPECT_NEAR(tets.cellVolumes()[0], 1.0 / 6.0);
  EXPECT_NEAR(tets.cellVolumes()[1], 1.0 / 3.0); // (1,0,0)(0,1,0)(0,0,1)(1,1,1)
  EXPECT(tets.topology.amountCellNeighbour(0) == 1);
  expectClosedCells(tets);

  // Unit hexahedron in format 4.1, with an unused node in another entity
  Mesh hex = parseGmsh(R"($MeshFormat
4.1 0 8
$EndMeshFormat
$Nodes
2 9 1 9
0 1 0 1
9
5 5 5
3 1 0 8
1
2
3
4
5
6
7
8
0 0 0
1 0 0
1 1 0
0 1 0
0 0 1
1 0 1
1 1 1
0 1 1
$EndNodes
$Elements
1 1 1 1
3 1 5 1
1 1 2 3 4 5 6 7 8
$EndElements
)");
  EXPECT(hex.topology.numCells() == 1);
  EXPECT(hex.topology.numFaces() == 6);
  EXPECT(hex.topology.numNodes() == 8); // node 9 dropped
  EXPECT_NEAR(hex.cellVolumes()[0], 1.0);
  for (double a : hex.faceSurfaces())
    EXPECT_NEAR(a, 1.0);
  expectClosedCells(hex);

  auto throws = [](const std::string &content) {
    try {
      parseGmsh(content);
    } catch (const std::runtime_error &) {
      return true;
    }
    return false;
  };
  EXPECT(throws("hello"));
  EXPECT(throws("$MeshFormat\n2.2 1 8\n$EndMeshFormat\n")); // binary
  EXPECT(throws("$MeshFormat\n2.2 0 8\n$EndMeshFormat\n$Nodes\n3\n1 0 0 0\n2 "
                "1 0 0\n3 0 1 0\n$EndNodes\n$Elements\n1\n1 2 0 1 2 3\n"
                "$EndElements\n")); // only a triangle
}

static void meshShapes() {
  std::vector<std::array<double, 3>> nodes = {
      {0, 0, 0}, {1, 0, 0}, {1, 1, 0}, {0, 1, 0}, {0.5, 0.5, 1}};
  Mesh pyramid = buildVolumeMesh(nodes, {{CellShape::Pyramid, {0, 1, 2, 3, 4}}});
  EXPECT_NEAR(pyramid.cellVolumes()[0], 1.0 / 3.0);
  EXPECT(pyramid.topology.numFaces() == 5);
  expectClosedCells(pyramid);

  std::vector<std::array<double, 3>> pn = {{0, 0, 0}, {1, 0, 0}, {0, 1, 0},
                                           {0, 0, 2}, {1, 0, 2}, {0, 1, 2}};
  Mesh prism = buildVolumeMesh(pn, {{CellShape::Prism, {0, 1, 2, 3, 4, 5}}});
  EXPECT_NEAR(prism.cellVolumes()[0], 1.0);
  expectClosedCells(prism);

  // Non-conforming: three tetrahedra sharing a face
  std::vector<std::array<double, 3>> tn = {
      {0, 0, 0}, {1, 0, 0}, {0, 1, 0}, {0, 0, 1}, {0, 0, -1}, {1, 1, 1}};
  bool thrown = false;
  try {
    buildVolumeMesh(tn, {{CellShape::Tetrahedron, {0, 1, 2, 3}},
                         {CellShape::Tetrahedron, {0, 1, 2, 4}},
                         {CellShape::Tetrahedron, {0, 1, 2, 5}}});
  } catch (const std::runtime_error &) {
    thrown = true;
  }
  EXPECT(thrown);
}

static std::vector<SurfaceTriangle> boxSurface(double s) {
  std::vector<std::array<double, 3>> v;
  for (int i = 0; i < 8; i++)
    v.push_back({i & 1 ? s : -s, i & 2 ? s : -s, i & 4 ? s : -s});
  const int quads[6][4] = {{0, 1, 3, 2}, {4, 6, 7, 5}, {0, 4, 5, 1},
                           {2, 3, 7, 6}, {0, 2, 6, 4}, {1, 5, 7, 3}};
  std::vector<SurfaceTriangle> tris;
  for (auto &q : quads) {
    tris.push_back({{v[q[0]], v[q[1]], v[q[2]]}});
    tris.push_back({{v[q[0]], v[q[2]], v[q[3]]}});
  }
  return tris;
}

static std::vector<SurfaceTriangle> sphereSurface(int slices, int stacks) {
  auto point = [&](int i, int j) -> std::array<double, 3> {
    double phi = M_PI * i / stacks, theta = 2 * M_PI * j / slices;
    return {std::sin(phi) * std::cos(theta), std::cos(phi),
            std::sin(phi) * std::sin(theta)};
  };
  std::vector<SurfaceTriangle> tris;
  for (int i = 0; i < stacks; i++)
    for (int j = 0; j < slices; j++) {
      auto a = point(i, j), b = point(i + 1, j), c = point(i + 1, j + 1),
           d = point(i, j + 1);
      tris.push_back({{a, b, c}});
      tris.push_back({{a, c, d}});
    }
  return tris;
}

static void meshVoxelize() {
  Mesh box = voxelizeSurface(boxSurface(1.0), 8);
  EXPECT(box.topology.numCells() == 512);
  EXPECT_NEAR(totalVolume(box), 8.0);
  EXPECT(box.topology.numBoundaryFaces() == 6 * 64);

  Mesh sphere = voxelizeSurface(sphereSurface(64, 32), 24);
  const double exact = 4.0 / 3.0 * M_PI;
  EXPECT(std::abs(totalVolume(sphere) - exact) < 0.05 * exact);
  expectClosedCells(sphere);

  Mesh masked = createMaskedGrid({0, 0, 0}, {2, 2, 2}, {2, 2, 2},
                                 [](size_t i, size_t, size_t) { return i == 0; });
  EXPECT(masked.topology.numCells() == 4);
  EXPECT(masked.topology.numNodes() == 2 * 3 * 3);
  EXPECT_NEAR(totalVolume(masked), 4.0);

  bool thrown = false;
  try {
    voxelizeSurface({}, 8);
  } catch (const std::runtime_error &) {
    thrown = true;
  }
  EXPECT(thrown);
}

static void languageOnTets() {
  // Language on an unstructured tetrahedral mesh: closure and volume
  std::vector<std::array<double, 3>> nodes = {
      {0, 0, 0}, {1, 0, 0}, {0, 1, 0}, {0, 0, 1}, {1, 1, 1}};
  Mesh mesh = buildVolumeMesh(nodes, {{CellShape::Tetrahedron, {0, 1, 2, 3}},
                                      {CellShape::Tetrahedron, {1, 2, 3, 4}}});
  Evaluator ev(DeviceMesh::build(mesh));
  auto defs = parseProgram(R"(
    v() = sum(cell k : vol(k))
    c(cell c) = norm(sum(face f in c : area(f) * normal(f, c)))
  )").definitions;
  EXPECT_NEAR(ev.runScalar(ev.upload(compileFunction(defs, "v"))).x, 0.5);
  auto r = ev.run(ev.upload(compileFunction(defs, "c")));
  auto h = Kokkos::create_mirror_view_and_copy(Kokkos::HostSpace(), r.values);
  for (size_t i = 0; i < h.extent(0); i++)
    EXPECT_NEAR(h(i).x, 0.0);
}

// ------------------------------------------------------------- language ----

struct Fixture {
  Mesh mesh = createCartesianGrid({0, 0, 0}, {1, 1, 1}, {4, 4, 4});
  Evaluator evaluator{DeviceMesh::build(mesh)};

  std::vector<Definition> parse(const std::string &src) {
    ParseResult r = parseProgram(src);
    for (auto &e : r.errors)
      std::cerr << "  parse error line " << e.line << ": " << e.message
                << '\n';
    EXPECT(r.errors.empty());
    EXPECT(validateDefinitions(r.definitions).empty());
    return r.definitions;
  }

  EvalResult run(const std::string &src, const std::string &fn) {
    auto defs = parse(src);
    return evaluator.run(evaluator.upload(compileFunction(defs, fn)));
  }

  std::vector<Val> host(const EvalResult &r) {
    auto h = Kokkos::create_mirror_view_and_copy(Kokkos::HostSpace(), r.values);
    return std::vector<Val>(h.data(), h.data() + h.extent(0));
  }

  Val single(const std::string &src, const std::string &fn) {
    auto defs = parse(src);
    return evaluator.runScalar(evaluator.upload(compileFunction(defs, fn)));
  }
};

static void languageBasics() {
  Fixture fx;
  // Cell field from coordinates
  auto r = fx.run("f(cell c) = 2*x(c) + y(c)^2 - z(c)/2", "f");
  EXPECT(r.location == LocationCell);
  EXPECT(r.type == ValueType::Scalar);
  auto vals = fx.host(r);
  EXPECT(vals.size() == 64);
  for (CellId c : fx.mesh.topology.cells()) {
    Coord b = fx.mesh.cellBarycenter(c);
    EXPECT_NEAR(vals[c].x, 2 * b.x() + b.y() * b.y() - b.z() / 2);
  }
  // Precedence, unary minus, comparisons, if, time
  EXPECT_NEAR(fx.single("g() = -2^2 + 3*(1+1)", "g").x, 2.0);
  EXPECT_NEAR(fx.single("g() = if(1 < 2, 10, 20) + (3 >= 4)", "g").x, 10.0);
  EXPECT_NEAR(fx.single("g() = sin(0.5) + max(2, 5) + 7 % 4", "g").x,
              std::sin(0.5) + 8);
}

static void languageSums() {
  Fixture fx;
  const auto &topo = fx.mesh.topology;
  // Global reductions (hoisted)
  EXPECT_NEAR(fx.single("v() = sum(cell k : vol(k))", "v").x, 1.0);
  EXPECT_NEAR(fx.single("v() = sum(cell k : 1)", "v").x, 64.0);
  EXPECT_NEAR(fx.single("b() = sum(face f : boundary(f) * area(f))", "b").x,
              6.0);
  // Neighbour counts
  auto nb = fx.host(fx.run("nb(cell c) = sum(cell k in c : 1)", "nb"));
  for (CellId c : topo.cells())
    EXPECT_NEAR(nb[c].x, topo.amountCellNeighbour(c));
  // Nested sum: number of (neighbour, neighbour-of-neighbour) pairs
  auto nn =
      fx.host(fx.run("n2(cell c) = sum(cell k in c : sum(cell l in k : 1))",
                     "n2"));
  for (CellId c : topo.cells()) {
    double expected = 0;
    for (CellId k : topo.getCellNeighbour(c))
      expected += topo.amountCellNeighbour(k);
    EXPECT_NEAR(nn[c].x, expected);
  }
  // A whole-mesh sum that depends on the outer index is not hoisted
  auto dist = fx.host(fx.run(
      "d(cell c) = sum(cell k : (id(k) < id(c)))", "d"));
  for (CellId c : topo.cells())
    EXPECT_NEAR(dist[c].x, static_cast<double>(c));
  // Node / face sums
  auto nodeCells = fx.host(fx.run("n(node n) = sum(cell k in n : 1)", "n"));
  EXPECT_NEAR(nodeCells[0].x, 1.0);
  auto faceNodes = fx.host(fx.run("q(face f) = sum(node n in f : 1)", "q"));
  for (auto &v : faceNodes)
    EXPECT_NEAR(v.x, 4.0);
}

static void languageVectorsAndCalls() {
  Fixture fx;
  // Closure of every cell: sum of outward area-weighted normals = 0 (vector)
  auto closure = fx.run(
      "closure(cell c) = sum(face f in c : area(f) * normal(f, c))", "closure");
  EXPECT(closure.type == ValueType::Vector);
  for (auto &v : fx.host(closure))
    EXPECT_NEAR(std::sqrt(v.x * v.x + v.y * v.y + v.z * v.z), 0.0);

  // Green-Gauss gradient of a linear field is exact on interior cells
  const std::string src = R"(
    u(cell c) = 3*x(c) - 2*y(c) + z(c)
    # face value: average of the cells around the face
    uf(face f) = sum(cell k in f : u(k)) / sum(cell k in f : 1)
    gg(cell c) = sum(face f in c : area(f) * uf(f) * normal(f, c)) / vol(c)
    interior(cell c) = sum(cell k in c : 1) == 6
  )";
  auto grad = fx.host(fx.run(src, "gg"));
  auto interior = fx.host(fx.run(src, "interior"));
  int amountInterior = 0;
  for (size_t c = 0; c < grad.size(); c++) {
    if (interior[c].x == 0)
      continue;
    amountInterior++;
    EXPECT_NEAR(grad[c].x, 3.0);
    EXPECT_NEAR(grad[c].y, -2.0);
    EXPECT_NEAR(grad[c].z, 1.0);
  }
  EXPECT(amountInterior == 8);

  // Calls with several indices, zero-arg function used in an indexed one
  const std::string src2 = R"(
    flux(face f, cell c) = dot(normal(f, c), vec(1, 0, 0)) * area(f)
    total() = sum(cell k : vol(k))
    out(cell c) = sum(face f in c : flux(f, c)) + total()
    meanx() = sum(cell k : x(k) * vol(k)) / total()
  )";
  for (auto &v : fx.host(fx.run(src2, "out")))
    EXPECT_NEAR(v.x, 1.0);
  EXPECT_NEAR(fx.single(src2, "meanx").x, 0.5);
  // Vector components
  EXPECT_NEAR(fx.single("v() = cross(vec(1,0,0), vec(0,1,0)).z", "v").x, 1.0);

  // Stats
  auto r = fx.run("f(cell c) = x(c)", "f");
  Stats s = Evaluator::stats(r, 0);
  EXPECT_NEAR(s.min, 0.125);
  EXPECT_NEAR(s.max, 0.875);
  EXPECT_NEAR(s.mean, 0.5);
}

static void languageConditions() {
  Fixture fx; // 4^3 cells in [0, 1]^3
  // Scalars: 1 or 0, symbols and words, precedence below comparisons
  EXPECT_NEAR(fx.single("g() = (1 < 2) && (3 > 4)", "g").x, 0.0);
  EXPECT_NEAR(fx.single("g() = (1 < 2) || 0", "g").x, 1.0);
  EXPECT_NEAR(fx.single("g() = !0 + !3", "g").x, 1.0);
  EXPECT_NEAR(fx.single("g() = 1 < 2 and 2 < 3", "g").x, 1.0);
  EXPECT_NEAR(fx.single("g() = 1 + 1 == 2 and not 0", "g").x, 1.0);
  EXPECT_NEAR(fx.single("g() = 0 or 0", "g").x, 0.0);
  EXPECT_NEAR(fx.single("g() = 0 and 1 or 1", "g").x, 1.0); // and first
  EXPECT_NEAR(fx.single("g() = sum(cell k : x(k) < 0.5 and y(k) < 0.5)", "g").x,
              16.0);

  // bary: a vector for every kind of element
  for (const char *kind : {"cell", "face", "edge", "node"}) {
    auto r = fx.run(std::string("b(") + kind + " i) = bary(i) - pos(i)", "b");
    EXPECT(r.type == ValueType::Vector);
    for (auto &v : fx.host(r))
      EXPECT_NEAR(std::abs(v.x) + std::abs(v.y) + std::abs(v.z), 0.0);
  }

  // Vectors: per component, scalars apply to every component
  auto above = fx.host(fx.run("m(cell c) = bary(c) > 0.5", "m"));
  auto below = fx.host(fx.run("m(cell c) = 0.5 < bary(c)", "m"));
  auto clamp = fx.host(fx.run("m(cell c) = if(bary(c) > 0.5, bary(c), 0)", "m"));
  auto notv = fx.host(fx.run("m(cell c) = all(!(bary(c) > 0.5) == (bary(c) <= 0.5))", "m"));
  auto andv = fx.host(fx.run("m(cell c) = (bary(c) > 0.5) && vec(1, 0, 1)", "m"));
  auto orv = fx.host(fx.run("m(cell c) = (bary(c) > 0.5) || 0", "m"));
  for (CellId c : fx.mesh.topology.cells()) {
    const Coord b = fx.mesh.cellBarycenter(c);
    const double e[3] = {b.x() > 0.5 ? 1.0 : 0.0, b.y() > 0.5 ? 1.0 : 0.0,
                         b.z() > 0.5 ? 1.0 : 0.0};
    EXPECT(above[c].x == e[0] && above[c].y == e[1] && above[c].z == e[2]);
    EXPECT(below[c].x == e[0] && below[c].y == e[1] && below[c].z == e[2]);
    EXPECT_NEAR(clamp[c].x, e[0] * b.x());
    EXPECT_NEAR(clamp[c].y, e[1] * b.y());
    EXPECT_NEAR(clamp[c].z, e[2] * b.z());
    EXPECT_NEAR(notv[c].x, 1.0);
    EXPECT(andv[c].x == e[0] && andv[c].y == 0.0 && andv[c].z == e[2]);
    EXPECT(orv[c].x == e[0] && orv[c].y == e[1] && orv[c].z == e[2]);
  }
  EXPECT_NEAR(fx.single("g() = sum(cell k : all(bary(k) > 0.5))", "g").x, 8.0);
  EXPECT_NEAR(fx.single("g() = sum(cell k : any(bary(k) > 0.5))", "g").x, 56.0);
  EXPECT_NEAR(fx.single("g() = all(vec(1, 2, 3) == vec(1, 2, 3)) + any(vec(0, 0, 0))", "g").x,
              1.0);
}

static void languageErrors() {
  auto compileError = [](const std::string &src, const std::string &fn) {
    ParseResult r = parseProgram(src);
    if (!r.errors.empty())
      return true;
    if (!validateDefinitions(r.definitions).empty())
      return true;
    try {
      compileFunction(r.definitions, fn);
    } catch (const CompileError &) {
      return true;
    }
    return false;
  };
  EXPECT(compileError("f(cell c) = 1 +", "f"));                // syntax
  EXPECT(compileError("f(cell c) = vol(c) * area(c)", "f"));   // kind
  EXPECT(compileError("f(cell c) = c + 1", "f"));              // index value
  EXPECT(compileError("f(cell c) = pos(c) * pos(c)", "f"));    // vec * vec
  EXPECT(compileError("f(cell c) = g(c)\ng(cell c) = f(c)", "f")); // recursion
  EXPECT(compileError("f(cell c) = unknown(c)", "f"));
  EXPECT(compileError("f(face a, cell b) = 1", "f")); // 2 indices: not main
  EXPECT(compileError("f(face a) = sum(face b in a : 1)", "f"));
  EXPECT(compileError("f() = 1\nf() = 2", "f"));      // duplicate
  EXPECT(compileError("sin() = 1", "sin"));           // builtin
  EXPECT(!compileError("f(cell c) = sum(cell k in c :\n  1)", "f"));

  // One broken definition does not hide the others
  ParseResult r = parseProgram("a() = 1\nb() = 2 *\nc() = 3");
  EXPECT(r.definitions.size() == 2);
  EXPECT(r.errors.size() == 1 && r.errors[0].line == 2);
}

static void meshVtk() {
  auto check = [](const Mesh &m) {
    EXPECT(m.topology.numCells() == 6);  // the triangle is not a volume
    EXPECT(m.topology.numFaces() == 29); // voxel and hexahedron share a face
    double volume = 0;
    for (auto c : m.topology.cells())
      volume += m.cellVolumes()[c];
    EXPECT_NEAR(volume, 8.5);
    // cells are closed: correct node orders, voxel included
    for (auto c : m.topology.cells()) {
      double s[3] = {0, 0, 0};
      for (auto f : m.topology.getCellFaces(c))
        for (int d = 0; d < 3; d++)
          s[d] += m.faceSurfaces()[f] * m.faceNormal(c, f)[d];
      EXPECT_NEAR(std::abs(s[0]) + std::abs(s[1]) + std::abs(s[2]), 0.0);
    }
  };
  check(parseVtkLegacy(vtkLegacy42));
  check(parseVtkLegacy(vtkLegacy51));
  check(parseVtu(vtuAscii));
  check(parseVtu(vtuBinary));
  if (vtkHasZlib())
    check(parseVtu(vtuZlibBigEndian));

  // Structured datasets become hexahedra
  Mesh grid = parseVtkLegacy("# vtk DataFile Version 3.0\nbox\nASCII\n"
                             "DATASET RECTILINEAR_GRID\nDIMENSIONS 3 2 2\n"
                             "X_COORDINATES 3 float\n0 1 3\n"
                             "Y_COORDINATES 2 float\n0 2\n"
                             "Z_COORDINATES 2 float\n-1 1\n"
                             "POINT_DATA 12\nSCALARS a float\n");
  EXPECT(grid.topology.numCells() == 2);
  EXPECT_NEAR(grid.cellVolumes()[CellId(0)] + grid.cellVolumes()[CellId(1)],
              12.0);
  Mesh points = parseVtkLegacy("# vtk DataFile Version 3.0\nbox\nASCII\n"
                               "DATASET STRUCTURED_POINTS\nDIMENSIONS 3 3 3\n"
                               "ORIGIN 0 0 0\nSPACING 0.5 1 2\n");
  EXPECT(points.topology.numCells() == 8);
  EXPECT_NEAR(points.cellVolumes()[CellId(0)], 1.0);

  auto throws = [](auto &&fn) {
    try {
      fn();
    } catch (const std::runtime_error &) {
      return true;
    }
    return false;
  };
  const std::string onlyTriangle =
      "# vtk DataFile Version 3.0\nt\nASCII\nDATASET UNSTRUCTURED_GRID\n"
      "POINTS 3 float\n0 0 0 1 0 0 0 1 0\nCELLS 1 4\n3 0 1 2\n"
      "CELL_TYPES 1\n5\n";
  EXPECT(throws([&] { parseVtkLegacy(onlyTriangle); }));
  EXPECT(throws([&] { parseVtkLegacy("not a vtk file"); }));
  EXPECT(throws([&] { parseVtu("<VTKFile type=\"PolyData\">"); }));
  std::string truncated = vtuBinary;
  truncated.resize(truncated.size() / 2);
  EXPECT(throws([&] { parseVtu(truncated); }));
  EXPECT(throws([&] { readVtk("does_not_exist.vtu"); }));
}

// ----------------------------------------------------------------- edges ---

static void meshEdges() {
  // 3D grid: edges along x, y and z
  const size_t nx = 3, ny = 4, nz = 2;
  Mesh grid = createCartesianGrid({0, 0, 0}, {3, 2, 1}, {nx, ny, nz});
  const auto &topo = grid.topology;
  EXPECT(topo.topologicalDimension() == 3);
  EXPECT(topo.numEdges() == nx * (ny + 1) * (nz + 1) + (nx + 1) * ny * (nz + 1) +
                                (nx + 1) * (ny + 1) * nz);
  for (CellId c : topo.cells())
    EXPECT(topo.cellToEdges().rowSize(c) == 12);
  for (FaceId f : topo.faces())
    EXPECT(topo.faceToEdges().rowSize(f) == 4);
  for (EdgeId e : topo.edges()) {
    EXPECT(topo.edgeToCells().rowSize(e) >= 1 && topo.edgeToCells().rowSize(e) <= 4);
    EXPECT(topo.getEdgeNodes(e)[0] != topo.getEdgeNodes(e)[1]);
  }
  // Total length: every unit cell has 12 edges of lengths 1, 0.5, 0.5 (x, y, z)
  double total = 0;
  for (EdgeId e : topo.edges())
    total += grid.edgeLengths()[e];
  EXPECT_NEAR(total, nx * (ny + 1) * (nz + 1) * 1.0 + (nx + 1) * ny * (nz + 1) * 0.5 +
                         (nx + 1) * (ny + 1) * nz * 0.5);

  // Euler characteristic of two tetrahedra (a ball): V - E + F - C = 1
  Mesh tets = buildVolumeMesh(
      {{0, 0, 0}, {1, 0, 0}, {0, 1, 0}, {0, 0, 1}, {1, 1, 1}},
      {{CellShape::Tetrahedron, {0, 1, 2, 3}}, {CellShape::Tetrahedron, {1, 2, 3, 4}}});
  EXPECT(tets.topology.numEdges() == 9);
  EXPECT(int(tets.topology.numNodes()) - int(tets.topology.numEdges()) +
             int(tets.topology.numFaces()) - int(tets.topology.numCells()) == 1);

  // Language
  Evaluator ev(DeviceMesh::build(grid));
  auto run = [&](const std::string &src, const std::string &fn) {
    auto r = ev.run(ev.upload(compileFunction(parseProgram(src).definitions, fn)));
    auto h = Kokkos::create_mirror_view_and_copy(Kokkos::HostSpace(), r.values);
    return std::vector<Val>(h.data(), h.data() + h.extent(0));
  };
  for (auto &v : run("n(cell c) = sum(edge e in c : 1)", "n"))
    EXPECT_NEAR(v.x, 12.0);
  for (auto &v : run("n(edge e) = sum(node n in e : 1)", "n"))
    EXPECT_NEAR(v.x, 2.0);
  // tangent is a unit vector from the first to the second node
  auto tl = run("d(edge e) = norm(tangent(e)) + abs(dot(tangent(e), "
                "sum(node n in e : pos(n)) / 2 - pos(e)))", "d");
  for (auto &v : tl)
    EXPECT_NEAR(v.x, 1.0);
  auto len = run("l() = sum(edge e : length(e))", "l");
  EXPECT_NEAR(len[0].x, total);
  // Interior edges of the grid are shared by 4 cells (and 4 faces)
  auto deg = run("d(edge e) = (sum(cell k in e : 1) == 4) * "
                 "(sum(face f in e : 1) - 4)", "d");
  for (auto &v : deg)
    EXPECT_NEAR(v.x, 0.0);
  auto inner = run("d(edge e) = sum(cell k in e : 1) == 4", "d");
  size_t interior = 0;
  for (auto &v : inner)
    interior += v.x == 1.0;
  EXPECT(interior == (nx * (ny - 1) * (nz - 1) + (nx - 1) * ny * (nz - 1) +
                      (nx - 1) * (ny - 1) * nz));

  // 2D: edges are the faces
  Mesh flat = createCartesianGrid({0, 0}, {1, 1}, {3, 3});
  EXPECT(flat.topology.numEdges() == flat.topology.numFaces());
  for (FaceId f : flat.topology.faces()) {
    EdgeId e(static_cast<ItemIdBaseType>(f));
    EXPECT_NEAR(flat.edgeLengths()[e], flat.faceSurfaces()[f]);
    EXPECT(flat.topology.edgeToFaces()[e][0] == f);
    EXPECT(flat.topology.getEdgeNodes(e)[0] == flat.topology.getUnorderedFaceNodes(f)[0]);
  }
  Evaluator ev2(DeviceMesh::build(flat));
  auto r2 = ev2.run(ev2.upload(compileFunction(
                        parseProgram("n(cell c) = sum(edge e in c : 1) - sum(face f in c : 1)")
                            .definitions, "n")));
  auto h2 = Kokkos::create_mirror_view_and_copy(Kokkos::HostSpace(), r2.values);
  for (size_t i = 0; i < h2.extent(0); i++)
    EXPECT_NEAR(h2(i).x, 0.0);
}

// --------------------------------------------------------------- systems ---

// ---------------------------------------------------------------- scripts --

static Runtime runScript(const Evaluator &ev, const std::string &src,
                         bool expectSuccess = true) {
  Runtime rt(ev, parseScript(src));
  rt.runToEnd();
  if (expectSuccess && rt.error())
    std::cerr << "  script error line " << rt.error()->line << ": "
              << rt.error()->message << '\n';
  if (expectSuccess)
    EXPECT(!rt.error());
  return rt;
}

static std::vector<Val> hostValues(const EvalResult &r) {
  auto h = Kokkos::create_mirror_view_and_copy(Kokkos::HostSpace(), r.values);
  return std::vector<Val>(h.data(), h.data() + h.extent(0));
}

static std::vector<Val> fieldOf(const Runtime &rt, const std::string &name) {
  auto f = rt.field(name);
  EXPECT(f.has_value());
  return f ? hostValues(*f) : std::vector<Val>{};
}

static std::string errorOf(const Evaluator &ev, const std::string &src) {
  Runtime rt(ev, parseScript(src));
  rt.runToEnd();
  return rt.error() ? rt.error()->message : std::string();
}

static void scriptBasics() {
  Mesh mesh = createCartesianGrid({0, 0, 0}, {1, 1, 1}, {4, 4, 4});
  Evaluator ev(DeviceMesh::build(mesh));
  // Variables, loops, branches
  {
    Runtime rt = runScript(ev, R"(
      let a = 2
      let s = 0
      for i in 0..5 { s = s + i }      // 0 + 1 + 2 + 3 + 4
      let n = 3
      for j in 1..n {
        if j % 2 == 0 { a = a * 10 } else if j == 1 { a = a + 1 } else { a = -1 }
      }
      if s != 10 { let bad = 1 }
      let empty = 0; for k in 5..2 { empty = 1 }
    )");
    EXPECT_NEAR(*rt.variable("s"), 10.0);
    EXPECT_NEAR(*rt.variable("a"), 30.0); // j = 1: 3, j = 2: 30
    EXPECT(!rt.variable("bad"));          // never set
    EXPECT_NEAR(*rt.variable("empty"), 0.0);
    EXPECT_NEAR(*rt.variable("i"), 5.0);
  }
  // Fields: per element, from functions, copies, vectors, variables inside
  {
    Runtime rt = runScript(ev, R"(
      let k = 3
      field u(cell c) = x(c)
      field v = u                         // a copy
      u(cell c) = k * u(c)                // reads the old values
      field g(cell c) = bary(c)           // vector field
      fn mag(cell c) = norm(g(c))
      field m = mag                       // a function with one index
      field flux(face f) = sum(cell j in f : u(j)) / sum(cell j in f : 1)
      fn back(cell c) = sum(face f in c : flux(f)) / sum(face f in c : 1)
      field b = back
      fn total() = sum(cell j : u(j) * vol(j))
      let t = total()
    )");
    auto u = fieldOf(rt, "u"), v = fieldOf(rt, "v"), m = fieldOf(rt, "m");
    for (CellId c : mesh.topology.cells()) {
      const Coord p = mesh.cellBarycenter(c);
      EXPECT_NEAR(u[c].x, 3 * p.x());
      EXPECT_NEAR(v[c].x, p.x());
      EXPECT_NEAR(m[c].x, std::sqrt(p.x() * p.x() + p.y() * p.y() + p.z() * p.z()));
    }
    EXPECT_NEAR(*rt.variable("t"), 1.5); // 3 * mean of x
    EXPECT(rt.field("g")->type == ValueType::Vector);
    EXPECT(rt.field("flux")->location == LocationFace);
  }
  // Exports: frames by time, same time overwritten, single values
  {
    Runtime rt = runScript(ev, R"(
      field u(cell c) = 1
      fn total() = sum(cell j : u(j) * vol(j))
      export u as "temperature" at 0
      for n in 0..3 {
        u(cell c) = u(c) * 2
        export u temperature (n + 1) * 0.5     // positional form
      }
      u(cell c) = 100
      export u temperature 1                    // replaces the frame at t = 1
      export total as mass
      export u                                  // name u, t = 0
      print "total", total(), u
    )");
    const auto &e = rt.exports();
    EXPECT(e.size() == 3);
    const Export &t = e.at("temperature");
    EXPECT(t.frames.size() == 4);
    EXPECT_NEAR(t.frames[0].time, 0.0);
    EXPECT_NEAR(t.frames[3].time, 1.5);
    EXPECT_NEAR(hostValues(t.frames[1].result)[0].x, 2.0);
    EXPECT_NEAR(hostValues(t.frames[2].result)[0].x, 100.0);
    EXPECT_NEAR(hostValues(t.frames[3].result)[0].x, 8.0);
    EXPECT(!e.at("mass").location);
    EXPECT_NEAR(hostValues(e.at("mass").frames[0].result)[0].x, 100.0);
    EXPECT(e.count("u"));
    EXPECT(rt.output().size() == 1);
    EXPECT(rt.output()[0].rfind("total 100 u in [100, 100]", 0) == 0);
  }
  // Errors, with their line
  {
    Runtime rt(ev, parseScript("let a = 1\nfield u(cell c) = a\nlet b = nope(1)"));
    rt.runToEnd();
    EXPECT(rt.error() && rt.error()->line == 3);
    EXPECT(errorOf(ev, "field u(cell c) = 1\nu(face f) = 2").find("holds") != std::string::npos);
    EXPECT(!errorOf(ev, "fn u(cell c) = 1\nfield u(cell c) = 2").empty()); // name clash
    EXPECT(!errorOf(ev, "let x = 1 +").empty());                          // parse
    EXPECT(!errorOf(ev, "for i in 0..2 {\n let a = 1\n").empty());       // missing }
    EXPECT(!errorOf(ev, "fn f(cell c) = v(c)\nfield w = f\nfield v(cell c) = 1").empty());
    EXPECT(!errorOf(ev, "let a = bary(0)").empty());
    EXPECT(!errorOf(ev, "field u(cell c) = 1\nlet a = u").empty()); // a field, no index
  }
}

// Order 1 operators written in the language, for the field u (as in the
// syntax help and the default source of the app)
static const std::string ops =
    "fn du(face f) = sum(cell k in f : -u(k) * normal(f, k))\n"
    "fn dx(face f) = sum(cell k in f : -dot(bary(k), normal(f, k)))\n"
    "fn grad_u(face f) = if(boundary(f), vec(0, 0, 0), du(f) / dx(f))\n"
    "fn div_flux(cell c) = sum(face f in c : area(f) * dot(flux(f), normal(f, c))) / vol(c)\n";
static const std::string dirichlet =
    "fn grad_g(face f) = if(boundary(f), sum(cell k in f : (g(f) - u(k)) * normal(f, k)"
    " / dot(bary(f) - bary(k), normal(f, k))), du(f) / dx(f))\n";

static void scriptSystems() {
  Mesh mesh = createCartesianGrid({0, 0, 0}, {1, 1, 1}, {10, 4, 4});
  Evaluator ev(DeviceMesh::build(mesh));
  auto centers = mesh.cellBarycenters();

  // The simplest system: u + 3 = 0
  {
    Runtime rt = runScript(ev, "field u(cell c) = 0\nfn f(cell c) = u(c) + 3\nsolve f for u");
    for (auto &v : fieldOf(rt, "u"))
      EXPECT_NEAR(v.x, -3.0);
    EXPECT(rt.lastSolve() && rt.lastSolve()->newton == 1);
  }

  // Poisson -div(grad u) = 2, u = x (1 - x) on the boundary: Newton and the
  // explicit matrix agree, the assembled matrix reproduces the residual
  {
    Runtime rt = runScript(ev, ops + dirichlet + R"(
      field u(cell c) = 0
      fn g(face f) = x(f) * (1 - x(f))
      fn flux(face f) = grad_g(f)
      fn poisson(cell c) = -div_flux(c) - 2
      field r0 = poisson                   // residual at u = 0
      matrix A = assemble(poisson, u)
      field rhs(cell c) = -r0(c)
      field explicit = solve(A, rhs)       // A u + r0 = 0
      solve poisson for u                  // Newton
      field Au = A * u
      field check = poisson                // r(u) = A u + r0 (linear)
    )");
    auto u = fieldOf(rt, "u"), ex = fieldOf(rt, "explicit"), au = fieldOf(rt, "Au"),
         r0 = fieldOf(rt, "r0"), check = fieldOf(rt, "check");
    double err = 0, diff = 0, lin = 0;
    for (CellId c : mesh.topology.cells()) {
      const double x = centers(c, 0);
      err = std::max(err, std::abs(u[c].x - x * (1 - x)));
      diff = std::max(diff, std::abs(u[c].x - ex[c].x));
      lin = std::max(lin, std::abs(au[c].x + r0[c].x - check[c].x));
    }
    EXPECT(err < 1e-2);
    EXPECT(err > 0); // order 1 boundary flux: not exact
    EXPECT(diff < 1e-8);
    EXPECT(lin < 1e-7);
  }

  // Heat equation in a time loop, no flux on the boundary: the total is
  // conserved, the maximum decreases, every step exported
  {
    Runtime rt = runScript(ev, ops + R"(
      let dt = 0.01
      field u(cell c) = exp(-20 * ((x(c) - 0.3)^2 + (y(c) - 0.5)^2))
      field u_old = u
      fn flux(face f) = 0.05 * grad_u(f)
      fn heat(cell c) = (u(c) - u_old(c)) / dt - div_flux(c)
      fn total() = sum(cell k : u(k) * vol(k))
      fn top() = sum(cell k : u(k)^8)^(1 / 8)
      let m0 = total()
      let max0 = top()
      export u as T at 0
      for n in 0..5 {
        u_old = u
        solve heat for u
        export u as T at (n + 1) * dt
      }
      let m1 = total()
      let max1 = top()
    )");
    EXPECT(std::abs(*rt.variable("m1") - *rt.variable("m0")) < 1e-8 * *rt.variable("m0"));
    EXPECT(*rt.variable("max1") < *rt.variable("max0"));
    const Export &t = rt.exports().at("T");
    EXPECT(t.frames.size() == 6);
    EXPECT_NEAR(t.frames.back().time, 0.05);
  }

  // Gradients of a linear field are exact inside
  {
    Runtime rt = runScript(ev, ops + R"(
      field u(cell c) = 2 * x(c) + y(c)
      fn flux(face f) = grad_u(f)
      fn uf(face f) = sum(cell k in f : u(k)) / sum(cell k in f : 1)
      fn gg(cell c) = sum(face f in c : area(f) * uf(f) * normal(f, c)) / vol(c)
      fn inner(cell c) = sum(face f in c : boundary(f)) == 0
      field e(cell c) = inner(c) * norm(gg(c) - vec(2, 1, 0))
      field ef(face f) = (1 - boundary(f)) * abs(dot(grad_u(f) - vec(2, 1, 0), normal(f)))
    )");
    for (auto &v : fieldOf(rt, "e"))
      EXPECT_NEAR(v.x, 0.0);
    for (auto &v : fieldOf(rt, "ef"))
      EXPECT_NEAR(v.x, 0.0);
  }

  // Upwind advection of a constant is 0
  {
    Runtime rt = runScript(ev, R"(
      field u(cell c) = 1
      fn v(face f) = vec(1, 0.5, 0)
      fn vn(face f, cell c) = dot(v(f), normal(f, c))
      fn up(face f, cell c) = if(vn(f, c) > 0 or boundary(f), u(c), sum(cell k in f : u(k)) - u(c))
      field a(cell c) = sum(face f in c : area(f) * vn(f, c) * up(f, c)) / vol(c)
    )");
    for (auto &v : fieldOf(rt, "a"))
      EXPECT_NEAR(v.x, 0.0);
  }

  // Errors
  EXPECT(!errorOf(ev, "field u(cell c) = vec(1, 0, 0)\nfn r(cell c) = 1\nsolve r for u").empty());
  EXPECT(!errorOf(ev, "field u(cell c) = 1\nfn r(cell c) = u(c) - sum(cell k : u(k))\nsolve r for u").empty());
  EXPECT(!errorOf(ev, "field u(cell c) = 0\nfn r(face f) = 1\nsolve r for u").empty());
  EXPECT(!errorOf(ev, "field u(cell c) = 0\nfield v = solve(A, u)").empty()); // no matrix A
  EXPECT(!errorOf(ev, "field u(cell c) = 0\nmatrix A = u").empty());
  EXPECT(errorOf(ev, "field u(cell c) = 0\nfn r(cell c) = 0 * u(c)\nsolve r for u").empty());
}

// Heat and Poisson on a 2D grid: faces are the segments, edges the same items
static void scriptSystems2D() {
  {
    Mesh mesh = createCartesianGrid({-1, -1}, {1, 1}, {24, 24});
    Evaluator ev(DeviceMesh::build(mesh));
    Runtime rt = runScript(ev, ops + R"(
      let dt = 0.01
      field u(cell c) = exp(-10 * (x(c)^2 + y(c)^2))
      field u_old = u
      fn flux(face f) = 0.1 * grad_u(f)
      fn heat(cell c) = (u(c) - u_old(c)) / dt - div_flux(c)
      fn total() = sum(cell k : u(k) * vol(k))
      let m0 = total()
      for n in 0..10 { u_old = u; solve heat for u }
      let m1 = total()
    )");
    EXPECT(std::abs(*rt.variable("m1") - *rt.variable("m0")) < 1e-8 * *rt.variable("m0"));
  }
  {
    Mesh unit = createCartesianGrid({0, 0}, {1, 1}, {32, 32});
    Evaluator ev(DeviceMesh::build(unit));
    Runtime rt = runScript(ev, ops + dirichlet + R"(
      field u(cell c) = 0
      fn g(face f) = x(f) * (1 - x(f))
      fn flux(face f) = grad_g(f)
      fn poisson(cell c) = -div_flux(c) - 2
      solve poisson for u
    )");
    auto u = fieldOf(rt, "u");
    double err = 0;
    for (CellId c : unit.topology.cells()) {
      const double x = unit.cellBarycenter(c).x();
      err = std::max(err, std::abs(u[static_cast<size_t>(c)].x - x * (1 - x)));
    }
    EXPECT(err < 2e-2);
  }
}

int main(int argc, char *argv[]) {
  Kokkos::ScopeGuard guard(argc, argv);
  test("mesh 1D", mesh1D);
  test("mesh 2D", mesh2D);
  test("mesh 3D", mesh3D);
  test("mesh gmsh", meshGmsh);
  test("mesh shapes", meshShapes);
  test("mesh voxelize", meshVoxelize);
  test("mesh vtk", meshVtk);
  test("mesh edges", meshEdges);
  test("language on tetrahedra", languageOnTets);
  test("language basics", languageBasics);
  test("language sums", languageSums);
  test("language vectors and calls", languageVectorsAndCalls);
  test("language conditions", languageConditions);
  test("language errors", languageErrors);
  test("script systems 2D", scriptSystems2D);
  test("script basics", scriptBasics);
  test("script systems", scriptSystems);
  std::cout << checks - failures << "/" << checks << " checks passed\n";
  return failures == 0 ? 0 : 1;
}
