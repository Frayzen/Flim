#include "mesh_loader.hh"

#include "fvm/mesh/mesh_io.hh"
#include "fvm/mesh/vtk_io.hh"
#include <algorithm>
#include <assimp/Importer.hpp>
#include <assimp/postprocess.h>
#include <assimp/scene.h>
#include <cctype>
#include <filesystem>
#include <sstream>
#include <stdexcept>

namespace Flim {

namespace {
std::string lowerExtension(const std::string &path) {
  std::string ext = std::filesystem::path(path).extension().string();
  std::transform(ext.begin(), ext.end(), ext.begin(),
                 [](unsigned char c) { return std::tolower(c); });
  return ext;
}
} // namespace

bool isVolumeMeshFile(const std::string &path) {
  const std::string ext = lowerExtension(path);
  return ext == ".msh" || ext == ".vtk" || ext == ".vtu";
}

const std::vector<std::string> &loadableExtensions() {
  static const std::vector<std::string> extensions = [] {
    std::vector<std::string> res = {".msh", ".vtk", ".vtu"};
    std::string list; // "*.3ds;*.obj;..."
    Assimp::Importer().GetExtensionList(list);
    std::stringstream ss(list);
    std::string item;
    while (std::getline(ss, item, ';')) {
      if (item.rfind("*", 0) == 0)
        item.erase(0, 1);
      std::transform(item.begin(), item.end(), item.begin(),
                     [](unsigned char c) { return std::tolower(c); });
      if (!item.empty() &&
          std::find(res.begin(), res.end(), item) == res.end())
        res.push_back(item);
    }
    return res;
  }();
  return extensions;
}

fvm::Mesh loadVolumeMesh(const std::string &path, size_t voxelResolution) {
  if (!std::filesystem::is_regular_file(path))
    throw std::runtime_error("no such file: " + path);
  if (lowerExtension(path) == ".msh")
    return fvm::readGmsh(path);
  if (isVolumeMeshFile(path))
    return fvm::readVtk(path);

  Assimp::Importer importer;
  const aiScene *scene = importer.ReadFile(
      path, aiProcess_Triangulate | aiProcess_JoinIdenticalVertices |
                aiProcess_PreTransformVertices);
  if (scene == nullptr || scene->mRootNode == nullptr)
    throw std::runtime_error("cannot read " + path + ": " +
                             importer.GetErrorString());

  std::vector<fvm::SurfaceTriangle> triangles;
  for (unsigned m = 0; m < scene->mNumMeshes; m++) {
    const aiMesh *mesh = scene->mMeshes[m];
    for (unsigned f = 0; f < mesh->mNumFaces; f++) {
      const aiFace &face = mesh->mFaces[f];
      if (face.mNumIndices != 3)
        continue; // points and lines
      fvm::SurfaceTriangle t;
      for (int i = 0; i < 3; i++) {
        const aiVector3D &v = mesh->mVertices[face.mIndices[i]];
        t.p[i] = {v.x, v.y, v.z};
      }
      triangles.push_back(t);
    }
  }
  if (triangles.empty())
    throw std::runtime_error(path + " contains no triangle");
  return fvm::voxelizeSurface(triangles, voxelResolution);
}

} // namespace Flim
