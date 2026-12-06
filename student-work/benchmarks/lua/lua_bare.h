/* Force-included (gcc -include) into every Lua source file.
 *
 * Adapts the unmodified Lua 5.4.7 sources to the bare-metal, FPU-less core
 * without editing them. The binary is built for the course's usual
 * rv64imafd/lp64d target (there are no soft-float libraries), so the rule is
 * that no floating-point instruction may ever execute; `make check` runs every
 * workload on spike with an FPU-less ISA to prove it.
 */
#ifndef WL_LUA_BARE_H
#define WL_LUA_BARE_H

/* Fixed string-hash seed: deterministic runs, and no call to time(). */
#define luai_makeseed(L) 0x5eedu

/* newlib's setjmp/longjmp save and restore the FP registers (fs0-fs11),
 * which traps without an FPU. GCC's builtins save only what they need. */
typedef void *wl_lua_jmpbuf[5];
#define luai_jmpbuf wl_lua_jmpbuf
#define LUAI_THROW(L, c) __builtin_longjmp((c)->b, 1)
#define LUAI_TRY(L, c, a) if (__builtin_setjmp((c)->b) == 0) { a }

/* luaL_checkversion_ compares two lua_Number (double) values. Including
 * lauxlib.h here first lets us replace the macro every library's
 * luaopen_* expands through luaL_newlib. */
#include "lauxlib.h"
#undef luaL_checkversion
#define luaL_checkversion(L) ((void)(L))

/* luaconf.h defines these only when LUA_CORE/LUA_LIB is already set, which
 * the source files do after this header has pulled luaconf.h in. */
#ifndef l_likely
#define l_likely(x) luai_likely(x)
#define l_unlikely(x) luai_unlikely(x)
#endif

/* Integers are formatted with "%lld", which newlib-nano's printf does not
 * implement (it prints "ld"). On LP64 'long' is the same 64 bits as Lua's
 * default 'long long', so format through 'long' instead. These macros are
 * expanded at their point of use, after this header has run. */
#undef LUA_INTEGER_FRMLEN
#define LUA_INTEGER_FRMLEN "l"
#undef LUAI_UACINT
#define LUAI_UACINT long

#endif
