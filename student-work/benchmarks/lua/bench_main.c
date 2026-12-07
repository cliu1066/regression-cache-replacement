/* Lua workload (stand-in for SPEC 403.gcc).
 *
 * The unmodified Lua 5.4.7 interpreter (third_party/lua) runs minicc.lua, a
 * small optimising compiler written in Lua, over a generated source program.
 * Interpreter dispatch, the GC-managed heap of tables/strings and the
 * compiler's own AST/IR data structures together give the irregular,
 * allocation-heavy, pointer-chasing behaviour gcc is known for.
 *
 * Setup (not measured): create the Lua state, compile minicc.lua (embedded
 * with WL_INCBIN) and generate the toy-language source program.
 * Phases: parse, opt, codegen, exec (see minicc.lua).
 *
 * Build notes: soft-float (the core has no FPU; the script uses integers
 * only), LUA_INT_TYPE=LUA_INT_LONG so integers print with %ld (newlib-nano
 * has no %lld), and a fixed string-hash seed so the run is deterministic.
 *
 * Sizing: LUA_NFUNCS functions of LUA_NSTMTS top-level statements each,
 * LUA_FUEL interpreter steps per function in the exec phase.
 */
#include <stdlib.h>
#include <string.h>

#include "bench.h"
#include "lua.h"
#include "lauxlib.h"
#include "lualib.h"

#ifndef LUA_SCRIPT
#error "LUA_SCRIPT must name minicc.lua (set by the Makefile)"
#endif
#ifndef LUA_NFUNCS
#define LUA_NFUNCS 2
#endif
#ifndef LUA_NSTMTS
#define LUA_NSTMTS 6
#endif
#ifndef LUA_FUEL
#define LUA_FUEL 300
#endif

WL_INCBIN(wl_script, LUA_SCRIPT);

static void check(lua_State *L, int rc, const char *what)
{
    if (rc != LUA_OK) {
        printf("lua error in %s: %s\n", what, lua_tostring(L, -1));
        wl_fail(what);
    }
}

/* Call M[name](args...) with the module table at stack index 1. */
static void call_phase(lua_State *L, const char *name, int nargs,
                       lua_Integer a, lua_Integer b)
{
    lua_getfield(L, 1, name);
    if (nargs > 0)
        lua_pushinteger(L, a);
    if (nargs > 1)
        lua_pushinteger(L, b);
    check(L, lua_pcall(L, nargs, 1, 0), name);
    lua_pop(L, 1);
}

int main(void)
{
    lua_State *L;
    const char *asm_text;
    size_t asm_len;
    uint64_t ck;
    int i;

    wl_start("lua");

    L = luaL_newstate();
    if (!L)
        wl_fail("luaL_newstate");
    luaL_requiref(L, LUA_GNAME, luaopen_base, 1);
    luaL_requiref(L, LUA_TABLIBNAME, luaopen_table, 1);
    luaL_requiref(L, LUA_STRLIBNAME, luaopen_string, 1);
    lua_settop(L, 0);

    check(L, luaL_loadbuffer(L, (const char *)wl_script,
                             (size_t)(wl_script_end - wl_script), "minicc"),
          "load");
    check(L, lua_pcall(L, 0, 1, 0), "init");          /* stack: [1] = M */

    lua_getfield(L, 1, "gen");
    lua_pushinteger(L, LUA_NFUNCS);
    lua_pushinteger(L, LUA_NSTMTS);
    check(L, lua_pcall(L, 2, 1, 0), "gen");
    printf("functions %d, source bytes %ld\n", LUA_NFUNCS,
           (long)lua_tointeger(L, -1));
    lua_pop(L, 1);

    {
        BENCH_BEGIN();
        call_phase(L, "parse", 0, 0, 0);
        BENCH_END("parse");
    }
    {
        BENCH_BEGIN();
        call_phase(L, "opt", 0, 0, 0);
        BENCH_END("opt");
    }
    {
        BENCH_BEGIN();
        call_phase(L, "codegen", 0, 0, 0);
        BENCH_END("codegen");
    }
    {
        BENCH_BEGIN();
        call_phase(L, "exec", 1, LUA_FUEL, 0);
        BENCH_END("exec");
    }

    lua_getfield(L, 1, "result");
    check(L, lua_pcall(L, 0, 6, 0), "result");
    asm_text = lua_tolstring(L, -6, &asm_len);
    printf("asm bytes %lu, exec %ld, tokens %ld, folded %ld, cse %ld, spills %ld\n",
           (unsigned long)asm_len, (long)lua_tointeger(L, -5),
           (long)lua_tointeger(L, -4), (long)lua_tointeger(L, -3),
           (long)lua_tointeger(L, -2), (long)lua_tointeger(L, -1));
    ck = wl_hash_bytes(0, asm_text, asm_len);
    for (i = 5; i >= 1; i--)
        ck = wl_hash(ck, (uint64_t)lua_tointeger(L, -i));
    lua_close(L);
    wl_checksum(ck);
    return 0;
}
