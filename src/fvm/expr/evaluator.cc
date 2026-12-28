#include "fvm/expr/evaluator.hh"
#include <limits>

namespace fvm {

namespace {
Kokkos::View<const Instr *, MemSpace> uploadCode(const std::vector<Instr> &code,
                                                 const std::string &label) {
  Kokkos::View<Instr *, MemSpace> dev(Kokkos::view_alloc(label), code.size());
  auto host = Kokkos::create_mirror_view(dev);
  for (size_t i = 0; i < code.size(); i++)
    host(i) = code[i];
  Kokkos::deep_copy(dev, host);
  return dev;
}

// Context with the hoisted reductions of `program` computed. Not a member:
// nvcc forbids kernels in private member functions.
EvalContext prepare(const DeviceMesh &mesh, const DeviceProgram &program,
                    const Inputs &inputs) {
  EvalContext ctx;
  ctx.mesh = mesh;
  ctx.vars = inputs.vars;
  for (int f = 0; f < MaxFields; f++)
    ctx.fields[f] = inputs.fields[f];

  // Hoisted reductions, in order (each may read the previous ones)
  Kokkos::View<Val *, MemSpace> globals("globals",
                                        program.globalCodes.size());
  ctx.globals = globals;
  for (size_t g = 0; g < program.globalCodes.size(); g++) {
    ctx.code = program.globalCodes[g];
    Val total;
    Kokkos::parallel_reduce(
        "fvm_global_reduction",
        Kokkos::RangePolicy<ExecSpace>(0, mesh.count[program.globalLocations[g]]),
        KOKKOS_LAMBDA(const int i, Val &acc) { acc += evaluate(ctx, i); },
        Kokkos::Sum<Val>(total));
    Kokkos::deep_copy(Kokkos::subview(globals, g), total);
  }
  ctx.code = program.code;
  return ctx;
}
} // namespace

DeviceProgram Evaluator::upload(const CompiledFunction &fn) const {
  DeviceProgram p;
  p.name = fn.name;
  p.location = fn.location;
  p.type = fn.type;
  p.readsFields = fn.readsFields;
  p.code = uploadCode(fn.code, fn.name + "_code");
  for (size_t i = 0; i < fn.globals.size(); i++) {
    p.globalLocations.push_back(fn.globals[i].location);
    p.globalCodes.push_back(uploadCode(
        fn.globals[i].code, fn.name + "_global" + std::to_string(i)));
  }
  return p;
}

void Evaluator::runInto(const DeviceProgram &program, const Inputs &inputs,
                        Kokkos::View<Val *, MemSpace> out) const {
  const EvalContext ctx = prepare(m_mesh, program, inputs);
  Kokkos::parallel_for(
      "fvm_evaluate_into",
      Kokkos::RangePolicy<ExecSpace>(0, static_cast<int>(out.extent(0))),
      KOKKOS_LAMBDA(const int i) { out(i) = evaluate(ctx, i); });
  Kokkos::fence("fvm_evaluate_into");
}

EvalResult Evaluator::run(const DeviceProgram &program,
                          const Inputs &inputs) const {
  const EvalContext ctx = prepare(m_mesh, program, inputs);
  EvalResult res;
  res.location = program.location;
  res.type = program.type;
  const int n = program.location ? m_mesh.count[*program.location] : 1;
  res.values = Kokkos::View<Val *, MemSpace>(
      Kokkos::view_alloc(Kokkos::WithoutInitializing, program.name), n);
  auto values = res.values;
  Kokkos::parallel_for(
      "fvm_evaluate", Kokkos::RangePolicy<ExecSpace>(0, n),
      KOKKOS_LAMBDA(const int i) { values(i) = evaluate(ctx, i); });
  Kokkos::fence("fvm_evaluate");
  return res;
}

Val Evaluator::runScalar(const DeviceProgram &program,
                         const Inputs &inputs) const {
  EvalResult res = run(program, inputs);
  auto host = Kokkos::create_mirror_view_and_copy(Kokkos::HostSpace(),
                                                  Kokkos::subview(res.values, 0));
  return host();
}

Stats Evaluator::stats(const EvalResult &result, int component) {
  Stats s;
  const int n = static_cast<int>(result.values.extent(0));
  if (n == 0)
    return s;
  const bool vector = result.type == ValueType::Vector;
  auto values = result.values;
  Kokkos::MinMaxScalar<double> mm;
  Kokkos::parallel_reduce(
      "fvm_minmax", Kokkos::RangePolicy<ExecSpace>(0, n),
      KOKKOS_LAMBDA(const int i, Kokkos::MinMaxScalar<double> &acc) {
        const double v = project(values(i), vector, component);
        if (v < acc.min_val)
          acc.min_val = v;
        if (v > acc.max_val)
          acc.max_val = v;
      },
      Kokkos::MinMax<double>(mm));
  double total = 0;
  Kokkos::parallel_reduce(
      "fvm_mean", Kokkos::RangePolicy<ExecSpace>(0, n),
      KOKKOS_LAMBDA(const int i, double &acc) {
        acc += project(values(i), vector, component);
      },
      total);
  s.min = mm.min_val;
  s.max = mm.max_val;
  s.mean = total / n;
  return s;
}

} // namespace fvm
