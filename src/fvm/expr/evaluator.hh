#pragma once

#include "fvm/expr/compiler.hh"
#include "fvm/expr/device_mesh.hh"
#include "fvm/expr/program.hh"
#include <Kokkos_Core.hpp>
#include <optional>
#include <string>
#include <vector>

namespace fvm {

// A CompiledFunction copied to the default memory space
struct DeviceProgram {
  std::string name;
  std::optional<Location> location;
  ValueType type = ValueType::Scalar;
  bool readsFields = false;
  Kokkos::View<const Instr *, MemSpace> code;
  std::vector<Location> globalLocations;
  std::vector<Kokkos::View<const Instr *, MemSpace>> globalCodes;
};

struct EvalResult {
  std::optional<Location> location; // nullopt: a single value
  ValueType type = ValueType::Scalar;
  Kokkos::View<Val *, MemSpace> values; // one per element (or one)
};

// Inputs of a program besides the mesh: the scalar variables and the fields
// of the script (indices given by the compile Environment), on the device
struct Inputs {
  Kokkos::View<const double *, MemSpace> vars;
  Kokkos::View<const Val *, MemSpace> fields[MaxFields];
};

struct Stats {
  double min = 0, max = 0, mean = 0;
};

// What is displayed of a value: the scalar itself, the norm of a vector or one
// of its components (component 1, 2, 3 = x, y, z).
KOKKOS_INLINE_FUNCTION double project(const Val &v, bool vector,
                                      int component) {
  if (!vector)
    return v.x;
  switch (component) {
  case 1:
    return v.x;
  case 2:
    return v.y;
  case 3:
    return v.z;
  default:
    return Kokkos::sqrt(v.x * v.x + v.y * v.y + v.z * v.z);
  }
}

class Evaluator {
public:
  explicit Evaluator(DeviceMesh mesh) : m_mesh(std::move(mesh)) {}

  DeviceProgram upload(const CompiledFunction &fn) const;
  EvalResult run(const DeviceProgram &program, const Inputs &inputs = {}) const;
  // Values written into `out` (one per element), no allocation
  void runInto(const DeviceProgram &program, const Inputs &inputs,
               Kokkos::View<Val *, MemSpace> out) const;

  // Single value, for functions without index (copied back to the host)
  Val runScalar(const DeviceProgram &program, const Inputs &inputs = {}) const;

  static Stats stats(const EvalResult &result, int component);

  const DeviceMesh &mesh() const { return m_mesh; }

private:
  DeviceMesh m_mesh;
  // Context with the hoisted reductions of `program` computed
  EvalContext prepare(const DeviceProgram &program, const Inputs &inputs) const;
};

} // namespace fvm
