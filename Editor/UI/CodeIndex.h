#pragma once

// Knows what the names in C# code mean: it reads the declarations (and their /// comments) from the engine's API files
// and the game's scripts, plus the actions in controls.input. The Scripting panel asks it what to show when the mouse is
// over a word, and where Ctrl+click (Cmd+click on a Mac) should go.
//
// It reads declarations, it is not a compiler: it covers the engine API, your own scripts and your input actions, not
// the parts of .NET that come without source files (MathF, List, ...).

#include <cstddef>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace Sage {

struct CodeSymbol {
    enum class Kind { Type, Method, Property, Field, EnumValue, Action, Local };

    Kind                  kind = Kind::Field;
    std::string           name;
    std::string           container;   // the type it belongs to, "" for types
    std::string           signature;   // the declaration as written
    std::string           type;        // what it is or returns, without namespace or <...>
    std::string           base;        // types: the first base type
    std::string           doc;         // the /// comment as plain text
    std::filesystem::path file;
    int                   line = 0;    // 1-based
    bool                  isPublic = false;
    bool                  engine = false;   // from the engine's API files
};

class CodeIndex {
public:
    // Forgets everything.
    void Clear();
    // Reads the declarations of one C# file. Engine files only contribute what game scripts can use (public members).
    void AddSource(const std::filesystem::path& file, std::string_view text, bool engine);
    // Reads the actions of controls.input.
    void AddControls(const std::filesystem::path& file, std::string_view text);

    // What the word at [offset] in `text` refers to: best match first, several for overloads. Empty when unknown, and
    // for words inside comments and strings. `file` is the file `text` belongs to; `begin` / `end` receive the word.
    std::vector<CodeSymbol> Resolve(const std::filesystem::path& file, std::string_view text, size_t offset,
                                    size_t* begin = nullptr, size_t* end = nullptr) const;

    const std::vector<CodeSymbol>& Symbols() const { return m_symbols; }

private:
    std::vector<CodeSymbol> m_symbols;
};

} // namespace Sage
