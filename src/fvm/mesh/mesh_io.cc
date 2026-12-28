#include "fvm/mesh/mesh_io.hh"
#include <algorithm>
#include <cmath>
#include <fstream>
#include <map>
#include <sstream>
#include <stdexcept>
#include <unordered_map>

namespace fvm {

namespace {

// Local faces of each shape (indices into CellDescription::nodes), each one a
// cycle around the face
const std::vector<std::vector<int>> &localFaces(CellShape shape) {
  static const std::vector<std::vector<int>> tet = {
      {0, 2, 1}, {0, 1, 3}, {0, 3, 2}, {1, 2, 3}};
  static const std::vector<std::vector<int>> hex = {
      {0, 3, 2, 1}, {4, 5, 6, 7}, {0, 1, 5, 4},
      {1, 2, 6, 5}, {2, 3, 7, 6}, {3, 0, 4, 7}};
  static const std::vector<std::vector<int>> prism = {
      {0, 2, 1}, {3, 4, 5}, {0, 1, 4, 3}, {1, 2, 5, 4}, {2, 0, 3, 5}};
  static const std::vector<std::vector<int>> pyramid = {
      {0, 3, 2, 1}, {0, 1, 4}, {1, 2, 4}, {2, 3, 4}, {3, 0, 4}};
  switch (shape) {
  case CellShape::Tetrahedron:
    return tet;
  case CellShape::Hexahedron:
    return hex;
  case CellShape::Prism:
    return prism;
  case CellShape::Pyramid:
    return pyramid;
  }
  throw std::logic_error("unknown cell shape");
}

// Gmsh element type -> 3D shape (high order elements list corners first)
bool gmshShape(int type, CellShape &shape) {
  switch (type) {
  case 4:  // tet4
  case 11: // tet10
    shape = CellShape::Tetrahedron;
    return true;
  case 5:  // hex8
  case 12: // hex27
  case 17: // hex20
    shape = CellShape::Hexahedron;
    return true;
  case 6:  // prism6
  case 13: // prism18
  case 18: // prism15
    shape = CellShape::Prism;
    return true;
  case 7:  // pyramid5
  case 14: // pyramid14
  case 19: // pyramid13
    shape = CellShape::Pyramid;
    return true;
  default:
    return false;
  }
}

[[noreturn]] void gmshError(const std::string &msg) {
  throw std::runtime_error("gmsh: " + msg);
}

// Skips to the line following `$Section`; returns false at end of input.
bool seekSection(std::istream &in, const std::string &section) {
  std::string line;
  while (std::getline(in, line)) {
    if (!line.empty() && line.back() == '\r')
      line.pop_back();
    if (line == section)
      return true;
  }
  return false;
}

struct GmshData {
  std::vector<std::array<double, 3>> nodes;
  std::unordered_map<long, size_t> nodeIndex; // gmsh tag -> index
  std::vector<CellDescription> cells;

  void addNode(long tag, double x, double y, double z) {
    nodeIndex[tag] = nodes.size();
    nodes.push_back({x, y, z});
  }

  void addElement(int type, const std::vector<long> &nodeTags) {
    CellShape shape;
    if (!gmshShape(type, shape))
      return; // points, lines, surfaces...
    CellDescription cell{shape, {}};
    const size_t corners = amountCorners(shape);
    if (nodeTags.size() < corners)
      gmshError("element with too few nodes");
    for (size_t i = 0; i < corners; i++) {
      auto it = nodeIndex.find(nodeTags[i]);
      if (it == nodeIndex.end())
        gmshError("element uses unknown node " + std::to_string(nodeTags[i]));
      cell.nodes[i] = it->second;
    }
    cells.push_back(cell);
  }
};

void parseGmsh2(std::istream &in, GmshData &data) {
  if (!seekSection(in, "$Nodes"))
    gmshError("missing $Nodes");
  size_t amount;
  in >> amount;
  for (size_t i = 0; i < amount; i++) {
    long tag;
    double x, y, z;
    if (!(in >> tag >> x >> y >> z))
      gmshError("truncated $Nodes");
    data.addNode(tag, x, y, z);
  }
  if (!seekSection(in, "$Elements"))
    gmshError("missing $Elements");
  in >> amount;
  std::string line;
  std::getline(in, line);
  for (size_t i = 0; i < amount; i++) {
    if (!std::getline(in, line))
      gmshError("truncated $Elements");
    std::istringstream ls(line);
    long tag;
    int type, amountTags;
    ls >> tag >> type >> amountTags;
    for (int t = 0; t < amountTags; t++)
      ls >> tag;
    std::vector<long> nodes;
    long n;
    while (ls >> n)
      nodes.push_back(n);
    data.addElement(type, nodes);
  }
}

void parseGmsh4(std::istream &in, GmshData &data) {
  if (!seekSection(in, "$Nodes"))
    gmshError("missing $Nodes");
  size_t blocks, amount;
  long minTag, maxTag;
  in >> blocks >> amount >> minTag >> maxTag;
  for (size_t b = 0; b < blocks; b++) {
    int entityDim, entityTag, parametric;
    size_t inBlock;
    if (!(in >> entityDim >> entityTag >> parametric >> inBlock))
      gmshError("truncated $Nodes");
    std::vector<long> tags(inBlock);
    for (auto &t : tags)
      in >> t;
    for (size_t i = 0; i < inBlock; i++) {
      double x, y, z, u;
      in >> x >> y >> z;
      for (int p = 0; p < parametric * entityDim; p++)
        in >> u;
      data.addNode(tags[i], x, y, z);
    }
  }
  if (!seekSection(in, "$Elements"))
    gmshError("missing $Elements");
  in >> blocks >> amount >> minTag >> maxTag;
  std::string line;
  for (size_t b = 0; b < blocks; b++) {
    int entityDim, entityTag, type;
    size_t inBlock;
    if (!(in >> entityDim >> entityTag >> type >> inBlock))
      gmshError("truncated $Elements");
    std::getline(in, line);
    for (size_t i = 0; i < inBlock; i++) {
      if (!std::getline(in, line))
        gmshError("truncated $Elements");
      std::istringstream ls(line);
      long tag, n;
      ls >> tag;
      std::vector<long> nodes;
      while (ls >> n)
        nodes.push_back(n);
      data.addElement(type, nodes);
    }
  }
}

} // namespace

size_t amountCorners(CellShape shape) {
  switch (shape) {
  case CellShape::Tetrahedron:
    return 4;
  case CellShape::Hexahedron:
    return 8;
  case CellShape::Prism:
    return 6;
  case CellShape::Pyramid:
    return 5;
  }
  return 0;
}

Mesh buildVolumeMesh(const std::vector<std::array<double, 3>> &nodes,
                     const std::vector<CellDescription> &cells) {
  if (cells.empty())
    throw std::runtime_error("the mesh has no 3D cell");

  // Keep only the nodes used by cells
  std::vector<ItemIdBaseType> remap(nodes.size(), EmptyItem);
  ItemIdBaseType amountNodes = 0;
  for (const auto &cell : cells)
    for (size_t i = 0; i < amountCorners(cell.shape); i++) {
      if (cell.nodes[i] >= nodes.size())
        throw std::runtime_error("cell uses an out of range node");
      if (remap[cell.nodes[i]] == EmptyItem)
        remap[cell.nodes[i]] = amountNodes++;
    }

  Geometry geometry(amountNodes, Dimension::three);
  for (size_t n = 0; n < nodes.size(); n++)
    if (remap[n] != EmptyItem)
      for (int d = 0; d < 3; d++)
        geometry(remap[n], d) = nodes[n][d];

  TopologyBuilder builder(amountNodes);
  std::map<std::vector<ItemIdBaseType>, FaceId> uniqueFaces;
  std::vector<int> faceUses;
  for (const auto &cell : cells) {
    std::vector<FaceId> cellFaces;
    for (const auto &local : localFaces(cell.shape)) {
      std::vector<NodeId> faceNodes;
      for (int i : local)
        faceNodes.push_back(remap[cell.nodes[i]]);
      std::vector<ItemIdBaseType> key(faceNodes.begin(), faceNodes.end());
      std::sort(key.begin(), key.end());
      auto [it, inserted] = uniqueFaces.emplace(
          key, static_cast<ItemIdBaseType>(builder.numFaces()));
      if (inserted) {
        builder.face_to_nodes.appendRow(faceNodes);
        faceUses.push_back(0);
      }
      if (++faceUses[it->second] > 2)
        throw std::runtime_error(
            "non-conforming mesh: a face is shared by more than two cells");
      cellFaces.push_back(it->second);
    }
    builder.cell_to_faces.appendRow(cellFaces);
  }
  return Mesh(geometry, builder.build());
}

Mesh parseGmsh(const std::string &content) {
  std::istringstream in(content);
  if (!seekSection(in, "$MeshFormat"))
    gmshError("not a gmsh file (missing $MeshFormat)");
  double version;
  int fileType, dataSize;
  if (!(in >> version >> fileType >> dataSize))
    gmshError("invalid $MeshFormat");
  if (fileType != 0)
    gmshError("binary files are not supported, export as ASCII");

  GmshData data;
  if (version >= 2.0 && version < 3.0)
    parseGmsh2(in, data);
  else if (version >= 4.1 && version < 5.0)
    parseGmsh4(in, data);
  else {
    std::ostringstream v;
    v << version;
    gmshError("unsupported format version " + v.str() +
              " (supported: 2.2 and 4.1)");
  }
  if (data.cells.empty())
    gmshError("no 3D element found (only volume meshes are supported)");
  return buildVolumeMesh(data.nodes, data.cells);
}

Mesh readGmsh(const std::string &path) {
  std::ifstream file(path);
  if (!file)
    throw std::runtime_error("cannot open " + path);
  std::stringstream content;
  content << file.rdbuf();
  return parseGmsh(content.str());
}

Mesh createMaskedGrid(std::array<double, 3> from, std::array<double, 3> to,
                      std::array<size_t, 3> n,
                      const std::function<bool(size_t, size_t, size_t)> &keep) {
  std::vector<std::array<double, 3>> nodes;
  nodes.reserve((n[0] + 1) * (n[1] + 1) * (n[2] + 1));
  for (size_t i = 0; i <= n[0]; i++)
    for (size_t j = 0; j <= n[1]; j++)
      for (size_t k = 0; k <= n[2]; k++)
        nodes.push_back({from[0] + (to[0] - from[0]) * i / n[0],
                         from[1] + (to[1] - from[1]) * j / n[1],
                         from[2] + (to[2] - from[2]) * k / n[2]});
  auto node = [&](size_t i, size_t j, size_t k) {
    return (i * (n[1] + 1) + j) * (n[2] + 1) + k;
  };
  std::vector<CellDescription> cells;
  for (size_t i = 0; i < n[0]; i++)
    for (size_t j = 0; j < n[1]; j++)
      for (size_t k = 0; k < n[2]; k++)
        if (keep(i, j, k))
          cells.push_back(
              {CellShape::Hexahedron,
               {node(i, j, k), node(i + 1, j, k), node(i + 1, j + 1, k),
                node(i, j + 1, k), node(i, j, k + 1), node(i + 1, j, k + 1),
                node(i + 1, j + 1, k + 1), node(i, j + 1, k + 1)}});
  return buildVolumeMesh(nodes, cells);
}

Mesh voxelizeSurface(const std::vector<SurfaceTriangle> &triangles,
                     size_t resolution) {
  if (triangles.empty())
    throw std::runtime_error("the surface has no triangle");
  if (resolution == 0)
    throw std::runtime_error("the resolution must be positive");

  std::array<double, 3> lo{1e300, 1e300, 1e300}, hi{-1e300, -1e300, -1e300};
  for (const auto &t : triangles)
    for (const auto &p : t.p)
      for (int d = 0; d < 3; d++) {
        lo[d] = std::min(lo[d], p[d]);
        hi[d] = std::max(hi[d], p[d]);
      }
  double longest = std::max({hi[0] - lo[0], hi[1] - lo[1], hi[2] - lo[2]});
  if (!(longest > 0))
    throw std::runtime_error("the surface is degenerate");
  const double h = longest / resolution;
  std::array<size_t, 3> n;
  std::array<double, 3> from, to;
  for (int d = 0; d < 3; d++) {
    n[d] = std::max<size_t>(1, std::ceil((hi[d] - lo[d]) / h - 1e-9));
    double center = 0.5 * (lo[d] + hi[d]);
    from[d] = center - 0.5 * n[d] * h;
    to[d] = center + 0.5 * n[d] * h;
  }

  // Inside test: for each (j, k) row, intersect the ray parallel to x going
  // through the cell centers with every triangle, then use the parity of the
  // crossings on the left of each cell center. The ray is slightly shifted to
  // avoid hitting edges exactly.
  std::vector<char> inside(n[0] * n[1] * n[2], 0);
  std::vector<double> hits;
  for (size_t j = 0; j < n[1]; j++)
    for (size_t k = 0; k < n[2]; k++) {
      const double y = from[1] + (j + 0.5) * h + 1.234567e-7 * h;
      const double z = from[2] + (k + 0.5) * h + 2.345678e-7 * h;
      hits.clear();
      for (const auto &t : triangles) {
        const auto &a = t.p[0], &b = t.p[1], &c = t.p[2];
        // Barycentric coordinates of (y, z) in the triangle projected on yz
        double det = (b[1] - a[1]) * (c[2] - a[2]) - (c[1] - a[1]) * (b[2] - a[2]);
        if (std::abs(det) < 1e-300)
          continue;
        double u = ((y - a[1]) * (c[2] - a[2]) - (c[1] - a[1]) * (z - a[2])) / det;
        double v = ((b[1] - a[1]) * (z - a[2]) - (y - a[1]) * (b[2] - a[2])) / det;
        if (u < 0 || v < 0 || u + v > 1)
          continue;
        hits.push_back(a[0] + u * (b[0] - a[0]) + v * (c[0] - a[0]));
      }
      std::sort(hits.begin(), hits.end());
      size_t crossed = 0;
      for (size_t i = 0; i < n[0]; i++) {
        const double x = from[0] + (i + 0.5) * h;
        while (crossed < hits.size() && hits[crossed] < x)
          crossed++;
        inside[(i * n[1] + j) * n[2] + k] = crossed % 2;
      }
    }

  if (std::find(inside.begin(), inside.end(), 1) == inside.end())
    throw std::runtime_error("no cell is inside the surface (is it closed?)");
  return createMaskedGrid(from, to, n, [&](size_t i, size_t j, size_t k) {
    return inside[(i * n[1] + j) * n[2] + k] != 0;
  });
}

} // namespace fvm
