#pragma once

#include "fvm/expr/device_mesh.hh"
#include <Kokkos_Core.hpp>

namespace fvm {

// Value manipulated by programs: a scalar (only x used, y = z = 0) or a 3D
// vector. Whether a value is a scalar or a vector is known at compile time.
struct Val {
  double x = 0.0, y = 0.0, z = 0.0;

  KOKKOS_INLINE_FUNCTION Val &operator+=(const Val &o) {
    x += o.x;
    y += o.y;
    z += o.z;
    return *this;
  }
};

// Bytecode limits, checked by the compiler
constexpr int MaxStack = 32;   // value stack
constexpr int MaxSlots = 8;    // index variables alive at the same time
constexpr int MaxSumDepth = 8; // nested (non hoisted) sums
constexpr int MaxFields = 32;  // fields of a script readable by programs

enum class Op : int {
  Const, // push value
  Var,   // push the script variable a
  Field, // push the value of field a at the element of slot b
  Global, // push globals(a): a hoisted reduction computed beforehand
  Id,     // push the element number of slot a
  // Geometry (a: slot, b: Location of the slot)
  Pos,        // vector
  Vol,        // cell volume
  Area,       // face area
  Normal,     // face unit normal (out of its first cell)
  NormalFrom, // normal of face slot a pointing out of cell slot c
  Boundary,   // 1 if the face is on the boundary
  Length,     // edge length
  Tangent,    // edge unit tangent (vector)
  // Scalar arithmetic
  Add,
  Sub,
  Mul,
  Div,
  Pow,
  Neg,
  Lt,
  Le,
  Gt,
  Ge,
  Eq,
  Ne,
  Sin,
  Cos,
  Tan,
  Asin,
  Acos,
  Atan,
  Exp,
  Log,
  Sqrt,
  Abs,
  Floor,
  Ceil,
  Sign,
  Tanh,
  Min,
  Max,
  Atan2,
  Mod, // fmod
  If, // if(cond, a, b)
  // Vector arithmetic
  AddV,
  SubV,
  NegV,
  MulSV, // scalar * vector
  MulVS, // vector * scalar
  DivVS, // vector / scalar
  Dot,
  Cross,
  Norm,
  MakeVec,
  Comp, // component a of a vector
  // Conditions: 1 (true) or 0 (false), any non zero value is true. Vector
  // versions work per component.
  And,
  Or,
  Not,
  CmpV, // per component comparison, a: 0 <, 1 <=, 2 >, 3 >=, 4 ==, 5 !=
  AndV,
  OrV,
  NotV,
  IfV,   // per component if: cond, a, b vectors
  Splat, // the scalar at depth a (1: top) becomes the vector (s, s, s)
  All,   // 1 if every component of the vector is non zero
  Any,   // 1 if a component is non zero
  // Reductions. SumBegin: a = new slot, b = source slot (-1: whole mesh),
  // c = source Location, d = summed Location, e = index of the matching SumEnd.
  // SumEnd: e = index of the matching SumBegin.
  SumBegin,
  SumEnd,
};

struct Instr {
  Op op = Op::Const;
  int a = 0, b = 0, c = 0, d = 0, e = 0;
  double value = 0.0;
};

struct EvalContext {
  DeviceMesh mesh;
  Kokkos::View<const Val *, MemSpace> globals;
  Kokkos::View<const Instr *, MemSpace> code;
  // Scalar variables and fields of the script
  Kokkos::View<const double *, MemSpace> vars;
  Kokkos::View<const Val *, MemSpace> fields[MaxFields];
};

namespace detail {
KOKKOS_INLINE_FUNCTION Val scalar(double v) { return Val{v, 0.0, 0.0}; }
KOKKOS_INLINE_FUNCTION Val vec3(const Kokkos::View<const double *[3], MemSpace> &v,
                                int i) {
  return Val{v(i, 0), v(i, 1), v(i, 2)};
}
} // namespace detail

// Runs ctx.code with slot 0 bound to `element`.
KOKKOS_INLINE_FUNCTION Val evaluate(const EvalContext &ctx, int element) {
  using detail::scalar;
  Val stack[MaxStack];
  int sp = 0;
  int slots[MaxSlots] = {};
  slots[0] = element;

  struct Frame {
    int pos, end;
    Val acc;
  } frames[MaxSumDepth];
  int fp = 0;

  const DeviceMesh &m = ctx.mesh;
  const int n = static_cast<int>(ctx.code.extent(0));

  // Element currently bound by a reduction frame
  auto elementAt = [&](const Instr &begin, int pos) {
    if (begin.b < 0)
      return pos;
    return m.adjacency[begin.c][begin.d].list(pos);
  };

  for (int pc = 0; pc < n; ++pc) {
    const Instr &in = ctx.code(pc);
    switch (in.op) {
    case Op::Const:
      stack[sp++] = scalar(in.value);
      break;
    case Op::Var:
      stack[sp++] = scalar(in.a < static_cast<int>(ctx.vars.extent(0)) ? ctx.vars(in.a) : 0.0);
      break;
    case Op::Field: {
      const auto &f = ctx.fields[in.a];
      const int i = slots[in.b];
      stack[sp++] = i < static_cast<int>(f.extent(0)) ? f(i) : Val{};
      break;
    }
    case Op::Global:
      stack[sp++] = ctx.globals(in.a);
      break;
    case Op::Id:
      stack[sp++] = scalar(slots[in.a]);
      break;
    case Op::Pos:
      stack[sp++] = detail::vec3(m.position[in.b], slots[in.a]);
      break;
    case Op::Vol:
      stack[sp++] = scalar(m.cellVolume(slots[in.a]));
      break;
    case Op::Area:
      stack[sp++] = scalar(m.faceArea(slots[in.a]));
      break;
    case Op::Normal:
      stack[sp++] = detail::vec3(m.faceNormal, slots[in.a]);
      break;
    case Op::NormalFrom: {
      const int f = slots[in.a];
      Val v = detail::vec3(m.faceNormal, f);
      if (m.faceCells(f, 0) != slots[in.c]) {
        v.x = -v.x;
        v.y = -v.y;
        v.z = -v.z;
      }
      stack[sp++] = v;
      break;
    }
    case Op::Boundary:
      stack[sp++] = scalar(m.faceCells(slots[in.a], 1) < 0 ? 1.0 : 0.0);
      break;
    case Op::Length:
      stack[sp++] = scalar(m.edgeLength(slots[in.a]));
      break;
    case Op::Tangent:
      stack[sp++] = detail::vec3(m.edgeTangent, slots[in.a]);
      break;

#define FVM_BINARY(OP, EXPR)                                                   \
  case Op::OP: {                                                               \
    const double r = stack[--sp].x;                                            \
    const double l = stack[sp - 1].x;                                          \
    stack[sp - 1] = scalar(EXPR);                                              \
    break;                                                                     \
  }
#define FVM_UNARY(OP, EXPR)                                                    \
  case Op::OP: {                                                               \
    const double v = stack[sp - 1].x;                                          \
    stack[sp - 1] = scalar(EXPR);                                              \
    break;                                                                     \
  }
      FVM_BINARY(Add, l + r)
      FVM_BINARY(Sub, l - r)
      FVM_BINARY(Mul, l *r)
      FVM_BINARY(Div, l / r)
      FVM_BINARY(Pow, Kokkos::pow(l, r))
      FVM_BINARY(Lt, l < r ? 1.0 : 0.0)
      FVM_BINARY(Le, l <= r ? 1.0 : 0.0)
      FVM_BINARY(Gt, l > r ? 1.0 : 0.0)
      FVM_BINARY(Ge, l >= r ? 1.0 : 0.0)
      FVM_BINARY(Eq, l == r ? 1.0 : 0.0)
      FVM_BINARY(Ne, l != r ? 1.0 : 0.0)
      FVM_BINARY(Min, Kokkos::fmin(l, r))
      FVM_BINARY(Max, Kokkos::fmax(l, r))
      FVM_BINARY(Atan2, Kokkos::atan2(l, r))
      FVM_BINARY(Mod, Kokkos::fmod(l, r))
      FVM_UNARY(Neg, -v)
      FVM_UNARY(Sin, Kokkos::sin(v))
      FVM_UNARY(Cos, Kokkos::cos(v))
      FVM_UNARY(Tan, Kokkos::tan(v))
      FVM_UNARY(Asin, Kokkos::asin(v))
      FVM_UNARY(Acos, Kokkos::acos(v))
      FVM_UNARY(Atan, Kokkos::atan(v))
      FVM_UNARY(Exp, Kokkos::exp(v))
      FVM_UNARY(Log, Kokkos::log(v))
      FVM_UNARY(Sqrt, Kokkos::sqrt(v))
      FVM_UNARY(Abs, Kokkos::fabs(v))
      FVM_UNARY(Floor, Kokkos::floor(v))
      FVM_UNARY(Ceil, Kokkos::ceil(v))
      FVM_UNARY(Sign, (v > 0.0) - (v < 0.0))
      FVM_UNARY(Tanh, Kokkos::tanh(v))
#undef FVM_BINARY
#undef FVM_UNARY

    case Op::If: { // stack: cond, a, b (values may be vectors)
      const Val b = stack[--sp];
      const Val a = stack[--sp];
      const double cond = stack[sp - 1].x;
      stack[sp - 1] = cond != 0.0 ? a : b;
      break;
    }
    case Op::AddV: {
      const Val r = stack[--sp];
      stack[sp - 1] += r;
      break;
    }
    case Op::SubV: {
      const Val r = stack[--sp];
      Val &l = stack[sp - 1];
      l = Val{l.x - r.x, l.y - r.y, l.z - r.z};
      break;
    }
    case Op::NegV: {
      Val &v = stack[sp - 1];
      v = Val{-v.x, -v.y, -v.z};
      break;
    }
    case Op::MulSV: {
      const Val v = stack[--sp];
      const double s = stack[sp - 1].x;
      stack[sp - 1] = Val{s * v.x, s * v.y, s * v.z};
      break;
    }
    case Op::MulVS:
    case Op::DivVS: {
      const double s0 = stack[--sp].x;
      const double s = in.op == Op::MulVS ? s0 : 1.0 / s0;
      Val &v = stack[sp - 1];
      v = Val{s * v.x, s * v.y, s * v.z};
      break;
    }
    case Op::Dot: {
      const Val r = stack[--sp];
      const Val l = stack[sp - 1];
      stack[sp - 1] = scalar(l.x * r.x + l.y * r.y + l.z * r.z);
      break;
    }
    case Op::Cross: {
      const Val r = stack[--sp];
      const Val l = stack[sp - 1];
      stack[sp - 1] = Val{l.y * r.z - l.z * r.y, l.z * r.x - l.x * r.z,
                          l.x * r.y - l.y * r.x};
      break;
    }
    case Op::Norm: {
      const Val v = stack[sp - 1];
      stack[sp - 1] = scalar(Kokkos::sqrt(v.x * v.x + v.y * v.y + v.z * v.z));
      break;
    }
    case Op::MakeVec: {
      const double z = stack[--sp].x;
      const double y = stack[--sp].x;
      stack[sp - 1] = Val{stack[sp - 1].x, y, z};
      break;
    }
    case Op::Comp: {
      const Val v = stack[sp - 1];
      stack[sp - 1] = scalar(in.a == 0 ? v.x : in.a == 1 ? v.y : v.z);
      break;
    }

    case Op::And: {
      const double r = stack[--sp].x;
      stack[sp - 1] = scalar(stack[sp - 1].x != 0.0 && r != 0.0 ? 1.0 : 0.0);
      break;
    }
    case Op::Or: {
      const double r = stack[--sp].x;
      stack[sp - 1] = scalar(stack[sp - 1].x != 0.0 || r != 0.0 ? 1.0 : 0.0);
      break;
    }
    case Op::Not:
      stack[sp - 1] = scalar(stack[sp - 1].x == 0.0 ? 1.0 : 0.0);
      break;
    case Op::CmpV: {
      const Val r = stack[--sp];
      const Val l = stack[sp - 1];
      auto cmp = [&](double a, double b) {
        switch (in.a) {
        case 0: return a < b;
        case 1: return a <= b;
        case 2: return a > b;
        case 3: return a >= b;
        case 4: return a == b;
        default: return a != b;
        }
      };
      stack[sp - 1] = Val{cmp(l.x, r.x) ? 1.0 : 0.0, cmp(l.y, r.y) ? 1.0 : 0.0,
                          cmp(l.z, r.z) ? 1.0 : 0.0};
      break;
    }
    case Op::AndV: {
      const Val r = stack[--sp];
      const Val l = stack[sp - 1];
      stack[sp - 1] = Val{l.x != 0.0 && r.x != 0.0 ? 1.0 : 0.0,
                          l.y != 0.0 && r.y != 0.0 ? 1.0 : 0.0,
                          l.z != 0.0 && r.z != 0.0 ? 1.0 : 0.0};
      break;
    }
    case Op::OrV: {
      const Val r = stack[--sp];
      const Val l = stack[sp - 1];
      stack[sp - 1] = Val{l.x != 0.0 || r.x != 0.0 ? 1.0 : 0.0,
                          l.y != 0.0 || r.y != 0.0 ? 1.0 : 0.0,
                          l.z != 0.0 || r.z != 0.0 ? 1.0 : 0.0};
      break;
    }
    case Op::NotV: {
      const Val v = stack[sp - 1];
      stack[sp - 1] = Val{v.x == 0.0 ? 1.0 : 0.0, v.y == 0.0 ? 1.0 : 0.0,
                          v.z == 0.0 ? 1.0 : 0.0};
      break;
    }
    case Op::IfV: {
      const Val b = stack[--sp];
      const Val a = stack[--sp];
      const Val c = stack[sp - 1];
      stack[sp - 1] = Val{c.x != 0.0 ? a.x : b.x, c.y != 0.0 ? a.y : b.y,
                          c.z != 0.0 ? a.z : b.z};
      break;
    }
    case Op::Splat: {
      Val &v = stack[sp - in.a];
      v = Val{v.x, v.x, v.x};
      break;
    }
    case Op::All: {
      const Val v = stack[sp - 1];
      stack[sp - 1] = scalar(v.x != 0.0 && v.y != 0.0 && v.z != 0.0 ? 1.0 : 0.0);
      break;
    }
    case Op::Any: {
      const Val v = stack[sp - 1];
      stack[sp - 1] = scalar(v.x != 0.0 || v.y != 0.0 || v.z != 0.0 ? 1.0 : 0.0);
      break;
    }

    case Op::SumBegin: {
      int from = 0, to = 0;
      if (in.b < 0) {
        to = m.count[in.d];
      } else {
        const Adjacency &adj = m.adjacency[in.c][in.d];
        from = adj.offsets(slots[in.b]);
        to = adj.offsets(slots[in.b] + 1);
      }
      if (from == to) { // empty set: the sum is 0
        stack[sp++] = Val{};
        pc = in.e;
        break;
      }
      frames[fp++] = Frame{from, to, Val{}};
      slots[in.a] = elementAt(in, from);
      break;
    }
    case Op::SumEnd: {
      Frame &f = frames[fp - 1];
      f.acc += stack[--sp];
      if (++f.pos < f.end) {
        const Instr &begin = ctx.code(in.e);
        slots[begin.a] = elementAt(begin, f.pos);
        pc = in.e; // loop body starts right after SumBegin
      } else {
        stack[sp++] = f.acc;
        --fp;
      }
      break;
    }
    }
  }
  return sp > 0 ? stack[sp - 1] : Val{};
}

} // namespace fvm

template <> struct Kokkos::reduction_identity<fvm::Val> {
  KOKKOS_FORCEINLINE_FUNCTION static fvm::Val sum() { return fvm::Val{}; }
};
