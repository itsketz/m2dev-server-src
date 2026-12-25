// [F-04b] Quest-Texte je Spielersprache (Beschreibung in quest_language.h)

#include "stdafx.h"

#include <filesystem>
#include <variant>

#include "quest_language.h"
#include "questmanager.h"
#include "char.h"
#include "lua_incl.h"

namespace quest
{
namespace lang
{
namespace
{
	// Registry-Felder
	const char REG_GAMEFORGE[] = "m2.lang.gameforge";	// [LangId+1] -> gameforge-Tabelle der Sprache
	const char REG_LOCALE[] = "m2.lang.locale";			// [LangId+1] -> locale-Tabelle der Sprache
	const char REG_BASE_GAMEFORGE[] = "m2.lang.gameforge.base";
	const char REG_BASE_LOCALE[] = "m2.lang.locale.base";
	const char REG_REVERSE[] = "m2.lang.reverse";		// Text -> { Wurzel (1 = gameforge, 2 = locale), Schluessel ... }
	const char REG_FORMAT[] = "m2.lang.format";			// string.format vor [F-04b] (Lua-5.0-Schicht)

	enum { ROOT_GAMEFORGE = 1, ROOT_LOCALE = 2 };
	enum { PATH_DEPTH_MAX = 6, FORMAT_RING = 32, TRANSLATE_DEPTH_MAX = 4 };

	bool s_bActive = false;
	size_t s_uiTableCount = 0;
	int s_iForced = -1;
	bool s_bLoading = false;
	unsigned s_uiLoadAccess = 0;

	// letzte string.format-Aufrufe mit bekanntem Format
	struct SArg
	{
		std::variant<std::monostate, lua_Integer, lua_Number, bool, std::string> v;
	};

	struct SFormatRecord
	{
		std::string stResult;
		std::string stFormat;
		std::vector<SArg> vecArgs;
	};

	std::vector<SFormatRecord> s_vecRing;
	size_t s_uiRingNext = 0;

	bool IsWorthIndexing(const char* s, size_t len)
	{
		// Leerzeichen/Satzzeichen allein (z. B. " ", ". ") nicht als Text wiedererkennen
		size_t significant = 0;
		for (size_t i = 0; i < len; ++i)
		{
			const unsigned char c = (unsigned char) s[i];
			if (c >= 0x80 || isalnum(c))
				++significant;
		}
		return significant >= 2;
	}

	// ---- Laden -------------------------------------------------------------------------

	// Fehlende Eintraege von t ueber __index aus base (rekursiv fuer Untertabellen)
	void LinkFallback(lua_State* L, int t, int base, int depth)
	{
		t = lua_absindex(L, t);
		base = lua_absindex(L, base);

		if (depth < PATH_DEPTH_MAX)
		{
			lua_pushnil(L);
			while (lua_next(L, t))
			{
				if (lua_istable(L, -1))
				{
					lua_pushvalue(L, -2);
					lua_rawget(L, base);
					if (lua_istable(L, -1))
						LinkFallback(L, -2, -1, depth + 1);
					lua_pop(L, 1);
				}
				lua_pop(L, 1);
			}
		}

		lua_createtable(L, 0, 1);
		lua_pushvalue(L, base);
		lua_setfield(L, -2, "__index");
		lua_setmetatable(L, t);
	}

	size_t CountStrings(lua_State* L, int t, int depth)
	{
		t = lua_absindex(L, t);
		size_t n = 0;
		lua_pushnil(L);
		while (lua_next(L, t))
		{
			if (lua_type(L, -1) == LUA_TSTRING)
				++n;
			else if (lua_istable(L, -1) && depth < PATH_DEPTH_MAX)
				n += CountStrings(L, -1, depth + 1);
			lua_pop(L, 1);
		}
		return n;
	}

	// rev[text] = { root, k1, k2, ... } fuer alle Texte der Tabelle t (erster Fund bleibt)
	void CollectReverse(lua_State* L, int t, int rev, int root, std::vector<int>& vecPathKeys, int depth)
	{
		t = lua_absindex(L, t);
		rev = lua_absindex(L, rev);

		lua_pushnil(L);
		while (lua_next(L, t))
		{
			// Stack: ... key value
			const int key = lua_absindex(L, -2);
			if (lua_type(L, -1) == LUA_TSTRING && (lua_type(L, key) == LUA_TSTRING || lua_isinteger(L, key)))
			{
				size_t len = 0;
				const char* s = lua_tolstring(L, -1, &len);
				if (IsWorthIndexing(s, len))
				{
					lua_pushvalue(L, -1);
					lua_rawget(L, rev);
					const bool bKnown = !lua_isnil(L, -1);
					lua_pop(L, 1);

					if (!bKnown)
					{
						lua_pushvalue(L, -1);	// Text
						lua_createtable(L, (int) vecPathKeys.size() + 2, 0);
						lua_pushinteger(L, root);
						lua_rawseti(L, -2, 1);
						int i = 2;
						for (int ref : vecPathKeys)
						{
							lua_pushvalue(L, ref);
							lua_rawseti(L, -2, i++);
						}
						lua_pushvalue(L, key);
						lua_rawseti(L, -2, i);
						lua_rawset(L, rev);
					}
				}
			}
			else if (lua_istable(L, -1) && depth < PATH_DEPTH_MAX && (lua_type(L, key) == LUA_TSTRING || lua_isinteger(L, key)))
			{
				vecPathKeys.push_back(key);
				CollectReverse(L, -1, rev, root, vecPathKeys, depth + 1);
				vecPathKeys.pop_back();
			}
			lua_pop(L, 1);
		}
	}

	// ---- Stellvertreter ------------------------------------------------------------------

	// upvalue 1: Sprachtabellen [LangId+1], upvalue 2: Basis
	int ProxyIndex(lua_State* L)
	{
		if (s_bLoading)
			++s_uiLoadAccess;

		lua_rawgeti(L, lua_upvalueindex(1), (lua_Integer) GetTextLanguage() + 1);
		if (!lua_istable(L, -1))
		{
			lua_pop(L, 1);
			lua_pushvalue(L, lua_upvalueindex(2));
		}
		lua_pushvalue(L, 2);
		lua_gettable(L, -2);
		return 1;
	}

	// Zuweisung an gameforge.x / locale.x zur Laufzeit: in alle Sprachtabellen
	int ProxyNewIndex(lua_State* L)
	{
		lua_pushnil(L);
		while (lua_next(L, lua_upvalueindex(1)))
		{
			lua_pushvalue(L, 2);
			lua_pushvalue(L, 3);
			lua_settable(L, -3);
			lua_pop(L, 1);
		}
		lua_pushvalue(L, lua_upvalueindex(2));
		lua_pushvalue(L, 2);
		lua_pushvalue(L, 3);
		lua_settable(L, -3);
		lua_pop(L, 1);
		return 0;
	}

	void InstallProxy(lua_State* L, const char* c_pszGlobal, const char* c_pszLangs, const char* c_pszBase)
	{
		lua_newtable(L);					// Stellvertreter
		lua_createtable(L, 0, 2);			// Metatabelle
		lua_getfield(L, LUA_REGISTRYINDEX, c_pszLangs);
		lua_getfield(L, LUA_REGISTRYINDEX, c_pszBase);
		lua_pushcclosure(L, ProxyIndex, 2);
		lua_setfield(L, -2, "__index");
		lua_getfield(L, LUA_REGISTRYINDEX, c_pszLangs);
		lua_getfield(L, LUA_REGISTRYINDEX, c_pszBase);
		lua_pushcclosure(L, ProxyNewIndex, 2);
		lua_setfield(L, -2, "__newindex");
		lua_setmetatable(L, -2);
		lua_setglobal(L, c_pszGlobal);
	}

	// ---- string.format merken ------------------------------------------------------------

	bool IsKnownText(lua_State* L, int idx)
	{
		if (lua_type(L, idx) != LUA_TSTRING)
			return false;
		idx = lua_absindex(L, idx);
		lua_getfield(L, LUA_REGISTRYINDEX, REG_REVERSE);
		lua_pushvalue(L, idx);
		lua_rawget(L, -2);
		const bool bKnown = lua_istable(L, -1);
		lua_pop(L, 2);
		return bKnown;
	}

	// upvalue 1: bisheriges string.format
	int TrackedFormat(lua_State* L)
	{
		const int n = lua_gettop(L);
		const bool bTrack = n >= 1 && IsKnownText(L, 1);

		// Argumente bleiben auf dem Stack (Kopien an das Original); ein Lua-Fehler im Original
		// bricht hier ab, bevor C++-Objekte angelegt sind
		lua_pushvalue(L, lua_upvalueindex(1));
		for (int i = 1; i <= n; ++i)
			lua_pushvalue(L, i);
		lua_call(L, n, 1);

		if (bTrack && lua_type(L, -1) == LUA_TSTRING)
		{
			SFormatRecord rec;
			bool bOk = true;
			for (int i = 2; i <= n && bOk; ++i)
			{
				SArg a;
				switch (lua_type(L, i))
				{
					case LUA_TNIL: break;
					case LUA_TBOOLEAN: a.v = (bool) lua_toboolean(L, i); break;
					case LUA_TNUMBER:
						if (lua_isinteger(L, i))
							a.v = (lua_Integer) lua_tointeger(L, i);
						else
							a.v = (lua_Number) lua_tonumber(L, i);
						break;
					case LUA_TSTRING:
					{
						size_t len = 0;
						const char* s = lua_tolstring(L, i, &len);
						a.v = std::string(s, len);
						break;
					}
					default: bOk = false; break;	// Tabellen/Funktionen: nicht nachbildbar
				}
				rec.vecArgs.push_back(std::move(a));
			}

			if (bOk)
			{
				size_t len = 0;
				const char* s = lua_tolstring(L, -1, &len);
				rec.stResult.assign(s, len);
				s = lua_tolstring(L, 1, &len);
				rec.stFormat.assign(s, len);

				if (s_vecRing.size() < FORMAT_RING)
					s_vecRing.push_back(std::move(rec));
				else
					s_vecRing[s_uiRingNext] = std::move(rec);
				s_uiRingNext = (s_uiRingNext + 1) % FORMAT_RING;
			}
		}
		return 1;
	}

	const SFormatRecord* FindRecord(const char* c_pszText)
	{
		// neuester zuerst
		for (size_t i = 0; i < s_vecRing.size(); ++i)
		{
			const size_t idx = (s_uiRingNext + s_vecRing.size() - 1 - i) % s_vecRing.size();
			if (s_vecRing[idx].stResult == c_pszText)
				return &s_vecRing[idx];
		}
		return NULL;
	}

	// ---- Uebersetzen ---------------------------------------------------------------------

	// Text an Pfad rev[text] in Sprache lang; true + rstOut bei Erfolg
	bool LookupKnown(lua_State* L, const char* c_pszText, size_t len, locale_text::LangId lang, std::string& rstOut)
	{
		const int top = lua_gettop(L);
		lua_getfield(L, LUA_REGISTRYINDEX, REG_REVERSE);
		lua_pushlstring(L, c_pszText, len);
		lua_rawget(L, -2);
		if (!lua_istable(L, -1))
		{
			lua_settop(L, top);
			return false;
		}
		const int path = lua_gettop(L);

		lua_rawgeti(L, path, 1);
		const int root = (int) lua_tointeger(L, -1);
		lua_pop(L, 1);

		lua_getfield(L, LUA_REGISTRYINDEX, root == ROOT_LOCALE ? REG_LOCALE : REG_GAMEFORGE);
		lua_rawgeti(L, -1, (lua_Integer) lang + 1);
		if (!lua_istable(L, -1))
		{
			lua_pop(L, 1);
			lua_getfield(L, LUA_REGISTRYINDEX, root == ROOT_LOCALE ? REG_BASE_LOCALE : REG_BASE_GAMEFORGE);
		}

		const lua_Integer nKeys = (lua_Integer) lua_rawlen(L, path);
		bool bOk = true;
		for (lua_Integer i = 2; i <= nKeys; ++i)
		{
			if (!lua_istable(L, -1))
			{
				bOk = false;
				break;
			}
			lua_rawgeti(L, path, i);
			lua_gettable(L, -2);	// mit Rueckfall (Metatabelle) auf Englisch
			lua_remove(L, -2);
		}

		if (bOk && lua_type(L, -1) == LUA_TSTRING)
		{
			size_t outLen = 0;
			const char* s = lua_tolstring(L, -1, &outLen);
			rstOut.assign(s, outLen);
		}
		else
			bOk = false;

		lua_settop(L, top);
		return bOk;
	}

	bool TranslateString(lua_State* L, const char* c_pszText, size_t len, locale_text::LangId lang, std::string& rstOut, int depth)
	{
		if (LookupKnown(L, c_pszText, len, lang, rstOut))
			return true;

		if (depth >= TRANSLATE_DEPTH_MAX)
			return false;

		const SFormatRecord* pRec = FindRecord(c_pszText);
		if (!pRec)
			return false;

		// Kopie: verschachtelte Aufrufe veraendern den Ring nicht, aber sicher ist sicher
		const SFormatRecord rec = *pRec;

		std::string stFormat;
		if (!LookupKnown(L, rec.stFormat.data(), rec.stFormat.size(), lang, stFormat))
			return false;

		const int top = lua_gettop(L);
		lua_getfield(L, LUA_REGISTRYINDEX, REG_FORMAT);
		lua_pushlstring(L, stFormat.data(), stFormat.size());
		for (const SArg& a : rec.vecArgs)
		{
			if (std::holds_alternative<lua_Integer>(a.v))
				lua_pushinteger(L, std::get<lua_Integer>(a.v));
			else if (std::holds_alternative<lua_Number>(a.v))
				lua_pushnumber(L, std::get<lua_Number>(a.v));
			else if (std::holds_alternative<bool>(a.v))
				lua_pushboolean(L, std::get<bool>(a.v));
			else if (std::holds_alternative<std::string>(a.v))
			{
				const std::string& s = std::get<std::string>(a.v);
				std::string stArg;
				if (TranslateString(L, s.data(), s.size(), lang, stArg, depth + 1))
					lua_pushlstring(L, stArg.data(), stArg.size());
				else
					lua_pushlstring(L, s.data(), s.size());
			}
			else
				lua_pushnil(L);
		}

		bool bOk = false;
		if (lua_pcall(L, (int) rec.vecArgs.size() + 1, 1, 0) == LUA_OK && lua_type(L, -1) == LUA_TSTRING)
		{
			size_t outLen = 0;
			const char* s = lua_tolstring(L, -1, &outLen);
			rstOut.assign(s, outLen);
			bOk = true;
		}
		else
			sys_err("QUEST_LANGUAGE: string.format for %s failed: %s", locale_text::GetLanguageCode(lang), lua_tostring(L, -1) ? lua_tostring(L, -1) : "?");

		lua_settop(L, top);
		return bOk;
	}

	bool IsRecognized(lua_State* L, const char* c_pszText)
	{
		const int top = lua_gettop(L);
		lua_pushstring(L, c_pszText);
		const bool bKnown = IsKnownText(L, -1);
		lua_settop(L, top);
		return bKnown || FindRecord(c_pszText) != NULL;
	}

	// wie notice_multiline in questlib.lua (Zeilen an "[ENTER]"; ein letztes Zeichen allein
	// nach dem letzten [ENTER] faellt dort weg - gleiches Verhalten)
	void SplitLikeQuestlib(const std::string& s, std::vector<std::string>& out)
	{
		const std::string stEnter = "[ENTER]";
		size_t p = 0;	// Lua-Index p (1-basiert, 0 = Anfang)
		size_t searchFrom = 0;
		while (true)
		{
			const size_t pos = s.find(stEnter, searchFrom);
			if (pos == std::string::npos)
			{
				if (s.size() > p)
					out.push_back(s.substr(p == 0 ? 0 : p - 1));
				break;
			}
			const size_t start = (p == 0 ? 0 : p - 1);
			out.push_back(pos > start ? s.substr(start, pos - start) : std::string());
			p = pos + 1 + 7;	// Lua: p = i + 7 mit i = pos + 1
			searchFrom = pos + 1;
		}
	}

	int lua_multilang_lines(lua_State* L)
	{
		if (lua_type(L, 1) != LUA_TSTRING || !IsActive())
		{
			lua_pushnil(L);
			return 1;
		}

		std::vector<std::string> vecLines;
		if (!MultiLines(L, lua_tostring(L, 1), vecLines))
		{
			lua_pushnil(L);
			return 1;
		}

		lua_createtable(L, (int) vecLines.size(), 0);
		for (size_t i = 0; i < vecLines.size(); ++i)
		{
			lua_pushlstring(L, vecLines[i].data(), vecLines[i].size());
			lua_rawseti(L, -2, (lua_Integer) i + 1);
		}
		return 1;
	}

	bool DoFile(lua_State* L, const std::string& c_rstFile)
	{
		return m2lua_dofile(L, c_rstFile.c_str()) == 0;
	}
}

	bool IsActive()
	{
		return s_bActive;
	}

	size_t GetTableCount()
	{
		return s_uiTableCount;
	}

	locale_text::LangId GetTextLanguage()
	{
		if (s_iForced >= 0)
			return (locale_text::LangId) s_iForced;

		LPCHARACTER ch = CQuestManager::instance().GetCurrentCharacterPtr();
		if (ch && ch->IsPC())
			return ch->GetLanguage();

		return locale_text::GetCurrentLanguage();
	}

	ScopedTextLanguage::ScopedTextLanguage(locale_text::LangId lang) : m_iPrev(s_iForced)
	{
		s_iForced = lang;
	}

	ScopedTextLanguage::~ScopedTextLanguage()
	{
		s_iForced = m_iPrev;
	}

	bool Load(lua_State* L, const std::string& c_rstTranslateFile, const std::string& c_rstQuestLocaleFile)
	{
		s_bActive = false;
		s_uiTableCount = 0;
		s_iForced = -1;
		s_vecRing.clear();
		s_uiRingNext = 0;
		s_uiLoadAccess = 0;

		lua_register(L, "multilang_lines", lua_multilang_lines);

		const size_t uiLanguages = locale_text::GetLanguageCount();

		if (c_rstTranslateFile.empty() || uiLanguages <= 1)
		{
			// wie vor [F-04b]: eine translate.lua, eine locale.lua
			if (!c_rstTranslateFile.empty())
			{
				const bool bOk = DoFile(L, c_rstTranslateFile);
				sys_log(0, "LoadTranslate(%s), returns %d", c_rstTranslateFile.c_str(), bOk ? 0 : 1);
				if (!bOk)
				{
					sys_err("LOAD_TRANSLATE_ERROR(%s)", c_rstTranslateFile.c_str());
					return false;
				}
			}

			const bool bOk = DoFile(L, c_rstQuestLocaleFile);
			sys_log(0, "LoadQuestLocale(%s), returns %d", c_rstQuestLocaleFile.c_str(), bOk ? 0 : 1);
			if (!bOk)
			{
				sys_err("LoadQuestLocale(%s) FAILURE", c_rstQuestLocaleFile.c_str());
				return false;
			}
			return true;
		}

		const int top = lua_gettop(L);
		lua_gc(L, LUA_GCCOLLECT);
		const int kbStart = lua_gc(L, LUA_GCCOUNT);

		// 1. translate.lua = Basis (Sprache en, Rueckfall)
		{
			const bool bOk = DoFile(L, c_rstTranslateFile);
			sys_log(0, "LoadTranslate(%s), returns %d", c_rstTranslateFile.c_str(), bOk ? 0 : 1);
			lua_getglobal(L, "gameforge");
			if (!bOk || !lua_istable(L, -1))
			{
				sys_err("LOAD_TRANSLATE_ERROR(%s)", c_rstTranslateFile.c_str());
				lua_settop(L, top);
				return false;
			}
			lua_setfield(L, LUA_REGISTRYINDEX, REG_BASE_GAMEFORGE);
		}

		const std::filesystem::path translateDir = std::filesystem::path(c_rstTranslateFile).parent_path();

		// 2. translate_<xx>.lua je weiterer Sprache
		lua_createtable(L, (int) uiLanguages, 0);
		const int gfLangs = lua_gettop(L);
		lua_getfield(L, LUA_REGISTRYINDEX, REG_BASE_GAMEFORGE);
		const int gfBase = lua_gettop(L);

		for (size_t i = 0; i < uiLanguages; ++i)
		{
			const char* c_pszCode = locale_text::GetLanguageCode((locale_text::LangId) i);
			if (!strcmp(c_pszCode, "en"))
			{
				lua_pushvalue(L, gfBase);
				lua_rawseti(L, gfLangs, (lua_Integer) i + 1);
				++s_uiTableCount;
				sys_log(0, "QUEST_LANGUAGE: en: %s (%zu texts)", c_rstTranslateFile.c_str(), CountStrings(L, gfBase, 0));
				continue;
			}

			const std::string stFile = (translateDir / (std::string("translate_") + c_pszCode + ".lua")).string();
			if (!std::filesystem::exists(stFile))
			{
				sys_err("QUEST_LANGUAGE: %s: %s not found, quests use English", c_pszCode, stFile.c_str());
				continue;
			}

			lua_pushnil(L);
			lua_setglobal(L, "gameforge");
			const bool bOk = DoFile(L, stFile);
			lua_getglobal(L, "gameforge");
			if (!bOk || !lua_istable(L, -1))
			{
				sys_err("QUEST_LANGUAGE: %s: %s could not be loaded, quests use English", c_pszCode, stFile.c_str());
				lua_pop(L, 1);
				continue;
			}

			LinkFallback(L, -1, gfBase, 0);
			sys_log(0, "QUEST_LANGUAGE: %s: %s (%zu texts, missing ones in English)", c_pszCode, stFile.c_str(), CountStrings(L, -1, 0));
			lua_rawseti(L, gfLangs, (lua_Integer) i + 1);
			++s_uiTableCount;
		}

		lua_pushvalue(L, gfLangs);
		lua_setfield(L, LUA_REGISTRYINDEX, REG_GAMEFORGE);

		// 3. quest/locale.lua je Sprache (setzt locale.* aus gameforge zusammen)
		lua_createtable(L, (int) uiLanguages, 0);
		const int locLangs = lua_gettop(L);
		{
			lua_pushvalue(L, gfBase);
			lua_setglobal(L, "gameforge");
			const bool bOk = DoFile(L, c_rstQuestLocaleFile);
			sys_log(0, "LoadQuestLocale(%s), returns %d", c_rstQuestLocaleFile.c_str(), bOk ? 0 : 1);
			lua_getglobal(L, "locale");
			if (!bOk || !lua_istable(L, -1))
			{
				sys_err("LoadQuestLocale(%s) FAILURE", c_rstQuestLocaleFile.c_str());
				lua_settop(L, top);
				return false;
			}
			lua_setfield(L, LUA_REGISTRYINDEX, REG_BASE_LOCALE);
		}

		for (size_t i = 0; i < uiLanguages; ++i)
		{
			lua_rawgeti(L, gfLangs, (lua_Integer) i + 1);
			if (!lua_istable(L, -1))
			{
				lua_pop(L, 1);
				continue;
			}

			if (lua_rawequal(L, -1, gfBase))
			{
				lua_pop(L, 1);
				lua_getfield(L, LUA_REGISTRYINDEX, REG_BASE_LOCALE);
				lua_rawseti(L, locLangs, (lua_Integer) i + 1);
				continue;
			}

			lua_setglobal(L, "gameforge");
			lua_pushnil(L);
			lua_setglobal(L, "locale");
			const bool bOk = DoFile(L, c_rstQuestLocaleFile);
			lua_getglobal(L, "locale");
			if (!bOk || !lua_istable(L, -1))
			{
				sys_err("QUEST_LANGUAGE: %s: %s failed, locale.* in English", locale_text::GetLanguageCode((locale_text::LangId) i), c_rstQuestLocaleFile.c_str());
				lua_pop(L, 1);
				continue;
			}
			lua_rawseti(L, locLangs, (lua_Integer) i + 1);
		}

		lua_pushvalue(L, locLangs);
		lua_setfield(L, LUA_REGISTRYINDEX, REG_LOCALE);

		if (s_uiTableCount <= 1)
		{
			// nur Englisch vorhanden: Globale wie vor [F-04b]
			lua_pushvalue(L, gfBase);
			lua_setglobal(L, "gameforge");
			lua_getfield(L, LUA_REGISTRYINDEX, REG_BASE_LOCALE);
			lua_setglobal(L, "locale");
			lua_settop(L, top);
			sys_log(0, "QUEST_LANGUAGE: only one language with quest texts, multi-language quests off");
			return true;
		}

		// 4. Ruecksuche Text -> Pfad (fuer Texte an viele Spieler)
		lua_gc(L, LUA_GCCOLLECT);
		const int kbIndex = lua_gc(L, LUA_GCCOUNT);
		lua_newtable(L);
		const int rev = lua_gettop(L);
		{
			std::vector<int> vecPath;
			CollectReverse(L, gfBase, rev, ROOT_GAMEFORGE, vecPath, 0);
			for (size_t i = 0; i < uiLanguages; ++i)
			{
				lua_rawgeti(L, gfLangs, (lua_Integer) i + 1);
				if (lua_istable(L, -1) && !lua_rawequal(L, -1, gfBase))
					CollectReverse(L, -1, rev, ROOT_GAMEFORGE, vecPath, 0);
				lua_pop(L, 1);
			}
			lua_getfield(L, LUA_REGISTRYINDEX, REG_BASE_LOCALE);
			const int locBase = lua_gettop(L);
			CollectReverse(L, locBase, rev, ROOT_LOCALE, vecPath, 0);
			for (size_t i = 0; i < uiLanguages; ++i)
			{
				lua_rawgeti(L, locLangs, (lua_Integer) i + 1);
				if (lua_istable(L, -1) && !lua_rawequal(L, -1, locBase))
					CollectReverse(L, -1, rev, ROOT_LOCALE, vecPath, 0);
				lua_pop(L, 1);
			}
			lua_pop(L, 1);
		}
		size_t uiRev = 0;
		lua_pushnil(L);
		while (lua_next(L, rev))
		{
			++uiRev;
			lua_pop(L, 1);
		}
		lua_pushvalue(L, rev);
		lua_setfield(L, LUA_REGISTRYINDEX, REG_REVERSE);
		lua_gc(L, LUA_GCCOLLECT);
		const int kbEnd = lua_gc(L, LUA_GCCOUNT);

		// 5. string.format merken (Lua-5.0-Schicht bleibt darunter)
		lua_getglobal(L, "string");
		lua_getfield(L, -1, "format");
		lua_pushvalue(L, -1);
		lua_setfield(L, LUA_REGISTRYINDEX, REG_FORMAT);
		lua_pushcclosure(L, TrackedFormat, 1);
		lua_setfield(L, -2, "format");
		lua_pop(L, 1);

		// 6. Stellvertreter fuer gameforge und locale
		InstallProxy(L, "gameforge", REG_GAMEFORGE, REG_BASE_GAMEFORGE);
		InstallProxy(L, "locale", REG_LOCALE, REG_BASE_LOCALE);

		lua_settop(L, top);
		s_bActive = true;
		s_bLoading = true;

		std::string stCodes;
		for (size_t i = 0; i < uiLanguages; ++i)
		{
			if (!stCodes.empty())
				stCodes += ' ';
			stCodes += locale_text::GetLanguageCode((locale_text::LangId) i);
		}
		sys_log(0, "QUEST_LANGUAGE: quest texts per player language (%s), %zu translate tables, reverse index %zu texts; Lua memory %d KB for all texts (index %d KB)",
				stCodes.c_str(), s_uiTableCount, uiRev, kbEnd - kbStart, kbEnd - kbIndex);
		return true;
	}

	void EndLoad(lua_State* L)
	{
		if (s_bLoading && s_uiLoadAccess)
			sys_log(0, "QUEST_LANGUAGE: %u gameforge/locale accesses while loading quest states (evaluated in %s)",
					s_uiLoadAccess, locale_text::GetLanguageCode(locale_text::GetDefaultLanguage()));
		s_bLoading = false;
	}

	std::string ToMulti(lua_State* L, const char* c_pszText)
	{
		if (!c_pszText)
			return std::string();

		if (!s_bActive || !*c_pszText || locale_text::IsMulti(c_pszText) || !IsRecognized(L, c_pszText))
			return c_pszText;

		const std::string stText(c_pszText);
		return locale_text::BuildAll([&]()
		{
			std::string stOut;
			if (TranslateString(L, stText.data(), stText.size(), locale_text::GetCurrentLanguage(), stOut, 0))
				return stOut;
			return stText;
		});
	}

	bool MultiLines(lua_State* L, const char* c_pszText, std::vector<std::string>& rvecLines)
	{
		rvecLines.clear();

		if (!s_bActive || !c_pszText || !*c_pszText || !IsRecognized(L, c_pszText))
			return false;

		const std::string stText(c_pszText);
		const size_t uiLanguages = locale_text::GetLanguageCount();
		std::vector<std::vector<std::string>> vecByLang(uiLanguages);
		size_t uiMax = 0;
		for (size_t i = 0; i < uiLanguages; ++i)
		{
			std::string stOut;
			if (!TranslateString(L, stText.data(), stText.size(), (locale_text::LangId) i, stOut, 0))
				stOut = stText;
			SplitLikeQuestlib(stOut, vecByLang[i]);
			uiMax = std::max(uiMax, vecByLang[i].size());
		}

		for (size_t line = 0; line < uiMax; ++line)
		{
			rvecLines.push_back(locale_text::BuildAll([&]()
			{
				const std::vector<std::string>& v = vecByLang[locale_text::GetCurrentLanguage()];
				return line < v.size() ? v[line] : std::string();
			}));
		}
		return true;
	}
}
}
