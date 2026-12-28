#include "fvm/expr/compiler.hh"
#include <algorithm>
#include <cmath>
#include <map>
#include <set>

namespace fvm {

namespace {

struct MathBuiltin {
  Op op;
  int arity;
};

const std::map<std::string, MathBuiltin> &mathBuiltins() {
  static const std::map<std::string, MathBuiltin> table = {
      {"sin", {Op::Sin, 1}},     {"cos", {Op::Cos, 1}},
      {"tan", {Op::Tan, 1}},     {"asin", {Op::Asin, 1}},
      {"acos", {Op::Acos, 1}},   {"atan", {Op::Atan, 1}},
      {"exp", {Op::Exp, 1}},     {"log", {Op::Log, 1}},
      {"sqrt", {Op::Sqrt, 1}},   {"abs", {Op::Abs, 1}},
      {"floor", {Op::Floor, 1}}, {"ceil", {Op::Ceil, 1}},
      {"sign", {Op::Sign, 1}},   {"tanh", {Op::Tanh, 1}},
      {"min", {Op::Min, 2}},     {"max", {Op::Max, 2}},
      {"atan2", {Op::Atan2, 2}}, {"pow", {Op::Pow, 2}},
  };
  return table;
}

const std::set<std::string> &otherBuiltins() {
  static const std::set<std::string> names = {
      // geometry and math
      "x", "y", "z", "pos", "bary", "vol", "area", "normal", "boundary", "id",
      "length", "tangent", "if", "dot", "cross", "norm", "vec", "sum", "pi",
      "all", "any", "and", "or", "not", "cell", "face", "node", "edge",
      // statements
      "in", "fn", "let", "field", "matrix", "assemble", "solve", "for",
      "else", "export", "print"};
  return names;
}

struct IndexVar {
  int slot;
  Location location;
};
using Scope = std::map<std::string, IndexVar>;
using Definitions = std::map<std::string, const Definition *>;

class Codegen {
public:
  Codegen(const Definitions &defs, const Environment &env,
          std::vector<GlobalReduction> &globals,
          std::vector<std::string> callStack, int nextSlot)
      : defs(defs), env(env), globals(globals),
        callStack(std::move(callStack)), nextSlot(nextSlot) {}

  std::vector<Instr> code;

  ValueType gen(const Ast &n, const Scope &scope) {
    switch (n.kind) {
    case Ast::Kind::Number:
      emit({.op = Op::Const, .value = n.number}, +1);
      return ValueType::Scalar;
    case Ast::Kind::Ident:
      return ident(n, scope);
    case Ast::Kind::Unary: {
      ValueType t = gen(*n.args[0], scope);
      if (n.name == "-")
        emit({.op = t == ValueType::Scalar ? Op::Neg : Op::NegV}, 0);
      else if (n.name == "!")
        emit({.op = t == ValueType::Scalar ? Op::Not : Op::NotV}, 0);
      return t;
    }
    case Ast::Kind::Binary:
      return binary(n, scope);
    case Ast::Kind::Member: {
      if (gen(*n.args[0], scope) != ValueType::Vector)
        fail(n, "'.x/.y/.z' can only be applied to a vector");
      emit({.op = Op::Comp, .a = n.component}, 0);
      return ValueType::Scalar;
    }
    case Ast::Kind::Sum:
      return sum(n, scope);
    case Ast::Kind::Call:
      return call(n, scope);
    }
    fail(n, "unknown expression");
  }

private:
  const Definitions &defs;
  const Environment &env;
  std::vector<GlobalReduction> &globals;
  std::vector<std::string> callStack;
  int nextSlot;
  int depth = 0;
  int sumDepth = 0;

  [[noreturn]] void fail(const Ast &n, const std::string &msg) const {
    throw CompileError(n.line, msg);
  }

  void emit(Instr in, int stackDelta) {
    code.push_back(in);
    depth += stackDelta;
    if (depth > MaxStack)
      throw CompileError(0, "expression too deep (value stack overflow)");
  }

  ValueType ident(const Ast &n, const Scope &scope) {
    if (scope.count(n.name))
      fail(n, "index '" + n.name +
                  "' cannot be used as a value (use id(" + n.name + "))");
    if (auto it = env.variables.find(n.name); it != env.variables.end()) {
      emit({.op = Op::Var, .a = it->second}, +1);
      return ValueType::Scalar;
    }
    if (n.name == "pi") {
      emit({.op = Op::Const, .value = M_PI}, +1);
      return ValueType::Scalar;
    }
    if (defs.count(n.name))
      fail(n, "'" + n.name + "' is a function: call it with its indices");
    if (env.fields.count(n.name))
      fail(n, "'" + n.name + "' is a field: read it at an element, e.g. " +
                  n.name + "(c)");
    fail(n, "unknown name '" + n.name + "'");
  }

  ValueType binary(const Ast &n, const Scope &scope) {
    ValueType l = gen(*n.args[0], scope);
    ValueType r = gen(*n.args[1], scope);
    const std::string &op = n.name;
    const bool ss = l == ValueType::Scalar && r == ValueType::Scalar;
    const bool vv = l == ValueType::Vector && r == ValueType::Vector;
    auto typeError = [&]() {
      fail(n, std::string("cannot apply '") + op + "' to a " +
                  valueTypeName(l) + " and a " + valueTypeName(r) +
                  (vv && op == "*" ? " (use dot or cross)" : ""));
    };
    static const std::map<std::string, Op> scalarOps = {
        {"+", Op::Add}, {"-", Op::Sub}, {"*", Op::Mul}, {"/", Op::Div}, {"%", Op::Mod},
        {"^", Op::Pow}, {"<", Op::Lt},  {"<=", Op::Le}, {">", Op::Gt},
        {">=", Op::Ge}, {"==", Op::Eq}, {"!=", Op::Ne}};
    if (ss) {
      if (op == "&&" || op == "||")
        emit({.op = op == "&&" ? Op::And : Op::Or}, -1);
      else
        emit({.op = scalarOps.at(op)}, -1);
      return ValueType::Scalar;
    }
    // Conditions with a vector: per component, a scalar applies to all
    static const std::map<std::string, int> comparisons = {
        {"<", 0}, {"<=", 1}, {">", 2}, {">=", 3}, {"==", 4}, {"!=", 5}};
    const bool logical = op == "&&" || op == "||";
    if (comparisons.count(op) || logical) {
      if (l == ValueType::Scalar)
        emit({.op = Op::Splat, .a = 2}, 0);
      if (r == ValueType::Scalar)
        emit({.op = Op::Splat, .a = 1}, 0);
      if (logical)
        emit({.op = op == "&&" ? Op::AndV : Op::OrV}, -1);
      else
        emit({.op = Op::CmpV, .a = comparisons.at(op)}, -1);
      return ValueType::Vector;
    }
    if (vv && (op == "+" || op == "-")) {
      emit({.op = op == "+" ? Op::AddV : Op::SubV}, -1);
      return ValueType::Vector;
    }
    if (op == "*" && !vv) {
      emit({.op = l == ValueType::Scalar ? Op::MulSV : Op::MulVS}, -1);
      return ValueType::Vector;
    }
    if (op == "/" && l == ValueType::Vector && r == ValueType::Scalar) {
      emit({.op = Op::DivVS}, -1);
      return ValueType::Vector;
    }
    typeError();
    return ValueType::Scalar;
  }

  IndexVar indexArg(const Ast &call, size_t i, const Scope &scope) {
    const Ast &arg = *call.args[i];
    if (arg.kind != Ast::Kind::Ident || !scope.count(arg.name))
      fail(arg, "argument " + std::to_string(i + 1) + " of '" + call.name +
                    "' must be an index (a parameter or a summed variable)");
    return scope.at(arg.name);
  }

  void expectArity(const Ast &n, size_t arity) {
    if (n.args.size() != arity)
      fail(n, "'" + n.name + "' expects " + std::to_string(arity) +
                  " argument(s), got " + std::to_string(n.args.size()));
  }

  IndexVar expectIndex(const Ast &n, size_t i, const Scope &scope,
                       Location loc) {
    IndexVar v = indexArg(n, i, scope);
    if (v.location != loc)
      fail(n, "'" + n.name + "' expects a " + locationName(loc) +
                  " index but '" + n.args[i]->name + "' is a " +
                  locationName(v.location));
    return v;
  }

  ValueType call(const Ast &n, const Scope &scope) {
    const std::string &f = n.name;
    // Geometry
    if (f == "x" || f == "y" || f == "z" || f == "pos" || f == "bary") {
      expectArity(n, 1);
      IndexVar v = indexArg(n, 0, scope);
      emit({.op = Op::Pos, .a = v.slot, .b = v.location}, +1);
      if (f == "pos" || f == "bary")
        return ValueType::Vector;
      emit({.op = Op::Comp, .a = f[0] - 'x'}, 0);
      return ValueType::Scalar;
    }
    if (f == "id") {
      expectArity(n, 1);
      emit({.op = Op::Id, .a = indexArg(n, 0, scope).slot}, +1);
      return ValueType::Scalar;
    }
    if (f == "vol") {
      expectArity(n, 1);
      emit({.op = Op::Vol, .a = expectIndex(n, 0, scope, LocationCell).slot},
           +1);
      return ValueType::Scalar;
    }
    if (f == "area" || f == "boundary") {
      expectArity(n, 1);
      emit({.op = f == "area" ? Op::Area : Op::Boundary,
            .a = expectIndex(n, 0, scope, LocationFace).slot},
           +1);
      return ValueType::Scalar;
    }
    if (f == "normal") {
      if (n.args.size() != 1 && n.args.size() != 2)
        fail(n, "'normal' expects (face) or (face, cell)");
      int face = expectIndex(n, 0, scope, LocationFace).slot;
      if (n.args.size() == 1)
        emit({.op = Op::Normal, .a = face}, +1);
      else
        emit({.op = Op::NormalFrom,
              .a = face,
              .c = expectIndex(n, 1, scope, LocationCell).slot},
             +1);
      return ValueType::Vector;
    }

    if (f == "length" || f == "tangent") {
      expectArity(n, 1);
      emit({.op = f == "length" ? Op::Length : Op::Tangent,
            .a = expectIndex(n, 0, scope, LocationEdge).slot},
           +1);
      return f == "length" ? ValueType::Scalar : ValueType::Vector;
    }

    // Fields of the script
    if (env.fields.count(f)) {
      expectArity(n, 1);
      return field(n, f, *n.args[0], scope);
    }

    // Math
    if (auto it = mathBuiltins().find(f); it != mathBuiltins().end()) {
      expectArity(n, it->second.arity);
      for (auto &arg : n.args)
        if (gen(*arg, scope) != ValueType::Scalar)
          fail(*arg, "'" + f + "' expects scalar arguments");
      emit({.op = it->second.op}, 1 - it->second.arity);
      return ValueType::Scalar;
    }
    if (f == "if") {
      expectArity(n, 3);
      const ValueType cond = gen(*n.args[0], scope);
      ValueType a = gen(*n.args[1], scope);
      if (cond == ValueType::Vector && a == ValueType::Scalar)
        emit({.op = Op::Splat, .a = 1}, 0);
      ValueType b = gen(*n.args[2], scope);
      if (cond == ValueType::Vector) {
        // per component: scalar branches apply to every component
        if (b == ValueType::Scalar)
          emit({.op = Op::Splat, .a = 1}, 0);
        emit({.op = Op::IfV}, -2);
        return ValueType::Vector;
      }
      if (a != b)
        fail(n, "both branches of 'if' must have the same type");
      emit({.op = Op::If}, -2);
      return a;
    }
    if (f == "all" || f == "any") {
      expectArity(n, 1);
      if (gen(*n.args[0], scope) == ValueType::Scalar)
        emit({.op = Op::Splat, .a = 1}, 0);
      emit({.op = f == "all" ? Op::All : Op::Any}, 0);
      return ValueType::Scalar;
    }
    if (f == "dot" || f == "cross") {
      expectArity(n, 2);
      for (auto &arg : n.args)
        if (gen(*arg, scope) != ValueType::Vector)
          fail(*arg, "'" + f + "' expects vectors");
      emit({.op = f == "dot" ? Op::Dot : Op::Cross}, -1);
      return f == "dot" ? ValueType::Scalar : ValueType::Vector;
    }
    if (f == "norm") {
      expectArity(n, 1);
      if (gen(*n.args[0], scope) != ValueType::Vector)
        fail(n, "'norm' expects a vector");
      emit({.op = Op::Norm}, 0);
      return ValueType::Scalar;
    }
    if (f == "vec") {
      expectArity(n, 3);
      for (auto &arg : n.args)
        if (gen(*arg, scope) != ValueType::Scalar)
          fail(*arg, "'vec' expects 3 scalars");
      emit({.op = Op::MakeVec}, -2);
      return ValueType::Vector;
    }

    // User function: inlined, its parameters bound to the caller's indices
    auto it = defs.find(f);
    if (it == defs.end())
      fail(n, "unknown function '" + f + "'");
    const Definition &def = *it->second;
    expectArity(n, def.params.size());
    if (std::find(callStack.begin(), callStack.end(), f) != callStack.end())
      fail(n, "recursive call to '" + f + "'");
    Scope inner;
    for (size_t i = 0; i < def.params.size(); i++)
      inner[def.params[i].name] =
          expectIndex(n, i, scope, def.params[i].location);
    callStack.push_back(f);
    ValueType t = gen(*def.body, inner);
    callStack.pop_back();
    return t;
  }

  ValueType field(const Ast &at, const std::string &name, const Ast &index,
                  const Scope &scope) {
    const FieldInfo &info = env.fields.at(name);
    if (index.kind != Ast::Kind::Ident || !scope.count(index.name))
      fail(at, "'" + name + "' must be read at an index, e.g. " + name + "(c)");
    IndexVar v = scope.at(index.name);
    if (v.location != info.location)
      fail(at, "'" + name + "' is a field on " + locationName(info.location) +
                   "s but '" + index.name + "' is a " + locationName(v.location));
    emit({.op = Op::Field, .a = info.id, .b = v.slot}, +1);
    return info.type;
  }

  ValueType sum(const Ast &n, const Scope &scope) {
    if (scope.count(n.sumVar))
      fail(n, "index '" + n.sumVar + "' is already defined");

    int sourceSlot = -1;
    Location sourceLoc = n.sumLocation;
    if (!n.sumSource.empty()) {
      if (!scope.count(n.sumSource))
        fail(n, "unknown index '" + n.sumSource + "' in sum");
      IndexVar src = scope.at(n.sumSource);
      sourceSlot = src.slot;
      sourceLoc = src.location;
      if (sourceLoc == n.sumLocation && sourceLoc != LocationCell)
        fail(n, std::string("summing ") + locationName(n.sumLocation) +
                    "s around a " + locationName(sourceLoc) +
                    " is not defined");
    } else {
      // Sum over the whole mesh: hoist it if it does not use outer indices
      const size_t before = globals.size();
      try {
        Codegen sub(defs, env, globals, callStack, 1);
        ValueType t =
            sub.gen(*n.args[0], Scope{{n.sumVar, {0, n.sumLocation}}});
        globals.push_back({n.sumLocation, t, std::move(sub.code)});
        emit({.op = Op::Global, .a = static_cast<int>(globals.size() - 1)},
             +1);
        return t;
      } catch (const CompileError &) {
        globals.resize(before); // depends on an outer index: inline it
      }
    }

    const int slot = nextSlot++;
    if (slot >= MaxSlots)
      fail(n, "too many nested sums");
    if (++sumDepth > MaxSumDepth)
      fail(n, "too many nested sums");

    const size_t begin = code.size();
    emit({.op = Op::SumBegin,
          .a = slot,
          .b = sourceSlot,
          .c = sourceLoc,
          .d = n.sumLocation},
         0);
    Scope inner = scope;
    inner[n.sumVar] = {slot, n.sumLocation};
    ValueType t = gen(*n.args[0], inner); // +1
    code[begin].e = static_cast<int>(code.size());
    emit({.op = Op::SumEnd, .e = static_cast<int>(begin)}, 0);

    --sumDepth;
    --nextSlot;
    return t;
  }
};

} // namespace

bool isBuiltinName(const std::string &name) {
  return mathBuiltins().count(name) || otherBuiltins().count(name);
}

std::vector<Diagnostic>
validateDefinitions(const std::vector<Definition> &definitions) {
  std::vector<Diagnostic> errors;
  std::set<std::string> seen;
  for (const auto &def : definitions) {
    if (isBuiltinName(def.name))
      errors.push_back({def.line, "'" + def.name + "' is a builtin name"});
    else if (!seen.insert(def.name).second)
      errors.push_back(
          {def.line, "function '" + def.name + "' is defined twice"});
    std::set<std::string> params;
    for (const auto &p : def.params) {
      if (isBuiltinName(p.name))
        errors.push_back(
            {def.line, "parameter '" + p.name + "' is a builtin name"});
      else if (!params.insert(p.name).second)
        errors.push_back(
            {def.line, "parameter '" + p.name + "' is declared twice"});
    }
  }
  return errors;
}

namespace {
CompiledFunction compileDefinition(const std::vector<Definition> &definitions,
                                   const Definition &def,
                                   const Environment &env) {
  Definitions defs;
  for (const auto &d : definitions)
    defs.emplace(d.name, &d);
  defs[def.name] = &def;
  if (def.params.size() > 1)
    throw CompileError(def.line,
                       "'" + def.name +
                           "' takes several indices: only functions with zero "
                           "or one index can be computed");
  for (const auto &[name, info] : env.fields)
    if (defs.count(name))
      throw CompileError(defs.at(name)->line,
                         "'" + name + "' is both a field and a function");

  CompiledFunction res;
  res.name = def.name;
  Scope scope;
  if (!def.params.empty()) {
    res.location = def.params[0].location;
    scope[def.params[0].name] = {0, def.params[0].location};
  }
  Codegen cg(defs, env, res.globals, {def.name}, 1);
  res.type = cg.gen(*def.body, scope);
  res.code = std::move(cg.code);
  auto reads = [](const std::vector<Instr> &code) {
    return std::any_of(code.begin(), code.end(),
                       [](const Instr &in) { return in.op == Op::Field; });
  };
  res.readsFields = reads(res.code);
  for (const auto &g : res.globals)
    res.readsFields = res.readsFields || reads(g.code);
  return res;
}
} // namespace

CompiledFunction compileFunction(const std::vector<Definition> &definitions,
                                 const std::string &name,
                                 const Environment &env) {
  auto it = std::find_if(definitions.begin(), definitions.end(),
                         [&](const Definition &d) { return d.name == name; });
  if (it == definitions.end())
    throw CompileError(0, "unknown function '" + name + "'");
  return compileDefinition(definitions, *it, env);
}

CompiledFunction compileExpression(const std::vector<Definition> &definitions,
                                   const AstPtr &body,
                                   const std::optional<Param> &index,
                                   const Environment &env,
                                   const std::string &name) {
  Definition def;
  def.name = name;
  def.body = body;
  def.line = body ? body->line : 0;
  if (index)
    def.params.push_back(*index);
  return compileDefinition(definitions, def, env);
}

const char *builtinHelp() {
  return R"(A script runs top to bottom, once. Whole fields are the values: every
statement on a field runs in parallel over its elements (on the device).
'#' or '//' start a comment; ';' also separates statements.

Statements:
  let n = 10               scalar variable (later: n = n + 1)
  fn f(cell c) = ...       function of element indices, any number of them
  fn total() = ...         a function without index is a single value
  field u(cell c) = ...    field: one value (scalar or vector) per cell,
                           computed from the current values of every field
  u(cell c) = ...          set it again (same kind of element, same type)
  field v = u              copy of a field, or of a function with 1 index
  matrix A = assemble(r, u)  d r(i) / d u(j): r a scalar function with 1 index
  field x = solve(A, b)    A x = b (BiCGSTAB, Jacobi preconditioner)
  field y = A * x          matrix times field
  solve r for u            change u so that r(i) = 0 (Newton, assembled matrix)
  if c { } else if d { } else { }
  for n in 0..N { }        n = 0, 1, ..., N - 1
  export u                 show u in the viewer (name "u", time 0)
  export u as T at t       ... under the name T at time t: one frame per time,
                           the same name and time replaces the frame
  print "text", n, u       to the console (a field prints its range)

Element kinds: cell, face, edge, node (2D: edges are the faces).
Sums (the only reduction, always yield a scalar or a vector):
  sum(cell k in c : ...)  cells around c  (c: cell -> neighbours,
                          face/edge -> cells using it, node -> cells)
  sum(face f in c : ...)  faces of a cell / using an edge or a node
  sum(edge e in c : ...)  edges of a cell / face, using a node
  sum(node n in c : ...)  nodes of a cell / face / edge
  sum(cell k : ...)       over the whole mesh -> a single value

Geometry:   x(i) y(i) z(i)  bary(i) = pos(i)  (vector: barycenter, node position)
            vol(cell)  area(face)  boundary(face)  id(i)
            normal(face)        unit, out of the face's first cell
            normal(face, cell)  unit, out of the given cell
            length(edge)  tangent(edge)  (unit, first to second node)
Vectors:    vec(a,b,c)  dot  cross  norm  v.x v.y v.z
Math:       + - * / % ^   sin cos tan asin acos atan atan2 exp log sqrt abs
            floor ceil sign tanh min max pow   pi
Conditions: < <= > >= == !=   && and   || or   ! not   -> 1 (true) or 0
            if(c, a, b): a when c != 0, else b
            with vectors: per component (bary(c) > 0 -> vec of 0/1)
            all(v) any(v): 1 if every / some component is non zero

Operators are functions, written for each field (order 1):
  fn ddt_u(cell c) = (u(c) - u_old(c)) / dt       implicit Euler
  # two point gradient on faces: (u1 - u0) / ((x1 - x0).n) n
  fn du(face f) = sum(cell k in f : -u(k) * normal(f, k))
  fn dx(face f) = sum(cell k in f : -dot(bary(k), normal(f, k)))
  fn grad_u(face f) = if(boundary(f), vec(0, 0, 0), du(f) / dx(f))  no flux
  # or a fixed value g(face) on the boundary (Dirichlet):
  #   if(boundary(f), sum(cell k in f : (g(f) - u(k)) * normal(f, k)
  #                       / dot(bary(f) - bary(k), normal(f, k))), du(f) / dx(f))
  fn div_F(cell c) = sum(face f in c : area(f) * dot(F(f), normal(f, c))) / vol(c)
  # upwind advection div(v u), v(face) a velocity
  fn vn(face f, cell c) = dot(v(f), normal(f, c))
  fn up(face f, cell c) = if(vn(f, c) > 0 or boundary(f), u(c),
                             sum(cell k in f : u(k)) - u(c))
  fn adv_u(cell c) = sum(face f in c : area(f) * vn(f, c) * up(f, c)) / vol(c)

Heat equation, with the functions above (F = flux):
  let dt = 0.01
  field u(cell c) = exp(-20 * (x(c)^2 + y(c)^2 + z(c)^2))
  field u_old = u
  fn flux(face f) = 0.1 * grad_u(f)
  fn heat(cell c) = ddt_u(c) - div_flux(c)
  export u as temperature at 0
  for n in 1..101 {
    u_old = u
    solve heat for u
    export u as temperature at n * dt
  })";
}

} // namespace fvm
