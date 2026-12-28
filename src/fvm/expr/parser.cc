#include "fvm/expr/parser.hh"
#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <set>
#include <stdexcept>

namespace fvm {

std::optional<Location> parseLocation(const std::string &word) {
  if (word == "cell")
    return LocationCell;
  if (word == "face")
    return LocationFace;
  if (word == "node")
    return LocationNode;
  if (word == "edge")
    return LocationEdge;
  return std::nullopt;
}

namespace {

struct Token {
  enum class Kind { Number, Ident, Symbol, String, End, Eos };
  Kind kind;
  std::string text;
  double number = 0.0;
  int line = 0;
};

struct ParseError : std::runtime_error {
  int line;
  ParseError(int line, const std::string &msg)
      : std::runtime_error(msg), line(line) {}
};

// Splits the source into tokens. Statement ends (Kind::End) are emitted for
// ';' and for newlines outside of parentheses.
std::vector<Token> tokenize(const std::string &src,
                            std::vector<Diagnostic> &errors) {
  std::vector<Token> tokens;
  int line = 1, depth = 0;
  size_t i = 0;
  auto end = [&] {
    if (!tokens.empty() && tokens.back().kind != Token::Kind::End)
      tokens.push_back({Token::Kind::End, "end of line", 0, line});
  };
  while (i < src.size()) {
    char c = src[i];
    if (c == '#' || (c == '/' && i + 1 < src.size() && src[i + 1] == '/')) {
      while (i < src.size() && src[i] != '\n')
        i++;
    } else if (c == '"') {
      size_t start = ++i;
      while (i < src.size() && src[i] != '"' && src[i] != '\n')
        i++;
      if (i >= src.size() || src[i] != '"')
        errors.push_back({line, "unterminated string"});
      tokens.push_back({Token::Kind::String, src.substr(start, i - start), 0, line});
      if (i < src.size() && src[i] == '"')
        i++;
    } else if (c == '\n') {
      if (depth == 0)
        end();
      line++;
      i++;
    } else if (std::isspace(static_cast<unsigned char>(c))) {
      i++;
    } else if (c == ';') {
      end();
      depth = 0;
      i++;
    } else if (std::isdigit(static_cast<unsigned char>(c)) ||
               (c == '.' && i + 1 < src.size() &&
                std::isdigit(static_cast<unsigned char>(src[i + 1])))) {
      const char *start = src.c_str() + i;
      char *stop = nullptr;
      double v = std::strtod(start, &stop);
      // "0..n": the dot belongs to the range
      if (stop > start && stop[-1] == '.' && stop[0] == '.') {
        stop--;
        v = std::strtod(std::string(start, static_cast<size_t>(stop - start)).c_str(), nullptr);
      }
      tokens.push_back(
          {Token::Kind::Number, std::string(start, static_cast<size_t>(stop - start)), v,
           line});
      i += stop - start;
    } else if (std::isalpha(static_cast<unsigned char>(c)) || c == '_') {
      size_t start = i;
      while (i < src.size() &&
             (std::isalnum(static_cast<unsigned char>(src[i])) || src[i] == '_'))
        i++;
      tokens.push_back(
          {Token::Kind::Ident, src.substr(start, i - start), 0, line});
    } else {
      static const std::set<std::string> twoChars = {"<=", ">=", "==", "!=",
                                                     "&&", "||", ".."};
      static const std::string singles = "+-*/%^()=,:<>.!{}";
      std::string two = src.substr(i, 2);
      if (twoChars.count(two)) {
        tokens.push_back({Token::Kind::Symbol, two, 0, line});
        i += 2;
      } else if (singles.find(c) != std::string::npos) {
        if (c == '(')
          depth++;
        if (c == ')' && depth > 0)
          depth--;
        tokens.push_back({Token::Kind::Symbol, std::string(1, c), 0, line});
        i++;
      } else {
        errors.push_back({line, std::string("unexpected character '") + c +
                                    "'"});
        i++;
      }
    }
  }
  end();
  tokens.push_back({Token::Kind::Eos, "end of input", 0, line});
  return tokens;
}

class Parser {
public:
  explicit Parser(std::vector<Token> tokens) : tokens(std::move(tokens)) {}

  Script parseAll(std::vector<Diagnostic> lexErrors) {
    Script script;
    script.errors = std::move(lexErrors);
    current = &script;
    script.body = block(false);
    classify(script.body);
    return script;
  }

private:
  std::vector<Token> tokens;
  size_t pos = 0;

  const Token &peek() const { return tokens[pos]; }
  bool isSymbol(const std::string &s) const {
    return peek().kind == Token::Kind::Symbol && peek().text == s;
  }
  bool accept(const std::string &s) {
    if (!isSymbol(s))
      return false;
    pos++;
    return true;
  }
  void expect(const std::string &s) {
    if (!accept(s))
      fail("expected '" + s + "' but found '" + peek().text + "'");
  }
  std::string ident(const char *what) {
    if (peek().kind != Token::Kind::Ident)
      fail(std::string("expected ") + what + " but found '" + peek().text +
           "'");
    return tokens[pos++].text;
  }
  Location location() {
    std::string word = ident("an element kind (cell, face, edge or node)");
    auto loc = parseLocation(word);
    if (!loc)
      fail("unknown element kind '" + word +
           "' (expected cell, face, edge or node)");
    return *loc;
  }
  [[noreturn]] void fail(const std::string &msg) const {
    throw ParseError(peek().line, msg);
  }

  std::shared_ptr<Ast> node(Ast::Kind kind) {
    auto n = std::make_shared<Ast>();
    n->kind = kind;
    n->line = peek().line;
    return n;
  }

  Script *current = nullptr;
  std::set<std::string> fieldNames, matrixNames;

  bool isWordAt(size_t at, const char *word) const {
    return at < tokens.size() && tokens[at].kind == Token::Kind::Ident &&
           tokens[at].text == word;
  }
  void skipEnds() {
    while (peek().kind == Token::Kind::End)
      pos++;
  }
  void endOfStatement(const char *what) {
    if (peek().kind != Token::Kind::End && peek().kind != Token::Kind::Eos &&
        !isSymbol("}"))
      fail("unexpected '" + peek().text + "' after the " + what);
  }
  void declare(std::vector<std::string> &names, const std::string &name) {
    if (std::find(names.begin(), names.end(), name) == names.end())
      names.push_back(name);
  }

  // Statements until '}' (braced) or the end of the source
  Block block(bool braced) {
    Block res;
    if (braced) {
      skipEnds();
      expect("{");
    }
    while (true) {
      skipEnds();
      if (peek().kind == Token::Kind::Eos) {
        if (braced)
          fail("missing '}'");
        break;
      }
      if (braced && accept("}"))
        break;
      try {
        if (auto st = statement())
          res.push_back(std::move(st));
      } catch (const ParseError &e) {
        current->errors.push_back({e.line, e.what()});
        // skip the rest of the statement (a whole block if it opens one)
        int depth = 0;
        while (peek().kind != Token::Kind::Eos) {
          if (isSymbol("{"))
            depth++;
          if (isSymbol("}")) {
            if (depth == 0)
              break;
            depth--;
          }
          if (peek().kind == Token::Kind::End && depth == 0)
            break;
          pos++;
        }
        if (peek().kind == Token::Kind::Eos && braced)
          break;
      }
    }
    return res;
  }

  std::shared_ptr<Statement> make(Statement::Kind kind) {
    auto st = std::make_shared<Statement>();
    st->kind = kind;
    st->line = peek().line;
    return st;
  }

  // Returns nullptr for a function definition (stored in the script)
  StatementPtr statement() {
    const Token &t = peek();
    if (t.kind != Token::Kind::Ident)
      fail("expected a statement but found '" + t.text + "'");
    const std::string &w = t.text;
    if (w == "fn") {
      pos++;
      current->definitions.push_back(definition());
      return nullptr;
    }
    if (w == "if")
      return ifStatement();
    if (w == "for")
      return forStatement();
    if (w == "export")
      return exportStatement();
    if (w == "print")
      return printStatement();
    if (w == "solve" && tokens[pos + 1].kind == Token::Kind::Ident) {
      auto st = make(Statement::Kind::Solve);
      pos++;
      st->arg1 = ident("the residual function name");
      if (!isWordAt(pos, "for"))
        fail("expected 'for' but found '" + peek().text + "'");
      pos++;
      st->arg2 = ident("the field to solve for");
      endOfStatement("solve statement");
      return st;
    }
    auto st = make(Statement::Kind::Variable);
    if (w == "let" || w == "field" || w == "matrix") {
      st->declare = true;
      st->kind = w == "let"     ? Statement::Kind::Variable
                 : w == "field" ? Statement::Kind::Field
                                : Statement::Kind::Matrix;
      pos++;
    }
    const size_t start = pos;
    st->name = ident("a name");
    if (isSymbol("(")) {
      // name(kind i) = ...: a field assignment or a function definition
      if (st->declare && st->kind != Statement::Kind::Field)
        fail("only fields and functions take an index");
      if (!st->declare && !fieldNames.count(st->name)) {
        pos = start;
        current->definitions.push_back(definition());
        return nullptr;
      }
      st->kind = Statement::Kind::Field;
      expect("(");
      Param p;
      p.location = location();
      p.name = ident("an index name");
      st->index = p;
      expect(")");
    }
    expect("=");
    st->value = expr();
    endOfStatement("assignment");
    if (st->declare && st->kind == Statement::Kind::Field)
      fieldNames.insert(st->name);
    if (st->declare && st->kind == Statement::Kind::Matrix)
      matrixNames.insert(st->name);
    if (st->declare) {
      auto &names = st->kind == Statement::Kind::Variable ? current->variables
                    : st->kind == Statement::Kind::Field  ? current->fields
                                                          : current->matrices;
      declare(names, st->name);
    }
    return st;
  }

  StatementPtr ifStatement() {
    auto st = make(Statement::Kind::If);
    pos++; // if
    st->conditions.push_back(expr());
    st->blocks.push_back(block(true));
    while (true) {
      const size_t save = pos;
      skipEnds();
      if (!isWordAt(pos, "else")) {
        pos = save;
        break;
      }
      pos++;
      if (isWordAt(pos, "if")) {
        pos++;
        st->conditions.push_back(expr());
        st->blocks.push_back(block(true));
        continue;
      }
      st->blocks.push_back(block(true));
      break;
    }
    return st;
  }

  StatementPtr forStatement() {
    auto st = make(Statement::Kind::For);
    pos++; // for
    st->name = ident("the loop variable");
    if (!isWordAt(pos, "in"))
      fail("expected 'in' but found '" + peek().text + "'");
    pos++;
    st->value = expr();
    expect("..");
    st->value2 = expr();
    declare(current->variables, st->name);
    st->blocks.push_back(block(true));
    return st;
  }

  StatementPtr exportStatement() {
    auto st = make(Statement::Kind::Export);
    pos++; // export
    st->name = ident("the field or function to export");
    st->arg1 = st->name;
    auto atEnd = [&] {
      return peek().kind == Token::Kind::End || peek().kind == Token::Kind::Eos ||
             isSymbol("}");
    };
    // [as] name, then [at] time
    const bool as = isWordAt(pos, "as");
    if (as)
      pos++;
    if (!atEnd() && !isWordAt(pos, "at") &&
        (peek().kind == Token::Kind::String || peek().kind == Token::Kind::Ident)) {
      st->arg1 = tokens[pos++].text;
    } else if (as) {
      fail("expected the exported name after 'as'");
    }
    if (isWordAt(pos, "at"))
      pos++;
    if (!atEnd())
      st->value = expr();
    endOfStatement("export statement");
    return st;
  }

  StatementPtr printStatement() {
    auto st = make(Statement::Kind::Print);
    pos++; // print
    do {
      PrintItem item;
      if (peek().kind == Token::Kind::String)
        item.text = tokens[pos++].text;
      else
        item.value = expr();
      st->items.push_back(std::move(item));
    } while (accept(","));
    endOfStatement("print statement");
    return st;
  }

  // Resolves `name = value` statements once every declaration is known: the
  // target decides between a variable, a field and a matrix assignment, and
  // the value between the whole field forms.
  void classify(const Block &statements) {
    for (const auto &cst : statements) {
      auto *st = const_cast<Statement *>(cst.get());
      for (const auto &b : st->blocks)
        classify(b);
      if (st->kind != Statement::Kind::Variable && st->kind != Statement::Kind::Field &&
          st->kind != Statement::Kind::Matrix)
        continue;
      if (!st->declare) {
        if (fieldNames.count(st->name))
          st->kind = Statement::Kind::Field;
        else if (matrixNames.count(st->name))
          st->kind = Statement::Kind::Matrix;
      }
      const Ast &v = *st->value;
      auto identArg = [&](size_t i) -> std::string {
        if (i >= v.args.size() || v.args[i]->kind != Ast::Kind::Ident)
          return {};
        return v.args[i]->name;
      };
      if (st->kind == Statement::Kind::Matrix) {
        if (v.kind != Ast::Kind::Call || v.name != "assemble" || v.args.size() != 2 ||
            identArg(0).empty() || identArg(1).empty()) {
          current->errors.push_back(
              {st->line, "a matrix is built with assemble(residual, field)"});
          continue;
        }
        st->source = Statement::Source::Assemble;
        st->arg1 = identArg(0);
        st->arg2 = identArg(1);
      } else if (st->kind == Statement::Kind::Field && !st->index) {
        if (v.kind == Ast::Kind::Ident) {
          st->source = Statement::Source::Copy;
          st->arg1 = v.name;
        } else if (v.kind == Ast::Kind::Call && v.name == "solve" && v.args.size() == 2 &&
                   !identArg(0).empty() && !identArg(1).empty()) {
          st->source = Statement::Source::Solve;
          st->arg1 = identArg(0);
          st->arg2 = identArg(1);
        } else if (v.kind == Ast::Kind::Binary && v.name == "*" && !identArg(0).empty() &&
                   !identArg(1).empty() && matrixNames.count(identArg(0))) {
          st->source = Statement::Source::Product;
          st->arg1 = identArg(0);
          st->arg2 = identArg(1);
        } else {
          current->errors.push_back(
              {st->line, "a whole field is set from a field or function name, "
                         "solve(A, b) or A * x; per element: " +
                             st->name + "(cell c) = ..."});
        }
      }
    }
  }

  Definition definition() {
    Definition def;
    def.line = peek().line;
    def.name = ident("a function name");
    expect("(");
    if (!isSymbol(")")) {
      do {
        Param p;
        p.location = location();
        p.name = ident("a parameter name");
        def.params.push_back(p);
      } while (accept(","));
    }
    expect(")");
    expect("=");
    def.body = expr();
    endOfStatement("definition");
    return def;
  }

  AstPtr expr() { return logicalOr(); }

  bool isWord(const char *word) {
    return pos < tokens.size() && tokens[pos].kind == Token::Kind::Ident &&
           tokens[pos].text == word;
  }

  AstPtr logicalOr() {
    AstPtr l = logicalAnd();
    while (isSymbol("||") || isWord("or")) {
      int line = tokens[pos++].line;
      l = binary("||", l, logicalAnd(), line);
    }
    return l;
  }

  AstPtr logicalAnd() {
    AstPtr l = logicalNot();
    while (isSymbol("&&") || isWord("and")) {
      int line = tokens[pos++].line;
      l = binary("&&", l, logicalNot(), line);
    }
    return l;
  }

  AstPtr logicalNot() {
    if (isWord("not")) { // low precedence, as in Python ('!' binds tightly)
      auto n = node(Ast::Kind::Unary);
      n->name = "!";
      pos++;
      n->args = {logicalNot()};
      return n;
    }
    return comparison();
  }

  AstPtr binary(const std::string &op, AstPtr l, AstPtr r, int line) {
    auto n = std::make_shared<Ast>();
    n->kind = Ast::Kind::Binary;
    n->name = op;
    n->args = {std::move(l), std::move(r)};
    n->line = line;
    return n;
  }

  AstPtr comparison() {
    AstPtr l = additive();
    for (const char *op : {"<", "<=", ">", ">=", "==", "!="}) {
      if (isSymbol(op)) {
        int line = peek().line;
        pos++;
        return binary(op, l, additive(), line);
      }
    }
    return l;
  }

  AstPtr additive() {
    AstPtr l = multiplicative();
    while (isSymbol("+") || isSymbol("-")) {
      Token op = tokens[pos++];
      l = binary(op.text, l, multiplicative(), op.line);
    }
    return l;
  }

  AstPtr multiplicative() {
    AstPtr l = unary();
    while (isSymbol("*") || isSymbol("/") || isSymbol("%")) {
      Token op = tokens[pos++];
      l = binary(op.text, l, unary(), op.line);
    }
    return l;
  }

  AstPtr unary() {
    if (isSymbol("-") || isSymbol("+") || isSymbol("!")) {
      auto n = node(Ast::Kind::Unary);
      n->name = tokens[pos++].text;
      n->args = {unary()};
      return n;
    }
    return power();
  }

  AstPtr power() {
    AstPtr base = postfix();
    if (isSymbol("^")) {
      int line = peek().line;
      pos++;
      return binary("^", base, unary(), line); // right associative
    }
    return base;
  }

  AstPtr postfix() {
    AstPtr e = primary();
    while (accept(".")) {
      auto n = node(Ast::Kind::Member);
      std::string c = ident("a component (x, y or z)");
      if (c != "x" && c != "y" && c != "z")
        fail("unknown component '" + c + "' (expected x, y or z)");
      n->component = c[0] - 'x';
      n->args = {e};
      e = n;
    }
    return e;
  }

  AstPtr primary() {
    const Token &t = peek();
    if (t.kind == Token::Kind::Number) {
      auto n = node(Ast::Kind::Number);
      n->number = t.number;
      pos++;
      return n;
    }
    if (accept("(")) {
      AstPtr e = expr();
      expect(")");
      return e;
    }
    if (t.kind != Token::Kind::Ident)
      fail("expected an expression but found '" + t.text + "'");

    std::string name = ident("a name");
    if (name == "sum") {
      auto n = node(Ast::Kind::Sum);
      expect("(");
      n->sumLocation = location();
      n->sumVar = ident("the summed index name");
      if (peek().kind == Token::Kind::Ident && peek().text == "in") {
        pos++;
        n->sumSource = ident("the index to iterate around");
      }
      expect(":");
      n->args = {expr()};
      expect(")");
      return n;
    }
    if (accept("(")) {
      auto n = node(Ast::Kind::Call);
      n->name = name;
      if (!isSymbol(")")) {
        do
          n->args.push_back(expr());
        while (accept(","));
      }
      expect(")");
      return n;
    }
    auto n = node(Ast::Kind::Ident);
    n->name = name;
    return n;
  }
};

} // namespace

Script parseScript(const std::string &source) {
  std::vector<Diagnostic> errors;
  auto tokens = tokenize(source, errors);
  return Parser(std::move(tokens)).parseAll(std::move(errors));
}

ParseResult parseProgram(const std::string &source) {
  Script script = parseScript(source);
  return {std::move(script.definitions), std::move(script.errors)};
}

} // namespace fvm
