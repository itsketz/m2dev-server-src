
#include "stdafx.h"

#include <sstream>

#include "questmanager.h"
#include "questlua.h"
#include "config.h"
#include "desc.h"
#include "char.h"
#include "char_manager.h"
#include "buffer_manager.h"
#include "db.h"
#include "xmas_event.h"
#include "locale_service.h"
#include "regen.h"
#include "affect.h"
#include "guild.h"
#include "guild_manager.h"
#include "sectree_manager.h"
#include "quest_language.h"

#include <filesystem>
#include "common/perf.h"

#undef sys_err
#define sys_err(fmt, ...) quest::CQuestManager::instance().QuestError(std::source_location::current(), fmt __VA_OPT__(, __VA_ARGS__))

namespace quest
{
	using namespace std;

	string ScriptToString(const string& str)
	{
		lua_State* L = CQuestManager::instance().GetLuaState();
		int x = lua_gettop(L);

		int errcode = m2lua_dobuffer(L, ("return "+str).c_str(), str.size()+7, "ScriptToString");
		string retstr;
		if (!errcode)
		{
			if (lua_isstring(L,-1))
				retstr = m2lua_tostring(L, -1);
		}
		else
		{
			sys_err("LUA ScriptRunError (code:%d src:[%s])", errcode, str.c_str());
		}
		lua_settop(L,x);
		return retstr;
	}

	void FSetWarpLocation::operator() (LPCHARACTER ch)
	{
		if (ch->IsPC())
		{
			ch->SetWarpLocation (map_index, x, y);
		}
	}

	void FSetQuestFlag::operator() (LPCHARACTER ch)
	{
		if (!ch->IsPC())
			return;

		PC * pPC = CQuestManager::instance().GetPCForce(ch->GetPlayerID());

		if (pPC)
			pPC->SetFlag(flagname, value);
	}

	bool FPartyCheckFlagLt::operator() (LPCHARACTER ch)
	{
		if (!ch->IsPC())
			return false;

		PC * pPC = CQuestManager::instance().GetPCForce(ch->GetPlayerID());
		bool returnBool = false;
		if (pPC)
		{
			int flagValue = pPC->GetFlag(flagname);
			if (value > flagValue)
				returnBool = true;
			else
				returnBool = false;
		}

		return returnBool;
	}

	FPartyChat::FPartyChat(int ChatType, const char* str) : iChatType(ChatType), str(str)
	{
	}

	void FPartyChat::operator() (LPCHARACTER ch)
	{
		ch->ChatPacket(iChatType, "%s", str);
	}

	void FPartyClearReady::operator() (LPCHARACTER ch)
	{
		ch->RemoveAffect(AFFECT_DUNGEON_READY);
	}

	void FSendPacket::operator() (LPENTITY ent)
	{
		if (ent->IsType(ENTITY_CHARACTER))
		{
			LPCHARACTER ch = (LPCHARACTER) ent;

			if (ch->GetDesc())
			{
				ch->GetDesc()->Packet(buf.read_peek(), buf.size());
			}
		}
	}

	void SendScriptByLanguage(LPCHARACTER ch, BYTE bSkin, const std::string& c_rstText, const std::string& c_rstSuffix)
	{
		if (!ch || !ch->GetDesc())
			return;

		std::string stScript(locale_text::Select(c_rstText.c_str(), ch->GetLanguage()));
		stScript += c_rstSuffix;

		struct ::packet_script packet_script;
		packet_script.header = GC::SCRIPT;
		packet_script.skin = bSkin;
		packet_script.src_size = (uint16_t) stScript.size();
		packet_script.length = (uint16_t) (packet_script.src_size + sizeof(struct packet_script));

		TEMP_BUFFER buf;
		buf.write(&packet_script, sizeof(struct packet_script));
		buf.write(stScript.data(), (int) stScript.size());
		ch->GetDesc()->Packet(buf.read_peek(), buf.size());
	}

	void FSendScriptByLanguage::operator() (LPENTITY ent)
	{
		if (ent->IsType(ENTITY_CHARACTER))
			SendScriptByLanguage((LPCHARACTER) ent, bSkin, stText, stSuffix);
	}

	void FSendPacketToEmpire::operator() (LPENTITY ent)
	{
		if (ent->IsType(ENTITY_CHARACTER))
		{
			LPCHARACTER ch = (LPCHARACTER) ent;

			if (ch->GetDesc())
			{
				if (ch->GetEmpire() == bEmpire)
					ch->GetDesc()->Packet(buf.read_peek(), buf.size());
			}
		}
	}

	void FWarpEmpire::operator() (LPENTITY ent)
	{
		if (ent->IsType(ENTITY_CHARACTER))
		{
			LPCHARACTER ch = (LPCHARACTER) ent;

			if (ch->IsPC() && ch->GetEmpire() == m_bEmpire)
			{
				ch->WarpSet(m_x, m_y, m_lMapIndexTo);
			}
		}
	}

	FBuildLuaGuildWarList::FBuildLuaGuildWarList(lua_State * lua_state) : L(lua_state), m_count(1)
	{
		lua_newtable(lua_state);
	}

	void FBuildLuaGuildWarList::operator() (DWORD g1, DWORD g2)
	{
		CGuild* g = CGuildManager::instance().FindGuild(g1);

		if (!g)
			return;

		if (g->GetGuildWarType(g2) == GUILD_WAR_TYPE_FIELD)
			return;

		if (g->GetGuildWarState(g2) != GUILD_WAR_ON_WAR)
			return;

		lua_newtable(L);
		m2lua_pushnumber(L, g1);
		lua_rawseti(L, -2, 1);
		m2lua_pushnumber(L, g2);
		lua_rawseti(L, -2, 2);
		lua_rawseti(L, -2, m_count++);
	}

	bool IsScriptTrue(const char* code, int size)
	{
		if (size==0)
			return true;

		lua_State* L = CQuestManager::instance().GetLuaState();
		int x = lua_gettop(L);
		int errcode = m2lua_dobuffer(L, code, size, "IsScriptTrue");
		int bStart = lua_toboolean(L, -1);
		if (errcode)
		{
			char buf[100];
			snprintf(buf, sizeof(buf), "LUA ScriptRunError (code:%%d src:[%%%ds])", size);
			sys_err(buf, errcode, code);
		}
		lua_settop(L,x);
		return bStart != 0;
	}

	void combine_lua_string(lua_State * L, ostringstream & s)
	{
		char buf[32];

		int n = lua_gettop(L);
		int i;

		for (i = 1; i <= n; ++i)
		{
			if (lua_isstring(L,i))
				//printf("%s\n",m2lua_tostring(L,i));
				s << m2lua_tostring(L, i);
			else if (lua_isnumber(L, i))
			{
				snprintf(buf, sizeof(buf), "%.14g\n", lua_tonumber(L,i));
				s << buf;
			}
		}
	}

	int highscore_show(lua_State* L)
	{
		CQuestManager & q = CQuestManager::instance();
		const char * pszBoardName = m2lua_tostring(L, 1);
		DWORD mypid = q.GetCurrentCharacterPtr()->GetPlayerID();
		bool bOrder = (int) lua_tonumber(L, 2) != 0 ? true : false;

		// [2d-18 Durchsicht] Tafelname aus der Quest: maskieren (Spalte board varchar(20))
		if (!pszBoardName)
			pszBoardName = "";
		char szBoard[20 * 2 + 1];
		DBManager::instance().EscapeString(szBoard, sizeof(szBoard), pszBoardName, strnlen(pszBoardName, 20));

		DBManager::instance().ReturnQuery(QID_HIGHSCORE_SHOW, mypid, NULL, 
				"SELECT h.pid, p.name, h.value FROM highscore%s as h, player%s as p WHERE h.board = '%s' AND h.pid = p.id ORDER BY h.value %s LIMIT 10",
				get_table_postfix(), get_table_postfix(), szBoard, bOrder ? "DESC" : "");
		return 0;
	}

	int highscore_register(lua_State* L)
	{
		CQuestManager & q = CQuestManager::instance();

		THighscoreRegisterQueryInfo * qi = M2_NEW THighscoreRegisterQueryInfo;

		const char * pszBoard = m2lua_tostring(L, 1);
		strlcpy(qi->szBoard, pszBoard ? pszBoard : "", sizeof(qi->szBoard));
		qi->dwPID = q.GetCurrentCharacterPtr()->GetPlayerID();
		qi->iValue = (int) lua_tonumber(L, 2);
		qi->bOrder = (int) lua_tonumber(L, 3);

		// [2d-18 Durchsicht] Tafelname aus der Quest: maskieren (auch beim REPLACE in DBManager::AnalyzeReturnQuery)
		char szBoard[sizeof(qi->szBoard) * 2 + 1];
		DBManager::instance().EscapeString(szBoard, sizeof(szBoard), qi->szBoard, strlen(qi->szBoard));

		DBManager::instance().ReturnQuery(QID_HIGHSCORE_REGISTER, qi->dwPID, qi, 
				"SELECT value FROM highscore%s WHERE board='%s' AND pid=%u", get_table_postfix(), szBoard, qi->dwPID);
		return 1;
	}

	// 
	// "member" Lua functions
	//
	int member_chat(lua_State* L)
	{
		ostringstream s;
		combine_lua_string(L, s);
		CQuestManager::Instance().GetCurrentPartyMember()->ChatPacket(CHAT_TYPE_TALKING, "%s", s.str().c_str());
		return 0;
	}

	int member_clear_ready(lua_State* L)
	{
		LPCHARACTER ch = CQuestManager::instance().GetCurrentPartyMember();
		ch->RemoveAffect(AFFECT_DUNGEON_READY);
		return 0;
	}

	int member_set_ready(lua_State* L)
	{
		LPCHARACTER ch = CQuestManager::instance().GetCurrentPartyMember();
		ch->AddAffect(AFFECT_DUNGEON_READY, POINT_NONE, 0, AFF_DUNGEON_READY, 65535, 0, true);
		return 0;
	}

	int mob_spawn(lua_State* L)
	{
		if (!lua_isnumber(L, 1) || !lua_isnumber(L, 2) || !lua_isnumber(L, 3) || !lua_isnumber(L, 4))
		{
			sys_err("invalid argument");
			return 0;
		}

		DWORD mob_vnum = (DWORD)lua_tonumber(L, 1);
		long local_x = (long) lua_tonumber(L, 2)*100;
		long local_y = (long) lua_tonumber(L, 3)*100;
		float radius = (float) lua_tonumber(L, 4)*100;
		bool bAggressive = lua_toboolean(L, 5);
		DWORD count = (lua_isnumber(L, 6))?(DWORD) lua_tonumber(L, 6):1;

		if (count == 0)
			count = 1;
		else if (count > 10)
		{
			sys_err("count bigger than 10");
			count = 10;
		}

		LPCHARACTER ch = CQuestManager::instance().GetCurrentCharacterPtr();
		LPSECTREE_MAP pMap = SECTREE_MANAGER::instance().GetMap(ch->GetMapIndex());
		if (pMap == NULL) {
			return 0;
		}
		DWORD dwQuestIdx = CQuestManager::instance().GetCurrentPC()->GetCurrentQuestIndex();

		bool ret = false;
		LPCHARACTER mob = NULL;

		while (count--)
		{
			for (int loop = 0; loop < 8; ++loop)
			{
				float angle = number(0, 999) * M_PI * 2 / 1000;
				float r = number(0, 999) * radius / 1000;

				long x = local_x + pMap->m_setting.iBaseX + (long)(r * cos(angle));
				long y = local_y + pMap->m_setting.iBaseY + (long)(r * sin(angle));

				mob = CHARACTER_MANAGER::instance().SpawnMob(mob_vnum, ch->GetMapIndex(), x, y, 0);

				if (mob)
					break;
			}

			if (mob)
			{
				if (bAggressive)
					mob->SetAggressive();

				mob->SetQuestBy(dwQuestIdx);

				if (!ret)
				{
					ret = true;
					m2lua_pushnumber(L, (DWORD) mob->GetVID());
				}
			}
		}

		if (!ret)
			m2lua_pushnumber(L, 0);

		return 1;
	}

	int mob_spawn_group(lua_State* L)
	{
		if (!lua_isnumber(L, 1) || !lua_isnumber(L, 2) || !lua_isnumber(L, 3) || !lua_isnumber(L, 4) || !lua_isnumber(L, 6))
		{
			sys_err("invalid argument");
			m2lua_pushnumber(L, 0);
			return 1;
		}

		DWORD group_vnum = (DWORD)lua_tonumber(L, 1);
		long local_x = (long) lua_tonumber(L, 2) * 100;
		long local_y = (long) lua_tonumber(L, 3) * 100;
		float radius = (float) lua_tonumber(L, 4) * 100;
		bool bAggressive = lua_toboolean(L, 5);
		DWORD count = (DWORD) lua_tonumber(L, 6);

		if (count == 0)
			count = 1;
		else if (count > 10)
		{
			sys_err("count bigger than 10");
			count = 10;
		}

		LPCHARACTER ch = CQuestManager::instance().GetCurrentCharacterPtr();
		LPSECTREE_MAP pMap = SECTREE_MANAGER::instance().GetMap(ch->GetMapIndex());
		if (pMap == NULL) {
			m2lua_pushnumber(L, 0);
			return 1;
		}
		DWORD dwQuestIdx = CQuestManager::instance().GetCurrentPC()->GetCurrentQuestIndex();

		bool ret = false;
		LPCHARACTER mob = NULL;

		while (count--)
		{
			for (int loop = 0; loop < 8; ++loop)
			{
				float angle = number(0, 999) * M_PI * 2 / 1000;
				float r = number(0, 999)*radius/1000;

				long x = local_x + pMap->m_setting.iBaseX + (long)(r * cos(angle));
				long y = local_y + pMap->m_setting.iBaseY + (long)(r * sin(angle));

				mob = CHARACTER_MANAGER::instance().SpawnGroup(group_vnum, ch->GetMapIndex(), x, y, x, y, NULL, bAggressive);

				if (mob)
					break;
			}

			if (mob)
			{
				mob->SetQuestBy(dwQuestIdx);

				if (!ret)
				{
					ret = true;
					m2lua_pushnumber(L, (DWORD) mob->GetVID());
				}
			}
		}

		if (!ret)
			m2lua_pushnumber(L, 0);

		return 1;
	}

	//
	// global Lua functions
	//
	//
	// Registers Lua function table
	//
	void CQuestManager::AddLuaFunctionTable(const char * c_pszName, luaL_Reg * preg)
	{
		lua_newtable(L);

		while ((preg->name))
		{
			lua_pushstring(L, preg->name);
			lua_pushcfunction(L, preg->func);
			lua_rawset(L, -3);
			preg++;
		}

		lua_setglobal(L, c_pszName);
	}

	void CQuestManager::BuildStateIndexToName(const char* questName)
	{
		int x = lua_gettop(L);
		lua_getglobal(L, questName);

		if (lua_isnil(L,-1))
		{
			sys_err("QUEST wrong quest state file for quest %s",questName);
			lua_settop(L,x);
			return;
		}

		// [3c] Rueckwaerts-Eintraege (Index -> Zustandsname) erst nach dem Durchlauf
		// eintragen: neue Schluessel waehrend lua_next sind undefiniert (Lua-Handbuch).
		// Mit Lua 5.0 ging das zufaellig gut; mit Lua 5.5 (zufaelliger Hash-Seed je
		// Start) fehlten einzelne Eintraege, GetQuestStateName lieferte dann NULL.
		std::vector<std::pair<std::string, lua_Number>> entries;

		for (lua_pushnil(L); lua_next(L, -2);)
		{
			if (lua_isstring(L, -2) && lua_isnumber(L, -1))
				entries.emplace_back(lua_tostring(L, -2), lua_tonumber(L, -1));

			lua_pop(L, 1);
		}

		for (const auto& entry : entries)
		{
			m2lua_pushnumber(L, entry.second);
			lua_pushstring(L, entry.first.c_str());
			lua_rawset(L, -3);
		}

		lua_settop(L, x);
	}

	/**
	 * @version 05/06/08	Bang2ni - __get_guildid_byname 스크립트 함수 등록
	 */
	bool CQuestManager::InitializeLua()
	{
		// [3c] Lua 5.5 + Kompatibilitaetsschicht (questlua_compat.cpp);
		// [3c-06] Sandbox: base/coroutine, table, os (nur Zeit), string, math
		PERF_PHASE("InitializeLua");
		size_t perfLibsIdx = perf::PhaseBegin("Lua-Zustand + Funktionstabellen registrieren");
		L = luaL_newstate();

		if (!L || !m2lua_open_libs(L))
		{
			sys_err("LUA_INIT_FAILURE (Lua-Zustand/Kompatibilitaetsschicht)");
			return false;
		}

		RegisterAffectFunctionTable();
		RegisterBuildingFunctionTable();
		RegisterDungeonFunctionTable();
		RegisterGameFunctionTable();
		RegisterGuildFunctionTable();
		RegisterHorseFunctionTable();
#ifdef __PET_SYSTEM__
		RegisterPetFunctionTable();
#endif
		RegisterITEMFunctionTable();
		RegisterMarriageFunctionTable();
		RegisterNPCFunctionTable();
		RegisterPartyFunctionTable();
		RegisterPCFunctionTable();
		RegisterQuestFunctionTable();
		RegisterTargetFunctionTable();
		RegisterArenaFunctionTable();
		RegisterForkedFunctionTable();
		RegisterOXEventFunctionTable();
		RegisterBattleArenaFunctionTable();
		RegisterDanceEventFunctionTable();
		RegisterDragonLairFunctionTable();
		RegisterDragonSoulFunctionTable();

		{
			luaL_Reg member_functions[] = 
			{
				{ "chat",			member_chat		},
				{ "set_ready",			member_set_ready	},
				{ "clear_ready",		member_clear_ready	},
				{ NULL,				NULL			}
			};

			AddLuaFunctionTable("member", member_functions);
		}

		{
			luaL_Reg highscore_functions[] = 
			{
				{ "register",			highscore_register	},
				{ "show",			highscore_show		},
				{ NULL,				NULL			}
			};

			AddLuaFunctionTable("highscore", highscore_functions);
		}

		{
			luaL_Reg mob_functions[] =
			{
				{ "spawn",			mob_spawn		},
				{ "spawn_group",		mob_spawn_group		},
				{ NULL,				NULL			}
			};

			AddLuaFunctionTable("mob", mob_functions);
		}

		//
		// global namespace functions
		//
		RegisterGlobalFunctionTable(L);

		perf::PhaseEnd(perfLibsIdx);

		// LUA_INIT_ERROR_MESSAGE
		const size_t perfScriptsIdx = perf::PhaseBegin("settings.lua, questlib.lua, translate/locale.lua");
		{
			char settingsFileName[256];
			snprintf(settingsFileName, sizeof(settingsFileName), "%s/settings.lua", LocaleService_GetBasePath().c_str());

			int settingsLoadingResult = m2lua_dofile(L, settingsFileName);
			sys_log(0, "LoadSettings(%s), returns %d", settingsFileName, settingsLoadingResult);
			if (settingsLoadingResult != 0)
			{
				sys_err("LOAD_SETTINS_FAILURE(%s)", settingsFileName);
				return false;
			}
		}

		{
			char questlibFileName[256];
			snprintf(questlibFileName, sizeof(questlibFileName), "%s/questlib.lua", LocaleService_GetQuestPath().c_str());

			int questlibLoadingResult = m2lua_dofile(L, questlibFileName);
			sys_log(0, "LoadQuestlib(%s), returns %d", questlibFileName, questlibLoadingResult);
			if (questlibLoadingResult != 0)
			{
				sys_err("LOAD_QUESTLIB_FAILURE(%s)", questlibFileName);
				return false;
			}
		}

		{
			// [F-04b] translate.lua und quest/locale.lua; mit mehreren Sprachen (LOCALE_LANGUAGES) je
			// Sprache eine eigene Tabelle, Auswahl je Spieler (quest_language.h)
			std::string stTranslateFile;
			if (LC_IsEurope())
				stTranslateFile = LocaleService_GetBasePath() + "/translate.lua";

			char questLocaleFileName[256];
			if (LC_IsEurope())
			{
				snprintf(questLocaleFileName, sizeof(questLocaleFileName), "%s/locale.lua", g_stQuestDir.c_str());
			}
			else
			{
				snprintf(questLocaleFileName, sizeof(questLocaleFileName), "%s/locale_%s.lua", g_stQuestDir.c_str(), g_stLocale.c_str());
			}

			if (!lang::Load(L, stTranslateFile, questLocaleFileName))
				return false;
		}
		// END_OF_LUA_INIT_ERROR_MESSAGE

		perf::PhaseEnd(perfScriptsIdx);	// Fehlerpfade oben brechen den Start ab (Phase bleibt dann "laeuft noch")

		PERF_PHASE("Quest-Zustandsdateien (state/*) laden");
		for (itertype(g_setQuestObjectDir) it = g_setQuestObjectDir.begin(); it != g_setQuestObjectDir.end(); ++it)
		{
			std::filesystem::path stateDir = *it;
			stateDir /= "state";

			int iQuestIdx = 0;
			if (std::filesystem::exists(stateDir) && std::filesystem::is_directory(stateDir))
			{
				for (const auto& entry : std::filesystem::directory_iterator(stateDir))
				{
					if (entry.is_regular_file())
					{
						const std::string& filename = entry.path().filename().string();
						if (filename.front() == '.')
							continue;

						RegisterQuest(filename, ++iQuestIdx);
						int ret;
						{
							PERF_SCOPE("boot.quest.state_dofile");
							ret = m2lua_dofile(L, entry.path().string().c_str());
						}
						sys_log(0, "QUEST: loading %s, returns %d", entry.path().string().c_str(), ret);

						BuildStateIndexToName(filename.c_str());
					}
				}
			}
		}

		lang::EndLoad(L); // [F-04b]

		m2lua_seal(L); // [3c-06] ab hier kein dofile mehr

		lua_gc(L, LUA_GCCOLLECT); // [3c] Lua 5.0: lua_setgcthreshold(L, 0) = volle Sammlung

		lua_newtable(L);
		lua_setglobal(L, "__codecache");
		return true;
	}

	void CQuestManager::GotoSelectState(QuestState& qs)
	{
		lua_checkstack(qs.co, 1);

		//int n = lua_gettop(L);
		int n = m2lua_getn(qs.co, -1);
		qs.args = n;
		//cout << "select here (1-" << qs.args << ")" << endl;
		//

		ostringstream os;
		os << "[QUESTION ";

		for (int i=1; i<=n; i++)
		{
			lua_rawgeti(qs.co,-1,i);
			if (lua_isstring(qs.co,-1))
			{
				//printf("%d\t%s\n",i,m2lua_tostring(qs.co,-1));
				if (i != 1)
					os << "|";
				os << i << ";" << m2lua_tostring(qs.co,-1);
			}
			else
			{
				sys_err("SELECT wrong data %s", luaL_typename(qs.co, -1));
				sys_err("here");
			}
			lua_pop(qs.co,1);
		}
		os << "]";


		AddScript(os.str());
		qs.suspend_state = SUSPEND_STATE_SELECT;
		if ( test_server )
			sys_log( 0, "%s", m_strScript.c_str() );
		SendScript();
	}

	EVENTINFO(confirm_timeout_event_info)
	{
		DWORD dwWaitPID;
		DWORD dwReplyPID;

		confirm_timeout_event_info()
		: dwWaitPID( 0 )
		, dwReplyPID( 0 )
		{
		}
	};

	EVENTFUNC(confirm_timeout_event)
	{
		confirm_timeout_event_info * info = dynamic_cast<confirm_timeout_event_info *>(event->info);

		if ( info == NULL )
		{
			sys_err( "confirm_timeout_event> <Factor> Null pointer" );
			return 0;
		}

		LPCHARACTER chWait = CHARACTER_MANAGER::instance().FindByPID(info->dwWaitPID);
		LPCHARACTER chReply = NULL; //CHARACTER_MANAGER::info().FindByPID(info->dwReplyPID);

		if (chReply)
		{
			// 시간 지나면 알아서 닫힘
		}

		if (chWait)
		{
			CQuestManager::instance().Confirm(info->dwWaitPID, CONFIRM_TIMEOUT);
		}

		return 0;
	}

	void CQuestManager::GotoConfirmState(QuestState & qs)
	{
		qs.suspend_state = SUSPEND_STATE_CONFIRM;
		DWORD dwVID = (DWORD) lua_tonumber(qs.co, -3);
		const char* szMsg = m2lua_tostring(qs.co, -2);
		int iTimeout = (int) lua_tonumber(qs.co, -1);

		sys_log(0, "GotoConfirmState vid %u msg '%s', timeout %d", dwVID, szMsg, iTimeout);

		// 1. 상대방에게 확인창 띄움
		// 2. 나에게 확인 기다린다고 표시하는 창 띄움
		// 3. 타임아웃 설정 (타임아웃 되면 상대방 창 닫고 나에게도 창 닫으라고 보냄)

		// 1
		// 상대방이 없는 경우는 그냥 상대방에게 보내지 않는다. 타임아웃에 의해서 넘어가게됨
		LPCHARACTER ch = CHARACTER_MANAGER::instance().Find(dwVID);
		if (ch && ch->IsPC())
		{
			ch->ConfirmWithMsg(szMsg, iTimeout, GetCurrentCharacterPtr()->GetPlayerID());
		}

		// 2
		GetCurrentPC()->SetConfirmWait((ch && ch->IsPC())?ch->GetPlayerID():0);
		ostringstream os;
		os << "[CONFIRM_WAIT timeout;" << iTimeout << "]";
		AddScript(os.str());
		SendScript();

		// 3
		confirm_timeout_event_info* info = AllocEventInfo<confirm_timeout_event_info>();

		info->dwWaitPID = GetCurrentCharacterPtr()->GetPlayerID();
		info->dwReplyPID = (ch && ch->IsPC()) ? ch->GetPlayerID() : 0;

		event_create(confirm_timeout_event, info, PASSES_PER_SEC(iTimeout));
	}

	void CQuestManager::GotoSelectItemState(QuestState& qs)
	{
		qs.suspend_state = SUSPEND_STATE_SELECT_ITEM;
		AddScript("[SELECT_ITEM]");
		SendScript();
	}

	void CQuestManager::GotoInputState(QuestState & qs)
	{
		qs.suspend_state = SUSPEND_STATE_INPUT;
		AddScript("[INPUT]");
		SendScript();

		// 시간 제한을 검
		//event_create(input_timeout_event, dwEI, PASSES_PER_SEC(iTimeout));
	}

	void CQuestManager::GotoPauseState(QuestState & qs)
	{
		qs.suspend_state = SUSPEND_STATE_PAUSE;
		AddScript("[NEXT]");
		SendScript();
	}

	void CQuestManager::GotoEndState(QuestState & qs)
	{
		AddScript("[DONE]");
		SendScript();
	}

	//
	// * OpenState
	//
	// The beginning of script
	// 

	QuestState CQuestManager::OpenState(const string& quest_name, int state_index)
	{
		QuestState qs;
		qs.args=0;
		qs.st = state_index;
		qs.co = lua_newthread(L);
		qs.ico = luaL_ref(L, LUA_REGISTRYINDEX); // [3c] Lua 5.0: lua_ref(L, 1)
		return qs;
	}

	//
	// * RunState
	// 
	// decides script to wait for user input, or finish
	// 
	bool CQuestManager::RunState(QuestState & qs)
	{
		ClearError();

		m_CurrentRunningState = &qs;

		// [3c] Lua 5.5: lua_resume liefert LUA_YIELD (angehalten) bzw. LUA_OK (fertig);
		// Lua 5.0 lieferte in beiden Faellen 0. Vor dem Fortsetzen nach einem yield
		// werden die damals uebergebenen Werte entfernt, nur die qs.args Antwortwerte
		// (Auswahl, Eingabe ...) bleiben stehen (Lua-5.5-Handbuch, lua_resume).
		if (lua_status(qs.co) == LUA_YIELD)
		{
			const int old_values = lua_gettop(qs.co) - qs.args;
			if (old_values > 0)
			{
				lua_rotate(qs.co, 1, -old_values);
				lua_pop(qs.co, old_values);
			}
		}

		int nresults = 0;
		int ret;
		{
			// [5a] Lua-Laufzeit je Fortsetzung (ein Quest-Ablauf = mehrere Fortsetzungen, je Dialogschritt eine)
			perf::Stat* perfQuest = nullptr;
			if (perf::Enabled())
			{
				char szName[160];
				auto itQ = m_mapQuestNameByIndex.find(qs.iIndex);	// ohne Fehlermeldung bei unbekanntem Index
				snprintf(szName, sizeof(szName), "quest.q.%s", itQ != m_mapQuestNameByIndex.end() ? itQ->second.c_str() : "?");
				perfQuest = perf::Get(szName);
			}
			PERF_SCOPE("quest.lua_resume");
			perf::DynScope perfQ(perfQuest);
			// [F-04b] LC_TEXT in Quest-Funktionen in der Sprache des Quest-Charakters (auch bei
			// Quest-Timern und Ereignissen ohne Client-Paket)
			locale_text::ScopedLanguage kLanguageScope(lang::GetTextLanguage());
			ret = lua_resume(qs.co, L, qs.args, &nresults);
		}

		if (ret == LUA_OK)
		{
			// end of quest (Lua 5.0: lua_gettop == 0 nach dem Ende des Skripts)
			GotoEndState(qs);
			return false;
		}

		if (ret == LUA_YIELD)
		{
			const char* what = lua_gettop(qs.co) > 0 ? lua_tostring(qs.co, 1) : NULL;

			if (what && !strcmp(what, "select"))
			{
				GotoSelectState(qs);
				return true;
			}

			if (what && !strcmp(what, "wait"))
			{
				GotoPauseState(qs);
				return true;
			}

			if (what && !strcmp(what, "input"))
			{
				GotoInputState(qs);
				return true;
			}

			if (what && !strcmp(what, "confirm"))
			{
				GotoConfirmState(qs);
				return true;
			}

			if (what && !strcmp(what, "select_item"))
			{
				GotoSelectItemState(qs);
				return true;
			}

			sys_err("LUA_ERROR: unknown yield %s", what ? what : "(none)");
		}
		else
		{
			const char* msg = lua_tostring(qs.co, -1);
			sys_err("LUA_ERROR: %s", msg ? msg : "(error object is not a string)");
		}

		WriteRunningStateToSyserr();
		SetError();

		GotoEndState(qs);
		return false;
	}

	//
	// * CloseState
	//
	// makes script end
	//
	void CQuestManager::CloseState(QuestState& qs)
	{
		if (qs.co)
		{
			//cerr << "ICO "<<qs.ico <<endl;
			luaL_unref(L, LUA_REGISTRYINDEX, qs.ico); // [3c] Lua 5.0: lua_unref
			qs.co = 0;
		}
	}
}
