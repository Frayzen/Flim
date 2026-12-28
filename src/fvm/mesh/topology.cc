#include "fvm/mesh/topology.hh"
#include <algorithm>
#include <cassert>
#include <map>
#include <vector>

namespace fvm {

Topology TopologyBuilder::build() const {
  Topology res(nbNodes);
  res.cell_to_faces = cell_to_faces.build();
  res.face_to_nodes = face_to_nodes.build();
  res.face_to_cells = FaceArray<CellId>(numFaces(), 2);
  for (FaceId faceId : res.faces()) {
    res.face_to_cells(faceId, 0) = EmptyItem;
    res.face_to_cells(faceId, 1) = EmptyItem;
  }
  for (CellId cellId : res.cells()) {
    for (FaceId faceId : res.getCellFaces(cellId)) {
      if (res.face_to_cells(faceId, 0) == EmptyItem)
        res.face_to_cells(faceId, 0) = cellId;
      else {
        assert(res.face_to_cells(faceId, 1) == EmptyItem &&
               "A face cannot be shared by more than two cells");
        res.face_to_cells(faceId, 1) = cellId;
      }
    }
  }
  return res;
}

ItemValues<FaceId> Topology::getCellFaces(CellId cellId) const {
  return cell_to_faces[cellId];
}

OrderedItemValues<NodeId> Topology::getFaceNodes(CellId cellId,
                                                 FaceId faceId) const {
  return OrderedItemValues<NodeId>(face_to_nodes[faceId],
                                   face_to_cells(faceId, 0) == cellId);
}

ItemValues<NodeId> Topology::getUnorderedFaceNodes(FaceId faceId) const {
  return face_to_nodes[faceId];
}

void Topology::buildCellToNodes() const {
  CellVectorBuilder<NodeId> builder;
  for (CellId cellId : cells()) {
    std::vector<NodeId> nodes;
    auto cellFaces = getCellFaces(cellId);
    bool polyhedral = false;
    for (FaceId faceId : cellFaces)
      polyhedral |= face_to_nodes.rowSize(faceId) > 2;

    if (!polyhedral) {
      // 1D (point faces) or 2D (edge faces, listed in cyclic order): taking
      // the last node of each face oriented from the cell walks the boundary.
      for (FaceId faceId : cellFaces) {
        auto faceNodes = getFaceNodes(cellId, faceId);
        nodes.push_back(faceNodes[faceNodes.size - 1]);
      }
    } else {
      // 3D: unique nodes, in order of appearance
      for (FaceId faceId : cellFaces)
        for (NodeId n : getUnorderedFaceNodes(faceId))
          if (std::find(nodes.begin(), nodes.end(), n) == nodes.end())
            nodes.push_back(n);
    }
    builder.appendRow(nodes);
  }
  cell_to_nodes = builder.build();
}

const CellVector<NodeId> &Topology::cellToNodes() const {
  if (!cell_to_nodes)
    buildCellToNodes();
  return *cell_to_nodes;
}

ItemValues<NodeId> Topology::getCellNodes(CellId cellId) const {
  return cellToNodes()[cellId];
}

ItemValues<CellId> Topology::getFaceCells(FaceId faceId) const {
  auto res = face_to_cells[faceId];
  res.size = (res[1] == EmptyItem) ? 1 : 2;
  return res;
}

void Topology::buildCellNeighbours() const {
  CellVectorBuilder<CellId> builder;
  for (CellId cellId : cells()) {
    std::vector<CellId> neighbours;
    for (FaceId face : getCellFaces(cellId)) {
      CellId c0 = face_to_cells(face, 0);
      CellId c1 = face_to_cells(face, 1);
      if (c0 == cellId && c1 != EmptyItem)
        neighbours.push_back(c1);
      else if (c1 == cellId)
        neighbours.push_back(c0);
    }
    builder.appendRow(neighbours);
  }
  cell_neighbours = builder.build();
}

const CellVector<CellId> &Topology::cellNeighbours() const {
  if (!cell_neighbours)
    buildCellNeighbours();
  return *cell_neighbours;
}

ItemValues<CellId> Topology::getCellNeighbour(CellId cellId) const {
  return cellNeighbours()[cellId];
}

size_t Topology::amountCellNeighbour(CellId cellId) const {
  return cellNeighbours().rowSize(cellId);
}

const NodeVector<CellId> &Topology::nodeToCells() const {
  if (!node_to_cells)
    node_to_cells = invertConnectivity(cellToNodes(), numNodes());
  return *node_to_cells;
}

const NodeVector<FaceId> &Topology::nodeToFaces() const {
  if (!node_to_faces)
    node_to_faces = invertConnectivity(face_to_nodes, numNodes());
  return *node_to_faces;
}

ItemValues<CellId> Topology::getNodeCells(NodeId nodeId) const {
  return nodeToCells()[nodeId];
}

ItemValues<FaceId> Topology::getNodeFaces(NodeId nodeId) const {
  return nodeToFaces()[nodeId];
}

bool Topology::isBoundaryFace(FaceId f) const {
  return face_to_cells(f, 1) == EmptyItem;
}

void Topology::buildBoundFaceIds() const {
  if (face_to_bound_face && bound_face_to_face)
    return;
  size_t nbBoundary = 0;
  face_to_bound_face.emplace(numFaces());
  for (FaceId f : faces()) {
    if (isBoundaryFace(f))
      nbBoundary++;
    (*face_to_bound_face)[f] = EmptyItem;
  }
  BoundFaceId cur = 0;
  bound_face_to_face.emplace(nbBoundary);
  for (FaceId f : faces()) {
    if (isBoundaryFace(f)) {
      (*face_to_bound_face)[f] = cur;
      (*bound_face_to_face)[cur] = f;
      cur++;
    }
  }
}

const FaceValue<BoundFaceId> &Topology::getFaceToBoundFace() const {
  buildBoundFaceIds();
  return *face_to_bound_face;
}

const BoundFaceValue<FaceId> &Topology::getBoundFaceToFace() const {
  buildBoundFaceIds();
  return *bound_face_to_face;
}

size_t Topology::numBoundaryFaces() const {
  buildBoundFaceIds();
  return bound_face_to_face->size();
}

int Topology::topologicalDimension() const {
  size_t maxNodes = 0;
  for (size_t f = 0; f < numFaces(); f++)
    maxNodes = std::max(maxNodes, face_to_nodes.rowSize(FaceId(f)));
  return maxNodes <= 1 ? 1 : maxNodes == 2 ? 2 : 3;
}

namespace {
template <ItemId Kind> PerItemVector<Kind, ItemIdT<Kind>> identity(size_t n) {
  PerItemVectorBuilder<Kind, ItemIdT<Kind>> b;
  for (size_t i = 0; i < n; i++)
    b.appendRow({ItemIdT<Kind>(static_cast<ItemIdBaseType>(i))});
  return b.build();
}
// Same CSR data, rows and values reinterpreted as other item kinds
template <ItemId NewFrom, ItemId NewTo, ItemId From, ItemId To>
PerItemVector<NewFrom, ItemIdT<NewTo>>
relabel(const PerItemVector<From, ItemIdT<To>> &conn) {
  PerItemVectorBuilder<NewFrom, ItemIdT<NewTo>> b;
  for (size_t i = 0; i < conn.size(); i++) {
    std::vector<ItemIdT<NewTo>> row;
    for (auto v : conn[ItemIdT<From>(static_cast<ItemIdBaseType>(i))])
      row.push_back(ItemIdT<NewTo>(static_cast<ItemIdBaseType>(v)));
    b.appendRow(row);
  }
  return b.build();
}
} // namespace

void Topology::buildEdges() const {
  Edges e;
  const int dim = topologicalDimension();
  if (dim == 3) {
    std::map<std::pair<NodeId, NodeId>, EdgeId> ids;
    EdgeVectorBuilder<NodeId> edgeNodes;
    FaceVectorBuilder<EdgeId> faceEdges;
    for (FaceId f : faces()) {
      auto nodes = getUnorderedFaceNodes(f);
      std::vector<EdgeId> row;
      for (size_t i = 0; i < nodes.size; i++) {
        NodeId a = nodes[i], b = nodes[(i + 1) % nodes.size];
        auto key = a < b ? std::make_pair(a, b) : std::make_pair(b, a);
        auto [it, inserted] = ids.emplace(
            key, EdgeId(static_cast<ItemIdBaseType>(edgeNodes.size())));
        if (inserted)
          edgeNodes.appendRow({key.first, key.second});
        row.push_back(it->second);
      }
      faceEdges.appendRow(row);
    }
    e.edge_to_nodes = edgeNodes.build();
    e.face_to_edges = faceEdges.build();
    CellVectorBuilder<EdgeId> cellEdges;
    for (CellId c : cells()) {
      std::vector<EdgeId> row;
      for (FaceId f : getCellFaces(c))
        for (EdgeId edge : e.face_to_edges[f])
          if (std::find(row.begin(), row.end(), edge) == row.end())
            row.push_back(edge);
      cellEdges.appendRow(row);
    }
    e.cell_to_edges = cellEdges.build();
  } else if (dim == 2) {
    e.edge_to_nodes = relabel<ItemId::edge, ItemId::node>(face_to_nodes);
    e.face_to_edges = relabel<ItemId::face, ItemId::edge>(identity<ItemId::face>(numFaces()));
    e.cell_to_edges = relabel<ItemId::cell, ItemId::edge>(cell_to_faces);
  } else {
    e.edge_to_nodes = relabel<ItemId::edge, ItemId::node>(cellToNodes());
    FaceVectorBuilder<EdgeId> faceEdges;
    for (FaceId f : faces()) {
      std::vector<EdgeId> row;
      for (CellId c : getFaceCells(f))
        row.push_back(EdgeId(static_cast<ItemIdBaseType>(c)));
      faceEdges.appendRow(row);
    }
    e.face_to_edges = faceEdges.build();
    e.cell_to_edges = relabel<ItemId::cell, ItemId::edge>(identity<ItemId::cell>(numCells()));
  }
  const size_t amountEdges = e.edge_to_nodes.size();
  e.edge_to_faces = invertConnectivity(e.face_to_edges, amountEdges);
  e.edge_to_cells = invertConnectivity(e.cell_to_edges, amountEdges);
  e.node_to_edges = invertConnectivity(e.edge_to_nodes, numNodes());
  edges_ = std::move(e);
}

const Topology::Edges &Topology::edgeData() const {
  if (!edges_)
    buildEdges();
  return *edges_;
}
const EdgeVector<NodeId> &Topology::edgeToNodes() const { return edgeData().edge_to_nodes; }
const FaceVector<EdgeId> &Topology::faceToEdges() const { return edgeData().face_to_edges; }
const CellVector<EdgeId> &Topology::cellToEdges() const { return edgeData().cell_to_edges; }
const EdgeVector<FaceId> &Topology::edgeToFaces() const { return edgeData().edge_to_faces; }
const EdgeVector<CellId> &Topology::edgeToCells() const { return edgeData().edge_to_cells; }
const NodeVector<EdgeId> &Topology::nodeToEdges() const { return edgeData().node_to_edges; }

std::ostream &operator<<(std::ostream &os, const Topology &topo) {
  os << "Topology\n========\n";
  os << "Cells     : " << topo.numCells() << '\n';
  os << "Faces     : " << topo.numFaces() << '\n';
  os << "Nodes     : " << topo.numNodes() << "\n\n";

  os << "Cell -> Faces\n";
  for (CellId c : topo.cells()) {
    os << "  Cell " << c << " : ";
    printRange(os, topo.getCellFaces(c));
    os << '\n';
  }
  os << "\nFace -> Nodes\n";
  for (FaceId f : topo.faces()) {
    os << "  Face " << f << " : ";
    printRange(os, topo.getUnorderedFaceNodes(f));
    os << '\n';
  }
  os << "\nCell -> Nodes\n";
  for (CellId c : topo.cells()) {
    os << "  Cell " << c << " : ";
    printRange(os, topo.getCellNodes(c));
    os << '\n';
  }
  return os;
}

} // namespace fvm
