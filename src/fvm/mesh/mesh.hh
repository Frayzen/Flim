#pragma once

#include "fvm/mesh/coord.hh"
#include "fvm/mesh/geometry.hh"
#include "fvm/mesh/per_item.hh"
#include "fvm/mesh/topology.hh"
#include <optional>
#include <vector>

namespace fvm {

// A 1D, 2D or 3D unstructured mesh. Geometric quantities are computed lazily
// and cached.
//
// Conventions:
//  - barycenters are the average of the item nodes,
//  - "volume" of a cell is a length (1D), an area (2D) or a volume (3D),
//  - "surface" of a face is 1 (1D point), a length (2D) or an area (3D),
//  - face normals are unit vectors pointing out of the first cell of the face.
class Mesh {
private:
  mutable std::optional<CellValue<double>> m_cell_volumes;
  mutable std::optional<FaceValue<double>> m_face_surface;
  mutable std::optional<CellArray<double>> m_cell_barycenter;
  mutable std::optional<FaceArray<double>> m_face_barycenter;
  mutable std::optional<FaceArray<double>> m_face_normals;
  mutable std::optional<EdgeValue<double>> m_edge_lengths;
  mutable std::optional<EdgeArray<double>> m_edge_barycenter;
  mutable std::optional<EdgeArray<double>> m_edge_tangents;

  // Polygon vector area (Newell): |S| is the area, S/|S| the normal.
  Coord faceVectorArea(FaceId faceId) const;
  double computeCellVolume(CellId cellId) const;
  double computeFaceSurface(FaceId faceId) const;
  Coord computeFaceNormal(FaceId faceId) const;
  Coord computeBarycenter(ItemValues<NodeId> nodes) const;

public:
  Geometry geometry;
  Topology topology;

  Mesh() = delete;
  Mesh(Geometry geometry, Topology topology);

  Dimension dimension() const { return geometry.dimension; }

  CellValue<double> cellVolumes() const;
  FaceValue<double> faceSurfaces() const;
  CellArray<double> cellBarycenters() const;
  FaceArray<double> faceBarycenters() const;
  FaceArray<double> faceUndirectionnedNormals() const;
  EdgeValue<double> edgeLengths() const;
  EdgeArray<double> edgeBarycenters() const;
  // Unit vector from the first to the second node of the edge
  EdgeArray<double> edgeTangents() const;
  // Unit normal of faceId pointing out of cellId
  Coord faceNormal(CellId cellId, FaceId faceId) const;

  Coord cellBarycenter(CellId cellId) const {
    return Coord(cellBarycenters()[cellId]);
  }
  Coord faceBarycenter(FaceId faceId) const {
    return Coord(faceBarycenters()[faceId]);
  }
};

// Regular grid of amountCells.size() dimensions (1, 2 or 3).
Mesh createCartesianGrid(std::vector<double> from, std::vector<double> to,
                         std::vector<size_t> amountCells);

} // namespace fvm
