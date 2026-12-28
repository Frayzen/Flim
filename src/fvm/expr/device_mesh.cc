#include "fvm/expr/device_mesh.hh"

namespace fvm {

namespace {

// Copy with the default layout of the device (LayoutLeft on GPUs): it differs
// from the host one, so the copy goes through a host mirror of the device view
template <typename T>
Kokkos::View<T, MemSpace>
toDevice(const Kokkos::View<T, Kokkos::LayoutRight, HostSpace> &host) {
  Kokkos::View<T, MemSpace> dev(
      Kokkos::view_alloc(Kokkos::WithoutInitializing, host.label()),
      host.extent(0));
  auto mirror = Kokkos::create_mirror_view(dev);
  Kokkos::deep_copy(mirror, host);
  Kokkos::deep_copy(dev, mirror);
  return dev;
}

template <ItemId From, typename To>
Adjacency makeAdjacency(const PerItemVector<From, To> &conn) {
  Kokkos::View<int *, Kokkos::LayoutRight, HostSpace> offsets(
      "adjacency_offsets", conn.size() + 1);
  size_t total = conn.size() == 0 ? 0 : conn.offsets(conn.size());
  Kokkos::View<int *, Kokkos::LayoutRight, HostSpace> list("adjacency_list",
                                                           total);
  for (size_t i = 0; i <= conn.size() && conn.size() > 0; i++)
    offsets(i) = static_cast<int>(conn.offsets(i));
  for (size_t i = 0; i < total; i++)
    list(i) = static_cast<int>(conn.data(i));
  Adjacency adj;
  adj.offsets = toDevice(offsets);
  adj.list = toDevice(list);
  adj.valid = true;
  return adj;
}

template <ItemId Kind>
Kokkos::View<double *[3], Kokkos::LayoutRight, HostSpace>
padded(const PerItemArray<Kind, double> &values, const std::string &name) {
  Kokkos::View<double *[3], Kokkos::LayoutRight, HostSpace> res(name,
                                                                values.size());
  for (size_t i = 0; i < values.size(); i++)
    for (size_t d = 0; d < values.getItemSize(); d++)
      res(i, d) = values.data(i, d);
  return res;
}

} // namespace

DeviceMesh DeviceMesh::build(const Mesh &mesh) {
  const Topology &topo = mesh.topology;
  DeviceMesh dm;
  dm.dimension = mesh.dimension();
  dm.count[LocationNode] = static_cast<int>(topo.numNodes());
  dm.count[LocationFace] = static_cast<int>(topo.numFaces());
  dm.count[LocationCell] = static_cast<int>(topo.numCells());
  dm.count[LocationEdge] = static_cast<int>(topo.numEdges());

  // Positions
  Kokkos::View<double *[3], Kokkos::LayoutRight, HostSpace> nodePos(
      "node_position", topo.numNodes());
  for (size_t n = 0; n < topo.numNodes(); n++)
    for (int d = 0; d < mesh.dimension(); d++)
      nodePos(n, d) = mesh.geometry.nodes(n, d);
  dm.position[LocationNode] = toDevice(nodePos);
  dm.position[LocationFace] =
      toDevice(padded(mesh.faceBarycenters(), "face_position"));
  dm.position[LocationCell] =
      toDevice(padded(mesh.cellBarycenters(), "cell_position"));
  dm.faceNormal = toDevice(padded(mesh.faceUndirectionnedNormals(), "normal"));
  dm.position[LocationEdge] =
      toDevice(padded(mesh.edgeBarycenters(), "edge_position"));
  dm.edgeTangent = toDevice(padded(mesh.edgeTangents(), "edge_tangent"));
  Kokkos::View<double *, Kokkos::LayoutRight, HostSpace> length(
      "edge_length", topo.numEdges());
  auto lengths = mesh.edgeLengths();
  for (EdgeId e : topo.edges())
    length(static_cast<size_t>(e)) = lengths[e];
  dm.edgeLength = toDevice(length);

  // Measures
  Kokkos::View<double *, Kokkos::LayoutRight, HostSpace> vol("cell_volume",
                                                             topo.numCells());
  auto volumes = mesh.cellVolumes();
  for (CellId c : topo.cells())
    vol(static_cast<size_t>(c)) = volumes[c];
  dm.cellVolume = toDevice(vol);

  Kokkos::View<double *, Kokkos::LayoutRight, HostSpace> area("face_area",
                                                              topo.numFaces());
  auto surfaces = mesh.faceSurfaces();
  for (FaceId f : topo.faces())
    area(static_cast<size_t>(f)) = surfaces[f];
  dm.faceArea = toDevice(area);

  Kokkos::View<int *[2], Kokkos::LayoutRight, HostSpace> faceCells(
      "face_cells", topo.numFaces());
  for (FaceId f : topo.faces()) {
    auto cells = topo.getFaceCells(f);
    const size_t fi = static_cast<size_t>(f);
    faceCells(fi, 0) = static_cast<int>(cells[0]);
    faceCells(fi, 1) = cells.size == 2 ? static_cast<int>(cells[1]) : -1;
  }
  dm.faceCells = toDevice(faceCells);

  // Adjacencies
  auto faceToCells = [&] {
    FaceVectorBuilder<CellId> b;
    for (FaceId f : topo.faces()) {
      auto cells = topo.getFaceCells(f);
      b.appendRow(std::vector<CellId>(cells.begin(), cells.end()));
    }
    return b.build();
  }();
  dm.adjacency[LocationCell][LocationCell] =
      makeAdjacency(topo.cellNeighbours());
  dm.adjacency[LocationCell][LocationFace] = makeAdjacency(topo.cell_to_faces);
  dm.adjacency[LocationCell][LocationNode] = makeAdjacency(topo.cellToNodes());
  dm.adjacency[LocationFace][LocationCell] = makeAdjacency(faceToCells);
  dm.adjacency[LocationFace][LocationNode] = makeAdjacency(topo.face_to_nodes);
  dm.adjacency[LocationNode][LocationCell] = makeAdjacency(topo.nodeToCells());
  dm.adjacency[LocationNode][LocationFace] = makeAdjacency(topo.nodeToFaces());
  dm.adjacency[LocationEdge][LocationNode] = makeAdjacency(topo.edgeToNodes());
  dm.adjacency[LocationEdge][LocationFace] = makeAdjacency(topo.edgeToFaces());
  dm.adjacency[LocationEdge][LocationCell] = makeAdjacency(topo.edgeToCells());
  dm.adjacency[LocationNode][LocationEdge] = makeAdjacency(topo.nodeToEdges());
  dm.adjacency[LocationFace][LocationEdge] = makeAdjacency(topo.faceToEdges());
  dm.adjacency[LocationCell][LocationEdge] = makeAdjacency(topo.cellToEdges());
  return dm;
}

} // namespace fvm
