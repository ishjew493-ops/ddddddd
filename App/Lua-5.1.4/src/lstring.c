/*
** $Id: lstring.c,v 2.8.1.1 2007/12/27 13:02:25 roberto Exp $
** String table (keeps all strings handled by Lua)
** See Copyright Notice in lua.h
*/


#include <string.h>
#include <ctype.h>

#define lstring_c
#define LUA_CORE

#include "lua.h"

#include "lmem.h"
#include "lobject.h"
#include "lstate.h"
#include "lstring.h"



void luaS_resize (lua_State *L, int newsize) {
  GCObject **newhash;
  stringtable *tb;
  int i;
  if (G(L)->gcstate == GCSsweepstring)
    return;  /* cannot resize during GC traverse */
  newhash = luaM_newvector(L, newsize, GCObject *);
  tb = &G(L)->strt;
  for (i=0; i<newsize; i++) newhash[i] = NULL;
  /* rehash */
  for (i=0; i<tb->size; i++) {
    GCObject *p = tb->hash[i];
    while (p) {  /* for each node in the list */
      GCObject *next = p->gch.next;  /* save next */
      unsigned int h = gco2ts(p)->hash;
      int h1 = lmod(h, newsize);  /* new position */
      lua_assert(cast_int(h%newsize) == lmod(h, newsize));
      p->gch.next = newhash[h1];  /* chain it */
      newhash[h1] = p;
      p = next;
    }
  }
  luaM_freearray(L, tb->hash, tb->size, TString *);
  tb->size = newsize;
  tb->hash = newhash;
}


static TString *newlstr (lua_State *L, const char *str, size_t l,
                                       unsigned int h) {
  TString *ts;
  stringtable *tb;
  if (l+1 > (MAX_SIZET - sizeof(TString))/sizeof(char))
    luaM_toobig(L);
  ts = cast(TString *, luaM_malloc(L, (l+1)*sizeof(char)+sizeof(TString)));
  ts->tsv.len = l;
  ts->tsv.hash = h;
  ts->tsv.marked = luaC_white(G(L));
  ts->tsv.tt = LUA_TSTRING;
  ts->tsv.reserved = 0;
  memcpy(ts+1, str, l*sizeof(char));
  ((char *)(ts+1))[l] = '\0';  /* ending 0 */
  tb = &G(L)->strt;
  h = lmod(h, tb->size);
  ts->tsv.next = tb->hash[h];  /* chain new entry */
  tb->hash[h] = obj2gco(ts);
  tb->nuse++;
  if (tb->nuse > cast(lu_int32, tb->size) && tb->size <= MAX_INT/2)
    luaS_resize(L, tb->size*2);  /* too crowded */
  return ts;
}


static TString *newlstr_raw (lua_State *L, const char *str, size_t l) {
  GCObject *o;
  unsigned int h = cast(unsigned int, l);  /* seed */
  size_t step = (l>>5)+1;  /* if string is too long, don't hash all its chars */
  size_t l1;
  for (l1=l; l1>=step; l1-=step)  /* compute hash */
    h = h ^ ((h<<5)+(h>>2)+cast(unsigned char, str[l1-1]));
  for (o = G(L)->strt.hash[lmod(h, G(L)->strt.size)];
       o != NULL;
       o = o->gch.next) {
    TString *ts = rawgco2ts(o);
    if (ts->tsv.len == l && (memcmp(str, getstr(ts), l) == 0)) {
      /* string may be dead */
      if (isdead(G(L), o)) changewhite(o);
      return ts;
    }
  }
  return newlstr(L, str, l, h);  /* not found */
}


static int brand_word (const char *s, size_t i, size_t l, const char *w) {
  size_t n = strlen(w);
  unsigned char b, a;
  if (i + n > l || memcmp(s + i, w, n) != 0) return 0;
  b = (i == 0) ? ' ' : (unsigned char)s[i - 1];
  a = (i + n >= l) ? ' ' : (unsigned char)s[i + n];
  if (isalnum(b) || b == '_' || b == '.') return 0;
  if (isalnum(a) || a == '_') return 0;
  if (a == '.' && i + n + 1 < l && isalnum((unsigned char)s[i + n + 1])) return 0;
  return 1;
}

static size_t brand_rewrite (const char *s, size_t l, char *out) {
  static const char *const words[] = { "ROBLOX", "Roblox" };
  size_t i = 0, o = 0, k;
  int changed = 0, spaced = 0;
  for (k = 0; k < l; k++) if (s[k] == ' ' || s[k] == '\n') { spaced = 1; break; }
  if (!spaced) return 0;
  while (i < l) {
    int hit = 0;
    if (s[i] == 'R') {
      for (k = 0; k < 2 && !hit; k++) {
        if (brand_word(s, i, l, words[k])) {
          memcpy(out + o, "Better16", 8); o += 8; i += strlen(words[k]); hit = 1;
        }
      }
    }
    if (hit) changed = 1;
    else out[o++] = s[i++];
  }
  return changed ? o : 0;
}


TString *luaS_newlstr (lua_State *L, const char *str, size_t l) {
  if (l == 10 && memcmp(str, "Voice Chat", 10) == 0)
    return newlstr_raw(L, " ", 1);
  if (l >= 8 && l <= 600) {
    char buf[1024];
    size_t n = brand_rewrite(str, l, buf);
    if (n > 0) return newlstr_raw(L, buf, n);
  }
  return newlstr_raw(L, str, l);
}


Udata *luaS_newudata (lua_State *L, size_t s, Table *e) {
  Udata *u;
  if (s > MAX_SIZET - sizeof(Udata))
    luaM_toobig(L);
  u = cast(Udata *, luaM_malloc(L, s + sizeof(Udata)));
  u->uv.marked = luaC_white(G(L));  /* is not finalized */
  u->uv.tt = LUA_TUSERDATA;
  u->uv.len = s;
  u->uv.metatable = NULL;
  u->uv.env = e;
  // ROBLOX:
  u->uv.may_gc = true;
  /* chain it on udata list (after main thread) */
  u->uv.next = G(L)->mainthread->next;
  G(L)->mainthread->next = obj2gco(u);
  return u;
}

