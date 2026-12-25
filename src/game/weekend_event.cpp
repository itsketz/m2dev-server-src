#include "stdafx.h"
#include "weekend_event.h"
#include "weekend_schedule.h"
#include "base_bonus.h"
#include "char.h"
#include "cmd.h"
#include "config.h"
#include "locale_service.h"
#include "locale_text.h"	// [F-04a]
#include "utils.h"

// [F-08] Wochenend-Events, Beschreibung in weekend_event.h

namespace
{
	// Standardwerte (Projektinhaber 25.12.2026). Listen abgeleitet aus den Spawn-Dateien
	// share/locale/english/map/<karte>/{regen,stone,boss}.txt, group.txt/group_group.txt,
	// mob_proto.txt und den Dungeon-Quests (Doku: DONE "Feature [F-08]").
	const char s_szDefaultDays[] = "fri sat sun";
	const char s_szDefaultPhases[] = "18:00-20:00 fieldboss, 20:00-22:00 dungeonboss, 22:00-24:00 metin";
	const char s_szDefaultTimeZone[] = "berlin";
	// Karten mit Metinsteinen (Typ STONE) in den Spawn-Dateien, ohne Dungeons (66 Daemonenturm, 208 Drachenraum)
	const char s_szDefaultFarmMaps[] = "1 3 21 23 41 43 61 62 63 64 67 68 70 301 302 303 304";
	// Farm-Karten + 65 (Hwang-Tempel: Feldbosse 791/1304, keine Metinsteine)
	const char s_szDefaultFieldBossMaps[] = "1 3 21 23 41 43 61 62 63 64 65 67 68 70 301 302 303 304";
	// Endboss je Dungeon-Quest: 1093 Todesreaper (Daemonenturm), 2598 Azrael (Teufelskatakombe),
	// 2493 Beran-Setaou (Blauer Drache), 2092 Spinnenbaronin (Spinnendungeon 3), 6091 Razador, 6191 Nemere
	const char s_szDefaultDungeonBosses[] = "1093 2598 2493 2092 6091 6191";

	enum { DEFAULT_DROP_MULT = 2, MAX_DROP_MULT = 10 };

	// Rohwerte aus game.txt/CONFIG (CONFIG wird spaeter gelesen und ueberschreibt)
	struct SRawConfig
	{
		std::string stEnabled = "1";
		std::string stDays = s_szDefaultDays;
		std::string stPhases = s_szDefaultPhases;
		std::string stTimeZone = s_szDefaultTimeZone;
		std::string stDropMult = "2";
		std::string stFarmMaps = s_szDefaultFarmMaps;
		std::string stFieldBossMaps = s_szDefaultFieldBossMaps;
		std::string stDungeonBosses = s_szDefaultDungeonBosses;
	};

	SRawConfig s_kRaw;

	bool s_bEnabled = false;	// erst nach erfolgreicher Pruefung in WeekendEvent_Init
	weekend::SSchedule s_kSchedule;
	int s_iDropMult = DEFAULT_DROP_MULT;
	std::set<long> s_setFarmMaps;
	std::set<long> s_setFieldBossMaps;
	std::set<long> s_setDungeonBosses;

	// GM-Steuerung (nur dieser Kern)
	enum EOverride { OVERRIDE_AUTO, OVERRIDE_FORCE, OVERRIDE_OFF };
	EOverride s_eOverride = OVERRIDE_AUTO;
	weekend::EPhaseType s_eForcedType = weekend::PHASE_NONE;
	time_t s_tForcedEnd = 0;

	// Zuletzt angekuendigter Zustand
	weekend::EPhaseType s_eLastType = weekend::PHASE_NONE;
	int s_iLastIndex = -1;
	bool s_bStateKnown = false;
	time_t s_tLastUpdate = 0;

	weekend::SActive GetActive(time_t tNow)
	{
		weekend::SActive active;

		if (s_eOverride == OVERRIDE_OFF)
			return active;

		if (s_eOverride == OVERRIDE_FORCE)
		{
			if (tNow < s_tForcedEnd)
			{
				active.eType = s_eForcedType;
				active.iIndex = 1000 + (int) s_eForcedType;	// eigener Index: Wechsel zu/von Zeitplan erkennbar
				active.llRemainSec = (long long) (s_tForcedEnd - tNow);
				return active;
			}

			// abgelaufen -> wieder Zeitplan
			s_eOverride = OVERRIDE_AUTO;
		}

		if (!s_bEnabled)
			return active;

		return weekend::FindActive(s_kSchedule, tNow);
	}

	const char* GetTargetText(weekend::EPhaseType eType)
	{
		switch (eType)
		{
			case weekend::PHASE_FIELD_BOSS:		return LC_TEXT("field bosses");
			case weekend::PHASE_DUNGEON_BOSS:	return LC_TEXT("dungeon end bosses");
			case weekend::PHASE_METIN:			return LC_TEXT("metin stones on farm maps");
			default:							return "";
		}
	}

	std::string GetDropText()
	{
		if (s_iDropMult == 2)
			return LC_TEXT("Double drop");

		char szBuf[64];
		snprintf(szBuf, sizeof(szBuf), LC_TEXT("%dx drop"), s_iDropMult);
		return szBuf;
	}

	void Announce(bool bStart, const weekend::SActive& c_rkActive, time_t tNow)
	{
		// Ende in der Zeitplan-Zeitzone (Standard deutsche Zeit)
		const weekend::SLocalTime lt = weekend::ToLocal(tNow + (time_t) c_rkActive.llRemainSec, s_kSchedule.eTimeZone);

		// [F-04a] Text je geladener Sprache bauen, jeder Spieler erhaelt seine Fassung
		const std::string stNotice = locale_text::BuildAll([&]()
		{
			char szBuf[CHAT_MAX_LEN + 1];
			// Text getrennt holen (eigene Puffer je Teiltext)
			const std::string stDrop = GetDropText();
			const std::string stTarget = GetTargetText(c_rkActive.eType);

			if (bStart)
				snprintf(szBuf, sizeof(szBuf), LC_TEXT("Weekend event: %s from %s until %02d:%02d!"),
						stDrop.c_str(), stTarget.c_str(), lt.iMinute / 60, lt.iMinute % 60);
			else
				snprintf(szBuf, sizeof(szBuf), LC_TEXT("Weekend event ended: %s from %s."), stDrop.c_str(), stTarget.c_str());

			return std::string(szBuf);
		});

		SendNotice(stNotice.c_str());
		sys_log(0, "WEEKEND_EVENT: %s %s (mult %d, remain %lld s)", bStart ? "start" : "end",
				weekend::GetPhaseTypeName(c_rkActive.eType), s_iDropMult, c_rkActive.llRemainSec);
	}

	// Zustand pruefen, bei Wechsel ankuendigen und Anzeige neu senden
	void Refresh(bool bAnnounce)
	{
		const time_t tNow = get_global_time();
		const weekend::SActive active = GetActive(tNow);

		if (s_bStateKnown && active.eType == s_eLastType && active.iIndex == s_iLastIndex)
			return;

		if (bAnnounce && s_bStateKnown)
		{
			if (s_eLastType != weekend::PHASE_NONE)
			{
				weekend::SActive last;
				last.eType = s_eLastType;
				Announce(false, last, tNow);
			}

			if (active.eType != weekend::PHASE_NONE)
				Announce(true, active, tNow);
		}

		s_eLastType = active.eType;
		s_iLastIndex = active.iIndex;
		s_bStateKnown = true;

		BaseBonus_BroadcastInfo();
	}

	bool ParseAll(std::string& rstError)
	{
		int iEnabled = 1;
		str_to_number(iEnabled, s_kRaw.stEnabled.c_str());

		weekend::SSchedule kSchedule;
		std::string stErr;

		if (!weekend::ParseDays(s_kRaw.stDays, kSchedule.abDays, stErr))
		{
			rstError = "WEEKEND_DAYS: " + stErr;
			return false;
		}

		if (!weekend::ParsePhases(s_kRaw.stPhases, kSchedule.vecPhases, stErr))
		{
			rstError = "WEEKEND_PHASES: " + stErr;
			return false;
		}

		if (!weekend::ParseTimeZone(s_kRaw.stTimeZone, kSchedule.eTimeZone, stErr))
		{
			rstError = "WEEKEND_TIMEZONE: " + stErr;
			return false;
		}

		std::set<long> setMult;
		if (!weekend::ParseNumberList(s_kRaw.stDropMult, 1, MAX_DROP_MULT, setMult, stErr) || setMult.size() != 1)
		{
			rstError = "WEEKEND_DROP_MULT: " + (stErr.empty() ? std::string("genau eine Zahl 1..10 erwartet") : stErr);
			return false;
		}

		std::set<long> setFarm, setField, setBoss;

		if (!weekend::ParseNumberList(s_kRaw.stFarmMaps, 1, 9999, setFarm, stErr))
		{
			rstError = "WEEKEND_FARM_MAP_INDICES: " + stErr;
			return false;
		}

		if (!weekend::ParseNumberList(s_kRaw.stFieldBossMaps, 1, 9999, setField, stErr))
		{
			rstError = "WEEKEND_FIELDBOSS_MAP_INDICES: " + stErr;
			return false;
		}

		if (!weekend::ParseNumberList(s_kRaw.stDungeonBosses, 1, 2147483647L, setBoss, stErr))
		{
			rstError = "WEEKEND_DUNGEON_BOSS_VNUMS: " + stErr;
			return false;
		}

		s_kSchedule = kSchedule;
		s_iDropMult = (int) *setMult.begin();
		s_setFarmMaps.swap(setFarm);
		s_setFieldBossMaps.swap(setField);
		s_setDungeonBosses.swap(setBoss);
		s_bEnabled = iEnabled != 0;
		return true;
	}

	std::string SetToString(const std::set<long>& c_rkSet)
	{
		std::string st;
		for (long l : c_rkSet)
			st += (st.empty() ? "" : " ") + std::to_string(l);
		return st.empty() ? std::string("-") : st;
	}
}

bool WeekendEvent_ParseConfigToken(const char* c_pszToken, const char* c_pszValue)
{
	struct SKey { const char* pszToken; std::string SRawConfig::* pMember; };
	static const SKey s_akKeys[] =
	{
		{ "weekend_events",					&SRawConfig::stEnabled },
		{ "weekend_days",					&SRawConfig::stDays },
		{ "weekend_phases",					&SRawConfig::stPhases },
		{ "weekend_timezone",				&SRawConfig::stTimeZone },
		{ "weekend_drop_mult",				&SRawConfig::stDropMult },
		{ "weekend_farm_map_indices",		&SRawConfig::stFarmMaps },
		{ "weekend_fieldboss_map_indices",	&SRawConfig::stFieldBossMaps },
		{ "weekend_dungeon_boss_vnums",		&SRawConfig::stDungeonBosses },
	};

	for (const SKey& c_rkKey : s_akKeys)
	{
		if (strcasecmp(c_pszToken, c_rkKey.pszToken) != 0)
			continue;

		s_kRaw.*(c_rkKey.pMember) = c_pszValue;
		return true;
	}

	return false;
}

void WeekendEvent_Init()
{
	std::string stError;

	if (!ParseAll(stError))
	{
		s_bEnabled = false;
		sys_err("WEEKEND_EVENT: Konfiguration ungueltig, Wochenend-Events auf diesem Kern AUS - %s", stError.c_str());
		fprintf(stderr, "WEEKEND_EVENT: invalid config, disabled - %s\n", stError.c_str());
		return;
	}

	sys_log(0, "WEEKEND_EVENT: %s days=%s phases=%s tz=%s mult=%d farm=%s fieldboss=%s dungeonboss=%s",
			s_bEnabled ? "on" : "off",
			weekend::DaysToString(s_kSchedule.abDays).c_str(),
			weekend::PhasesToString(s_kSchedule.vecPhases).c_str(),
			s_kRaw.stTimeZone.c_str(), s_iDropMult,
			SetToString(s_setFarmMaps).c_str(), SetToString(s_setFieldBossMaps).c_str(), SetToString(s_setDungeonBosses).c_str());
	fprintf(stderr, "WEEKEND_EVENTS: %s (mult %d)\n", s_bEnabled ? "on" : "off", s_iDropMult);
}

void WeekendEvent_Update()
{
	if (g_bAuthServer)
		return;

	const time_t tNow = get_global_time();
	if (tNow == s_tLastUpdate)
		return;

	s_tLastUpdate = tNow;
	Refresh(true);
}

int WeekendEvent_GetDropRolls(LPCHARACTER pkVictim)
{
	if (!pkVictim || pkVictim->IsPC())
		return 1;

	// Phase zum Zeitpunkt des Kills (nur Rechnung, keine Systemaufrufe)
	const weekend::SActive active = GetActive(get_global_time());

	if (active.eType == weekend::PHASE_NONE)
		return 1;

	const long lVnum = (long) pkVictim->GetRaceNum();
	const long lMapIndex = pkVictim->GetMapIndex();	// Dungeon-Instanzen haben Index >= 10000, nie in den Kartenlisten
	bool bMatch = false;

	switch (active.eType)
	{
		case weekend::PHASE_FIELD_BOSS:
			bMatch = pkVictim->IsMonster() && pkVictim->GetMobRank() >= MOB_RANK_BOSS
				&& s_setDungeonBosses.find(lVnum) == s_setDungeonBosses.end()
				&& s_setFieldBossMaps.find(lMapIndex) != s_setFieldBossMaps.end();
			break;

		case weekend::PHASE_DUNGEON_BOSS:
			bMatch = !pkVictim->IsStone() && s_setDungeonBosses.find(lVnum) != s_setDungeonBosses.end();
			break;

		case weekend::PHASE_METIN:
			bMatch = pkVictim->IsStone() && s_setFarmMaps.find(lMapIndex) != s_setFarmMaps.end();
			break;

		default:
			break;
	}

	if (!bMatch)
		return 1;

	sys_log(0, "WEEKEND_DROP: %s vnum %ld map %ld phase %s rolls %d",
			pkVictim->GetName(), lVnum, lMapIndex, weekend::GetPhaseTypeName(active.eType), s_iDropMult);
	return s_iDropMult;
}

void WeekendEvent_AppendInfo(std::string& rstEvents)
{
	const weekend::SActive active = GetActive(get_global_time());

	if (active.eType == weekend::PHASE_NONE || s_iDropMult <= 1)
		return;

	// Wert = zusaetzliche Wuerfe in Prozent (2 Wuerfe -> +100), alte Clients zeigen "+100%"
	char szBuf[64];
	snprintf(szBuf, sizeof(szBuf), "%swkdrop:%s:%d:%lld", rstEvents.empty() ? "" : ",",
			weekend::GetPhaseTypeName(active.eType), (s_iDropMult - 1) * 100, std::max<long long>(1LL, active.llRemainSec));
	rstEvents += szBuf;
}

void WeekendEvent_Command(LPCHARACTER ch, const char* c_pszArgument)
{
	char szArg1[64] = { 0 };
	char szArg2[64] = { 0 };
	char szArg3[64] = { 0 };
	const char* pszRest = two_arguments(c_pszArgument, szArg1, sizeof(szArg1), szArg2, sizeof(szArg2));
	one_argument(pszRest, szArg3, sizeof(szArg3));

	const time_t tNow = get_global_time();

	if (!*szArg1 || !strcasecmp(szArg1, "status"))
	{
		const weekend::SLocalTime lt = weekend::ToLocal(tNow, s_kSchedule.eTimeZone);
		static const char* const s_apszDays[7] = { "sun", "mon", "tue", "wed", "thu", "fri", "sat" };
		const weekend::SActive active = GetActive(tNow);

		ch->ChatPacket(CHAT_TYPE_INFO, "WEEKEND: config %s, override %s, time %s %02d:%02d:%02d (UTC%+d, %s)",
				s_bEnabled ? "on" : "off",
				s_eOverride == OVERRIDE_AUTO ? "auto" : (s_eOverride == OVERRIDE_OFF ? "off" : "force"),
				s_apszDays[lt.iWeekDay], lt.iMinute / 60, lt.iMinute % 60, lt.iSecond, lt.iUtcOffsetSec / 3600,
				s_kRaw.stTimeZone.c_str());
		ch->ChatPacket(CHAT_TYPE_INFO, "WEEKEND: days %s, mult %d", weekend::DaysToString(s_kSchedule.abDays).c_str(), s_iDropMult);
		ch->ChatPacket(CHAT_TYPE_INFO, "WEEKEND: phases %s", weekend::PhasesToString(s_kSchedule.vecPhases).c_str());
		ch->ChatPacket(CHAT_TYPE_INFO, "WEEKEND: active %s, remain %lld s", weekend::GetPhaseTypeName(active.eType), active.llRemainSec);
		ch->ChatPacket(CHAT_TYPE_INFO, "WEEKEND: lists farm %u, fieldboss %u maps, dungeonboss %u vnums",
				(unsigned) s_setFarmMaps.size(), (unsigned) s_setFieldBossMaps.size(), (unsigned) s_setDungeonBosses.size());
		return;
	}

	if (!strcasecmp(szArg1, "start"))
	{
		const weekend::EPhaseType eType = weekend::ParsePhaseType(szArg2);
		int iMinutes = 60;

		if (*szArg3)
			str_to_number(iMinutes, szArg3);

		if (eType == weekend::PHASE_NONE || iMinutes < 1 || iMinutes > 1440)
		{
			ch->ChatPacket(CHAT_TYPE_INFO, "Usage: weekend start <fieldboss|dungeonboss|metin> [minutes 1..1440, default 60]");
			return;
		}

		s_eOverride = OVERRIDE_FORCE;
		s_eForcedType = eType;
		s_tForcedEnd = tNow + iMinutes * 60;
		Refresh(true);
		ch->ChatPacket(CHAT_TYPE_INFO, "WEEKEND: %s forced for %d min on this core", weekend::GetPhaseTypeName(eType), iMinutes);
		return;
	}

	if (!strcasecmp(szArg1, "stop"))
	{
		s_eOverride = OVERRIDE_OFF;
		Refresh(true);
		ch->ChatPacket(CHAT_TYPE_INFO, "WEEKEND: off on this core until 'weekend auto' or restart");
		return;
	}

	if (!strcasecmp(szArg1, "auto"))
	{
		s_eOverride = OVERRIDE_AUTO;
		Refresh(true);
		ch->ChatPacket(CHAT_TYPE_INFO, "WEEKEND: back to schedule");
		return;
	}

	ch->ChatPacket(CHAT_TYPE_INFO, "Usage: weekend status | start <fieldboss|dungeonboss|metin> [minutes] | stop | auto");
}
