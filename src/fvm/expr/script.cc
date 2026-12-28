#include "fvm/expr/script.hh"
#include <chrono>
#include <cmath>
#include <sstream>

namespace fvm {

namespace {

using Clock = std::chrono::steady_clock;
using Policy = Kokkos::RangePolicy<ExecSpace>;
using Values = Kokkos::View<Val *, MemSpace>;
using Vector = Kokkos::View<double *, MemSpace>;

Values copyOf(const Kokkos::View<const Val *, MemSpace> &v, const std::string &label) {
  Values res(Kokkos::view_alloc(Kokkos::WithoutInitializing, label), v.extent(0));
  Kokkos::deep_copy(res, v);
  return res;
}

// Scalar part of field values, and back
Vector scalars(const Kokkos::View<const Val *, MemSpace> &v) {
  Vector res(Kokkos::view_alloc(Kokkos::WithoutInitializing, "scalars"), v.extent(0));
  Kokkos::parallel_for(
      "fvm_scalars", Policy(0, static_cast<int>(v.extent(0))),
      KOKKOS_LAMBDA(const int i) { res(i) = v(i).x; });
  return res;
}
Values fromScalars(const Vector &v, const std::string &label) {
  Values res(Kokkos::view_alloc(Kokkos::WithoutInitializing, label), v.extent(0));
  Kokkos::parallel_for(
      "fvm_from_scalars", Policy(0, static_cast<int>(v.extent(0))),
      KOKKOS_LAMBDA(const int i) { res(i) = Val{v(i), 0.0, 0.0}; });
  return res;
}

// values -= delta (scalar fields)
void subtract(const Values &values, const Vector &delta) {
  Kokkos::parallel_for(
      "fvm_newton_update", Policy(0, static_cast<int>(values.extent(0))),
      KOKKOS_LAMBDA(const int i) { values(i).x -= delta(i); });
}

double norm(const Vector &v) {
  double s = 0;
  Kokkos::parallel_reduce(
      "fvm_norm", Policy(0, static_cast<int>(v.extent(0))),
      KOKKOS_LAMBDA(const int i, double &acc) { acc += v(i) * v(i); }, s);
  return std::sqrt(s);
}

std::string number(double v) {
  std::ostringstream s;
  s.precision(6);
  s << v;
  return s.str();
}

std::string valueText(const Val &v, ValueType type) {
  if (type == ValueType::Scalar)
    return number(v.x);
  return "(" + number(v.x) + ", " + number(v.y) + ", " + number(v.z) + ")";
}

void collectVariables(const Block &block, std::vector<std::string> &names) {
  for (const auto &st : block) {
    if ((st->kind == Statement::Kind::Variable || st->kind == Statement::Kind::For) &&
        std::find(names.begin(), names.end(), st->name) == names.end())
      names.push_back(st->name);
    for (const auto &b : st->blocks)
      collectVariables(b, names);
  }
}

[[noreturn]] void fail(const std::string &msg) { throw RuntimeError(msg); }

} // namespace

Runtime::Runtime(const Evaluator &evaluator, Script script)
    : m_evaluator(evaluator), m_script(std::move(script)) {
  auto stop = [&](int line, const std::string &msg) {
    m_error = Diagnostic{line, msg};
    m_finished = true;
  };
  if (!m_script.errors.empty()) {
    stop(m_script.errors.front().line, m_script.errors.front().message);
    return;
  }
  if (auto errors = validateDefinitions(m_script.definitions); !errors.empty()) {
    stop(errors.front().line, errors.front().message);
    return;
  }
  std::vector<std::string> variables;
  collectVariables(m_script.body, variables);
  // One name, one meaning
  std::map<std::string, std::string> kinds;
  auto claim = [&](const std::string &name, const char *kind) {
    if (isBuiltinName(name))
      return stop(0, "'" + name + "' is a builtin name"), false;
    auto [it, inserted] = kinds.emplace(name, kind);
    if (!inserted && it->second != kind)
      return stop(0, "'" + name + "' is both a " + it->second + " and a " + kind), false;
    return true;
  };
  for (const auto &d : m_script.definitions)
    if (!claim(d.name, "function"))
      return;
  for (const auto &v : variables)
    if (!claim(v, "variable"))
      return;
  for (const auto &f : m_script.fields)
    if (!claim(f, "field"))
      return;
  for (const auto &m : m_script.matrices)
    if (!claim(m, "matrix"))
      return;

  for (const auto &v : variables)
    m_varIds.emplace(v, static_cast<int>(m_varIds.size()));
  m_vars.assign(m_varIds.size(), 0.0);
  m_varSet.assign(m_varIds.size(), false);
  m_deviceVars = Kokkos::View<double *, MemSpace>("script_vars", std::max<size_t>(1, m_vars.size()));
  m_stack.push_back({&m_script.body, 0, nullptr, 0});
}

bool Runtime::run(double budgetMs) {
  if (m_finished)
    return false;
  const auto start = Clock::now();
  do {
    if (m_stack.empty()) {
      m_finished = true;
      return false;
    }
    Frame &frame = m_stack.back();
    if (frame.pc >= frame.block->size()) {
      if (frame.loop) {
        const std::string &var = frame.loop->name;
        const double next = m_vars[m_varIds.at(var)] + 1;
        setVariable(var, next);
        if (next < frame.end) {
          frame.pc = 0;
          continue;
        }
      }
      m_stack.pop_back();
      continue;
    }
    const Statement &st = *(*frame.block)[frame.pc++];
    m_line = st.line;
    try {
      execute(st);
      m_statements++;
    } catch (const CompileError &e) {
      m_error = Diagnostic{e.line > 0 ? e.line : st.line, e.what()};
    } catch (const std::exception &e) {
      m_error = Diagnostic{st.line, e.what()};
    }
    if (m_error) {
      m_finished = true;
      return false;
    }
  } while (std::chrono::duration<double, std::milli>(Clock::now() - start).count() <
           budgetMs);
  return true;
}

void Runtime::execute(const Statement &st) {
  switch (st.kind) {
  case Statement::Kind::Variable:
    return variableStatement(st);
  case Statement::Kind::Field:
    return fieldStatement(st);
  case Statement::Kind::Matrix:
    return matrixStatement(st);
  case Statement::Kind::Solve:
    return solveStatement(st);
  case Statement::Kind::Export:
    return exportStatement(st);
  case Statement::Kind::Print:
    return printStatement(st);
  case Statement::Kind::If:
    for (size_t i = 0; i < st.blocks.size(); i++)
      if (i >= st.conditions.size() || scalar(st.conditions[i]) != 0.0) {
        m_stack.push_back({&st.blocks[i], 0, nullptr, 0});
        break;
      }
    return;
  case Statement::Kind::For: {
    const double from = scalar(st.value), to = scalar(st.value2);
    setVariable(st.name, from);
    if (from < to)
      m_stack.push_back({&st.blocks[0], 0, &st, to});
    return;
  }
  }
}

// ---------------------------------------------------------------- values --

Environment Runtime::environment() const {
  Environment env;
  env.variables = m_varIds;
  for (const auto &[name, f] : m_fields)
    env.fields.emplace(name, f.info);
  return env;
}

Inputs Runtime::inputs() {
  if (m_varsDirty && !m_vars.empty()) {
    auto host = Kokkos::create_mirror_view(m_deviceVars);
    for (size_t i = 0; i < m_vars.size(); i++)
      host(i) = m_vars[i];
    Kokkos::deep_copy(m_deviceVars, host);
  }
  m_varsDirty = false;
  Inputs in;
  in.vars = m_deviceVars;
  for (const auto &[name, f] : m_fields)
    in.fields[f.info.id] = f.values;
  return in;
}

const DeviceProgram &Runtime::expression(const AstPtr &ast,
                                         const std::optional<Param> &index) {
  auto it = m_expressions.find(ast.get());
  if (it != m_expressions.end())
    return it->second;
  auto fn = compileExpression(m_script.definitions, ast, index, environment(),
                              "line " + std::to_string(ast->line));
  return m_expressions.emplace(ast.get(), m_evaluator.upload(fn)).first->second;
}

const std::pair<CompiledFunction, DeviceProgram> &
Runtime::function(const std::string &name) {
  auto it = m_functions.find(name);
  if (it != m_functions.end())
    return it->second;
  auto fn = compileFunction(m_script.definitions, name, environment());
  auto program = m_evaluator.upload(fn);
  return m_functions.emplace(name, std::make_pair(std::move(fn), std::move(program)))
      .first->second;
}

bool Runtime::isFunction(const std::string &name) const {
  return std::any_of(m_script.definitions.begin(), m_script.definitions.end(),
                     [&](const Definition &d) { return d.name == name; });
}

double Runtime::scalar(const AstPtr &ast) {
  const DeviceProgram &p = expression(ast, std::nullopt);
  if (p.type != ValueType::Scalar)
    fail("expected a scalar, this is a vector");
  return m_evaluator.runScalar(p, inputs()).x;
}

void Runtime::setVariable(const std::string &name, double value) {
  const int id = m_varIds.at(name);
  m_vars[id] = value;
  m_varSet[id] = true;
  m_varsDirty = true;
}

EvalResult Runtime::fieldValues(const std::string &name, int) {
  if (auto it = m_fields.find(name); it != m_fields.end())
    return EvalResult{it->second.info.location, it->second.info.type, it->second.values};
  if (isFunction(name)) {
    const auto &[fn, program] = function(name);
    if (!fn.location)
      fail("'" + name + "' gives a single value, not one per element");
    return m_evaluator.run(program, inputs());
  }
  if (std::find(m_script.fields.begin(), m_script.fields.end(), name) !=
      m_script.fields.end())
    fail("field '" + name + "' is not set yet");
  fail("'" + name + "' is not a field nor a function");
}

Runtime::FieldStore &Runtime::store(const std::string &name, Location location,
                                    ValueType type, bool declare, int) {
  if (auto it = m_fields.find(name); it != m_fields.end()) {
    FieldInfo &info = it->second.info;
    if (info.location != location || info.type != type)
      fail("field '" + name + "' holds " + valueTypeName(info.type) + "s on " +
           locationName(info.location) + "s, not " + valueTypeName(type) + "s on " +
           locationName(location) + "s");
    return it->second;
  }
  if (!declare)
    fail("field '" + name + "' is not declared yet: field " + name + "(" +
         locationName(location) + " i) = ...");
  if (m_fields.size() >= static_cast<size_t>(MaxFields))
    fail("too many fields (at most " + std::to_string(MaxFields) + ")");
  FieldStore s;
  s.info = {static_cast<int>(m_fields.size()), location, type};
  // Programs compiled before may not know this field: they never read it
  return m_fields.emplace(name, s).first->second;
}

// ------------------------------------------------------------ statements --

void Runtime::variableStatement(const Statement &st) {
  setVariable(st.name, scalar(st.value));
}

void Runtime::fieldStatement(const Statement &st) {
  const std::string &name = st.name;
  switch (st.source) {
  case Statement::Source::Expression: {
    if (!st.index)
      fail("set the field per element: " + name + "(cell c) = ...");
    const DeviceProgram &p = expression(st.value, st.index);
    // computed from the current values, then swapped in
    EvalResult r = m_evaluator.run(p, inputs());
    store(name, st.index->location, p.type, st.declare, st.line).values = r.values;
    return;
  }
  case Statement::Source::Copy: {
    if (m_varIds.count(st.arg1))
      fail("'" + st.arg1 + "' is a variable: " + name + "(cell c) = " + st.arg1);
    EvalResult r = fieldValues(st.arg1, st.line);
    Values v = m_fields.count(st.arg1) ? copyOf(r.values, name) : r.values;
    store(name, *r.location, r.type, st.declare, st.line).values = v;
    return;
  }
  case Statement::Source::Solve: {
    auto it = m_matrices.find(st.arg1);
    if (it == m_matrices.end())
      fail("matrix '" + st.arg1 + "' is not assembled yet");
    const SparseMatrix &a = it->second;
    EvalResult b = fieldValues(st.arg2, st.line);
    if (b.type != ValueType::Scalar || b.location != a.rowLocation)
      fail("the right-hand side of solve must be a scalar field on " +
           std::string(locationName(a.rowLocation)) + "s");
    // initial guess: the current values of the target
    Vector x("solution", a.cols);
    if (auto f = m_fields.find(name);
        f != m_fields.end() && f->second.info.type == ValueType::Scalar &&
        f->second.info.location == a.colLocation)
      x = scalars(f->second.values);
    SolveInfo info = solveLinear(a, scalars(b.values), x);
    if (!info.converged)
      fail("solve(" + st.arg1 + ", " + st.arg2 + ") did not converge: |b - Ax| = " +
           number(info.residual) + " for |b| = " + number(info.rhs) + " after " +
           std::to_string(info.iterations) + " iterations");
    store(name, a.colLocation, ValueType::Scalar, st.declare, st.line).values =
        fromScalars(x, name);
    return;
  }
  case Statement::Source::Product: {
    const SparseMatrix &a = m_matrices.at(st.arg1);
    EvalResult x = fieldValues(st.arg2, st.line);
    if (x.type != ValueType::Scalar || x.location != a.colLocation)
      fail("'" + st.arg2 + "' must be a scalar field on " +
           std::string(locationName(a.colLocation)) + "s");
    Vector y("product", a.rows);
    multiply(a, scalars(x.values), y);
    store(name, a.rowLocation, ValueType::Scalar, st.declare, st.line).values =
        fromScalars(y, name);
    return;
  }
  case Statement::Source::Assemble:
    break;
  }
  fail("invalid field statement");
}

SparseMatrix &Runtime::assemble(const std::string &residual, const std::string &field) {
  auto f = m_fields.find(field);
  if (f == m_fields.end())
    fail("field '" + field + "' is not set yet");
  if (f->second.info.type != ValueType::Scalar)
    fail("field '" + field + "' must be scalar to be solved for");
  if (!isFunction(residual))
    fail("'" + residual + "' is not a function");
  const auto &[fn, program] = function(residual);
  const auto key = std::make_pair(residual, field);
  auto it = m_patterns.find(key);
  if (it == m_patterns.end())
    it = m_patterns
             .emplace(key, matrixPattern(m_evaluator.mesh(), fn, f->second.info.id,
                                         f->second.info.location))
             .first;
  assembleValues(m_evaluator, program, inputs(), f->second.info.id, it->second);
  return it->second;
}

void Runtime::matrixStatement(const Statement &st) {
  const SparseMatrix &a = assemble(st.arg1, st.arg2);
  SparseMatrix copy = a; // own values: the structure is shared
  copy.values = Vector(Kokkos::view_alloc(Kokkos::WithoutInitializing, st.name),
                       a.values.extent(0));
  Kokkos::deep_copy(copy.values, a.values);
  m_matrices[st.name] = copy;
}

void Runtime::solveStatement(const Statement &st) {
  auto f = m_fields.find(st.arg2);
  if (f == m_fields.end())
    fail("field '" + st.arg2 + "' is not set yet");
  if (!isFunction(st.arg1))
    fail("'" + st.arg1 + "' is not a function");
  const auto &[fn, program] = function(st.arg1);
  if (!fn.location || *fn.location != f->second.info.location ||
      fn.type != ValueType::Scalar)
    fail("'" + st.arg1 + "' must be a scalar function on " +
         std::string(locationName(f->second.info.location)) + "s, like '" + st.arg2 + "'");
  FieldStore &u = f->second;
  const int n = static_cast<int>(u.values.extent(0));
  Values r("residual", n);
  auto residual = [&] {
    m_evaluator.runInto(program, inputs(), r);
    return scalars(r);
  };
  NewtonInfo info{st.arg1, st.arg2, 0, 0, 0, 0, false};
  Vector rx = residual();
  info.initialResidual = info.finalResidual = norm(rx);
  const double target =
      std::max(1e-10 * info.initialResidual, 1e-13 * std::sqrt(double(std::max(n, 1))));
  while (info.finalResidual > target && info.newton < 50) {
    info.newton++;
    const SparseMatrix &j = assemble(st.arg1, st.arg2);
    Vector delta("newton_delta", n);
    SolveInfo lin = solveLinear(j, rx, delta);
    info.linear += lin.iterations;
    subtract(u.values, delta);
    rx = residual();
    info.finalResidual = norm(rx);
    if (!std::isfinite(info.finalResidual))
      break;
  }
  info.converged = info.finalResidual <= target;
  m_lastSolve = info;
  if (!info.converged)
    fail("solve " + st.arg1 + " for " + st.arg2 + " did not converge: |r| = " +
         number(info.finalResidual) + " (from " + number(info.initialResidual) +
         ") after " + std::to_string(info.newton) + " Newton iterations");
}

void Runtime::exportStatement(const Statement &st) {
  const double time = st.value ? scalar(st.value) : 0.0;
  EvalResult r;
  if (m_fields.count(st.name)) {
    r = fieldValues(st.name, st.line);
    r.values = copyOf(r.values, st.arg1);
  } else if (auto v = m_varIds.find(st.name); v != m_varIds.end()) {
    r.type = ValueType::Scalar;
    r.values = Values(st.arg1, 1);
    Kokkos::deep_copy(Kokkos::subview(r.values, 0), Val{m_vars[v->second], 0, 0});
  } else if (isFunction(st.name)) {
    const auto &[fn, program] = function(st.name);
    r = m_evaluator.run(program, inputs());
  } else {
    fail("'" + st.name + "' is not a field, a variable nor a function");
  }
  Export &e = m_exports[st.arg1];
  if (!e.frames.empty() && (e.location != r.location || e.type != r.type))
    e.frames.clear(); // a different kind of value under this name
  e.name = st.arg1;
  e.location = r.location;
  e.type = r.type;
  e.line = st.line;
  auto it = std::lower_bound(
      e.frames.begin(), e.frames.end(), time,
      [](const ExportFrame &f, double t) { return f.time < t; });
  const double tol = 1e-12 * std::max(1.0, std::abs(time));
  if (it != e.frames.end() && std::abs(it->time - time) <= tol)
    it->result = r; // same name, same time: overwritten
  else
    e.frames.insert(it, ExportFrame{time, r});
  m_exportsRevision++;
}

void Runtime::printStatement(const Statement &st) {
  std::string line;
  for (const auto &item : st.items) {
    if (!line.empty())
      line += " ";
    if (!item.value) {
      line += item.text;
      continue;
    }
    const Ast &a = *item.value;
    if (a.kind == Ast::Kind::Ident && (m_fields.count(a.name) ||
                                       (isFunction(a.name) && function(a.name).first.location))) {
      EvalResult r = fieldValues(a.name, st.line);
      const bool vector = r.type == ValueType::Vector;
      Stats s = Evaluator::stats(r, 0);
      line += a.name + (vector ? " |.|" : "") + " in [" + number(s.min) + ", " +
              number(s.max) + "] mean " + number(s.mean);
      continue;
    }
    const DeviceProgram &p = expression(item.value, std::nullopt);
    line += valueText(m_evaluator.runScalar(p, inputs()), p.type);
  }
  print(line);
}

void Runtime::print(std::string line) {
  m_output.push_back(std::move(line));
  if (m_output.size() > 2000)
    m_output.erase(m_output.begin(), m_output.begin() + 500);
}

// ---------------------------------------------------------------- access --

size_t Runtime::exportBytes() const {
  size_t res = 0;
  for (const auto &[name, e] : m_exports)
    for (const auto &f : e.frames)
      res += f.result.values.extent(0) * sizeof(Val);
  return res;
}

std::optional<double> Runtime::variable(const std::string &name) const {
  auto it = m_varIds.find(name);
  if (it == m_varIds.end() || !m_varSet[it->second])
    return std::nullopt;
  return m_vars[it->second];
}

std::optional<EvalResult> Runtime::field(const std::string &name) const {
  auto it = m_fields.find(name);
  if (it == m_fields.end())
    return std::nullopt;
  return EvalResult{it->second.info.location, it->second.info.type, it->second.values};
}

} // namespace fvm
