#include "stdafx.h"
#include "script/LuaVM.h"

#include "util/Guid.h"
#include "util/ProtectedString.h"

#include "util/MD5Hasher.h"
#include "v8datamodel/DataModel.h"
#include "v8datamodel/ContentProvider.h"
#include <fstream>
#include <sstream>
#include "v8datamodel/HackDefines.h"

#define LUAVM_DESERIALIZER
#include "LuaSerializer.inl"

struct CoreScriptBytecode 
{ 
    const char* name; 
    const unsigned char* value; 
    size_t dataSize; 
};

#include "LuaGenCS.inl"
#include "LuaGenB16.inl"

// ---- Better16: run Luau bytecode (sent by newer servers) by translating it to Lua 5.1 prototypes ----
#include "LuauTranslate.h"
#include "util/StandardOut.h"

namespace
{
    static const unsigned char kRzSt2Rb[38] = {6,4,0,7,2,8,1,3,5,15,13,9,16,11,17,10,12,14,24,22,18,25,20,26,19,21,23,33,31,27,34,29,35,28,30,32,37,36};

    static unsigned int b16InvMod32(unsigned int a)
    {
        unsigned int x = a;
        for (int i = 0; i < 6; ++i)
            x *= 2u - a * x;
        return x;
    }

    static unsigned int b16DaxEnc(unsigned int x, unsigned int me, unsigned int ae, unsigned int mo, unsigned int ao)
    {
        unsigned int res = 0, mask = 1;
        for (int i = 0; i < 32; ++i)
        {
            unsigned int want = mask & x;
            unsigned int bo = mask & (res * mo + ao);
            unsigned int be = mask & (res * me + ae);
            if ((bo ^ be) != want)
                res |= mask;
            mask <<= 1;
        }
        return res;
    }

    static unsigned int b16EncodeInsn(unsigned int st, int pc)
    {
        unsigned int op = st & 63u;
        unsigned int a = (st >> 6) & 255u;
        unsigned int c = (st >> 14) & 511u;
        unsigned int b = (st >> 23) & 511u;
        unsigned int bx = (st >> 14) & 0x3FFFFu;
        unsigned int rop = kRzSt2Rb[op];
        bool modeBx = (op == 1 || op == 5 || op == 7 || op == 36 || op == 22 || op == 31 || op == 32);
        unsigned int enc = modeBx ? ((rop << 26) | (a << 18) | bx) : ((rop << 26) | (a << 18) | (c << 9) | b);
        if (op == 28 || op == 29 || op == 30 || op == 36)
        {
            unsigned int e = b16DaxEnc(enc, 0x72394BC8u, (unsigned int)pc, 0x29451AFBu, 0x46582A8Bu);
            enc = (e & ~(63u << 26)) | (rop << 26);
        }
        else if (op == 0)
        {
            enc = (enc & ~(511u << 9)) | ((((unsigned int)pc | 1u) & 511u) << 9);
        }
        return enc;
    }

    static Proto* b16BuildProto(lua_State* L, const LuauXlate::XProto& xp, TString* source, unsigned int invkey)
    {
        Proto* p = luaF_newproto(L);
        p->source = source;
        p->linedefined = xp.linedefined;

        p->sizep = (int)xp.children.size();
        p->p = luaM_newvector(L, p->sizep, Proto*);
        for (int i = 0; i < p->sizep; ++i) p->p[i] = NULL;

        p->sizek = (int)xp.k.size();
        p->k = luaM_newvector(L, p->sizek, TValue);

        p->sizecode = (int)xp.code.size();
        p->code = luaM_newvector(L, p->sizecode, InstructionV);

        p->sizelocvars = 0;
        p->locvars = NULL;

        p->sizelineinfo = (int)xp.lines.size();
        p->lineinfo = luaM_newvector(L, p->sizelineinfo, int);

        p->sizeupvalues = (int)xp.upnames.size();
        p->upvalues = luaM_newvector(L, p->sizeupvalues, TString*);

        p->maxstacksize = (lu_byte)xp.maxstack;
        p->is_vararg = (lu_byte)xp.vararg;
        p->nups = (lu_byte)xp.nups;
        p->numparams = (lu_byte)xp.nparams;

        for (int i = 0; i < p->sizek; ++i)
        {
            TValue* o = &p->k[i];
            const LuauXlate::XK& k = xp.k[i];
            switch (k.t)
            {
            case 1: setbvalue(o, k.b ? 1 : 0); break;
            case 3: setnvalue(o, k.n); break;
            case 4: { std::string text = rewriteBrandText(k.s.data(), k.s.size()); setsvalue2n(L, o, luaS_newlstr(L, text.data(), text.size())); break; }
            default: setnilvalue(o); break;
            }
        }

        for (int i = 0; i < p->sizelineinfo; ++i)
            p->lineinfo[i] = xp.lines[i] ^ (i << 8);

        for (int i = 0; i < p->sizeupvalues; ++i)
            p->upvalues[i] = luaS_newlstr(L, xp.upnames[i].data(), xp.upnames[i].size());

        for (int i = 0; i < p->sizecode; ++i)
            p->code[i].v = b16EncodeInsn(xp.code[i], i) * invkey;

        for (int i = 0; i < p->sizep; ++i)
            p->p[i] = b16BuildProto(L, xp.children[i], source, invkey);

        return p;
    }

    // Generalized iteration helper: for k, v in <table or __iter object> do
    static int b16LxIter(lua_State* L)
    {
        if (lua_istable(L, 1))
        {
            if (lua_getmetatable(L, 1))
            {
                lua_pushstring(L, "__iter");
                lua_rawget(L, -2);
                if (!lua_isnil(L, -1))
                {
                    lua_pushvalue(L, 1);
                    lua_call(L, 1, 3);
                    return 3;
                }
                lua_pop(L, 1);
                lua_pushstring(L, "__call");
                lua_rawget(L, -2);
                bool hasCall = !lua_isnil(L, -1);
                lua_pop(L, 2);
                if (hasCall)
                {
                    lua_settop(L, 3);
                    return 3;
                }
            }
            lua_getfield(L, LUA_GLOBALSINDEX, "next");
            lua_pushvalue(L, 1);
            lua_pushnil(L);
            return 3;
        }
        lua_settop(L, 3);
        return 3;
    }

    static int b16LoadLuau(lua_State* L, const std::string& bc, const char* chunkname)
    {
        LuauXlate::XProto xp;
        std::string err;
        if (!LuauXlate::translate(bc.data(), bc.size(), xp, err))
            return LuaDeserializer::deserializeError(L, ": " + err, chunkname);

        unsigned int ck = L->l_G->ckey;
        if ((ck & 1u) == 0)
            return LuaDeserializer::deserializeError(L, ": invalid key", chunkname);

        lua_getfield(L, LUA_GLOBALSINDEX, "__lxiter");
        bool haveIter = !lua_isnil(L, -1);
        lua_pop(L, 1);
        if (!haveIter)
        {
            lua_pushcfunction(L, b16LxIter);
            lua_setfield(L, LUA_GLOBALSINDEX, "__lxiter");
        }

        TString* source = luaS_new(L, chunkname);
        Proto* p = b16BuildProto(L, xp, source, b16InvMod32(ck));
        Closure* cl = luaF_newLclosure(L, p->nups, hvalue(gt(L)));
        cl->l.p = p;
        for (int i = 0; i < p->nups; i++)
            cl->l.upvals[i] = luaF_newupval(L);

        setclvalue(L, L->top, cl);
        incr_top(L);
        return 0;
    }
}


// Dummy implementation of Lua parser (referenced by Lua sources)
Proto *luaY_parser(lua_State *L, ZIO *z, Mbuffer *buff, const char *name)
{
    lua_pushstring(L, "");
    luaD_throw(L, LUA_ERRSYNTAX);

    return NULL;
}

namespace LuaVM
{
    std::string compile(const std::string& source)
    {
        return "";
    }

    std::string compileLegacy(const std::string& source)
    {
        return "";
    }

    int load(lua_State* L, const RBX::ProtectedString& source, const char* chunkname, unsigned int modkey)
    {
        try
        {
            if (LuauXlate::looksLikeLuau(source.getBytecode().data(), source.getBytecode().size()))
                return b16LoadLuau(L, source.getBytecode(), chunkname);

            return LuaDeserializer::deserialize(L, source.getBytecode(), chunkname, modkey);
        }
        catch (std::bad_alloc&)
        {
            return LuaDeserializer::deserializeFailure(L, chunkname);
        }
    }
    
    unsigned int getKey()
    {
        // This is an initial value, it will be corrected by the server via SET_GLOBALS packet
        return LUAVM_KEY_DUMMY;
    }

    std::string compileCore(const std::string& source)
    {
        return "";
    }

    unsigned int getKeyCore()
    {
        return LUAVM_INTERNAL_CORE_DECODE_KEY;
    }

    unsigned int getModKeyCore()
    {
        // This is an initial value, it will be corrected by the server via SET_GLOBALS packet
        return LUAVM_MODKEY_DUMMY;
    }

    bool useSecureReplication()
    {
        return true;
    }

    bool canCompileScripts()
    {
        return false;
    }

	std::string getBytecodeCore(const std::string& name)
    {
        std::string rotName = RBX::rot13(name);
        // 360-client scripts take priority over the stock ones
        for (int i = 0; i < sizeof(gB16CoreScripts)/sizeof(gB16CoreScripts[0]); i++)
            if (gB16CoreScripts[i].name == rotName)
                return std::string(reinterpret_cast<const char*>(gB16CoreScripts[i].value), gB16CoreScripts[i].dataSize);
        for (int i = 0; i < sizeof(gCoreScripts)/sizeof(gCoreScripts[0]); i++)
            if (gCoreScripts[i].name == rotName)
                return std::string(reinterpret_cast<const char*>(gCoreScripts[i].value), gCoreScripts[i].dataSize);

        return "";
    }

	boost::unordered_map<std::string, std::string> getBytecodeCoreModules()
	{
		boost::unordered_map<std::string, std::string> coreModuleScripts;

		for (int i = 0; i < sizeof(gCoreModuleScripts)/sizeof(gCoreModuleScripts[0]); i++)
		{
			coreModuleScripts[gCoreModuleScripts[i].name] = std::string(reinterpret_cast<const char*>(gCoreModuleScripts[i].value), gCoreModuleScripts[i].dataSize);
		}

		// 360-client modules replace or extend the stock ones
		for (int i = 0; i < sizeof(gB16ModuleScripts)/sizeof(gB16ModuleScripts[0]); i++)
		{
			coreModuleScripts[gB16ModuleScripts[i].name] = std::string(reinterpret_cast<const char*>(gB16ModuleScripts[i].value), gB16ModuleScripts[i].dataSize);
		}

		// loose compiled replacements: <content>/scripts/Modules/<name>.luauc
		for (boost::unordered_map<std::string, std::string>::iterator it = coreModuleScripts.begin(); it != coreModuleScripts.end(); ++it)
		{
			const std::string names[2] = { it->first, RBX::rot13(it->first) };
			for (int n = 0; n < 2; n++)
			{
				std::ifstream in((RBX::ContentProvider::assetFolder() + "scripts/Modules/" + names[n] + ".luauc").c_str(), std::ios::in | std::ios::binary);
				if (!in)
					continue;
				std::stringstream ss;
				ss << in.rdbuf();
				if (!ss.str().empty())
				{
					it->second = ss.str();
				}
				break;
			}
		}

		return coreModuleScripts;
	}

    unsigned int rbxOldEncode(unsigned int i, int pc, unsigned int key)
    {
        return i;
    } 

    unsigned int rbxDaxEncode(unsigned int i, int pc, unsigned int key) 
    {
        return i;
    }
}
