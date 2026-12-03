// Put this file in Editor/Tests/CodeFormatTests.cpp
#include "Tests/TestFramework.h"
#include "Scene/VisualScript/CodeFormat.h"

#include <string>

using namespace Sage;

namespace {
    // Removes all indentation, so that the formatter has to put it back.
    std::string Flatten(const std::string& s) {
        std::string out;
        size_t at = 0;
        while (at <= s.size()) {
            const size_t nl = s.find('\n', at);
            std::string line = s.substr(at, nl == std::string::npos ? std::string::npos : nl - at);
            size_t k = 0;
            while (k < line.size() && (line[k] == ' ' || line[k] == '\t')) ++k;
            out += line.substr(k);
            if (nl == std::string::npos) break;
            out += '\n';
            at = nl + 1;
        }
        return out;
    }

    const char* kGood = R"(using System;

public sealed class Hero : Script
{
    int _tick;
    public float speed = 5f;

    void Update()
    {
        if (Pressed("T"))
        {
            Print("Hello", _tick++);   // keeps the comment
            PrintWarning("x {not a brace");
        }

        if (Pressed("Y")) Log("combat", "hit for", 12, "damage");

        if (Pressed("A"))
            Move(-1, 0);
        else if (Pressed("D"))
            Move(1, 0);
        else
            Move(0, 0);

        for (int i = 0; i < 3; i++)
        {
            switch (i)
            {
                case 0:
                    Print("zero");
                    break;
                case 1:
                case 2:
                    {
                        Print("other");
                        break;
                    }
                default:
                    break;
            }
        }

        var total = Add(1,
            2,
            3);
        var text = "a" +
            "b";
        var items = new[]
        {
            1,
            2,
        };
        Run(() =>
        {
            Print("inside");
        });
        list
            .Where(x => x > 1)
            .ToList();
    }

    int Add(int a, int b, int c) => a + b + c;

    /// <summary>
    /// A doc comment.
    /// </summary>
    void End()
    {
        /* a block
         * comment */
        Print(@"verbatim
keeps    its spaces");
    }
}
)";
}

TEST(CodeFormat_PutsBackTheIndentation) {
    const std::string flat = Flatten(kGood);
    CHECK(flat != kGood);
    const std::string formatted = FormatCSharp(flat);
    if (formatted != kGood) std::fprintf(stderr, "---- got ----\n%s\n", formatted.c_str());
    CHECK(formatted == kGood);
}

TEST(CodeFormat_LeavesWellFormattedCodeAlone) {
    CHECK(FormatCSharp(kGood) == kGood);
}

TEST(CodeFormat_IsIdempotent) {
    const std::string once = FormatCSharp(Flatten(kGood));
    CHECK(FormatCSharp(once) == once);
}

TEST(CodeFormat_TabsTrailingSpacesBlankLinesAndKeywordSpacing) {
    const std::string in = "class A\n{\n\tvoid F()\t \n\t{\n\t\tif(x)   \n\t\t{\n\t\t\tG(1,2);\n\t\t}\n\n\n\n\t\tfor(int i=0;i<3;i++) H();\n\t}\n}\n\n\n";
    const std::string expected = "class A\n{\n    void F()\n    {\n        if (x)\n        {\n            G(1, 2);\n        }\n\n        for (int i=0;i<3;i++) H();\n    }\n}\n";
    const std::string got = FormatCSharp(in);
    if (got != expected) std::fprintf(stderr, "---- got ----\n%s\n", got.c_str());
    CHECK(got == expected);
}

TEST(CodeFormat_StringsAndCommentsAreNotTouched) {
    const std::string in = "class A\n{\n    void F()\n    {\n        Print(\"a,b  if(x) {\");\n        // if(x) {  ,\n        char c = '{';\n    }\n}\n";
    CHECK(FormatCSharp(in) == in);
}
