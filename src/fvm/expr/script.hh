#pragma once

#include "fvm/expr/compiler.hh"
#include "fvm/expr/evaluator.hh"
#include "fvm/expr/parser.hh"
#include "fvm/expr/sparse.hh"
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace fvm {

// A value sent to the viewer by `export`, at one time
struct ExportFrame {
  double time = 0;
  EvalResult result; // result.location: nullopt for a single value
};

// All the frames exported under one name, sorted by time. Exporting the same
// name at the same time replaces the frame.
struct Export {
  std::string name;
  std::optional<Location> location;
  ValueType type = ValueType::Scalar;
  std::vector<ExportFrame> frames;
  int line = 0; // last export statement
};

// What the last `solve r for u` did
struct NewtonInfo {
  std::string residual, field;
  int newton = 0, linear = 0; // iterations
  double initialResidual = 0, finalResidual = 0;
  bool converged = false;
};

// Runs a script statement by statement. Control flow and scalar variables
// live on the host; fields and matrices are Kokkos views in the default
// memory space, and every whole field operation is a parallel kernel.
class Runtime {
public:
  Runtime(const Evaluator &evaluator, Script script);

  // Runs statements for about `budgetMs` (at least one). Returns false once
  // the script is finished or stopped by an error.
  bool run(double budgetMs);
  void runToEnd() {
    while (run(1e9)) {
    }
  }

  bool finished() const { return m_finished; }
  const std::optional<Diagnostic> &error() const { return m_error; }
  const std::vector<std::string> &output() const { return m_output; }
  const std::map<std::string, Export> &exports() const { return m_exports; }
  // Bumped whenever an export changes
  size_t exportsRevision() const { return m_exportsRevision; }
  size_t exportBytes() const;
  int currentLine() const { return m_line; }
  size_t statementsRun() const { return m_statements; }
  const std::optional<NewtonInfo> &lastSolve() const { return m_lastSolve; }
  const Script &script() const { return m_script; }

  // Current values, for tests and the UI
  std::optional<double> variable(const std::string &name) const;
  std::optional<EvalResult> field(const std::string &name) const;

private:
  struct FieldStore {
    FieldInfo info;
    Kokkos::View<Val *, MemSpace> values;
  };
  struct Frame {
    const Block *block = nullptr;
    size_t pc = 0;
    const Statement *loop = nullptr; // For: the variable is incremented
    double end = 0;
  };

  const Evaluator &m_evaluator;
  Script m_script;
  std::vector<Frame> m_stack;
  bool m_finished = false;
  std::optional<Diagnostic> m_error;
  std::vector<std::string> m_output;
  std::map<std::string, Export> m_exports;
  size_t m_exportsRevision = 0;
  int m_line = 0;
  size_t m_statements = 0;
  std::optional<NewtonInfo> m_lastSolve;

  // Scalar variables (host values, device copy refreshed before kernels)
  std::map<std::string, int> m_varIds;
  std::vector<double> m_vars;
  std::vector<bool> m_varSet;
  Kokkos::View<double *, MemSpace> m_deviceVars;
  bool m_varsDirty = true;

  std::map<std::string, FieldStore> m_fields;
  std::map<std::string, SparseMatrix> m_matrices;
  // Compiled programs: expressions of statements, functions by name
  std::map<const Ast *, DeviceProgram> m_expressions;
  std::map<std::string, std::pair<CompiledFunction, DeviceProgram>> m_functions;
  // Matrix structures, by (residual, field)
  std::map<std::pair<std::string, std::string>, SparseMatrix> m_patterns;

  void execute(const Statement &st);
  void variableStatement(const Statement &st);
  void fieldStatement(const Statement &st);
  void matrixStatement(const Statement &st);
  void solveStatement(const Statement &st);
  void exportStatement(const Statement &st);
  void printStatement(const Statement &st);

  Environment environment() const;
  Inputs inputs();
  const DeviceProgram &expression(const AstPtr &ast, const std::optional<Param> &index);
  const std::pair<CompiledFunction, DeviceProgram> &function(const std::string &name);
  bool isFunction(const std::string &name) const;
  double scalar(const AstPtr &ast);
  void setVariable(const std::string &name, double value);
  // The values of a field, or of a function with one index
  EvalResult fieldValues(const std::string &name, int line);
  FieldStore &store(const std::string &name, Location location, ValueType type,
                    bool declare, int line);
  SparseMatrix &assemble(const std::string &residual, const std::string &field);
  void print(std::string line);
};

} // namespace fvm
