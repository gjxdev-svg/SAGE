#pragma once

// Put this file in Editor/Scene/VisualScript/CSharpSyntax.h  (CSharpSyntax.cpp next to it)
//
// A small C# reader for the subset game scripts use. It is not a compiler: it finds where things start and end
// (statements, expressions, fields, methods and their parameters) so the Scripting panel can show the same code as
// nodes and write it back without disturbing anything it did not touch.
//
//   Lex()              text -> tokens (+ comments, which the tokens skip)
//   ParseStatements()  the inside of a { } block -> statements; anything it does not understand (try, using, a local
//                      function, a lambda...) becomes a "Raw" statement that keeps its exact text
//   ParseExpression()  one expression -> a tree; unknown pieces (lambdas, switch expressions...) become "Raw" leaves
//   ScanClass()        a class -> its fields, methods (with parameters), properties and where each one sits in the text
//
// No ImGui here: SageCore and the unit tests use it.

#include <cstddef>
#include <memory>
#include <string>
#include <vector>

namespace Sage::Cs {

    constexpr size_t npos = static_cast<size_t>(-1);

    struct Token {
        enum class Kind { Ident, Number, String, Char, Punct, End };
        Kind   kind = Kind::End;
        size_t begin = 0, end = 0;   // [begin, end) in the text
        bool   interpolated = false; // String: $"..."
    };

    struct Comment {
        size_t begin = 0, end = 0;
        bool   line = true;          // // and /// (and # lines); false: /* */
        bool   doc = false;          // ///
    };

    struct Lexed {
        std::vector<Token>   tokens;      // ends with an End token
        std::vector<Comment> comments;
    };

    Lexed Lex(const std::string& text, size_t from = 0, size_t to = npos);

    // ---- expressions ----------------------------------------------------------------------------------------------
    struct Expr;
    using ExprP = std::shared_ptr<Expr>;

    struct Expr {
        enum class Kind {
            Number, String, Char, Bool, Null,
            Name,       // x                        op = "x"
            Member,     // a.b                      kids = { a }, op = "b"        (a?.b: op = "b", conditional = true)
            Call,       // f(x, y: 2)               kids = { callee, args... }, argNames parallel to the args
            Index,      // a[i]                     kids = { a, i }
            Unary,      // -x  !x  ~x  ++x  --x     op, kids = { x }
            Postfix,    // x++ x--                  op, kids = { x }
            Binary,     // a + b ... is as          op, kids = { a, b }
            Assign,     // a = b  a += b ...        op, kids = { a, b }
            Cond,       // c ? a : b                kids = { c, a, b }
            Cast,       // (T)x                     op = "T", kids = { x }
            New,        // new T(args) { ... }      op = "T" (empty for new(...)), kids = args, argNames parallel
            Paren,      // (x)                      kids = { x }
            Raw         // anything else, text kept as written
        };
        Kind kind = Kind::Raw;
        size_t begin = 0, end = 0;
        std::string text;                   // the source text of this expression, exactly
        std::string op;
        std::vector<ExprP>       kids;
        std::vector<std::string> argNames;
        bool conditional = false;           // ?.
        bool boolValue = false;
    };

    // nullptr when [from, to) is not one complete expression.
    ExprP ParseExpression(const std::string& text, size_t from, size_t to);

    // ---- statements -----------------------------------------------------------------------------------------------
    struct Stmt;
    using StmtP = std::shared_ptr<Stmt>;

    struct SwitchSection {
        std::vector<std::string> labels;    // "1", "'a'", "default" (the text between case and :)
        std::vector<StmtP>       body;
        size_t begin = 0, end = 0;
    };

    struct Stmt {
        enum class Kind { Block, Local, ExprS, If, For, ForEach, While, DoWhile, Switch, Return, Break, Continue, Throw, Raw };
        Kind   kind = Kind::Raw;
        size_t begin = 0, end = 0;          // [begin, end) in the text, from the first word to the ; or }
        std::string type, name;             // Local (type may be "var"), ForEach
        ExprP  expr;                        // Local initializer, ExprS, If / While / DoWhile condition, Switch value, Return / Throw value, ForEach collection
        ExprP  cond, incr;                  // For
        StmtP  init;                        // For: a Local or ExprS
        StmtP  body, elseBody;              // If: body / elseBody. Loops: body.
        std::vector<StmtP>       stmts;     // Block
        std::vector<SwitchSection> sections;
    };

    struct ParsedBlock {
        std::vector<StmtP>   stmts;
        std::vector<Comment> comments;      // every comment inside [from, to)
    };

    // The statements inside [from, to), which is the text between the { and } of a block.
    ParsedBlock ParseStatements(const std::string& text, size_t from, size_t to);

    // ---- classes --------------------------------------------------------------------------------------------------
    struct Param {
        std::string type, name, defaultValue;
        std::string mods;                   // "ref", "out", "in", "params", "this" ("" = a plain parameter)
    };

    struct Member {
        enum class Kind { Field, Method, Property, Ctor, Type, Other };
        Kind   kind = Kind::Other;
        size_t begin = 0;                   // first character of the leading comments / attributes / declaration
        size_t declBegin = 0;               // first character of the declaration itself (after comments and [attributes])
        size_t end = 0;                     // after the ; or }
        std::string name, type;             // type: the field type, the method's return type
        std::string mods;                   // "public static"
        std::string attrs;                  // "[Blueprint(\"x\")]" or ""
        std::string doc;                    // the /// lines as written ("" = none)
        std::vector<Param> params;
        bool   paramsOk = true;             // false: generic method, ref / out / params, or anything else the graph cannot show
        bool   generic = false;
        size_t bodyOpen = npos, bodyClose = npos;   // method { }
        size_t exprBegin = npos, exprEnd = npos;    // method / property => expression ;
        size_t initBegin = npos, initEnd = npos;    // field = initializer
        bool   multi = false;               // int a, b;
    };

    struct ClassInfo {
        bool   found = false;
        std::string name;
        std::vector<std::string> bases;
        size_t keyword = 0;                 // the position of the word "class"
        size_t headerBegin = 0;             // start of the line the declaration begins on
        size_t open = 0, close = 0;         // the { and } of the class
        std::string indent;                 // how far the members are indented (the first member's indentation)
        std::vector<Member> members;
        std::vector<Comment> comments;
    };

    // The class called `name`; with an empty name the first class that has a base type.
    ClassInfo ScanClass(const std::string& text, const std::string& name);
    // Every class declared in the text (with bases), in order.
    std::vector<ClassInfo> ScanClasses(const std::string& text);

    // ---- helpers --------------------------------------------------------------------------------------------------
    std::string Trim(const std::string& s);
    std::string SliceTrim(const std::string& text, size_t from, size_t to);
    // Parses "float x = 1f, Entity other" style parameter lists (the text between the parentheses).
    std::vector<Param> ParseParams(const std::string& text, bool* ok = nullptr);
    // "int", "float", "Vector2", "Entity", "List<int>" ... exactly as written, whitespace collapsed.
    std::string NormalizeType(const std::string& type);
    bool IsKeyword(const std::string& word);

} // namespace Sage::Cs
