// Translates Luau bytecode (v3..v9) into Lua 5.1 style function prototypes.
// Standalone: only depends on the C++ standard library (C++11).
#pragma once
#include <string>
#include <vector>
#include <stdint.h>

namespace LuauXlate
{
    struct XK
    {
        XK() : t(0), b(false), n(0) {}
        int t;              // 0 nil, 1 bool, 3 number, 4 string
        bool b;
        double n;
        std::string s;
    };

    struct XProto
    {
        XProto() : maxstack(2), nparams(0), nups(0), vararg(0), linedefined(0) {}
        int maxstack, nparams, nups, vararg;
        std::vector<uint32_t> code;        // stock Lua 5.1 instruction words
        std::vector<XK> k;
        std::vector<int> lines;            // one per instruction
        std::vector<std::string> upnames;  // size == nups
        std::vector<XProto> children;
        int linedefined;
    };

    // Does the buffer look like a Luau bytecode blob?
    bool looksLikeLuau(const char* data, size_t size);

    // Translate; returns false and fills err on failure.
    bool translate(const char* data, size_t size, XProto& out, std::string& err);

    // Stock Lua 5.1 binary chunk (for testing with the stock interpreter).
    std::string dumpStock(const XProto& p);
}
