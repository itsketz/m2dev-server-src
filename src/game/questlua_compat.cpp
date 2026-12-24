// [3c] Lua-5.5-Laufzeit mit dem Verhalten von Lua 5.0 fuer Quests.
//
// Die Quests (share/locale/<locale>/quest) und die Bibliotheken questlib.lua,
// GFquestlib.lua, settings.lua, translate.lua, locale.lua, oxquiz.lua,
// BlueDragon.lua sind fuer Lua 5.0 geschrieben. Diese Datei richtet den Lua-5.5-
// Zustand so ein, dass sie unveraendert laufen. Bewusst klein gehalten: nur was die
// vorhandenen Skripte benutzen, plus drei triviale Aliasnamen aus der 5.0-Basis.
// Beschreibung und Hinweise fuer Quest-Autoren: Documents/STRUKTUR.md.

#include "stdafx.h"

#include "lua_incl.h"

namespace
{
	// Wird vor settings.lua ausgefuehrt. Alle Hilfen sind lokal, damit spaetere
	// Ueberschreibungen globaler Namen (questlib.lua definiert z. B. "select" neu)
	// sie nicht treffen.
	const char kCompatChunk[] = R"LUA(
local type, rawget, next, tonumber, tostring = type, rawget, next, tonumber, tostring
local floor, ceil, fmod, tointeger, huge, mtype = math.floor, math.ceil, math.fmod, math.tointeger, math.huge, math.type
local sfind, ssub, format = string.find, string.sub, string.format
local tpack, tunpack = table.pack, table.unpack
local nargs = select
local random = math.random

-- Ganzzahliges double -> Integer (Lua 5.0 zeigte 5.0 als "5", Lua 5.5 als "5.0")
local function num50(x)
	if type(x) == "number" then
		local i = tointeger(x)
		if i then return i end
	end
	return x
end

-- Text einer Zahl wie Lua 5.0 (LUA_NUMBER_FMT "%.14g"). Lua 5.5 schreibt
-- ganzzahlige doubles als "5.0" und andere mit bis zu 17 Stellen.
local function str50(x)
	if mtype(x) == "float" then return format("%.14g", x) end
	return tostring(x)
end

-- Umwandlung wie (int)luaL_checknumber in Lua 5.0: Richtung 0 abschneiden
local function int50(x)
	if type(x) == "string" then x = tonumber(x) or x end
	if type(x) == "number" and x == x and x ~= huge and x ~= -huge then
		local t = x >= 0 and floor(x) or ceil(x)
		return tointeger(t) or t
	end
	return x
end

-- luaL_getn von Lua 5.0: Feld n, sonst Elemente bis zum ersten nil
local function getn(t)
	local n = rawget(t, "n")
	if type(n) == "number" or (type(n) == "string" and tonumber(n)) then
		n = int50(n)
		if n >= 0 then return n end
	end
	local i = 0
	while rawget(t, i + 1) ~= nil do i = i + 1 end
	return i
end

table.getn = getn

function table.foreach(t, f)
	for k, v in next, t do
		local r = f(k, v)
		if r ~= nil then return r end
	end
end

function table.foreachi(t, f)
	for i = 1, getn(t) do
		local r = f(i, rawget(t, i))
		if r ~= nil then return r end
	end
end

-- math.mod von Lua 5.0 = C-fmod auf double (Divisor 0 -> nan statt Fehler)
function math.mod(a, b)
	return num50(fmod(a + 0.0, b + 0.0))
end

-- math.random wie Lua 5.0: Grenzen werden abgeschnitten statt Fehler
-- "number has no integer representation" bei Bruchzahlen
function math.random(...)
	local c = nargs("#", ...)
	if c == 0 then return random() end
	local m, n = ...
	if c == 1 then return random(int50(m)) end
	return random(int50(m), int50(n))
end

-- string.format wie Lua 5.0: %d/%i/%c/%o/%u/%x/%X schneiden Bruchzahlen ab
-- (Lua 5.5: Fehler), %s zeigt Zahlen wie Lua 5.0 ("%.14g")
function string.format(fmt, ...)
	local args = tpack(...)
	if type(fmt) == "string" then
		local i, pos = 0, 1
		while true do
			local s = sfind(fmt, "%", pos, true)
			if not s then break end
			if ssub(fmt, s + 1, s + 1) == "%" then
				pos = s + 2
			else
				local _, e, conv = sfind(fmt, "^[-+ #0]*%d*%.?%d*(%a)", s + 1)
				if not e then break end -- ungueltig: Fehlermeldung kommt vom Original
				i = i + 1
				if conv == "d" or conv == "i" or conv == "c" or conv == "o"
					or conv == "u" or conv == "x" or conv == "X" then
					args[i] = int50(args[i])
				elseif conv == "s" and type(args[i]) == "number" then
					args[i] = str50(args[i])
				end
				pos = e + 1
			end
		end
	end
	return format(fmt, tunpack(args, 1, args.n))
end

-- Text einer Zahl wie unter Lua 5.0 (fuer ".."-Verkettung von "/"-Ergebnissen);
-- andere Werte wie tostring
function tostring50(x)
	if type(x) == "number" then return str50(x) end
	return tostring(x)
end

-- Namen der Lua-5.0-Basis, die es in 5.5 nicht mehr gibt (Aliase)
function unpack(t, i, j)
	return tunpack(t, i or 1, j or getn(t))
end
string.gfind = string.gmatch
)LUA";

	int ReportError(lua_State* L, int status, const char* what)
	{
		if (status != LUA_OK)
		{
			const char* msg = lua_tostring(L, -1);
			sys_err("LUA %s: %s", what, msg ? msg : "(error object is not a string)");
			lua_pop(L, 1);
		}
		return status;
	}
}

// [3c-06] Nur Text-Chunks laden ("t"): vorkompilierter Lua-Bytecode wird nicht
// geprueft und koennte den Prozess zum Absturz bringen. Alle Quest-Objekte und
// .lua-Dateien sind Quelltext.
int m2lua_dofile(lua_State* L, const char* filename)
{
	int status = luaL_loadfilex(L, filename, "t");
	if (status == LUA_OK)
		status = lua_pcall(L, 0, LUA_MULTRET, 0);
	return ReportError(L, status, filename);
}

int m2lua_dobuffer(lua_State* L, const char* buffer, size_t size, const char* name)
{
	int status = luaL_loadbufferx(L, buffer, size, name, "t");
	if (status == LUA_OK)
		status = lua_pcall(L, 0, LUA_MULTRET, 0);
	return ReportError(L, status, name);
}

bool m2lua_open_libs(lua_State* L)
{
	// [3c-06] Lua-Sandbox. Lua 5.0 oeffnete zusaetzlich io und debug sowie das
	// ganze os. Der gesamte Quest-Bestand (Quellen, Objekte, .lua-Dateien) braucht
	// davon nur os.time und os.date; io.*, debug.*, os.execute/getenv/remove/
	// rename/tmpname/exit/setlocale wuerden einer einzigen fehlerhaften oder
	// fremden Quest Shell-, Datei- und Speicherzugriff als Server-Benutzer geben.
	// "package" (require, C-Module) und "utf8" gab es unter 5.0 nicht und bleiben zu.
	static const luaL_Reg libs[] =
	{
		{ LUA_GNAME, luaopen_base },
		{ LUA_COLIBNAME, luaopen_coroutine },
		{ LUA_TABLIBNAME, luaopen_table },
		{ LUA_OSLIBNAME, luaopen_os },
		{ LUA_STRLIBNAME, luaopen_string },
		{ LUA_MATHLIBNAME, luaopen_math },
	};

	for (const luaL_Reg& lib : libs)
	{
		luaL_requiref(L, lib.name, lib.func, 1);
		lua_pop(L, 1);
	}

	// os: nur Zeitfunktionen behalten (neue Tabelle, Rest faellt weg)
	{
		static const char* const kOsKeep[] = { "time", "date", "clock", "difftime" };
		lua_getglobal(L, LUA_OSLIBNAME);
		lua_createtable(L, 0, 4);
		for (const char* name : kOsKeep)
		{
			lua_getfield(L, -2, name);
			lua_setfield(L, -2, name);
		}
		lua_setglobal(L, LUA_OSLIBNAME);
		lua_pop(L, 1);
	}

	// Basis: Laden aus Dateien bzw. von beliebigem Code entfernen. "dofile" bleibt
	// nur bis zum Ende von InitializeLua (settings.lua laedt damit BlueDragon.lua
	// und GFquestlib.lua) und wird dann von m2lua_seal entfernt.
	static const char* const kBaseRemove[] = { "loadfile", "load" };
	for (const char* name : kBaseRemove)
	{
		lua_pushnil(L);
		lua_setglobal(L, name);
	}

	return m2lua_dobuffer(L, kCompatChunk, sizeof(kCompatChunk) - 1, "=lua50compat") == LUA_OK;
}

void m2lua_seal(lua_State* L)
{
	lua_pushnil(L);
	lua_setglobal(L, "dofile");
}
