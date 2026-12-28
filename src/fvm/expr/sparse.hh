#pragma once

#include "fvm/expr/compiler.hh"
#include "fvm/expr/evaluator.hh"
#include <Kokkos_Core.hpp>
#include <stdexcept>
#include <string>

namespace fvm {

struct RuntimeError : std::runtime_error {
  using std::runtime_error::runtime_error;
};

// Sparse matrix (CSR) on the device. Rows are the elements of `rowLocation`,
// columns those of `colLocation`.
struct SparseMatrix {
  Location rowLocation = LocationCell, colLocation = LocationCell;
  int rows = 0, cols = 0;
  Kokkos::View<int *, MemSpace> rowPtr, colIdx;
  Kokkos::View<double *, MemSpace> values;
  // Column coloring: two columns of a row never share a color. Assembly
  // evaluates the residual twice per color.
  Kokkos::View<int *, MemSpace> colors;
  int amountColors = 0;
  size_t nonZeros() const { return colIdx.extent(0); }
};

// Structure of d r / d u: r is a compiled scalar function with one index, u
// the field `field` (location `fieldLocation`). The columns of row i are the
// elements of u that r(i) reads, found from the sums of r (mesh
// connectivity). Computed on the host, once per (r, u).
SparseMatrix matrixPattern(const DeviceMesh &mesh, const CompiledFunction &r,
                           int field, Location fieldLocation);

// Values of d r / d u at the current inputs, by central finite differences:
// all the columns of a color are perturbed at once. Exact for an r linear in
// u (up to rounding).
void assembleValues(const Evaluator &evaluator, const DeviceProgram &r,
                    Inputs inputs, int field, SparseMatrix &matrix);

// y = A x (x on the columns, y on the rows)
void multiply(const SparseMatrix &a, Kokkos::View<const double *, MemSpace> x,
              Kokkos::View<double *, MemSpace> y);

struct SolveInfo {
  int iterations = 0;
  double residual = 0, rhs = 0; // final |b - A x|, |b|
  bool converged = false;
};

// A x = b by BiCGSTAB with a Jacobi preconditioner, x as initial guess
SolveInfo solveLinear(const SparseMatrix &a,
                      Kokkos::View<const double *, MemSpace> b,
                      Kokkos::View<double *, MemSpace> x,
                      double relativeTolerance = 1e-12, int maxIterations = 10000);

} // namespace fvm
