#pragma once

// Put this file in Editor/Scene/VisualScript/CodeFormat.h  (CodeFormat.cpp next to it)
//
// "Format Document" for the C# in the Script Editor. No ImGui here: the unit tests use it.
//
// What it does (and nothing more, so your code keeps its shape):
//   - indents every line by how deep it sits in { } (4 spaces per level), with one more step for a statement that
//     continues on the next line, for lines inside ( ), and for the single statement under an if / for / while / else
//     that has no braces
//   - "case" and "default:" labels sit one step in from the switch, their statements one more
//   - removes spaces at the end of lines, turns tabs at the start of a line into spaces
//   - puts a space after if / for / foreach / while / switch / catch / lock / using before "(" and after a comma
//   - turns runs of blank lines into one blank line, and ends the text with exactly one line break
// It never moves a brace to another line, never splits or joins lines, and leaves the inside of strings, comments
// (including /* */ blocks and /// documentation) and verbatim strings exactly as they are.

#include <string>

namespace Sage {

    std::string FormatCSharp(const std::string& text);

} // namespace Sage
