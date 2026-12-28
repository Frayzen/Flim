#include "fvm/expr/sparse.hh"
#include <algorithm>
#include <cmath>
#include <map>
#include <set>
#include <vector>

namespace fvm {

namespace {

using Policy = Kokkos::RangePolicy<ExecSpace>;
using Vector = Kokkos::View<double *, MemSpace>;
using ConstVector = Kokkos::View<const double *, MemSpace>;

// A path from the evaluated element through the mesh connectivity:
// (from, to) location pairs, as walked by nested sums
using Chain = std::vector<std::pair<int, int>>;

bool readsField(const std::vector<Instr> &code, int field) {
  return std::any_of(code.begin(), code.end(), [&](const Instr &in) {
    return in.op == Op::Field && in.a == field;
  });
}

// Every way the program reaches the field from its element
std::set<Chain> fieldChains(const CompiledFunction &r, int field) {
  for (const auto &g : r.globals)
    if (readsField(g.code, field))
      throw RuntimeError("'" + r.name +
                         "' reads the field in a sum over the whole mesh: "
                         "every row would depend on every element");
  std::vector<Chain> chains(MaxSlots);
  std::vector<bool> wholeMesh(MaxSlots, false);
  std::set<Chain> res;
  for (const Instr &in : r.code) {
    if (in.op == Op::SumBegin) {
      if (in.b < 0) {
        chains[in.a].clear();
        wholeMesh[in.a] = true;
      } else {
        chains[in.a] = chains[in.b];
        chains[in.a].push_back({in.c, in.d});
        wholeMesh[in.a] = wholeMesh[in.b];
      }
    } else if (in.op == Op::Field && in.a == field) {
      if (wholeMesh[in.b])
        throw RuntimeError("'" + r.name +
                           "' reads the field in a sum over the whole mesh: "
                           "every row would depend on every element");
      res.insert(chains[in.b]);
    }
  }
  return res;
}

struct HostAdjacency {
  std::vector<int> offsets, list;
};

double dot(ConstVector a, ConstVector b) {
  double res = 0;
  Kokkos::parallel_reduce(
      "fvm_dot", Policy(0, static_cast<int>(a.extent(0))),
      KOKKOS_LAMBDA(const int i, double &acc) { acc += a(i) * b(i); }, res);
  return res;
}

double norm(ConstVector a) { return std::sqrt(dot(a, a)); }

// Finite difference step, relative to the value: central differences are
// exact for a residual linear in the field (up to rounding)
KOKKOS_INLINE_FUNCTION double fdStep(const double v) {
  return 1e-5 * Kokkos::fmax(1.0, Kokkos::fabs(v));
}

} // namespace

SparseMatrix matrixPattern(const DeviceMesh &mesh, const CompiledFunction &r,
                           int field, Location fieldLocation) {
  if (!r.location)
    throw RuntimeError("'" + r.name + "' must take an index (the matrix rows)");
  if (r.type != ValueType::Scalar)
    throw RuntimeError("'" + r.name + "' must be a scalar function");
  const std::set<Chain> chains = fieldChains(r, field);

  SparseMatrix m;
  m.rowLocation = *r.location;
  m.colLocation = fieldLocation;
  m.rows = mesh.count[m.rowLocation];
  m.cols = mesh.count[fieldLocation];

  // Connectivity used by the chains, on the host
  std::map<std::pair<int, int>, HostAdjacency> adjacency;
  for (const Chain &chain : chains)
    for (const auto &step : chain) {
      if (adjacency.count(step))
        continue;
      const Adjacency &a = mesh.adjacency[step.first][step.second];
      auto offsets = Kokkos::create_mirror_view_and_copy(Kokkos::HostSpace(), a.offsets);
      auto list = Kokkos::create_mirror_view_and_copy(Kokkos::HostSpace(), a.list);
      adjacency[step] = {std::vector<int>(offsets.data(), offsets.data() + offsets.extent(0)),
                         std::vector<int>(list.data(), list.data() + list.extent(0))};
    }

  // Rows: the elements reached by every chain
  std::vector<int> rowPtr(m.rows + 1, 0), colIdx;
  std::vector<int> frontier, next, row;
  for (int i = 0; i < m.rows; i++) {
    row.clear();
    for (const Chain &chain : chains) {
      frontier.assign(1, i);
      for (const auto &step : chain) {
        const HostAdjacency &a = adjacency.at(step);
        next.clear();
        for (int e : frontier)
          next.insert(next.end(), a.list.begin() + a.offsets[e],
                      a.list.begin() + a.offsets[e + 1]);
        std::sort(next.begin(), next.end());
        next.erase(std::unique(next.begin(), next.end()), next.end());
        frontier.swap(next);
      }
      row.insert(row.end(), frontier.begin(), frontier.end());
    }
    std::sort(row.begin(), row.end());
    row.erase(std::unique(row.begin(), row.end()), row.end());
    colIdx.insert(colIdx.end(), row.begin(), row.end());
    rowPtr[i + 1] = static_cast<int>(colIdx.size());
  }

  // Greedy coloring of the columns: columns sharing a row get different colors
  std::vector<int> colPtr(m.cols + 1, 0), colRows(colIdx.size());
  for (int j : colIdx)
    colPtr[j + 1]++;
  for (int j = 0; j < m.cols; j++)
    colPtr[j + 1] += colPtr[j];
  {
    std::vector<int> fill(colPtr.begin(), colPtr.end() - 1);
    for (int i = 0; i < m.rows; i++)
      for (int p = rowPtr[i]; p < rowPtr[i + 1]; p++)
        colRows[fill[colIdx[p]]++] = i;
  }
  std::vector<int> colors(m.cols, -1), forbidden;
  int amountColors = 0;
  for (int j = 0; j < m.cols; j++) {
    forbidden.assign(amountColors + 1, -1);
    for (int p = colPtr[j]; p < colPtr[j + 1]; p++) {
      const int i = colRows[p];
      for (int q = rowPtr[i]; q < rowPtr[i + 1]; q++) {
        const int c = colors[colIdx[q]];
        if (c >= 0)
          forbidden[c] = j;
      }
    }
    int c = 0;
    while (c < amountColors && forbidden[c] == j)
      c++;
    colors[j] = c;
    amountColors = std::max(amountColors, c + 1);
  }

  auto upload = [](const std::vector<int> &v, const std::string &label) {
    Kokkos::View<int *, Kokkos::HostSpace> host(label, v.size());
    std::copy(v.begin(), v.end(), host.data());
    return Kokkos::create_mirror_view_and_copy(MemSpace(), host);
  };
  m.rowPtr = upload(rowPtr, "matrix_row_ptr");
  m.colIdx = upload(colIdx, "matrix_columns");
  m.colors = upload(colors, "matrix_colors");
  m.amountColors = amountColors;
  m.values = Vector("matrix_values", colIdx.size());
  return m;
}

void assembleValues(const Evaluator &evaluator, const DeviceProgram &r,
                    Inputs inputs, int field, SparseMatrix &m) {
  auto u = inputs.fields[field];
  const int n = static_cast<int>(u.extent(0));
  Kokkos::View<Val *, MemSpace> shifted("assemble_u", n);
  Kokkos::View<Val *, MemSpace> plus("assemble_r_plus", m.rows),
      minus("assemble_r_minus", m.rows);
  inputs.fields[field] = shifted;
  auto colors = m.colors;
  auto rowPtr = m.rowPtr;
  auto colIdx = m.colIdx;
  auto values = m.values;
  for (int color = 0; color < m.amountColors; color++) {
    for (const double sign : {1.0, -1.0}) {
      Kokkos::parallel_for(
          "fvm_assemble_shift", Policy(0, n), KOKKOS_LAMBDA(const int j) {
            Val v = u(j);
            if (colors(j) == color)
              v.x += sign * fdStep(v.x);
            shifted(j) = v;
          });
      evaluator.runInto(r, inputs, sign > 0 ? plus : minus);
    }
    Kokkos::parallel_for(
        "fvm_assemble_values", Policy(0, m.rows), KOKKOS_LAMBDA(const int i) {
          for (int p = rowPtr(i); p < rowPtr(i + 1); p++) {
            const int j = colIdx(p);
            if (colors(j) == color)
              values(p) = (plus(i).x - minus(i).x) / (2.0 * fdStep(u(j).x));
          }
        });
  }
  Kokkos::fence("fvm_assemble");
}

void multiply(const SparseMatrix &a, ConstVector x, Vector y) {
  auto rowPtr = a.rowPtr;
  auto colIdx = a.colIdx;
  auto values = a.values;
  Kokkos::parallel_for(
      "fvm_spmv", Policy(0, a.rows), KOKKOS_LAMBDA(const int i) {
        double s = 0;
        for (int p = rowPtr(i); p < rowPtr(i + 1); p++)
          s += values(p) * x(colIdx(p));
        y(i) = s;
      });
}

SolveInfo solveLinear(const SparseMatrix &a, ConstVector b, Vector x,
                      double relativeTolerance, int maxIterations) {
  if (a.rows != a.cols)
    throw RuntimeError("the matrix is not square (" + std::to_string(a.rows) +
                       " rows, " + std::to_string(a.cols) + " columns)");
  const int n = a.rows;
  // Jacobi preconditioner: inverse of the diagonal (1 where it is zero)
  Vector invDiag("inverse_diagonal", n);
  {
    auto rowPtr = a.rowPtr;
    auto colIdx = a.colIdx;
    auto values = a.values;
    Kokkos::parallel_for(
        "fvm_jacobi", Policy(0, n), KOKKOS_LAMBDA(const int i) {
          double d = 0;
          for (int p = rowPtr(i); p < rowPtr(i + 1); p++)
            if (colIdx(p) == i)
              d = values(p);
          invDiag(i) = d != 0.0 ? 1.0 / d : 1.0;
        });
  }
  Vector r("bicg_r", n), rhat("bicg_rhat", n), p("bicg_p", n), v("bicg_v", n),
      s("bicg_s", n), t("bicg_t", n), ph("bicg_phat", n), sh("bicg_shat", n);
  SolveInfo info;
  info.rhs = norm(b);
  multiply(a, x, r);
  Kokkos::parallel_for(
      "fvm_bicg_init", Policy(0, n), KOKKOS_LAMBDA(const int i) {
        r(i) = b(i) - r(i);
        rhat(i) = r(i);
      });
  const double target = std::max(relativeTolerance * info.rhs, 1e-300);
  info.residual = norm(r);
  double rho = 1, alpha = 1, omega = 1;
  while (info.residual > target && info.iterations < maxIterations) {
    info.iterations++;
    const double rhoNew = dot(rhat, r);
    if (rhoNew == 0)
      break;
    const double beta = (rhoNew / rho) * (alpha / omega);
    rho = rhoNew;
    Kokkos::parallel_for(
        "fvm_bicg_p", Policy(0, n), KOKKOS_LAMBDA(const int i) {
          p(i) = r(i) + beta * (p(i) - omega * v(i));
          ph(i) = invDiag(i) * p(i);
        });
    multiply(a, ph, v);
    const double rv = dot(rhat, v);
    if (rv == 0)
      break;
    alpha = rho / rv;
    Kokkos::parallel_for(
        "fvm_bicg_s", Policy(0, n), KOKKOS_LAMBDA(const int i) {
          s(i) = r(i) - alpha * v(i);
          sh(i) = invDiag(i) * s(i);
        });
    if (norm(s) <= target) {
      Kokkos::parallel_for(
          "fvm_bicg_x_half", Policy(0, n),
          KOKKOS_LAMBDA(const int i) { x(i) += alpha * ph(i); });
      info.residual = norm(s);
      break;
    }
    multiply(a, sh, t);
    const double tt = dot(t, t);
    omega = tt == 0 ? 0 : dot(t, s) / tt;
    Kokkos::parallel_for(
        "fvm_bicg_x", Policy(0, n), KOKKOS_LAMBDA(const int i) {
          x(i) += alpha * ph(i) + omega * sh(i);
          r(i) = s(i) - omega * t(i);
        });
    info.residual = norm(r);
    if (omega == 0)
      break;
  }
  info.converged = info.residual <= target;
  Kokkos::fence("fvm_bicg");
  return info;
}

} // namespace fvm
