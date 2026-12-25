#pragma once

// [2a-21] Grundbonus fuer alle Spieler (Yang, EXP, Item-Drop), Projektinhaber 24.12.2026.
//
// Konfiguration (conf/game.txt oder CONFIG je Kern, CONFIG gewinnt):
//   BONUS_EXP_PCT: 50     EXP aus Monstern            +50 %
//   BONUS_GOLD_PCT: 50    Yang-Dropchance             +50 %
//   BONUS_DROP_PCT: 50    Item-Dropchance             +50 %
// Standard je 50, 0 = aus, gueltig 0..1000 (wie die priv-Werte).
//
// Rechnung: Grundbonus, priv (Reich/Gilde/Spieler, /priv_empire) und die Event-Flags
// mob_exp / mob_gold_pct / mob_item (Abweichung von 100) werden ADDIERT:
//   Summe = 100 + Grundbonus + priv + (Event-Flag - 100)
// Ist das Event-Flag 0 (bzw. <= 0), bleibt die Summe 0 (Abschalten wie bisher).
// Die uebrigen Quellen (Ringe, Premium, Hochzeit, Mall-Punkte, Stufenabstand ...)
// wirken weiterhin als Faktor auf das Ergebnis.

#include <string>

enum EBaseBonusRate
{
	BASE_BONUS_EXP,
	BASE_BONUS_GOLD,
	BASE_BONUS_DROP,
	BASE_BONUS_MAX_NUM
};

enum
{
	BASE_BONUS_DEFAULT_PCT	= 50,
	BASE_BONUS_MAX_PCT		= 1000,
};

extern int g_aiBaseBonusPct[BASE_BONUS_MAX_NUM];

// CONFIG/game.txt: BONUS_EXP_PCT, BONUS_GOLD_PCT, BONUS_DROP_PCT
bool BaseBonus_ParseConfigToken(const char* c_pszToken, const char* c_pszValue);

// Grundbonus in Prozent (0 fuer Nicht-Spieler)
int BaseBonus_GetBase(LPCHARACTER ch, EBaseBonusRate eRate);

// Summe in Prozent (100 = unveraendert), siehe oben. ch darf kein Spieler sein
// (dann ohne Grundbonus; priv wie bisher: EXP/Drop immer, Yang nur fuer Spieler).
int BaseBonus_GetSum(LPCHARACTER ch, EBaseBonusRate eRate);

// Anzeige im Client (Server-Befehl "BonusInfo", CHAT_TYPE_COMMAND):
//   BonusInfo <exp> <gold> <drop> <events>
// <events> = "-" oder durch Komma getrennte Eintraege <rate>:<quelle>:<wert>:<rest_s>
//   rate   exp | gold | drop | goldamt (Yang-Menge, mob_gold) | gold10 (Yang-Explosion, PRIV_GOLD10_DROP)
//   quelle all (alle Reiche) | empire (eigenes Reich) | guild | char | flag (Event-Flag)
//   [F-08] zusaetzlich rate wkdrop (Wochenend-Event, mehrfacher Drop-Wurf) mit quelle
//          fieldboss | dungeonboss | metin, wert = zusaetzliche Wuerfe in Prozent (2 Wuerfe = 100)
//   wert   Prozent (mit Vorzeichen), rest_s Restsekunden (0 = kein Ende bekannt)
std::string BaseBonus_BuildInfo(LPCHARACTER ch);
void BaseBonus_SendInfo(LPCHARACTER ch);
void BaseBonus_BroadcastInfo();			// alle Spieler dieses Kerns
void BaseBonus_SendInfoByPID(DWORD dwPID);	// nur ein Spieler (Charakter-priv)
bool BaseBonus_IsRateEventFlag(const std::string& c_rstFlagName);
