#include "fvm/mesh/mesh.hh"
#include <algorithm>
#include <cassert>
#include <cmath>
#include <map>
#include <stdexcept>

namespace fvm {

Mesh::Mesh(Geometry geometry, Topology topology)
    : geometry(geometry), topology(topology) {
  if (geometry.numNodes() < topology.numNodes())
    throw std::invalid_argument("Geometry has fewer nodes than the topology");
}

CellValue<double> Mesh::cellVolumes() const {
  if (!m_cell_volumes) {
    CellValue<double> res(topology.numCells());
    for (CellId c : topology.cells())
      res[c] = computeCellVolume(c);
    m_cell_volumes = res;
  }
  return *m_cell_volumes;
}

FaceValue<double> Mesh::faceSurfaces() const {
  if (!m_face_surface) {
    FaceValue<double> res(topology.numFaces());
    for (FaceId f : topology.faces())
      res[f] = computeFaceSurface(f);
    m_face_surface = res;
  }
  return *m_face_surface;
}

CellArray<double> Mesh::cellBarycenters() const {
  if (!m_cell_barycenter) {
    CellArray<double> res(topology.numCells(), geometry.dimension);
    for (CellId c : topology.cells()) {
      Coord b = computeBarycenter(topology.getCellNodes(c));
      for (int d = 0; d < geometry.dimension; d++)
        res(c, d) = b.data[d];
    }
    m_cell_barycenter = res;
  }
  return *m_cell_barycenter;
}

FaceArray<double> Mesh::faceBarycenters() const {
  if (!m_face_barycenter) {
    FaceArray<double> res(topology.numFaces(), geometry.dimension);
    for (FaceId f : topology.faces()) {
      Coord b = computeBarycenter(topology.getUnorderedFaceNodes(f));
      for (int d = 0; d < geometry.dimension; d++)
        res(f, d) = b.data[d];
    }
    m_face_barycenter = res;
  }
  return *m_face_barycenter;
}

FaceArray<double> Mesh::faceUndirectionnedNormals() const {
  if (!m_face_normals) {
    FaceArray<double> res(topology.numFaces(), geometry.dimension);
    for (FaceId f : topology.faces()) {
      Coord n = computeFaceNormal(f);
      for (int d = 0; d < geometry.dimension; d++)
        res(f, d) = n.data[d];
    }
    m_face_normals = res;
  }
  return *m_face_normals;
}

Coord Mesh::faceNormal(CellId cellId, FaceId faceId) const {
  Coord normal(faceUndirectionnedNormals()[faceId]);
  auto faceCells = topology.getFaceCells(faceId);
  assert(faceCells[0] == cellId ||
         (faceCells.size == 2 && faceCells[1] == cellId));
  return faceCells[0] == cellId ? normal : -normal;
}

EdgeValue<double> Mesh::edgeLengths() const {
  if (!m_edge_lengths) {
    const size_t n = topology.numEdges();
    EdgeValue<double> lengths(n);
    EdgeArray<double> centers(n, dimension()), tangents(n, dimension());
    for (EdgeId e : topology.edges()) {
      auto nodes = topology.getEdgeNodes(e);
      Coord a = geometry.coord(nodes[0]), b = geometry.coord(nodes[1]);
      double length = 0;
      for (size_t d = 0; d < dimension(); d++)
        length += (b[d] - a[d]) * (b[d] - a[d]);
      length = std::sqrt(length);
      lengths[e] = length;
      for (size_t d = 0; d < dimension(); d++) {
        centers(e, d) = 0.5 * (a[d] + b[d]);
        tangents(e, d) = length > 0 ? (b[d] - a[d]) / length : 0.0;
      }
    }
    m_edge_lengths = lengths;
    m_edge_barycenter = centers;
    m_edge_tangents = tangents;
  }
  return *m_edge_lengths;
}

EdgeArray<double> Mesh::edgeBarycenters() const {
  edgeLengths();
  return *m_edge_barycenter;
}

EdgeArray<double> Mesh::edgeTangents() const {
  edgeLengths();
  return *m_edge_tangents;
}

Coord Mesh::faceVectorArea(FaceId faceId) const {
  assert(geometry.dimension == Dimension::three);
  auto nodes = topology.getUnorderedFaceNodes(faceId);
  Coord res(Dimension::three);
  for (size_t i = 0; i < nodes.size; i++) {
    Coord a = geometry.coord(nodes[i]);
    Coord b = geometry.coord(nodes[(i + 1) % nodes.size]);
    res += cross(a, b);
  }
  return res * 0.5;
}

double Mesh::computeFaceSurface(FaceId faceId) const {
  auto nodes = topology.getUnorderedFaceNodes(faceId);
  switch (nodes.size) {
  case 1:
    return 1.0;
  case 2:
    return geometry.coord(nodes[0]).distance(geometry.coord(nodes[1]));
  default:
    return faceVectorArea(faceId).length();
  }
}

Coord Mesh::computeFaceNormal(FaceId faceId) const {
  auto nodes = topology.getUnorderedFaceNodes(faceId);
  CellId owner = topology.getFaceCells(faceId)[0];
  Coord toFace = faceBarycenter(faceId) - cellBarycenter(owner);
  Coord normal(geometry.dimension);
  switch (nodes.size) {
  case 1: // 1D: the face is a point
    normal.x() = 1.0;
    break;
  case 2: { // 2D: rotate the edge by 90 degrees
    Coord edge = geometry.coord(nodes[1]) - geometry.coord(nodes[0]);
    normal.x() = edge.y();
    normal.y() = -edge.x();
    normal = normal.normalized();
    break;
  }
  default: // 3D polygon
    normal = faceVectorArea(faceId).normalized();
  }
  if (dot(normal, toFace) < 0)
    normal = -normal;
  return normal;
}

double Mesh::computeCellVolume(CellId cellId) const {
  switch (geometry.dimension) {
  case 1: {
    auto nodes = topology.getCellNodes(cellId);
    assert(nodes.size == 2);
    return geometry.coord(nodes[0]).distance(geometry.coord(nodes[1]));
  }
  case 2: { // shoelace formula on the ordered boundary nodes
    auto nodes = topology.getCellNodes(cellId);
    double res = 0.0;
    for (size_t i = 0; i < nodes.size; ++i) {
      Coord a = geometry.coord(nodes[i]);
      Coord b = geometry.coord(nodes[(i + 1) % nodes.size]);
      res += a.x() * b.y() - b.x() * a.y();
    }
    return std::abs(res) * 0.5;
  }
  default: {
    // Divergence theorem: V = 1/3 sum_f (x_f - c) . S_f. Exact for planar
    // faces, as any point of the face plane gives the same dot product.
    Coord center = cellBarycenter(cellId);
    double res = 0.0;
    for (FaceId f : topology.getCellFaces(cellId))
      res += std::abs(dot(faceBarycenter(f) - center, faceVectorArea(f)));
    return res / 3.0;
  }
  }
}

Coord Mesh::computeBarycenter(ItemValues<NodeId> nodes) const {
  Coord res(geometry.dimension);
  for (NodeId node : nodes)
    res += geometry.coord(node);
  return res / static_cast<double>(nodes.size);
}

Mesh createCartesianGrid(std::vector<double> from, std::vector<double> to,
                         std::vector<size_t> amountCells) {
  if (from.size() != to.size() || amountCells.size() != to.size())
    throw std::invalid_argument("createCartesianGrid: inconsistent sizes");
  if (amountCells.empty() || amountCells.size() > 3)
    throw std::invalid_argument("createCartesianGrid: dimension must be 1-3");

  Dimension dim = static_cast<int>(amountCells.size());
  std::vector<size_t> amountNodes(dim);
  size_t totalNodes = 1;
  for (int d = 0; d < dim; ++d) {
    amountNodes[d] = amountCells[d] + 1;
    totalNodes *= amountNodes[d];
  }

  // Nodes are stored row-major, the last axis varying fastest
  Geometry geometry(totalNodes, dim);
  for (size_t node = 0; node < totalNodes; node++) {
    size_t remaining = node;
    for (int d = dim - 1; d >= 0; --d) {
      size_t gridIdx = remaining % amountNodes[d];
      remaining /= amountNodes[d];
      double fraction = static_cast<double>(gridIdx) / amountCells[d];
      geometry(static_cast<ItemIdBaseType>(node), d) =
          from[d] + fraction * (to[d] - from[d]);
    }
  }

  auto nodeAt = [&](std::vector<size_t> coords) -> NodeId {
    size_t idx = 0, stride = 1;
    for (int d = static_cast<int>(coords.size()) - 1; d >= 0; --d) {
      idx += coords[d] * stride;
      stride *= amountNodes[d];
    }
    return static_cast<ItemIdBaseType>(idx);
  };

  TopologyBuilder tbuilder(totalNodes);
  std::map<std::vector<ItemIdBaseType>, FaceId> uniqueFaces;
  auto getOrCreateFace = [&](const std::vector<NodeId> &faceNodes) -> FaceId {
    std::vector<ItemIdBaseType> key(faceNodes.begin(), faceNodes.end());
    std::sort(key.begin(), key.end());
    auto it = uniqueFaces.find(key);
    if (it != uniqueFaces.end())
      return it->second;
    FaceId newFace = static_cast<ItemIdBaseType>(tbuilder.numFaces());
    tbuilder.face_to_nodes.appendRow(faceNodes);
    uniqueFaces.emplace(key, newFace);
    return newFace;
  };

  if (dim == Dimension::one) {
    for (size_t i = 0; i < amountCells[0]; ++i) {
      FaceId f0 = getOrCreateFace({nodeAt({i})});
      FaceId f1 = getOrCreateFace({nodeAt({i + 1})});
      tbuilder.cell_to_faces.appendRow({f0, f1});
    }
  } else if (dim == Dimension::two) {
    for (size_t i = 0; i < amountCells[0]; ++i)
      for (size_t j = 0; j < amountCells[1]; ++j) {
        NodeId n00 = nodeAt({i, j}), n10 = nodeAt({i + 1, j});
        NodeId n11 = nodeAt({i + 1, j + 1}), n01 = nodeAt({i, j + 1});
        // Cyclic order (required to recover the ordered cell nodes)
        tbuilder.cell_to_faces.appendRow(
            {getOrCreateFace({n00, n10}), getOrCreateFace({n10, n11}),
             getOrCreateFace({n11, n01}), getOrCreateFace({n01, n00})});
      }
  } else {
    for (size_t i = 0; i < amountCells[0]; ++i)
      for (size_t j = 0; j < amountCells[1]; ++j)
        for (size_t k = 0; k < amountCells[2]; ++k) {
          NodeId n000 = nodeAt({i, j, k}), n100 = nodeAt({i + 1, j, k});
          NodeId n110 = nodeAt({i + 1, j + 1, k}), n010 = nodeAt({i, j + 1, k});
          NodeId n001 = nodeAt({i, j, k + 1}), n101 = nodeAt({i + 1, j, k + 1});
          NodeId n111 = nodeAt({i + 1, j + 1, k + 1});
          NodeId n011 = nodeAt({i, j + 1, k + 1});
          tbuilder.cell_to_faces.appendRow({
              getOrCreateFace({n000, n010, n110, n100}), // k-
              getOrCreateFace({n001, n101, n111, n011}), // k+
              getOrCreateFace({n000, n100, n101, n001}), // j-
              getOrCreateFace({n010, n011, n111, n110}), // j+
              getOrCreateFace({n000, n001, n011, n010}), // i-
              getOrCreateFace({n100, n110, n111, n101}), // i+
          });
        }
  }

  return Mesh(geometry, tbuilder.build());
}

} // namespace fvm
