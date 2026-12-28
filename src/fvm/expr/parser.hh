#pragma once

#include "fvm/expr/device_mesh.hh"
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace fvm {

// Grammar. Statements end at a newline (outside parentheses), ';' or '}'.
//
//   script     := {statement}
//   statement  := ['fn'] name '(' [param {',' param}] ')' '=' expr   (function)
//               | ['let'] name '=' expr                  (scalar variable)
//               | ['field'] name '(' param ')' '=' expr   (field, per element)
//               | ['field'] name '=' name | 'solve' '(' name ',' name ')'
//                                        | name '*' name  (whole field)
//               | ['matrix'] name '=' 'assemble' '(' name ',' name ')'
//               | 'solve' name 'for' name
//               | 'if' expr block {'else' 'if' expr block} ['else' block]
//               | 'for' name 'in' expr '..' expr block
//               | 'export' name [['as'] (name | string)] [['at'] expr]
//               | 'print' (string | expr) {',' (string | expr)}
//   block      := '{' {statement} '}'
//   param      := ('cell' | 'face' | 'node' | 'edge') name
//   expr       := and {('||' | 'or') and}
//   and        := not {('&&' | 'and') not}
//   not        := 'not' not | cmp
//   cmp        := add [('<' | '<=' | '>' | '>=' | '==' | '!=') add]
//   add        := mul {('+' | '-') mul}
//   mul        := unary {('*' | '/' | '%') unary}
//   unary      := ('-' | '+' | '!') unary | power
//   power      := postfix ['^' unary]
//   postfix    := primary {'.' ('x' | 'y' | 'z')}
//   primary    := number | name | name '(' [expr {',' expr}] ')'
//               | 'sum' '(' kind name ['in' name] ':' expr ')'
//               | '(' expr ')'
//   comments start with '#' or '//'

struct Ast {
  enum class Kind { Number, Ident, Call, Unary, Binary, Sum, Member };
  Kind kind = Kind::Number;
  double number = 0.0;
  std::string name; // Ident / Call name, operator for Unary / Binary
  std::vector<std::shared_ptr<const Ast>> args;
  // Sum: sum(<sumLocation> <sumVar> [in <sumSource>] : args[0])
  Location sumLocation = LocationCell;
  std::string sumVar;
  std::string sumSource; // empty: the whole mesh
  int component = 0;     // Member
  int line = 0;
};
using AstPtr = std::shared_ptr<const Ast>;

struct Param {
  Location location;
  std::string name;
};

struct Definition {
  std::string name;
  std::vector<Param> params;
  AstPtr body;
  int line = 0;
};

struct Diagnostic {
  int line = 0;
  std::string message;
};

// ------------------------------------------------------------- scripts ----

struct Statement;
using StatementPtr = std::shared_ptr<const Statement>;
using Block = std::vector<StatementPtr>;

struct PrintItem {
  std::string text; // a string literal, or
  AstPtr value;     // an expression
};

// Statements of a script, run in order. Whole field operations (assignments,
// assemble, solve) run in parallel over the mesh.
struct Statement {
  enum class Kind {
    Variable, // [let] name = value                     (scalar)
    Field,    // [field] name(kind i) = value            (per element)
              // [field] name = field | fn | solve(A, b) | A * x
    Matrix,   // [matrix] name = assemble(residual, field)
    Solve,    // solve residual for field   (Newton, assembled Jacobian)
    If,       // if c { } else if c { } else { }
    For,      // for name in value .. value2 { }
    Export,   // export name [as] [exportName] [[at] value]
    Print,    // print item, item...
  };
  enum class Source { Expression, Copy, Solve, Product, Assemble };
  Kind kind = Kind::Variable;
  int line = 0;
  std::string name;     // target, loop variable, exported or solved name
  bool declare = false; // let / field / matrix
  std::optional<Param> index; // name(kind i) = ...
  Source source = Source::Expression;
  std::string arg1, arg2; // Copy: arg1; Solve: arg1 = A, arg2 = b;
                          // Product: A * arg2; Assemble / solve statement:
                          // arg1 = residual, arg2 = field; Export: arg1 = name
  AstPtr value, value2;
  std::vector<AstPtr> conditions; // If: blocks[i] runs when conditions[i] holds,
  std::vector<Block> blocks;      // blocks.back() is the else block if any
  std::vector<PrintItem> items;
};

struct Script {
  Block body;
  std::vector<Definition> definitions; // 'fn' (anywhere in the script)
  std::vector<Diagnostic> errors;
  // Declared names, by kind
  std::vector<std::string> variables, fields, matrices;
};

// Parses a script: statements, separated by newlines or ';', and function
// definitions (with or without 'fn'). `name(kind i) = ...` assigns the field
// `name` when one is declared, else defines a function.
Script parseScript(const std::string &source);

// Function definitions only (the statements of the source are ignored)
struct ParseResult {
  std::vector<Definition> definitions;
  std::vector<Diagnostic> errors;
};
ParseResult parseProgram(const std::string &source);

std::optional<Location> parseLocation(const std::string &word);

} // namespace fvm
