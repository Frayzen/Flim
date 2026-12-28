#pragma once

#include "fvm/mesh/coord.hh"
#include "fvm/mesh/dimension.hh"
#include "fvm/mesh/item_id.hh"
#include "fvm/mesh/item_values.hh"

namespace fvm {

// Node coordinates: (amountNodes x dimension)
class Geometry {
public:
  Dimension dimension;
  HostView2<double> nodes;

  Geometry(size_t nbNode, Dimension dimension)
      : dimension(dimension),
        nodes("geometry_nodes", nbNode, static_cast<size_t>(dimension)) {}

  size_t numNodes() const { return nodes.extent(0); }

  ItemValues<double> operator[](NodeId nodeId) const {
    return ItemValues<double>(
        Kokkos::subview(nodes, static_cast<size_t>(nodeId), Kokkos::ALL));
  }

  Coord coord(NodeId nodeId) const { return Coord((*this)[nodeId]); }

  double &operator()(NodeId nodeId, size_t dim) const {
    return nodes(static_cast<size_t>(nodeId), dim);
  }
};

} // namespace fvm
