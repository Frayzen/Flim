#pragma once

#include "fvm/mesh/dimension.hh"
#include "fvm/mesh/item_values.hh"
#include <cassert>
#include <cmath>
#include <initializer_list>
#include <ostream>

namespace fvm {

// A point / vector of dimension 1, 2 or 3. Unused components stay at 0 so that
// a Coord can always be read as a 3D vector.
class Coord {
public:
  double data[3] = {0.0, 0.0, 0.0};
  Dimension dimension = Dimension::three;

  Coord() = default;
  explicit Coord(Dimension dim) : dimension(dim) {}
  Coord(const double v[3], Dimension dim) : dimension(dim) {
    for (int i = 0; i < dim; i++)
      data[i] = v[i];
  }
  Coord(std::initializer_list<double> values)
      : dimension(static_cast<int>(values.size())) {
    int i = 0;
    for (double v : values)
      data[i++] = v;
  }
  Coord(const ItemValues<double> &values)
      : dimension(static_cast<int>(values.size)) {
    for (size_t i = 0; i < values.size; i++)
      data[i] = values[i];
  }

  double &x() { return data[0]; }
  double &y() {
    assert(dimension > Dimension::one);
    return data[1];
  }
  double &z() {
    assert(dimension > Dimension::two);
    return data[2];
  }
  double x() const { return data[0]; }
  double y() const {
    assert(dimension > Dimension::one);
    return data[1];
  }
  double z() const {
    assert(dimension > Dimension::two);
    return data[2];
  }

  double &operator[](size_t id) {
    assert(id < static_cast<size_t>(dimension));
    return data[id];
  }
  const double &operator[](size_t id) const {
    assert(id < static_cast<size_t>(dimension));
    return data[id];
  }

  double length() const {
    double res = 0;
    for (int d = 0; d < dimension; d++)
      res += data[d] * data[d];
    return std::sqrt(res);
  }

  double distance(const Coord &other) const {
    return (*this - other).length();
  }

  Coord operator+(const Coord &o) const {
    assert(o.dimension == dimension);
    Coord r(dimension);
    for (int i = 0; i < dimension; i++)
      r.data[i] = data[i] + o.data[i];
    return r;
  }
  Coord operator-(const Coord &o) const {
    assert(o.dimension == dimension);
    Coord r(dimension);
    for (int i = 0; i < dimension; i++)
      r.data[i] = data[i] - o.data[i];
    return r;
  }
  Coord operator-() const { return *this * -1.0; }
  Coord operator*(double s) const {
    Coord r(dimension);
    for (int i = 0; i < dimension; i++)
      r.data[i] = data[i] * s;
    return r;
  }
  Coord operator/(double s) const {
    assert(s != 0);
    return *this * (1.0 / s);
  }
  Coord &operator+=(const Coord &o) { return *this = *this + o; }
  Coord &operator-=(const Coord &o) { return *this = *this - o; }
  Coord &operator*=(double s) { return *this = *this * s; }
  Coord &operator/=(double s) { return *this = *this / s; }

  Coord normalized() const { return *this / length(); }
};

inline double dot(const Coord &a, const Coord &b) {
  assert(a.dimension == b.dimension);
  double r = 0.0;
  for (int i = 0; i < a.dimension; i++)
    r += a.data[i] * b.data[i];
  return r;
}

inline Coord cross(const Coord &a, const Coord &b) {
  assert(a.dimension == Dimension::three && b.dimension == Dimension::three);
  return Coord{a.data[1] * b.data[2] - a.data[2] * b.data[1],
               a.data[2] * b.data[0] - a.data[0] * b.data[2],
               a.data[0] * b.data[1] - a.data[1] * b.data[0]};
}

inline std::ostream &operator<<(std::ostream &os, const Coord &coord) {
  os << "[";
  for (int d = 0; d < coord.dimension; d++) {
    if (d != 0)
      os << ", ";
    os << coord.data[d];
  }
  return os << "]";
}

} // namespace fvm
