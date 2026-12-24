#pragma once

extern "C" {
	#include <lua.h>
	#include <lauxlib.h>
	#include <lualib.h>
}

#include <cmath>
#include <cstdio>

// ---------------------------------------------------------------------------
// [3c] Anbindung an Lua 5.5 mit dem Zahlen-/Tabellenverhalten von Lua 5.0
// (Quests und Bibliotheken wurden fuer Lua 5.0 geschrieben). Beschreibung:
// Documents/STRUKTUR.md, Abschnitt "Lua-Laufzeit".
// ---------------------------------------------------------------------------

// Ganzzahliges double im Integer-Bereich von Lua? (wie lua_numbertointeger in
// Lua 5.4, das in 5.5 nicht mehr oeffentlich ist)
inline bool m2lua_integral(lua_Number n, lua_Integer* out)
{
	if (n == std::floor(n) && n >= static_cast<lua_Number>(LUA_MININTEGER) && n < -static_cast<lua_Number>(LUA_MININTEGER))
	{
		*out = static_cast<lua_Integer>(n);
		return true;
	}
	return false;
}

// Zahl an Lua uebergeben. Lua 5.0 kannte nur double und zeigte ganze Werte ohne
// Nachkommastellen ("5"); Lua 5.5 zeigt ein double 5.0 als "5.0". Ganzzahlige Werte
// gehen deshalb als Lua-Integer, alle anderen (Bruchteile, inf, NaN) als double.
inline void m2lua_pushnumber(lua_State* L, lua_Number n)
{
	lua_Integer i;
	if (m2lua_integral(n, &i))
		lua_pushinteger(L, i);
	else
		lua_pushnumber(L, n);
}

// lua_tostring mit der Zahlendarstellung von Lua 5.0 (LUA_NUMBER_FMT "%.14g"):
// Lua 5.5 schreibt ein ganzzahliges double als "5.0" und andere doubles mit bis zu
// 17 Stellen. Wie lua_tostring wandelt die Funktion den Stack-Eintrag selbst um.
inline const char* m2lua_tostring(lua_State* L, int idx)
{
	if (lua_type(L, idx) == LUA_TNUMBER && !lua_isinteger(L, idx))
	{
		idx = lua_absindex(L, idx);
		char buf[64];
		std::snprintf(buf, sizeof(buf), "%.14g", static_cast<double>(lua_tonumber(L, idx)));
		lua_pushstring(L, buf);
		lua_replace(L, idx);
	}
	return lua_tostring(L, idx);
}

// luaL_getn von Lua 5.0: Feld "n" (Zahl >= 0), sonst Anzahl der Elemente 1..k bis
// zum ersten nil (Lua 5.5 "#" liefert bei Luecken irgendeine Grenze).
// Die 5.0-Groessentabelle von table.setn wird nicht nachgebildet (nirgends benutzt).
inline int m2lua_getn(lua_State* L, int idx)
{
	idx = lua_absindex(L, idx);
	lua_pushliteral(L, "n");
	lua_rawget(L, idx);
	const int n = lua_isnumber(L, -1) ? static_cast<int>(lua_tonumber(L, -1)) : -1;
	lua_pop(L, 1);
	if (n >= 0)
		return n;

	int count = 0;
	for (;;)
	{
		const int type = lua_rawgeti(L, idx, count + 1);
		lua_pop(L, 1);
		if (type == LUA_TNIL)
			break;
		++count;
	}
	return count;
}

// lua_dofile/lua_dobuffer von Lua 5.0 (in 5.5 entfallen): laden und ausfuehren,
// Ergebnisse bleiben auf dem Stack. Im Fehlerfall wird die Meldung wie bisher vom
// Stack entfernt, aber (statt nach stderr) mit sys_err protokolliert.
// Rueckgabe 0 = Erfolg, sonst Lua-5.5-Fehlercode (LUA_ERRSYNTAX, LUA_ERRRUN, ...).
int m2lua_dofile(lua_State* L, const char* filename);
int m2lua_dobuffer(lua_State* L, const char* buffer, size_t size, const char* name);

// Lua-5.5-Zustand wie unter Lua 5.0 einrichten: Bibliotheken base (+ coroutine),
// table, os, string, math oeffnen und die Kompatibilitaetsschicht laden
// (questlua_compat.cpp). [3c-06] Sandbox: kein io/debug/package, von os nur
// time/date/clock/difftime, ohne load/loadfile. Rueckgabe false bei Fehler.
bool m2lua_open_libs(lua_State* L);

// [3c-06] Nach dem Laden von settings.lua/questlib.lua/Quest-Zustaenden: auch
// "dofile" entfernen. Danach kann Lua-Code keine Dateien mehr laden.
void m2lua_seal(lua_State* L);
