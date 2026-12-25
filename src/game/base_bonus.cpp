#include "stdafx.h"
#include "constants.h"
#include "base_bonus.h"
#include "char.h"
#include "char_manager.h"
#include "desc.h"
#include "desc_manager.h"
#include "guild.h"
#include "priv_manager.h"
#include "utils.h"
#include "weekend_event.h"

// [2a-21] Grundbonus, Beschreibung in base_bonus.h

int g_aiBaseBonusPct[BASE_BONUS_MAX_NUM] =
{
	BASE_BONUS_DEFAULT_PCT,
	BASE_BONUS_DEFAULT_PCT,
	BASE_BONUS_DEFAULT_PCT,
};

bool BaseBonus_ParseConfigToken(const char* c_pszToken, const char* c_pszValue)
{
	static const char* const s_apszTokens[BASE_BONUS_MAX_NUM] =
	{
		"bonus_exp_pct",
		"bonus_gold_pct",
		"bonus_drop_pct",
	};

	for (int i = 0; i < BASE_BONUS_MAX_NUM; ++i)
	{
		if (strcasecmp(c_pszToken, s_apszTokens[i]) != 0)
			continue;

		int iValue = BASE_BONUS_DEFAULT_PCT;
		str_to_number(iValue, c_pszValue);

		if (iValue < 0 || iValue > BASE_BONUS_MAX_PCT)
		{
			fprintf(stderr, "%s: %d out of range 0..%d, clamped\n", s_apszTokens[i], iValue, BASE_BONUS_MAX_PCT);
			iValue = MINMAX(0, iValue, (int) BASE_BONUS_MAX_PCT);
		}

		g_aiBaseBonusPct[i] = iValue;
		fprintf(stderr, "BONUS_%s_PCT: %d\n", i == BASE_BONUS_EXP ? "EXP" : (i == BASE_BONUS_GOLD ? "GOLD" : "DROP"), iValue);
		return true;
	}

	return false;
}

static BYTE BaseBonus_PrivType(EBaseBonusRate eRate)
{
	switch (eRate)
	{
		case BASE_BONUS_EXP:	return PRIV_EXP_PCT;
		case BASE_BONUS_GOLD:	return PRIV_GOLD_DROP;
		case BASE_BONUS_DROP:	return PRIV_ITEM_DROP;
		default:				return PRIV_NONE;
	}
}

// Event-Flag-Rate in Prozent (100 = normal), wie bisher je Spieler (Premium-Variante "_buyer")
static int BaseBonus_EventRate(LPCHARACTER ch, EBaseBonusRate eRate)
{
	switch (eRate)
	{
		case BASE_BONUS_EXP:	return CHARACTER_MANAGER::instance().GetMobExpRate(ch);
		case BASE_BONUS_GOLD:	return CHARACTER_MANAGER::instance().GetMobGoldDropRate(ch);
		case BASE_BONUS_DROP:	return CHARACTER_MANAGER::instance().GetMobItemRate(ch);
		default:				return 100;
	}
}

int BaseBonus_GetBase(LPCHARACTER ch, EBaseBonusRate eRate)
{
	if (!ch || !ch->IsPC() || eRate < 0 || eRate >= BASE_BONUS_MAX_NUM)
		return 0;

	return g_aiBaseBonusPct[eRate];
}

int BaseBonus_GetSum(LPCHARACTER ch, EBaseBonusRate eRate)
{
	if (eRate < 0 || eRate >= BASE_BONUS_MAX_NUM)
		return 100;

	const int iEventRate = BaseBonus_EventRate(ch, eRate);

	// Event-Flag 0 schaltet wie bisher ab (vorher Faktor 0)
	if (iEventRate <= 0)
		return 0;

	int iPriv = 0;

	// priv wie bisher: Yang nur fuer Spieler (RewardGold), EXP/Drop ohne Bedingung
	if (ch && (eRate != BASE_BONUS_GOLD || ch->IsPC()))
		iPriv = CPrivManager::instance().GetPriv(ch, BaseBonus_PrivType(eRate));

	const int iSum = 100 + BaseBonus_GetBase(ch, eRate) + iPriv + (iEventRate - 100);
	return MAX(0, iSum);
}

// Gewinnende priv-Quelle (GetPriv nimmt das Maximum aus Spieler, alle Reiche, eigenes Reich, Gilde)
static void BaseBonus_AppendPriv(LPCHARACTER ch, BYTE bType, const char* c_pszRate, std::string& rstOut)
{
	const int iValue = CPrivManager::instance().GetPriv(ch, bType);

	if (iValue == 0)
		return;

	CPrivManager& rkPriv = CPrivManager::instance();
	const char* pszSrc = "char";
	time_t tEnd = 0;
	int iBest = rkPriv.GetPrivByCharacter(ch->GetPlayerID(), bType);

	CPrivManager::SPrivEmpireData* pAll = rkPriv.GetPrivByEmpireEx(0, bType);
	if (pAll && pAll->m_value > iBest)
	{
		iBest = pAll->m_value;
		pszSrc = "all";
		tEnd = pAll->m_end_time_sec;
	}

	CPrivManager::SPrivEmpireData* pEmp = rkPriv.GetPrivByEmpireEx(ch->GetEmpire(), bType);
	if (pEmp && ch->GetEmpire() != 0 && pEmp->m_value > iBest)
	{
		iBest = pEmp->m_value;
		pszSrc = "empire";
		tEnd = pEmp->m_end_time_sec;
	}

	if (ch->GetGuild())
	{
		const CPrivManager::SPrivGuildData* pGuild = rkPriv.GetPrivByGuildEx(ch->GetGuild()->GetID(), bType);
		if (pGuild && pGuild->value > iBest)
		{
			iBest = pGuild->value;
			pszSrc = "guild";
			tEnd = pGuild->end_time_sec;
		}
	}

	long long llRemain = 0;
	if (tEnd > 0)
		llRemain = MAX(0LL, (long long) (tEnd - get_global_time()));

	char szBuf[64];
	snprintf(szBuf, sizeof(szBuf), "%s%s:%s:%d:%lld", rstOut.empty() ? "" : ",", c_pszRate, pszSrc, iValue, llRemain);
	rstOut += szBuf;
}

static void BaseBonus_AppendFlag(int iRate, const char* c_pszRate, std::string& rstOut)
{
	if (iRate == 100)
		return;

	char szBuf[64];
	snprintf(szBuf, sizeof(szBuf), "%s%s:flag:%d:0", rstOut.empty() ? "" : ",", c_pszRate, iRate - 100);
	rstOut += szBuf;
}

std::string BaseBonus_BuildInfo(LPCHARACTER ch)
{
	std::string stEvents;

	BaseBonus_AppendPriv(ch, PRIV_EXP_PCT, "exp", stEvents);
	BaseBonus_AppendPriv(ch, PRIV_GOLD_DROP, "gold", stEvents);
	BaseBonus_AppendPriv(ch, PRIV_ITEM_DROP, "drop", stEvents);
	BaseBonus_AppendPriv(ch, PRIV_GOLD10_DROP, "gold10", stEvents);

	BaseBonus_AppendFlag(CHARACTER_MANAGER::instance().GetMobExpRate(ch), "exp", stEvents);
	BaseBonus_AppendFlag(CHARACTER_MANAGER::instance().GetMobGoldDropRate(ch), "gold", stEvents);
	BaseBonus_AppendFlag(CHARACTER_MANAGER::instance().GetMobItemRate(ch), "drop", stEvents);
	BaseBonus_AppendFlag(CHARACTER_MANAGER::instance().GetMobGoldAmountRate(ch), "goldamt", stEvents);

	// [F-08] laufende Wochenend-Phase ("wkdrop:<typ>:<prozent>:<rest_s>")
	WeekendEvent_AppendInfo(stEvents);

	char szBuf[64];
	snprintf(szBuf, sizeof(szBuf), "BonusInfo %d %d %d ",
			BaseBonus_GetBase(ch, BASE_BONUS_EXP),
			BaseBonus_GetBase(ch, BASE_BONUS_GOLD),
			BaseBonus_GetBase(ch, BASE_BONUS_DROP));

	// hoechstens 9 Eintraege a <= 30 Zeichen -> weit unter CHAT_MAX_LEN (512)
	return std::string(szBuf) + (stEvents.empty() ? std::string("-") : stEvents);
}

void BaseBonus_SendInfo(LPCHARACTER ch)
{
	if (!ch || !ch->IsPC() || !ch->GetDesc() || !ch->GetDesc()->IsPhase(PHASE_GAME))
		return;

	const std::string stInfo = BaseBonus_BuildInfo(ch);
	ch->ChatPacket(CHAT_TYPE_COMMAND, "%s", stInfo.c_str());
}

void BaseBonus_BroadcastInfo()
{
	const DESC_MANAGER::DESC_SET& c_rkSet = DESC_MANAGER::instance().GetClientSet();

	for (DESC_MANAGER::DESC_SET::const_iterator it = c_rkSet.begin(); it != c_rkSet.end(); ++it)
		BaseBonus_SendInfo((*it)->GetCharacter());
}

void BaseBonus_SendInfoByPID(DWORD dwPID)
{
	BaseBonus_SendInfo(CHARACTER_MANAGER::instance().FindByPID(dwPID));
}

bool BaseBonus_IsRateEventFlag(const std::string& c_rstFlagName)
{
	static const char* const s_apszFlags[] =
	{
		"mob_exp", "mob_exp_buyer",
		"mob_item", "mob_item_buyer",
		"mob_gold", "mob_gold_buyer",
		"mob_gold_pct", "mob_gold_pct_buyer",
	};

	for (const char* pszFlag : s_apszFlags)
		if (c_rstFlagName == pszFlag)
			return true;

	return false;
}
