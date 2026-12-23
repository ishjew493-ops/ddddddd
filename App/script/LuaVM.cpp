#include "stdafx.h"
#include <string>
#include <cctype>
#include <set>
#include "script/LuaVM.h"
#include "v8datamodel/HackDefines.h"
#include "v8datamodel/DataModel.h"
#include "security/FuzzyTokens.h"
#include "security/ApiSecurity.h"

#include "script/ScriptContext.h"
#include "network/api.h"
#include "util/StandardOut.h"

#include "luaconf.h"

#if defined(I_AM_GOY_THAT_LOVES_VMPROTECT) 
#include "VMProtectSDK.h"
#endif

extern int gB16Robux;
extern int gB16Tickets;

static std::string withCommas(int v)
{
    std::string d = std::to_string(v), out;
    for (size_t i = 0; i < d.size(); ++i)
    {
        if (i && (d.size() - i) % 3 == 0)
            out += ',';
        out += d[i];
    }
    return out;
}

void adjustGuiText(std::string& s)
{
    if (s == "Send Game Invites")
    {
        s.clear();
        return;
    }
    {
        std::string low;
        for (size_t i = 0; i < s.size() && i < 24; ++i)
            low += (char)tolower((unsigned char)s[i]);
        if (low == "snap party app")
        {
            s = "Add Friend";
            return;
        }
        if (low == "view gamer card" || low == "check gamertag" || low == "view gamertag")
        {
            s = "FRIEND OPTIONS";
            return;
        }
    }
    if (s.compare(0, 27, "Your friends are not online") == 0)
    {
        s = "You have no friends.";
        return;
    }
    if (gB16Robux >= 0 && s.size() >= 1 && s.size() <= 14)
    {
        size_t d = s.find_first_of("0123456789");
        if (d != std::string::npos && d <= 3 && s.find_first_not_of("0123456789,", d) == std::string::npos)
        {
            std::string digits;
            for (size_t i = d; i < s.size(); ++i)
                if (s[i] != ',')
                    digits += s[i];
            if (digits.size() < 10 && atoi(digits.c_str()) == gB16Robux)
                s += "   " + withCommas(gB16Tickets) + " Tix";
        }
    }
}

struct lua_State;

// If you are getting to this point in a debugger, you probably added a lua_*
// call to one of the VM protected sections.
void lua_vmhooked_handler(lua_State* L) {
    #if defined(I_AM_GOY_THAT_LOVES_VMPROTECT) 
    VMProtectBeginVirtualization(NULL);
    #endif
    RBX::Tokens::sendStatsToken.addFlagFast(HATE_LUA_VM_HOOKED);
    RBX::DataModel* dm = RBX::DataModel::get(RobloxExtraSpace::get(L)->context());
    if (dm)
    {
        dm->addHackFlag(HATE_LUA_VM_HOOKED);
    }
    #if defined(I_AM_GOY_THAT_LOVES_VMPROTECT)
    VMProtectEnd();
    #endif
};

#ifdef RBX_SECURE_DOUBLE
RBX_ALIGN(16) int LuaSecureDouble::luaXorMask[4];

// For lua, create a random bitstring to use for doubles.
// Mainly care about the exponent bits.  This ensures at least one of the top 7 exp
// bits gets changed.
void LuaSecureDouble::initDouble()
{
    uint32_t luaRandMask;
    do
    {
        luaRandMask = (rand() << 16) | rand();
    } while ((luaRandMask & 0x7F000000) == 0);

    for (int i = 0; i < sizeof(LuaSecureDouble::luaXorMask)/sizeof(int); ++i)
    {
        LuaSecureDouble::luaXorMask[i] = luaRandMask;
    }
}
#endif

#ifdef _WIN32
// used for the patching process.  this is the .text section, 
// fallback defaults are to start at 0x00400000 and be 20MB
namespace RBX { namespace Security {
    // All of the .text
    volatile const uintptr_t rbxTextBase = 0x00400000;
    volatile const size_t rbxTextSize = 0xFFFFFFFF;
}
}
#endif
