#include "LuauTranslate.h"
#include <string.h>
#include <stdexcept>
#include <map>
#include <utility>

namespace LuauXlate
{
namespace
{
    // ---- Luau opcodes (only the ones that matter, numbering from Bytecode.h) ----
    enum LOp
    {
        L_NOP, L_BREAK, L_LOADNIL, L_LOADB, L_LOADN, L_LOADK, L_MOVE, L_GETGLOBAL, L_SETGLOBAL,
        L_GETUPVAL, L_SETUPVAL, L_CLOSEUPVALS, L_GETIMPORT, L_GETTABLE, L_SETTABLE, L_GETTABLEKS,
        L_SETTABLEKS, L_GETTABLEN, L_SETTABLEN, L_NEWCLOSURE, L_NAMECALL, L_CALL, L_RETURN,
        L_JUMP, L_JUMPBACK, L_JUMPIF, L_JUMPIFNOT, L_JUMPIFEQ, L_JUMPIFLE, L_JUMPIFLT,
        L_JUMPIFNOTEQ, L_JUMPIFNOTLE, L_JUMPIFNOTLT, L_ADD, L_SUB, L_MUL, L_DIV, L_MOD, L_POW,
        L_ADDK, L_SUBK, L_MULK, L_DIVK, L_MODK, L_POWK, L_AND, L_OR, L_ANDK, L_ORK, L_CONCAT,
        L_NOT, L_MINUS, L_LENGTH, L_NEWTABLE, L_DUPTABLE, L_SETLIST, L_FORNPREP, L_FORNLOOP,
        L_FORGLOOP, L_FORGPREP_INEXT, L_FASTCALL3, L_FORGPREP_NEXT, L_NATIVECALL, L_GETVARARGS,
        L_DUPCLOSURE, L_PREPVARARGS, L_LOADKX, L_JUMPX, L_FASTCALL, L_COVERAGE, L_CAPTURE,
        L_SUBRK, L_DIVRK, L_FASTCALL1, L_FASTCALL2, L_FASTCALL2K, L_FORGPREP, L_JUMPXEQKNIL,
        L_JUMPXEQKB, L_JUMPXEQKN, L_JUMPXEQKS, L_IDIV, L_IDIVK, L_GETUDATAKS, L_SETUDATAKS,
        L_NAMECALLUDATA, L__COUNT
    };

    // ---- stock Lua 5.1 opcodes ----
    enum SOp
    {
        S_MOVE, S_LOADK, S_LOADBOOL, S_LOADNIL, S_GETUPVAL, S_GETGLOBAL, S_GETTABLE, S_SETGLOBAL,
        S_SETUPVAL, S_SETTABLE, S_NEWTABLE, S_SELF, S_ADD, S_SUB, S_MUL, S_DIV, S_MOD, S_POW,
        S_UNM, S_NOT, S_LEN, S_CONCAT, S_JMP, S_EQ, S_LT, S_LE, S_TEST, S_TESTSET, S_CALL,
        S_TAILCALL, S_RETURN, S_FORLOOP, S_FORPREP, S_TFORLOOP, S_SETLIST, S_CLOSE, S_CLOSURE,
        S_VARARG
    };

    const int MAXARG_sBx = 131071;
    const int BITRK = 256;

    inline int opLength(int op)
    {
        switch (op)
        {
        case L_GETGLOBAL: case L_SETGLOBAL: case L_GETIMPORT: case L_GETTABLEKS: case L_SETTABLEKS:
        case L_NAMECALL: case L_JUMPIFEQ: case L_JUMPIFLE: case L_JUMPIFLT: case L_JUMPIFNOTEQ:
        case L_JUMPIFNOTLE: case L_JUMPIFNOTLT: case L_NEWTABLE: case L_SETLIST: case L_FORGLOOP:
        case L_LOADKX: case L_FASTCALL2: case L_FASTCALL2K: case L_FASTCALL3: case L_JUMPXEQKNIL:
        case L_JUMPXEQKB: case L_JUMPXEQKN: case L_JUMPXEQKS: case L_GETUDATAKS: case L_SETUDATAKS:
        case L_NAMECALLUDATA:
            return 2;
        default:
            return 1;
        }
    }

    struct LK
    {
        LK() : t(0), b(false), n(0), imp(0), fid(0) {}
        int t;      // 0 nil, 1 bool, 3 number, 4 string, 5 vector, 6 import, 7 table, 8 closure, 9 integer
        bool b;
        double n;
        std::string s;
        uint32_t imp;
        std::vector<int> keys;
        std::vector<int> vals;   // -1 = no constant
        int fid;
    };

    struct LProto
    {
        LProto() : maxstack(0), nparams(0), nups(0), isvararg(0), linedefined(0), gap(0) {}
        int maxstack, nparams, nups, isvararg, linedefined;
        std::vector<uint32_t> code;
        std::vector<LK> k;
        std::vector<int> childIds;
        std::vector<uint8_t> lineinfo;
        std::vector<int> absline;
        int gap;
        std::vector<std::string> upnames;
        int lineOf(size_t j) const
        {
            if (lineinfo.empty() || absline.empty()) return 0;
            size_t iv = j >> gap;
            if (iv >= absline.size()) iv = absline.size() - 1;
            return absline[iv] + (int)lineinfo[j];
        }
    };

    struct Fail : public std::runtime_error
    {
        Fail(const std::string& m) : std::runtime_error(m) {}
    };

    struct Reader
    {
        const unsigned char* d; size_t n; size_t o;
        Reader(const char* data, size_t size) : d((const unsigned char*)data), n(size), o(0) {}
        uint8_t u8() { if (o + 1 > n) throw Fail("luau: truncated"); return d[o++]; }
        uint32_t u32() { if (o + 4 > n) throw Fail("luau: truncated"); uint32_t v; memcpy(&v, d + o, 4); o += 4; return v; }
        double f64() { if (o + 8 > n) throw Fail("luau: truncated"); double v; memcpy(&v, d + o, 8); o += 8; return v; }
        uint32_t var()
        {
            uint32_t r = 0; int sh = 0; uint8_t b;
            do { b = u8(); r |= (uint32_t)(b & 127) << sh; sh += 7; if (sh > 35) throw Fail("luau: bad varint"); } while (b & 128);
            return r;
        }
        uint64_t var64()
        {
            uint64_t r = 0; int sh = 0; uint8_t b;
            do { b = u8(); r |= (uint64_t)(b & 127) << sh; sh += 7; if (sh > 70) throw Fail("luau: bad varint"); } while (b & 128);
            return r;
        }
        void skip(size_t k) { if (o + k > n) throw Fail("luau: truncated"); o += k; }
    };

    // ------------------------------------------------------------------
    struct Chunk
    {
        std::vector<std::string> strings;
        std::vector<LProto> protos;
        uint32_t mainid;
    };

    static std::string readStr(Reader& r, const std::vector<std::string>& strings, bool* isnull = 0)
    {
        uint32_t idx = r.var();
        if (idx == 0) { if (isnull) *isnull = true; return std::string(); }
        if (idx > strings.size()) throw Fail("luau: bad string index");
        if (isnull) *isnull = false;
        return strings[idx - 1];
    }

    static void parse(const char* data, size_t size, Chunk& c)
    {
        Reader r(data, size);
        int version = r.u8();
        if (version == 0) throw Fail(std::string("luau: ") + std::string(data + 1, size - 1));
        if (version < 3 || version > 14) throw Fail("luau: unsupported bytecode version");
        int typesversion = 0;
        if (version >= 4) typesversion = r.u8();
        uint32_t sc = r.var();
        c.strings.resize(sc);
        for (uint32_t i = 0; i < sc; ++i)
        {
            uint32_t len = r.var();
            if (r.o + len > r.n) throw Fail("luau: truncated");
            c.strings[i].assign((const char*)r.d + r.o, len);
            r.o += len;
        }
        if (typesversion == 3)
        {
            uint8_t index = r.u8();
            while (index != 0) { r.var(); index = r.u8(); }
        }
        uint32_t pc = r.var();
        c.protos.resize(pc);
        for (uint32_t pi = 0; pi < pc; ++pi)
        {
            LProto& p = c.protos[pi];
            p.maxstack = r.u8(); p.nparams = r.u8(); p.nups = r.u8(); p.isvararg = r.u8();
            if (version >= 4)
            {
                r.u8(); // flags
                if (typesversion >= 1 && typesversion <= 3)
                {
                    uint32_t ts = r.var();
                    r.skip(ts);
                }
            }
            uint32_t sizecode = r.var();
            p.code.resize(sizecode);
            for (uint32_t j = 0; j < sizecode; ++j) p.code[j] = r.u32();
            uint32_t sizek = r.var();
            p.k.resize(sizek);
            for (uint32_t j = 0; j < sizek; ++j)
            {
                LK& k = p.k[j];
                switch (r.u8())
                {
                case 0: k.t = 0; break;
                case 1: k.t = 1; k.b = r.u8() != 0; break;
                case 2: k.t = 3; k.n = r.f64(); break;
                case 3: k.t = 4; { bool nl; k.s = readStr(r, c.strings, &nl); } break;
                case 4: k.t = 6; k.imp = r.u32(); break;
                case 5:
                {
                    k.t = 7;
                    uint32_t keys = r.var();
                    for (uint32_t q = 0; q < keys; ++q) { k.keys.push_back((int)r.var()); k.vals.push_back(-1); }
                    break;
                }
                case 6: k.t = 8; k.fid = (int)r.var(); break;
                case 7: k.t = 5; r.skip(16); break;
                case 8:
                {
                    k.t = 7;
                    uint32_t keys = r.var();
                    for (uint32_t q = 0; q < keys; ++q) { k.keys.push_back((int)r.var()); k.vals.push_back((int)r.u32()); }
                    break;
                }
                case 9: k.t = 9; r.u8(); r.var64(); break;
                default:
                    throw Fail("luau: unsupported constant kind");
                }
            }
            uint32_t sizep = r.var();
            for (uint32_t j = 0; j < sizep; ++j) p.childIds.push_back((int)r.var());
            p.linedefined = (int)r.var();
            r.var(); // debugname
            uint8_t li = r.u8();
            if (li)
            {
                p.gap = r.u8();
                uint32_t intervals = ((sizecode - 1) >> p.gap) + 1;
                p.lineinfo.resize(sizecode);
                uint8_t last = 0;
                for (uint32_t j = 0; j < sizecode; ++j) { last = (uint8_t)(last + r.u8()); p.lineinfo[j] = last; }
                p.absline.resize(intervals);
                int lastline = 0;
                for (uint32_t j = 0; j < intervals; ++j) { lastline += (int)r.u32(); p.absline[j] = lastline; }
            }
            uint8_t di = r.u8();
            if (di)
            {
                uint32_t nl = r.var();
                for (uint32_t j = 0; j < nl; ++j) { r.var(); r.var(); r.var(); r.u8(); }
                uint32_t nu = r.var();
                for (uint32_t j = 0; j < nu; ++j) { bool nul; p.upnames.push_back(readStr(r, c.strings, &nul)); }
            }
        }
        c.mainid = r.var();
        if (c.mainid >= c.protos.size()) throw Fail("luau: bad main proto");
    }

    // ------------------------------------------------------------------
    inline uint32_t mkABC(int op, int a, int b, int c)
    {
        return (uint32_t)op | ((uint32_t)a << 6) | ((uint32_t)c << 14) | ((uint32_t)b << 23);
    }
    inline uint32_t mkABx(int op, int a, int bx)
    {
        return (uint32_t)op | ((uint32_t)a << 6) | ((uint32_t)bx << 14);
    }

    static int int2fb(unsigned x)
    {
        int e = 0;
        while (x >= 16) { x = (x + 1) >> 1; e++; }
        if (x < 8) return (int)x;
        return ((e + 1) << 3) | ((int)x - 8);
    }

    struct Fix { size_t at; size_t target; };   // JMP-style word at 'at' -> old instruction index

    struct PendingPro { bool on; int dst; int src; PendingPro() : on(false), dst(0), src(0) {} };

    struct Tr
    {
        const Chunk& c;
        const LProto& lp;
        XProto& out;
        std::vector<size_t> pcmap;     // old word index -> new instruction index
        std::vector<Fix> fixes;
        std::vector<PendingPro> pro;
        std::vector<std::pair<size_t, size_t> > loops;  // (end old idx, start old idx)
        int curLine;
        int origMax, loopBase, miscBase, miscMax, maxDepth;
        std::vector<int> importDummy;

        Tr(const Chunk& ch, const LProto& l, XProto& o) : c(ch), lp(l), out(o), curLine(0), origMax(0), loopBase(0), miscBase(0), miscMax(0), maxDepth(0) {}

        // ---- constants ----
        int kAddNum(double v)
        {
            for (size_t i = 0; i < out.k.size(); ++i)
                if (out.k[i].t == 3 && memcmp(&out.k[i].n, &v, sizeof(double)) == 0) return (int)i;
            XK k; k.t = 3; k.n = v; out.k.push_back(k); return (int)out.k.size() - 1;
        }
        int kAddNil()
        {
            for (size_t i = 0; i < out.k.size(); ++i) if (out.k[i].t == 0) return (int)i;
            XK k; out.k.push_back(k); return (int)out.k.size() - 1;
        }
        int kAddBool(bool b)
        {
            for (size_t i = 0; i < out.k.size(); ++i) if (out.k[i].t == 1 && out.k[i].b == b) return (int)i;
            XK k; k.t = 1; k.b = b; out.k.push_back(k); return (int)out.k.size() - 1;
        }
        int kAddStr(const std::string& s)
        {
            for (size_t i = 0; i < out.k.size(); ++i) if (out.k[i].t == 4 && out.k[i].s == s) return (int)i;
            XK k; k.t = 4; k.s = s; out.k.push_back(k); return (int)out.k.size() - 1;
        }

        // ---- emit ----
        size_t emit(uint32_t w) { out.code.push_back(w); out.lines.push_back(curLine); return out.code.size() - 1; }
        size_t emitABC(int op, int a, int b, int c2) { return emit(mkABC(op, a, b, c2)); }
        size_t emitABx(int op, int a, int bx) { return emit(mkABx(op, a, bx)); }
        void emitJmpTo(size_t oldTarget)
        {
            size_t at = emit(mkABx(S_JMP, 0, MAXARG_sBx));
            Fix f; f.at = at; f.target = oldTarget; fixes.push_back(f);
        }
        void emitJmpRel(int rel) { emit(mkABx(S_JMP, 0, MAXARG_sBx + rel)); }

        int misc(int idx)   // scratch register
        {
            if (idx + 1 > miscMax) miscMax = idx + 1;
            return miscBase + idx;
        }

        // returns an RK operand for constant index 'ki' (loads into scratch 'slot' when too large)
        int rkConst(int ki, int slot)
        {
            if (ki <= 255) return BITRK + ki;
            int r = misc(slot);
            emitABx(S_LOADK, r, ki);
            return r;
        }

        int newConstFor(const LK& k)
        {
            (void)k; return 0;
        }

        void failIf(bool cond, const char* msg) { if (cond) throw Fail(std::string("luau translate: ") + msg); }

        void run();
    };


    void Tr::run()
    {
        const std::vector<uint32_t>& code = lp.code;
        size_t n = code.size();

        out.nparams = lp.nparams;
        out.nups = lp.nups;
        out.vararg = lp.isvararg ? 2 : 0;
        out.linedefined = lp.linedefined;
        for (int i = 0; i < lp.nups; ++i)
            out.upnames.push_back((size_t)i < lp.upnames.size() ? lp.upnames[i] : std::string());

        // constants (positions preserved)
        out.k.resize(lp.k.size());
        for (size_t i = 0; i < lp.k.size(); ++i)
        {
            const LK& k = lp.k[i];
            XK& o = out.k[i];
            if (k.t == 1) { o.t = 1; o.b = k.b; }
            else if (k.t == 3) { o.t = 3; o.n = k.n; }
            else if (k.t == 4) { o.t = 4; o.s = k.s; }
            else o.t = 0;
        }

        // pre-scan for numeric for loop nesting
        {
            std::vector<size_t> st; int depth = 0;
            for (size_t i = 0; i < n; )
            {
                int op = code[i] & 0xff;
                if (op == L_FORNPREP)
                {
                    int d = (int32_t)code[i] >> 16;
                    st.push_back(i + (size_t)d);
                    if ((int)st.size() > depth) depth = (int)st.size();
                }
                else if (op == L_FORNLOOP)
                {
                    if (!st.empty() && st.back() == i) st.pop_back();
                }
                i += opLength(op);
            }
            maxDepth = depth;
        }

        origMax = lp.maxstack;
        loopBase = origMax;
        miscBase = origMax;

        pcmap.assign(n + 1, 0);
        pro.assign(n + 1, PendingPro());

        for (size_t i = 0; i < n; )
        {
            uint32_t w = code[i];
            int op = w & 0xff;
            int A = (w >> 8) & 0xff, B = (w >> 16) & 0xff, C = (w >> 24) & 0xff;
            int D = (int32_t)w >> 16;
            int E = (int32_t)w >> 8;
            int len = opLength(op);
            uint32_t aux = (len == 2 && i + 1 < n) ? code[i + 1] : 0;
            if (len == 2 && i + 1 >= n) throw Fail("luau translate: truncated code");
            curLine = lp.lineOf(i);
            pcmap[i] = out.code.size();

            if (pro[i].on)
                emitABC(S_MOVE, pro[i].dst, pro[i].src, 0);

            switch (op)
            {
            case L_NOP: case L_BREAK: case L_COVERAGE: case L_PREPVARARGS:
            case L_FASTCALL: case L_FASTCALL1: case L_FASTCALL2: case L_FASTCALL2K: case L_FASTCALL3:
                break;

            case L_LOADNIL: emitABC(S_LOADNIL, A, A, 0); break;
            case L_LOADB:
                emitABC(S_LOADBOOL, A, B, 0);
                if (C) emitJmpTo(i + 1 + C);
                break;
            case L_LOADN: emitABx(S_LOADK, A, kAddNum((double)D)); break;
            case L_LOADK:
                failIf(D >= (int)lp.k.size() || (lp.k[D].t != 1 && lp.k[D].t != 3 && lp.k[D].t != 4 && lp.k[D].t != 0), "unsupported LOADK constant (vector/integer)");
                emitABx(S_LOADK, A, D);
                break;
            case L_LOADKX:
                failIf((int)aux >= (int)lp.k.size() || (lp.k[aux].t != 1 && lp.k[aux].t != 3 && lp.k[aux].t != 4 && lp.k[aux].t != 0), "unsupported LOADKX constant");
                emitABx(S_LOADK, A, (int)aux);
                break;
            case L_MOVE: emitABC(S_MOVE, A, B, 0); break;
            case L_GETGLOBAL: emitABx(S_GETGLOBAL, A, (int)aux); break;
            case L_SETGLOBAL: emitABx(S_SETGLOBAL, A, (int)aux); break;
            case L_GETUPVAL: emitABC(S_GETUPVAL, A, B, 0); break;
            case L_SETUPVAL: emitABC(S_SETUPVAL, A, B, 0); break;
            case L_CLOSEUPVALS: emitABC(S_CLOSE, A, 0, 0); break;

            case L_GETIMPORT:
            {
                failIf(D >= (int)lp.k.size() || lp.k[D].t != 6, "bad import constant");
                uint32_t id = lp.k[D].imp;
                int cnt = (int)(id >> 30);
                int ids[3] = { (int)((id >> 20) & 1023), (int)((id >> 10) & 1023), (int)(id & 1023) };
                failIf(cnt < 1 || cnt > 3, "bad import path");
                emitABx(S_GETGLOBAL, A, ids[0]);
                for (int q = 1; q < cnt; ++q)
                {
                    int rk = rkConst(ids[q], 0);
                    emitABC(S_GETTABLE, A, A, rk);
                }
                break;
            }
            case L_GETTABLE: emitABC(S_GETTABLE, A, B, C); break;
            case L_SETTABLE: emitABC(S_SETTABLE, B, C, A); break;
            case L_GETTABLEKS:
            {
                int rk = rkConst((int)aux, 0);
                emitABC(S_GETTABLE, A, B, rk);
                break;
            }
            case L_SETTABLEKS:
            {
                int rk = rkConst((int)aux, 0);
                emitABC(S_SETTABLE, B, rk, A);
                break;
            }
            case L_GETTABLEN:
            {
                int ki = kAddNum((double)(C + 1));
                int rk = rkConst(ki, 0);
                emitABC(S_GETTABLE, A, B, rk);
                break;
            }
            case L_SETTABLEN:
            {
                int ki = kAddNum((double)(C + 1));
                int rk = rkConst(ki, 0);
                emitABC(S_SETTABLE, B, rk, A);
                break;
            }

            case L_NEWCLOSURE:
            case L_DUPCLOSURE:
            {
                int childIdx;
                if (op == L_NEWCLOSURE)
                    childIdx = D;
                else
                {
                    failIf(D >= (int)lp.k.size() || lp.k[D].t != 8, "bad closure constant");
                    childIdx = -1;
                    for (size_t q = 0; q < lp.childIds.size(); ++q) if (lp.childIds[q] == lp.k[D].fid) { childIdx = (int)q; break; }
                    failIf(childIdx < 0, "closure constant not in child list");
                }
                failIf(childIdx >= (int)lp.childIds.size(), "bad child index");
                const LProto& child = c.protos[lp.childIds[childIdx]];
                int nup = child.nups;
                // gather captures
                std::vector<int> ct, cb;
                size_t j = i + 1;
                {
                    for (int q = 0; q < nup; ++q, ++j)
                    {
                        failIf(j >= n || (code[j] & 0xff) != L_CAPTURE, "missing CAPTURE");
                        ct.push_back((code[j] >> 8) & 0xff);
                        cb.push_back((code[j] >> 16) & 0xff);
                    }
                }
                int valCount = 0;
                for (size_t q = 0; q < ct.size(); ++q) if (ct[q] == 0) valCount++;
                std::vector<int> tmp(ct.size(), -1);
                int ti = 0;
                // closure temps live above scratch used by other things: use high misc slots
                std::vector<int> selfTmp;
                for (size_t q = 0; q < ct.size(); ++q)
                    if (ct[q] == 0)
                    {
                        tmp[q] = misc(4 + ti); ti++;
                        if (cb[q] == A) selfTmp.push_back(tmp[q]);   // captures the new closure itself
                        else emitABC(S_MOVE, tmp[q], cb[q], 0);
                    }
                emitABx(S_CLOSURE, A, childIdx);
                for (size_t q = 0; q < ct.size(); ++q)
                {
                    if (ct[q] == 2) emitABC(S_GETUPVAL, 0, cb[q], 0);
                    else if (ct[q] == 1) emitABC(S_MOVE, 0, cb[q], 0);
                    else emitABC(S_MOVE, 0, tmp[q], 0);
                }
                for (size_t q = 0; q < selfTmp.size(); ++q) emitABC(S_MOVE, selfTmp[q], A, 0);
                if (valCount) emitABC(S_CLOSE, misc(4), 0, 0);
                // CAPTURE words consumed
                for (size_t q = 0; q < ct.size(); ++q) pcmap[i + 1 + q] = out.code.size();
                i = j;
                continue;
            }
            case L_CAPTURE:
                throw Fail("luau translate: stray CAPTURE");

            case L_NAMECALL:
            {
                int rk = rkConst((int)aux, 0);
                emitABC(S_SELF, A, B, rk);
                break;
            }
            case L_CALL: emitABC(S_CALL, A, B, C); break;
            case L_RETURN: emitABC(S_RETURN, A, B, 0); break;
            case L_JUMP: case L_JUMPBACK: emitJmpTo(i + 1 + D); break;
            case L_JUMPX: emitJmpTo(i + 1 + E); break;
            case L_JUMPIF: emitABC(S_TEST, A, 0, 1); emitJmpTo(i + 1 + D); break;
            case L_JUMPIFNOT: emitABC(S_TEST, A, 0, 0); emitJmpTo(i + 1 + D); break;
            case L_JUMPIFEQ:    emitABC(S_EQ, 1, A, (int)(aux & 0xff)); emitJmpTo(i + 1 + D); break;
            case L_JUMPIFNOTEQ: emitABC(S_EQ, 0, A, (int)(aux & 0xff)); emitJmpTo(i + 1 + D); break;
            case L_JUMPIFLE:    emitABC(S_LE, 1, A, (int)(aux & 0xff)); emitJmpTo(i + 1 + D); break;
            case L_JUMPIFNOTLE: emitABC(S_LE, 0, A, (int)(aux & 0xff)); emitJmpTo(i + 1 + D); break;
            case L_JUMPIFLT:    emitABC(S_LT, 1, A, (int)(aux & 0xff)); emitJmpTo(i + 1 + D); break;
            case L_JUMPIFNOTLT: emitABC(S_LT, 0, A, (int)(aux & 0xff)); emitJmpTo(i + 1 + D); break;

            case L_ADD: emitABC(S_ADD, A, B, C); break;
            case L_SUB: emitABC(S_SUB, A, B, C); break;
            case L_MUL: emitABC(S_MUL, A, B, C); break;
            case L_DIV: emitABC(S_DIV, A, B, C); break;
            case L_MOD: emitABC(S_MOD, A, B, C); break;
            case L_POW: emitABC(S_POW, A, B, C); break;
            case L_ADDK: case L_SUBK: case L_MULK: case L_DIVK: case L_MODK: case L_POWK:
            {
                static const int map[] = { S_ADD, S_SUB, S_MUL, S_DIV, S_MOD, S_POW };
                int rk = rkConst(C, 0);
                emitABC(map[op - L_ADDK], A, B, rk);
                break;
            }
            case L_SUBRK: case L_DIVRK:
            {
                int rk = rkConst(B, 0);
                emitABC(op == L_SUBRK ? S_SUB : S_DIV, A, rk, C);
                break;
            }
            case L_IDIV: case L_IDIVK:
            {
                // floor(B / C) via math.floor
                int f = misc(0), x = misc(1);
                int rkc = (op == L_IDIVK) ? rkConst(C, 2) : C;
                emitABC(S_DIV, x, B, rkc);
                emitABx(S_GETGLOBAL, f, kAddStr("math"));
                int rkf = rkConst(kAddStr("floor"), 3);
                emitABC(S_GETTABLE, f, f, rkf);
                // argument x lives at f+1
                emitABC(S_CALL, f, 2, 2);
                emitABC(S_MOVE, A, f, 0);
                break;
            }
            case L_AND: case L_OR: case L_ANDK: case L_ORK:
            {
                bool isAnd = (op == L_AND || op == L_ANDK);
                bool isK = (op == L_ANDK || op == L_ORK);
                // AND: B falsy -> B else C ; OR: B truthy -> B else C
                emitABC(S_TEST, B, 0, isAnd ? 0 : 1);
                emitJmpRel(2);
                if (isK) emitABx(S_LOADK, A, C); else emitABC(S_MOVE, A, C, 0);
                emitJmpRel(1);
                emitABC(S_MOVE, A, B, 0);
                break;
            }
            case L_CONCAT: emitABC(S_CONCAT, A, B, C); break;
            case L_NOT: emitABC(S_NOT, A, B, 0); break;
            case L_MINUS: emitABC(S_UNM, A, B, 0); break;
            case L_LENGTH: emitABC(S_LEN, A, B, 0); break;

            case L_NEWTABLE:
            {
                int hash = B ? (1 << (B - 1)) : 0;
                emitABC(S_NEWTABLE, A, int2fb(aux), int2fb(hash));
                break;
            }
            case L_DUPTABLE:
            {
                failIf(D >= (int)lp.k.size() || lp.k[D].t != 7, "bad table template");
                const LK& t = lp.k[D];
                emitABC(S_NEWTABLE, A, 0, int2fb((unsigned)t.keys.size()));
                for (size_t q = 0; q < t.keys.size(); ++q)
                {
                    if (t.vals[q] < 0) continue;
                    const LK& v = lp.k[t.vals[q]];
                    if (v.t == 0) continue;
                    failIf(v.t != 1 && v.t != 3 && v.t != 4, "unsupported table constant");
                    int rkk = rkConst(t.keys[q], 0);
                    int rkv = rkConst(t.vals[q], 1);
                    emitABC(S_SETTABLE, A, rkk, rkv);
                }
                break;
            }
            case L_SETLIST:
            {
                int start = (int)aux;       // 1-based index of first element
                int cnt = C - 1;            // -1 == multret
                if (cnt >= 0)
                {
                    for (int q = 0; q < cnt; ++q)
                    {
                        int ki = kAddNum((double)(start + q));
                        int rk = rkConst(ki, 0);
                        emitABC(S_SETTABLE, A, rk, B + q);
                    }
                }
                else
                {
                    failIf(B != A + 1, "SETLIST multret with non-adjacent registers");
                    failIf(((start - 1) % 50) != 0, "SETLIST multret at unaligned position");
                    int batch = (start - 1) / 50 + 1;
                    failIf(batch > 511, "SETLIST batch too large");
                    emitABC(S_SETLIST, A, 0, batch);
                }
                break;
            }

            case L_FORNPREP:
            {
                size_t q = i + (size_t)D;
                failIf(q >= n || (code[q] & 0xff) != L_FORNLOOP, "bad FORNPREP target");
                loops.push_back(std::make_pair(q, i));
                int zero = rkConst(kAddNum(0), 0);
                emitABC(S_LT, 1, zero, A + 1);
                emitJmpRel(3);
                emitABC(S_LE, 0, A, A + 2);
                emitJmpTo(q + 1);
                emitJmpRel(2);
                emitABC(S_LE, 0, A + 2, A);
                emitJmpTo(q + 1);
                break;
            }
            case L_FORNLOOP:
            {
                failIf(loops.empty() || loops.back().first != i, "unbalanced FORNLOOP");
                size_t start = loops.back().second;
                loops.pop_back();
                int zero = rkConst(kAddNum(0), 0);
                emitABC(S_ADD, A + 2, A + 2, A + 1);
                emitABC(S_LT, 1, zero, A + 1);
                emitJmpRel(3);
                emitABC(S_LE, 1, A, A + 2);
                emitJmpTo(start + 1);
                emitJmpRel(2);
                emitABC(S_LE, 1, A + 2, A);
                emitJmpTo(start + 1);
                break;
            }
            case L_FORGPREP:
            {
                // generalized iteration: let the runtime helper turn tables / __iter objects into (gen, state, index)
                int s0 = misc(0), s1 = misc(1), s2 = misc(2), s3 = misc(3);
                emitABx(S_GETGLOBAL, s0, kAddStr("__lxiter"));
                emitABC(S_MOVE, s1, A, 0);
                emitABC(S_MOVE, s2, A + 1, 0);
                emitABC(S_MOVE, s3, A + 2, 0);
                emitABC(S_CALL, s0, 4, 4);
                emitABC(S_MOVE, A, s0, 0);
                emitABC(S_MOVE, A + 1, s1, 0);
                emitABC(S_MOVE, A + 2, s2, 0);
                emitJmpTo(i + 1 + D);
                break;
            }
            case L_FORGPREP_NEXT: case L_FORGPREP_INEXT:
                emitJmpTo(i + 1 + D);
                break;
            case L_FORGLOOP:
            {
                int nv = (int)(aux & 0xff);
                emitABC(S_TFORLOOP, A, 0, nv);
                emitJmpTo(i + 1 + D);
                break;
            }
            case L_GETVARARGS: emitABC(S_VARARG, A, B, 0); break;

            case L_JUMPXEQKNIL:
            {
                emitABC(S_EQ, (aux >> 31) ? 0 : 1, A, BITRK + kAddNil());
                emitJmpTo(i + 1 + D);
                break;
            }
            case L_JUMPXEQKB:
            {
                int ki = kAddBool((aux & 1) != 0);
                int rk = rkConst(ki, 0);
                emitABC(S_EQ, (aux >> 31) ? 0 : 1, A, rk);
                emitJmpTo(i + 1 + D);
                break;
            }
            case L_JUMPXEQKN: case L_JUMPXEQKS:
            {
                int ki = (int)(aux & 0xffffff);
                failIf(ki >= (int)lp.k.size(), "bad JUMPXEQK constant");
                int rk = rkConst(ki, 0);
                emitABC(S_EQ, (aux >> 31) ? 0 : 1, A, rk);
                emitJmpTo(i + 1 + D);
                break;
            }
            default:
            {
                throw Fail(std::string("luau translate: unsupported opcode ") + std::to_string(op));
            }
            }
            i += len;
        }
        pcmap[n] = out.code.size();
        // ensure a terminating RETURN exists (Lua 5.1 requires the code to end in RETURN)
        {
            bool endsRet = !out.code.empty() && (out.code.back() & 63) == S_RETURN;
            if (!endsRet) { curLine = n ? lp.lineOf(n - 1) : 0; pcmap[n] = out.code.size(); emitABC(S_RETURN, 0, 1, 0); }
        }

        // patch jumps
        for (size_t q = 0; q < fixes.size(); ++q)
        {
            const Fix& f = fixes[q];
            failIf(f.target > n, "jump out of range");
            long rel = (long)pcmap[f.target] - (long)(f.at + 1);
            failIf(rel < -MAXARG_sBx || rel > MAXARG_sBx, "jump too far");
            uint32_t w = out.code[f.at];
            int a = (w >> 6) & 0xff;
            int opc = w & 63;
            out.code[f.at] = mkABx(opc, a, (int)(rel + MAXARG_sBx));
        }

        out.maxstack = miscBase + miscMax;
        if (out.maxstack < origMax) out.maxstack = origMax;
        if (out.maxstack < 2) out.maxstack = 2;
        failIf(out.maxstack > 249, "function uses too many registers");
        failIf(lp.nups > 60, "too many upvalues");

        // children
        out.children.resize(lp.childIds.size());
        for (size_t q = 0; q < lp.childIds.size(); ++q)
        {
            Tr sub(c, c.protos[lp.childIds[q]], out.children[q]);
            sub.run();
        }
    }
}

bool looksLikeLuau(const char* data, size_t size)
{
    if (size < 4) return false;
    unsigned char v = (unsigned char)data[0];
    if (v < 3 || v > 14) return false;
    unsigned char tv = (unsigned char)data[1];
    if (v >= 4 && (tv < 1 || tv > 3)) return false;
    return true;
}

bool translate(const char* data, size_t size, XProto& out, std::string& err)
{
    try
    {
        Chunk c;
        parse(data, size, c);
        Tr t(c, c.protos[c.mainid], out);
        t.run();
        return true;
    }
    catch (std::exception& e)
    {
        err = e.what();
        return false;
    }
}

// ---------------- stock Lua 5.1 dump (testing) ----------------
static void putI(std::string& s, int v) { s.append((const char*)&v, 4); }
static void putStr(std::string& s, const std::string* str)
{
    if (!str) { uint64_t z = 0; s.append((const char*)&z, 8); return; }
    uint64_t n = str->size() + 1; s.append((const char*)&n, 8); s += *str; s.push_back(0);
}
static void dumpFn(std::string& s, const XProto& p, bool top)
{
    std::string src = "=lx";
    if (top) putStr(s, &src); else putStr(s, 0);
    putI(s, p.linedefined); putI(s, 0);
    s.push_back((char)p.nups); s.push_back((char)p.nparams); s.push_back((char)p.vararg); s.push_back((char)p.maxstack);
    putI(s, (int)p.code.size());
    for (size_t i = 0; i < p.code.size(); ++i) { uint32_t w = p.code[i]; s.append((const char*)&w, 4); }
    putI(s, (int)p.k.size());
    for (size_t i = 0; i < p.k.size(); ++i)
    {
        const XK& k = p.k[i];
        if (k.t == 0) s.push_back(0);
        else if (k.t == 1) { s.push_back(1); s.push_back(k.b ? 1 : 0); }
        else if (k.t == 3) { s.push_back(3); s.append((const char*)&k.n, 8); }
        else { s.push_back(4); putStr(s, &k.s); }
    }
    putI(s, (int)p.children.size());
    for (size_t i = 0; i < p.children.size(); ++i) dumpFn(s, p.children[i], false);
    putI(s, (int)p.lines.size());
    for (size_t i = 0; i < p.lines.size(); ++i) putI(s, p.lines[i]);
    putI(s, 0); // locvars
    putI(s, (int)p.upnames.size());
    for (size_t i = 0; i < p.upnames.size(); ++i) putStr(s, &p.upnames[i]);
}
std::string dumpStock(const XProto& p)
{
    std::string s("\x1b" "Lua\x51\x00\x01\x04\x08\x04\x08\x00", 12);
    dumpFn(s, p, true);
    return s;
}

}
