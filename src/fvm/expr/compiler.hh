#pragma once

#include "fvm/expr/parser.hh"
#include "fvm/expr/program.hh"
#include <map>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

namespace fvm {

enum class ValueType { Scalar, Vector };

inline const char *valueTypeName(ValueType t) {
  return t == ValueType::Scalar ? "scalar" : "vector";
}

// A sum over a whole mesh whose body does not depend on any outer index. It is
// computed once with a parallel reduction (slot 0 = summed element) and its
// result is read by the Op::Global instruction.
struct GlobalReduction {
  Location location;
  ValueType type;
  std::vector<Instr> code;
};

struct CompiledFunction {
  std::string name;
  // Element kind of the single index parameter; nullopt for a function
  // without parameter (it evaluates to one value)
  std::optional<Location> location;
  ValueType type = ValueType::Scalar;
  std::vector<Instr> code;
  // Must be evaluated in order: a reduction may read the previous ones
  std::vector<GlobalReduction> globals;
  // Reads fields (directly or through its reductions)
  bool readsFields = false;
};

struct CompileError : std::runtime_error {
  int line;
  CompileError(int line, const std::string &msg)
      : std::runtime_error(msg), line(line) {}
};

// Checks the set of definitions (duplicates, reserved names...).
std::vector<Diagnostic>
validateDefinitions(const std::vector<Definition> &definitions);

// What programs can read besides the mesh: the fields and the scalar
// variables of a script
struct FieldInfo {
  int id = 0; // < MaxFields: index in EvalContext::fields
  Location location = LocationCell;
  ValueType type = ValueType::Scalar;
};
struct Environment {
  std::map<std::string, FieldInfo> fields;
  std::map<std::string, int> variables; // name -> index in EvalContext::vars
};

// Compiles `name` (which must take zero or one index) with every function it
// calls inlined. Throws CompileError.
CompiledFunction compileFunction(const std::vector<Definition> &definitions,
                                 const std::string &name,
                                 const Environment &env = {});

// An expression of the script, with an optional element index (`name` only
// names the result)
CompiledFunction compileExpression(const std::vector<Definition> &definitions,
                                   const AstPtr &body,
                                   const std::optional<Param> &index,
                                   const Environment &env,
                                   const std::string &name);

bool isBuiltinName(const std::string &name);

// Human readable list of the builtins, for the UI
const char *builtinHelp();

} // namespace fvm
