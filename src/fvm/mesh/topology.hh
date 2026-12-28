#pragma once

#include "fvm/mesh/item_id.hh"
#include "fvm/mesh/item_values.hh"
#include "fvm/mesh/per_item.hh"
#include <iostream>
#include <optional>
#include <ranges>

namespace fvm {

// Mesh connectivity. Only (cell -> faces) and (face -> nodes) are required,
// everything else is derived lazily on first use.
class Topology {
private:
  FaceArray<CellId> face_to_cells; // (amountFaces x 2), EmptyItem if boundary

  mutable std::optional<CellVector<NodeId>> cell_to_nodes;
  mutable std::optional<CellVector<CellId>> cell_neighbours;
  mutable std::optional<NodeVector<CellId>> node_to_cells;
  mutable std::optional<NodeVector<FaceId>> node_to_faces;
  mutable std::optional<FaceValue<BoundFaceId>> face_to_bound_face;
  mutable std::optional<BoundFaceValue<FaceId>> bound_face_to_face;

  // Edges: the 1D items. 3D: unique node pairs of the face polygons.
  // 2D: an edge is the face with the same id. 1D: the cell with the same id.
  struct Edges {
    EdgeVector<NodeId> edge_to_nodes; // 2 nodes
    FaceVector<EdgeId> face_to_edges;
    CellVector<EdgeId> cell_to_edges;
    EdgeVector<FaceId> edge_to_faces;
    EdgeVector<CellId> edge_to_cells;
    NodeVector<EdgeId> node_to_edges;
  };
  mutable std::optional<Edges> edges_;

  void buildCellToNodes() const;
  void buildCellNeighbours() const;
  void buildBoundFaceIds() const;
  void buildEdges() const;
  const Edges &edgeData() const;

public:
  CellVector<FaceId> cell_to_faces;
  FaceVector<NodeId> face_to_nodes;

  size_t nbNodes;

  explicit Topology(size_t nbNodes) : nbNodes(nbNodes) {}

  size_t numCells() const { return cell_to_faces.size(); }
  size_t numFaces() const { return face_to_nodes.size(); }
  size_t numNodes() const { return nbNodes; }
  size_t numEdges() const { return edgeData().edge_to_nodes.size(); }
  // 1, 2 or 3, deduced from the faces (points, segments or polygons)
  int topologicalDimension() const;
  auto cells() const {
    return std::views::iota(ItemIdBaseType{0},
                            static_cast<ItemIdBaseType>(numCells())) |
           std::views::transform([](ItemIdBaseType i) { return CellId(i); });
  }
  auto faces() const {
    return std::views::iota(ItemIdBaseType{0},
                            static_cast<ItemIdBaseType>(numFaces())) |
           std::views::transform([](ItemIdBaseType i) { return FaceId(i); });
  }
  auto edges() const {
    return std::views::iota(ItemIdBaseType{0},
                            static_cast<ItemIdBaseType>(numEdges())) |
           std::views::transform([](ItemIdBaseType i) { return EdgeId(i); });
  }
  auto nodes() const {
    return std::views::iota(ItemIdBaseType{0},
                            static_cast<ItemIdBaseType>(numNodes())) |
           std::views::transform([](ItemIdBaseType i) { return NodeId(i); });
  }

  template <ItemId itemType> size_t numItems() const {
    if constexpr (itemType == ItemId::cell)
      return numCells();
    else if constexpr (itemType == ItemId::face)
      return numFaces();
    else if constexpr (itemType == ItemId::node)
      return numNodes();
    else if constexpr (itemType == ItemId::edge)
      return numEdges();
    else
      static_assert(itemType == ItemId::cell, "Unknown item");
  }

  ItemValues<FaceId> getCellFaces(CellId cellId) const;
  // Face nodes read with the orientation seen from cellId
  OrderedItemValues<NodeId> getFaceNodes(CellId cellId, FaceId faceId) const;
  ItemValues<NodeId> getUnorderedFaceNodes(FaceId faceId) const;
  // 1D/2D: nodes ordered along the cell boundary. 3D: unique nodes of the cell.
  ItemValues<NodeId> getCellNodes(CellId cellId) const;
  // One or two cells; the first one is the face "owner".
  ItemValues<CellId> getFaceCells(FaceId faceId) const;
  ItemValues<CellId> getCellNeighbour(CellId cellId) const;
  size_t amountCellNeighbour(CellId cellId) const;
  ItemValues<CellId> getNodeCells(NodeId nodeId) const;
  ItemValues<FaceId> getNodeFaces(NodeId nodeId) const;

  bool isBoundaryFace(FaceId faceId) const;
  const FaceValue<BoundFaceId> &getFaceToBoundFace() const;
  const BoundFaceValue<FaceId> &getBoundFaceToFace() const;
  size_t numBoundaryFaces() const;

  const CellVector<NodeId> &cellToNodes() const;
  const CellVector<CellId> &cellNeighbours() const;
  const NodeVector<CellId> &nodeToCells() const;
  const NodeVector<FaceId> &nodeToFaces() const;
  const FaceArray<CellId> &faceToCells() const { return face_to_cells; }

  const EdgeVector<NodeId> &edgeToNodes() const;
  const FaceVector<EdgeId> &faceToEdges() const;
  const CellVector<EdgeId> &cellToEdges() const;
  const EdgeVector<FaceId> &edgeToFaces() const;
  const EdgeVector<CellId> &edgeToCells() const;
  const NodeVector<EdgeId> &nodeToEdges() const;
  ItemValues<NodeId> getEdgeNodes(EdgeId e) const { return edgeToNodes()[e]; }

  friend class TopologyBuilder;
};

class TopologyBuilder {
public:
  const size_t nbNodes;
  CellVectorBuilder<FaceId> cell_to_faces;
  FaceVectorBuilder<NodeId> face_to_nodes;

  explicit TopologyBuilder(size_t nbNodes) : nbNodes(nbNodes) {}

  size_t numCells() const { return cell_to_faces.size(); }
  size_t numFaces() const { return face_to_nodes.size(); }
  size_t numNodes() const { return nbNodes; }

  Topology build() const;
};

template <std::ranges::input_range R>
std::ostream &printRange(std::ostream &os, const R &r) {
  os << '[';
  bool first = true;
  for (const auto &x : r) {
    if (!first)
      os << ", ";
    first = false;
    os << x;
  }
  return os << ']';
}

std::ostream &operator<<(std::ostream &os, const Topology &topo);

} // namespace fvm
