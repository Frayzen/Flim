#include "fvm/mesh/vtk_io.hh"
#include "fvm/mesh/mesh_io.hh"
#include <algorithm>
#include <bit>
#include <cctype>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <sstream>
#include <stdexcept>

#ifdef FLIM_HAVE_ZLIB
#include <zlib.h>
#endif

namespace fvm {

bool vtkHasZlib() {
#ifdef FLIM_HAVE_ZLIB
  return true;
#else
  return false;
#endif
}

namespace {

[[noreturn]] void vtkError(const std::string &msg) {
  throw std::runtime_error("vtk: " + msg);
}

// ------------------------------------------------------- scalar decoding --

enum class Scalar { I8, U8, I16, U16, I32, U32, I64, U64, F32, F64 };

size_t scalarSize(Scalar t) {
  switch (t) {
  case Scalar::I8:
  case Scalar::U8:
    return 1;
  case Scalar::I16:
  case Scalar::U16:
    return 2;
  case Scalar::I32:
  case Scalar::U32:
  case Scalar::F32:
    return 4;
  default:
    return 8;
  }
}

Scalar xmlScalar(const std::string &name) {
  static const std::map<std::string, Scalar> table = {
      {"Int8", Scalar::I8},     {"UInt8", Scalar::U8},
      {"Int16", Scalar::I16},   {"UInt16", Scalar::U16},
      {"Int32", Scalar::I32},   {"UInt32", Scalar::U32},
      {"Int64", Scalar::I64},   {"UInt64", Scalar::U64},
      {"Float32", Scalar::F32}, {"Float64", Scalar::F64},
      // Old XML files
      {"Char", Scalar::I8},     {"UChar", Scalar::U8},
      {"Int", Scalar::I32},     {"Float", Scalar::F32},
      {"Double", Scalar::F64},
  };
  auto it = table.find(name);
  if (it == table.end())
    vtkError("unsupported data type '" + name + "'");
  return it->second;
}

Scalar legacyScalar(std::string name) {
  std::transform(name.begin(), name.end(), name.begin(), ::tolower);
  static const std::map<std::string, Scalar> table = {
      {"char", Scalar::I8},         {"unsigned_char", Scalar::U8},
      {"short", Scalar::I16},       {"unsigned_short", Scalar::U16},
      {"int", Scalar::I32},         {"unsigned_int", Scalar::U32},
      {"long", Scalar::I64},        {"unsigned_long", Scalar::U64},
      {"vtktypeint64", Scalar::I64}, {"vtktypeuint64", Scalar::U64},
      {"vtkidtype", Scalar::I32},   {"float", Scalar::F32},
      {"double", Scalar::F64},
  };
  auto it = table.find(name);
  if (it == table.end())
    vtkError("unsupported data type '" + name + "'");
  return it->second;
}

template <typename T> double readAs(const uint8_t *p, bool swap) {
  uint8_t tmp[sizeof(T)];
  std::memcpy(tmp, p, sizeof(T));
  if (swap)
    std::reverse(tmp, tmp + sizeof(T));
  T v;
  std::memcpy(&v, tmp, sizeof(T));
  return static_cast<double>(v);
}

double decodeScalar(const uint8_t *p, Scalar t, bool swap) {
  switch (t) {
  case Scalar::I8:
    return readAs<int8_t>(p, swap);
  case Scalar::U8:
    return readAs<uint8_t>(p, swap);
  case Scalar::I16:
    return readAs<int16_t>(p, swap);
  case Scalar::U16:
    return readAs<uint16_t>(p, swap);
  case Scalar::I32:
    return readAs<int32_t>(p, swap);
  case Scalar::U32:
    return readAs<uint32_t>(p, swap);
  case Scalar::I64:
    return readAs<int64_t>(p, swap);
  case Scalar::U64:
    return readAs<uint64_t>(p, swap);
  case Scalar::F32:
    return readAs<float>(p, swap);
  case Scalar::F64:
    return readAs<double>(p, swap);
  }
  return 0;
}

std::vector<double> decodeArray(const std::vector<uint8_t> &bytes, Scalar t,
                                bool swap) {
  const size_t size = scalarSize(t);
  std::vector<double> res(bytes.size() / size);
  for (size_t i = 0; i < res.size(); i++)
    res[i] = decodeScalar(bytes.data() + i * size, t, swap);
  return res;
}

std::vector<double> parseAsciiNumbers(const char *begin, const char *end) {
  std::vector<double> res;
  const char *p = begin;
  while (p < end) {
    while (p < end && std::isspace(static_cast<unsigned char>(*p)))
      p++;
    if (p >= end)
      break;
    char *stop = nullptr;
    double v = std::strtod(p, &stop);
    if (stop == p)
      vtkError("invalid number in ascii data");
    res.push_back(v);
    p = stop;
  }
  return res;
}

// ----------------------------------------------------------------- cells --

// VTK cell -> corner nodes, false for cells that are not 3D
bool vtkCell(int type, const double *ids, size_t amount, CellDescription &out) {
  static const int identity[8] = {0, 1, 2, 3, 4, 5, 6, 7};
  static const int voxel[8] = {0, 1, 3, 2, 4, 5, 7, 6};
  const int *order = identity;
  switch (type) {
  case 10: // tetra
  case 24: // quadratic tetra
    out.shape = CellShape::Tetrahedron;
    break;
  case 11: // voxel (axis aligned, different node order)
    out.shape = CellShape::Hexahedron;
    order = voxel;
    break;
  case 12: // hexahedron
  case 25: // quadratic hexahedron
  case 29: // triquadratic hexahedron
  case 33: // biquadratic quadratic hexahedron
    out.shape = CellShape::Hexahedron;
    break;
  case 13: // wedge
  case 26: // quadratic wedge
  case 31: // quadratic linear wedge
  case 32: // biquadratic quadratic wedge
    out.shape = CellShape::Prism;
    break;
  case 14: // pyramid
  case 27: // quadratic pyramid
    out.shape = CellShape::Pyramid;
    break;
  case 42:
    vtkError("polyhedron cells are not supported");
  default:
    return false;
  }
  const size_t corners = amountCorners(out.shape);
  if (amount < corners)
    vtkError("cell of type " + std::to_string(type) + " has too few points");
  for (size_t i = 0; i < corners; i++) {
    double id = ids[order[i]];
    if (id < 0)
      vtkError("negative point index");
    out.nodes[i] = static_cast<size_t>(id);
  }
  return true;
}

using Points = std::vector<std::array<double, 3>>;

Points toPoints(const std::vector<double> &xyz, size_t amount) {
  if (xyz.size() < 3 * amount)
    vtkError("not enough point coordinates");
  Points res(amount);
  for (size_t i = 0; i < amount; i++)
    res[i] = {xyz[3 * i], xyz[3 * i + 1], xyz[3 * i + 2]};
  return res;
}

Mesh buildChecked(const Points &points, const std::vector<CellDescription> &cells) {
  if (cells.empty())
    vtkError("no 3D cell found (only volume meshes are supported)");
  return buildVolumeMesh(points, cells);
}

// Hexahedra of a structured block of points (x varying fastest)
Mesh structuredMesh(const Points &points, size_t nx, size_t ny, size_t nz) {
  if (points.size() != nx * ny * nz)
    vtkError("point count does not match DIMENSIONS");
  if (nx < 2 || ny < 2 || nz < 2)
    vtkError("structured dataset is not 3D (a dimension is smaller than 2)");
  auto p = [&](size_t i, size_t j, size_t k) { return i + nx * (j + ny * k); };
  std::vector<CellDescription> cells;
  for (size_t k = 0; k + 1 < nz; k++)
    for (size_t j = 0; j + 1 < ny; j++)
      for (size_t i = 0; i + 1 < nx; i++)
        cells.push_back({CellShape::Hexahedron,
                         {p(i, j, k), p(i + 1, j, k), p(i + 1, j + 1, k),
                          p(i, j + 1, k), p(i, j, k + 1), p(i + 1, j, k + 1),
                          p(i + 1, j + 1, k + 1), p(i, j + 1, k + 1)}});
  return buildChecked(points, cells);
}

std::vector<CellDescription> cellsFromOffsets(const std::vector<double> &conn,
                                              const std::vector<double> &offsets,
                                              const std::vector<double> &types,
                                              bool offsetsHaveStart) {
  // offsetsHaveStart: offsets = [0, end0, end1...] (legacy 5.1), otherwise
  // offsets = [end0, end1...] (XML)
  std::vector<CellDescription> cells;
  const size_t amount = types.size();
  if (offsets.size() < amount + (offsetsHaveStart ? 1 : 0))
    vtkError("not enough cell offsets");
  for (size_t c = 0; c < amount; c++) {
    size_t from = offsetsHaveStart ? offsets[c] : (c == 0 ? 0 : offsets[c - 1]);
    size_t to = offsetsHaveStart ? offsets[c + 1] : offsets[c];
    if (to < from || to > conn.size())
      vtkError("invalid cell offsets");
    CellDescription cell;
    if (vtkCell(static_cast<int>(types[c]), conn.data() + from, to - from, cell))
      cells.push_back(cell);
  }
  return cells;
}

// ---------------------------------------------------------------- legacy --

class LegacyReader {
public:
  explicit LegacyReader(const std::string &s) : s(s) {}

  Mesh parse() {
    std::string header = line();
    if (header.rfind("# vtk DataFile Version", 0) != 0)
      vtkError("not a legacy vtk file (missing '# vtk DataFile Version')");
    line(); // title
    std::string format = upper(trim(line()));
    if (format == "BINARY")
      binary = true;
    else if (format != "ASCII")
      vtkError("expected ASCII or BINARY, found '" + format + "'");
    if (upper(word()) != "DATASET")
      vtkError("expected DATASET");
    const std::string dataset = upper(word());

    Points points;
    std::vector<double> cellData, offsets, connectivity, types;
    bool newLayout = false;
    size_t dims[3] = {0, 0, 0};
    double origin[3] = {0, 0, 0}, spacing[3] = {1, 1, 1};
    std::vector<double> axes[3];

    for (std::string key = upper(word()); !key.empty(); key = upper(word())) {
      if (key == "POINTS") {
        size_t n = number();
        std::string type = word();
        points = toPoints(values(3 * n, legacyScalar(type)), n);
      } else if (key == "CELLS") {
        size_t a = number(), b = number();
        // 5.1: "CELLS <offsets> <connectivity>" then OFFSETS / CONNECTIVITY
        size_t save = pos;
        if (upper(word()) == "OFFSETS") {
          newLayout = true;
          offsets = values(a, legacyScalar(word()));
          if (upper(word()) != "CONNECTIVITY")
            vtkError("expected CONNECTIVITY");
          connectivity = values(b, legacyScalar(word()));
        } else {
          pos = save;
          cellData = values(b, Scalar::I32);
        }
      } else if (key == "CELL_TYPES") {
        size_t n = number();
        types = values(n, Scalar::I32);
      } else if (key == "DIMENSIONS") {
        for (auto &d : dims)
          d = number();
      } else if (key == "ORIGIN") {
        for (auto &o : origin)
          o = real();
      } else if (key == "SPACING" || key == "ASPECT_RATIO") {
        for (auto &sp : spacing)
          sp = real();
      } else if (key == "X_COORDINATES" || key == "Y_COORDINATES" ||
                 key == "Z_COORDINATES") {
        size_t n = number();
        axes[key[0] - 'X'] = values(n, legacyScalar(word()));
      } else if (key == "METADATA") {
        // VTK 9 array information, up to the next empty line
        line();
        while (pos < s.size() && !trim(line()).empty()) {
        }
      } else if (key == "POINT_DATA" || key == "CELL_DATA" || key == "FIELD") {
        break; // attributes: not needed
      } else {
        vtkError("unexpected keyword '" + key + "'");
      }
    }

    if (dataset == "UNSTRUCTURED_GRID") {
      std::vector<CellDescription> cells;
      if (newLayout) {
        cells = cellsFromOffsets(connectivity, offsets, types, true);
      } else {
        size_t p = 0;
        for (double type : types) {
          if (p >= cellData.size())
            vtkError("not enough cell data");
          size_t n = cellData[p];
          if (p + 1 + n > cellData.size())
            vtkError("not enough cell data");
          CellDescription cell;
          if (vtkCell(static_cast<int>(type), cellData.data() + p + 1, n, cell))
            cells.push_back(cell);
          p += n + 1;
        }
      }
      return buildChecked(points, cells);
    }
    if (dataset == "STRUCTURED_GRID")
      return structuredMesh(points, dims[0], dims[1], dims[2]);
    if (dataset == "STRUCTURED_POINTS" || dataset == "RECTILINEAR_GRID") {
      Points grid;
      for (size_t k = 0; k < dims[2]; k++)
        for (size_t j = 0; j < dims[1]; j++)
          for (size_t i = 0; i < dims[0]; i++) {
            if (dataset == "STRUCTURED_POINTS")
              grid.push_back({origin[0] + i * spacing[0],
                              origin[1] + j * spacing[1],
                              origin[2] + k * spacing[2]});
            else {
              if (axes[0].size() != dims[0] || axes[1].size() != dims[1] ||
                  axes[2].size() != dims[2])
                vtkError("coordinate count does not match DIMENSIONS");
              grid.push_back({axes[0][i], axes[1][j], axes[2][k]});
            }
          }
      return structuredMesh(grid, dims[0], dims[1], dims[2]);
    }
    vtkError("unsupported dataset '" + dataset + "'");
  }

private:
  const std::string &s;
  size_t pos = 0;
  bool binary = false;

  static std::string trim(const std::string &v) {
    size_t a = v.find_first_not_of(" \t\r\n");
    if (a == std::string::npos)
      return "";
    return v.substr(a, v.find_last_not_of(" \t\r\n") - a + 1);
  }
  static std::string upper(std::string v) {
    std::transform(v.begin(), v.end(), v.begin(), ::toupper);
    return v;
  }
  std::string line() {
    size_t end = s.find('\n', pos);
    if (end == std::string::npos)
      end = s.size();
    std::string res = s.substr(pos, end - pos);
    pos = std::min(end + 1, s.size());
    if (!res.empty() && res.back() == '\r')
      res.pop_back();
    return res;
  }
  std::string word() {
    while (pos < s.size() && std::isspace(static_cast<unsigned char>(s[pos])))
      pos++;
    size_t start = pos;
    while (pos < s.size() && !std::isspace(static_cast<unsigned char>(s[pos])))
      pos++;
    return s.substr(start, pos - start);
  }
  size_t number() {
    std::string w = word();
    char *stop = nullptr;
    long long v = std::strtoll(w.c_str(), &stop, 10);
    if (w.empty() || *stop != '\0' || v < 0)
      vtkError("expected a count, found '" + w + "'");
    return static_cast<size_t>(v);
  }
  double real() {
    std::string w = word();
    char *stop = nullptr;
    double v = std::strtod(w.c_str(), &stop);
    if (w.empty() || *stop != '\0')
      vtkError("expected a number, found '" + w + "'");
    return v;
  }
  // n values following the current keyword line
  std::vector<double> values(size_t n, Scalar type) {
    std::vector<double> res(n);
    if (!binary) {
      for (auto &v : res)
        v = real();
      return res;
    }
    // Binary data starts after the end of the keyword line, big endian
    size_t eol = s.find('\n', pos);
    if (eol == std::string::npos)
      vtkError("truncated binary data");
    pos = eol + 1;
    const size_t size = scalarSize(type);
    if (pos + n * size > s.size())
      vtkError("truncated binary data");
    const bool swap = std::endian::native == std::endian::little;
    for (size_t i = 0; i < n; i++)
      res[i] = decodeScalar(
          reinterpret_cast<const uint8_t *>(s.data()) + pos + i * size, type,
          swap);
    pos += n * size;
    return res;
  }
};

// ------------------------------------------------------------------- vtu --

using Attributes = std::map<std::string, std::string>;

struct Tag {
  size_t begin = std::string::npos; // position of '<'
  size_t contentBegin = 0;          // after '>'
  Attributes attributes;
};

// Finds the next <name ...> tag at or after `from`
Tag findTag(const std::string &s, const std::string &name, size_t from,
            size_t limit = std::string::npos) {
  Tag tag;
  size_t p = from;
  while ((p = s.find("<" + name, p)) != std::string::npos && p < limit) {
    char next = s[p + 1 + name.size()];
    if (std::isspace(static_cast<unsigned char>(next)) || next == '>' ||
        next == '/')
      break;
    p++;
  }
  if (p == std::string::npos || p >= limit)
    return tag;
  size_t end = s.find('>', p);
  if (end == std::string::npos)
    vtkError("unterminated <" + name + "> tag");
  tag.begin = p;
  tag.contentBegin = end + 1;
  // key="value" pairs
  size_t q = p + 1 + name.size();
  while (q < end) {
    while (q < end && std::isspace(static_cast<unsigned char>(s[q])))
      q++;
    size_t eq = s.find('=', q);
    if (eq == std::string::npos || eq > end)
      break;
    std::string key = s.substr(q, eq - q);
    key.erase(key.find_last_not_of(" \t\r\n") + 1);
    size_t open = s.find_first_of("\"'", eq);
    if (open == std::string::npos || open > end)
      break;
    size_t close = s.find(s[open], open + 1);
    tag.attributes[key] = s.substr(open + 1, close - open - 1);
    q = close + 1;
  }
  return tag;
}

std::string attribute(const Tag &tag, const std::string &key,
                      const std::string &fallback = "") {
  auto it = tag.attributes.find(key);
  return it == tag.attributes.end() ? fallback : it->second;
}

class ByteSource {
public:
  virtual ~ByteSource() = default;
  virtual std::vector<uint8_t> read(size_t n) = 0;
};

class RawSource : public ByteSource {
public:
  RawSource(const std::string &s, size_t pos) : s(s), pos(pos) {}
  std::vector<uint8_t> read(size_t n) override {
    if (pos + n > s.size())
      vtkError("truncated appended data");
    std::vector<uint8_t> res(s.begin() + pos, s.begin() + pos + n);
    pos += n;
    return res;
  }

private:
  const std::string &s;
  size_t pos;
};

// Decodes base64 group by group. Concatenated, separately padded streams (VTK
// encodes the header and the data separately) decode as one byte stream.
class Base64Source : public ByteSource {
public:
  Base64Source(const std::string &s, size_t pos) : s(s), pos(pos) {}
  std::vector<uint8_t> read(size_t n) override {
    while (buffer.size() < n)
      decodeGroup();
    std::vector<uint8_t> res(buffer.begin(), buffer.begin() + n);
    buffer.erase(buffer.begin(), buffer.begin() + n);
    return res;
  }

private:
  const std::string &s;
  size_t pos;
  std::vector<uint8_t> buffer;

  static int value(char c) {
    if (c >= 'A' && c <= 'Z')
      return c - 'A';
    if (c >= 'a' && c <= 'z')
      return c - 'a' + 26;
    if (c >= '0' && c <= '9')
      return c - '0' + 52;
    if (c == '+')
      return 62;
    if (c == '/')
      return 63;
    return -1;
  }
  void decodeGroup() {
    char group[4];
    int got = 0;
    while (got < 4) {
      if (pos >= s.size() || s[pos] == '<')
        vtkError("truncated base64 data");
      char c = s[pos++];
      if (c == '=' || value(c) >= 0)
        group[got++] = c;
    }
    uint32_t bits = 0;
    int padding = 0;
    for (char c : group) {
      bits <<= 6;
      if (c == '=')
        padding++;
      else
        bits |= value(c);
    }
    buffer.push_back((bits >> 16) & 0xff);
    if (padding < 2)
      buffer.push_back((bits >> 8) & 0xff);
    if (padding < 1)
      buffer.push_back(bits & 0xff);
  }
};

struct VtuFormat {
  size_t headerSize = 4; // UInt32 or UInt64
  bool swap = false;     // file byte order differs from the host
  bool compressed = false;
};

uint64_t readHeaderValue(ByteSource &src, const VtuFormat &f) {
  auto bytes = src.read(f.headerSize);
  return static_cast<uint64_t>(
      decodeScalar(bytes.data(), f.headerSize == 4 ? Scalar::U32 : Scalar::U64,
                   f.swap));
}

// [header][data] block, possibly zlib compressed
std::vector<uint8_t> readBlock(ByteSource &src, const VtuFormat &f) {
  if (!f.compressed)
    return src.read(readHeaderValue(src, f));
#ifdef FLIM_HAVE_ZLIB
  const uint64_t blocks = readHeaderValue(src, f);
  const uint64_t blockSize = readHeaderValue(src, f);
  const uint64_t lastSize = readHeaderValue(src, f);
  std::vector<uint64_t> sizes(blocks);
  for (auto &size : sizes)
    size = readHeaderValue(src, f);
  std::vector<uint8_t> res;
  for (uint64_t b = 0; b < blocks; b++) {
    auto compressed = src.read(sizes[b]);
    uLongf size = (b + 1 == blocks && lastSize != 0) ? lastSize : blockSize;
    std::vector<uint8_t> out(size);
    if (uncompress(out.data(), &size, compressed.data(), compressed.size()) !=
        Z_OK)
      vtkError("zlib decompression failed");
    res.insert(res.end(), out.begin(), out.begin() + size);
  }
  return res;
#else
  vtkError("compressed data requires zlib (rebuild with zlib available)");
#endif
}

class VtuReader {
public:
  explicit VtuReader(const std::string &s) : s(s) {}

  Mesh parse() {
    Tag file = findTag(s, "VTKFile", 0);
    if (file.begin == std::string::npos)
      vtkError("not a VTK XML file (missing <VTKFile>)");
    const std::string type = attribute(file, "type");
    if (type != "UnstructuredGrid")
      vtkError("unsupported XML dataset '" + type +
               "' (only UnstructuredGrid / .vtu)");
    format.headerSize = attribute(file, "header_type", "UInt32") == "UInt64" ? 8 : 4;
    const bool bigEndian = attribute(file, "byte_order", "LittleEndian") == "BigEndian";
    format.swap = bigEndian != (std::endian::native == std::endian::big);
    const std::string compressor = attribute(file, "compressor");
    if (!compressor.empty()) {
      if (compressor != "vtkZLibDataCompressor")
        vtkError("unsupported compressor '" + compressor + "' (only zlib)");
      format.compressed = true;
    }

    Tag appended = findTag(s, "AppendedData", 0);
    if (appended.begin != std::string::npos) {
      appendedRaw = attribute(appended, "encoding", "raw") == "raw";
      size_t underscore = s.find('_', appended.contentBegin);
      if (underscore == std::string::npos)
        vtkError("missing '_' in <AppendedData>");
      appendedStart = underscore + 1;
    }

    Tag piece = findTag(s, "Piece", file.contentBegin);
    if (piece.begin == std::string::npos)
      vtkError("missing <Piece>");
    if (findTag(s, "Piece", piece.contentBegin).begin != std::string::npos)
      vtkError("files with several pieces are not supported");
    const size_t amountPoints = std::stoull(attribute(piece, "NumberOfPoints", "0"));
    const size_t amountCells = std::stoull(attribute(piece, "NumberOfCells", "0"));

    Tag pointsTag = findTag(s, "Points", piece.contentBegin);
    if (pointsTag.begin == std::string::npos)
      vtkError("missing <Points>");
    Points points = toPoints(
        array(findTag(s, "DataArray", pointsTag.contentBegin)), amountPoints);

    Tag cellsTag = findTag(s, "Cells", piece.contentBegin);
    if (cellsTag.begin == std::string::npos)
      vtkError("missing <Cells>");
    const size_t cellsEnd = s.find("</Cells>", cellsTag.contentBegin);
    std::map<std::string, std::vector<double>> arrays;
    for (size_t p = cellsTag.contentBegin;;) {
      Tag tag = findTag(s, "DataArray", p, cellsEnd);
      if (tag.begin == std::string::npos)
        break;
      arrays[attribute(tag, "Name")] = array(tag);
      p = tag.contentBegin;
    }
    for (const char *name : {"connectivity", "offsets", "types"})
      if (!arrays.count(name))
        vtkError(std::string("missing cell array '") + name + "'");
    auto &types = arrays["types"];
    if (types.size() < amountCells)
      vtkError("not enough cell types");
    types.resize(amountCells);
    return buildChecked(points, cellsFromOffsets(arrays["connectivity"],
                                                 arrays["offsets"], types,
                                                 false));
  }

private:
  const std::string &s;
  VtuFormat format;
  bool appendedRaw = true;
  size_t appendedStart = std::string::npos;

  std::vector<double> array(const Tag &tag) {
    if (tag.begin == std::string::npos)
      vtkError("missing <DataArray>");
    const Scalar type = xmlScalar(attribute(tag, "type"));
    const std::string fmt = attribute(tag, "format", "ascii");
    if (fmt == "ascii") {
      // numbers end at the closing tag or at nested <InformationKey> elements
      size_t end = s.find('<', tag.contentBegin);
      if (end == std::string::npos)
        vtkError("unterminated <DataArray>");
      return parseAsciiNumbers(s.data() + tag.contentBegin, s.data() + end);
    }
    if (fmt == "binary") {
      Base64Source src(s, tag.contentBegin);
      return decodeArray(readBlock(src, format), type, format.swap);
    }
    if (fmt == "appended") {
      if (appendedStart == std::string::npos)
        vtkError("appended array without <AppendedData>");
      const size_t offset = std::stoull(attribute(tag, "offset", "0"));
      if (appendedRaw) {
        RawSource src(s, appendedStart + offset);
        return decodeArray(readBlock(src, format), type, format.swap);
      }
      Base64Source src(s, appendedStart + offset);
      return decodeArray(readBlock(src, format), type, format.swap);
    }
    vtkError("unsupported DataArray format '" + fmt + "'");
  }
};

} // namespace

Mesh parseVtkLegacy(const std::string &content) {
  return LegacyReader(content).parse();
}

Mesh parseVtu(const std::string &content) { return VtuReader(content).parse(); }

Mesh readVtk(const std::string &path) {
  std::ifstream file(path, std::ios::binary);
  if (!file)
    throw std::runtime_error("cannot open " + path);
  std::stringstream content;
  content << file.rdbuf();
  std::string ext = std::filesystem::path(path).extension().string();
  std::transform(ext.begin(), ext.end(), ext.begin(), ::tolower);
  if (ext == ".vtu")
    return parseVtu(content.str());
  return parseVtkLegacy(content.str());
}

} // namespace fvm
