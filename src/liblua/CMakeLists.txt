# Lua 5.5.1 (Schritt 3c) - unveraenderte Upstream-Dateien in src/:
# offizielles Git-Mirror https://github.com/lua/lua, Tag v5.5.1
# (Commit 7579fc9d7ed90240487251dfb69168f8e64e9294). Lizenz: MIT (Ende von lua.h).
# Nicht uebernommen: ltests.c/.h (interne Testhilfen), onelua.c, lua.c (Interpreter).
# Konfiguration nur ueber Compiler-Definitionen, luaconf.h bleibt unveraendert.
# Bis 3b lag hier eine von Ymir veraenderte Lua 5.0.3 (Quest-Schluesselwoerter im
# Lexer); die Quest-Sprache liest seit 3c der eigene Lexer von qc (src/qc/qc_lexer.*).

set(LUA_SOURCES
	src/lapi.c
	src/lcode.c
	src/lctype.c
	src/ldebug.c
	src/ldo.c
	src/ldump.c
	src/lfunc.c
	src/lgc.c
	src/llex.c
	src/lmem.c
	src/lobject.c
	src/lopcodes.c
	src/lparser.c
	src/lstate.c
	src/lstring.c
	src/ltable.c
	src/ltm.c
	src/lundump.c
	src/lvm.c
	src/lzio.c
	src/lauxlib.c
	src/lbaselib.c
	src/lcorolib.c
	src/ldblib.c
	src/liolib.c
	src/lmathlib.c
	src/loadlib.c
	src/loslib.c
	src/lstrlib.c
	src/ltablib.c
	src/lutf8lib.c
	src/linit.c
)

add_library(liblua STATIC ${LUA_SOURCES})

# Unix: POSIX-Funktionen wie im offiziellen Makefile (mkstemp statt tmpnam, popen).
# Kein LUA_USE_DLOPEN: die Bibliothek "package" (require/C-Module) wird vom Server
# nicht geoeffnet. Windows: luaconf.h setzt LUA_USE_WINDOWS selbst.
if (NOT WIN32)
	target_compile_definitions(liblua PUBLIC LUA_USE_POSIX)
	target_link_libraries(liblua PUBLIC m)
endif()

target_include_directories(liblua PUBLIC src)
