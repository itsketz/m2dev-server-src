#include "weekend_schedule.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>

// [F-08] Zeitplan der Wochenend-Events, Beschreibung in weekend_schedule.h.
// Bewusst ohne stdafx.h/Spielheader, damit die Datei auch allein (Unit-Test) uebersetzbar ist.

namespace weekend
{
	static const char* const s_apszTypeNames[PHASE_TYPE_MAX] = { "fieldboss", "dungeonboss", "metin" };
	static const char* const s_apszDayNames[7] = { "sun", "mon", "tue", "wed", "thu", "fri", "sat" };
	// deutsche Kurzformen als Alternative (So, Mo, Di, Mi, Do, Fr, Sa)
	static const char* const s_apszDayNamesDe[7] = { "so", "mo", "di", "mi", "do", "fr", "sa" };

	const char* GetPhaseTypeName(EPhaseType eType)
	{
		if (eType < 0 || eType >= PHASE_TYPE_MAX)
			return "none";

		return s_apszTypeNames[eType];
	}

	static std::string ToLower(const std::string& c_rst)
	{
		std::string st(c_rst);
		for (char& c : st)
			c = (char) std::tolower((unsigned char) c);
		return st;
	}

	EPhaseType ParsePhaseType(const std::string& c_rstName)
	{
		const std::string st = ToLower(c_rstName);

		for (int i = 0; i < PHASE_TYPE_MAX; ++i)
			if (st == s_apszTypeNames[i])
				return (EPhaseType) i;

		return PHASE_NONE;
	}

	// Tage seit 1970-01-01 fuer ein Datum des gregorianischen Kalenders (H. Hinnant, days_from_civil)
	static long long DaysFromCivil(long long y, unsigned m, unsigned d)
	{
		y -= m <= 2;
		const long long era = (y >= 0 ? y : y - 399) / 400;
		const unsigned yoe = (unsigned) (y - era * 400);
		const unsigned doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
		const unsigned doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
		return era * 146097 + (long long) doe - 719468;
	}

	static void CivilFromDays(long long z, long long& y, unsigned& m, unsigned& d)
	{
		z += 719468;
		const long long era = (z >= 0 ? z : z - 146096) / 146097;
		const unsigned doe = (unsigned) (z - era * 146097);
		const unsigned yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
		y = (long long) yoe + era * 400;
		const unsigned doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
		const unsigned mp = (5 * doy + 2) / 153;
		d = doy - (153 * mp + 2) / 5 + 1;
		m = mp < 10 ? mp + 3 : mp - 9;
		y += (m <= 2);
	}

	static long long FloorDiv(long long a, long long b)
	{
		long long q = a / b;
		if ((a % b != 0) && ((a < 0) != (b < 0)))
			--q;
		return q;
	}

	static int WeekDayFromDays(long long llDays)
	{
		// 1970-01-01 war ein Donnerstag (4)
		long long w = (llDays + 4) % 7;
		if (w < 0)
			w += 7;
		return (int) w;
	}

	// Zeitpunkt (UTC) des letzten Sonntags im Monat um 01:00 UTC
	static long long LastSundayAt0100Utc(long long llYear, unsigned uMonth)
	{
		const unsigned uNextMonth = uMonth == 12 ? 1 : uMonth + 1;
		const long long llNextYear = uMonth == 12 ? llYear + 1 : llYear;
		const long long llLastDay = DaysFromCivil(llNextYear, uNextMonth, 1) - 1;
		const long long llSunday = llLastDay - WeekDayFromDays(llLastDay);
		return llSunday * 86400LL + 3600LL;
	}

	bool IsBerlinSummerTime(time_t tUtc)
	{
		const long long llT = (long long) tUtc;
		long long y;
		unsigned m, d;
		CivilFromDays(FloorDiv(llT, 86400LL), y, m, d);

		return llT >= LastSundayAt0100Utc(y, 3) && llT < LastSundayAt0100Utc(y, 10);
	}

	SLocalTime ToLocal(time_t tUtc, ETimeZone eTimeZone)
	{
		long long llOffset = 0;

		if (eTimeZone == TZ_BERLIN)
			llOffset = IsBerlinSummerTime(tUtc) ? 7200 : 3600;
		else if (eTimeZone == TZ_LOCAL)
		{
			struct tm tmLocal;
#ifdef _WIN32
			localtime_s(&tmLocal, &tUtc);
#else
			localtime_r(&tUtc, &tmLocal);
#endif
			const long long llLocalAsUtc = DaysFromCivil(tmLocal.tm_year + 1900LL, (unsigned) tmLocal.tm_mon + 1, (unsigned) tmLocal.tm_mday) * 86400LL
				+ tmLocal.tm_hour * 3600LL + tmLocal.tm_min * 60LL + tmLocal.tm_sec;
			llOffset = llLocalAsUtc - (long long) tUtc;
		}

		const long long llLocal = (long long) tUtc + llOffset;
		const long long llDays = FloorDiv(llLocal, 86400LL);
		const long long llSecOfDay = llLocal - llDays * 86400LL;

		SLocalTime lt;
		lt.iWeekDay = WeekDayFromDays(llDays);
		lt.iMinute = (int) (llSecOfDay / 60);
		lt.iSecond = (int) (llSecOfDay % 60);
		lt.iUtcOffsetSec = (int) llOffset;
		return lt;
	}

	// Trennt an Komma, Semikolon und Leerraum
	static std::vector<std::string> SplitList(const std::string& c_rstValue)
	{
		std::vector<std::string> vec;
		std::string stCur;

		for (char c : c_rstValue)
		{
			if (c == ',' || c == ';' || std::isspace((unsigned char) c))
			{
				if (!stCur.empty())
					vec.push_back(stCur);
				stCur.clear();
			}
			else
				stCur += c;
		}

		if (!stCur.empty())
			vec.push_back(stCur);

		return vec;
	}

	bool ParseDays(const std::string& c_rstValue, bool abDays[7], std::string& rstError)
	{
		bool abTmp[7] = { false, false, false, false, false, false, false };
		const std::vector<std::string> vec = SplitList(c_rstValue);

		if (vec.empty())
		{
			rstError = "keine Tage angegeben";
			return false;
		}

		for (const std::string& c_rstTok : vec)
		{
			const std::string st = ToLower(c_rstTok);
			int iDay = -1;

			for (int i = 0; i < 7; ++i)
				if (st == s_apszDayNames[i] || st == s_apszDayNamesDe[i])
					iDay = i;

			if (iDay < 0)
			{
				rstError = "unbekannter Tag '" + c_rstTok + "' (erlaubt: mon tue wed thu fri sat sun bzw. mo di mi do fr sa so)";
				return false;
			}

			abTmp[iDay] = true;
		}

		std::copy(abTmp, abTmp + 7, abDays);
		return true;
	}

	// "HH:MM" -> Minuten; 24:00 nur mit bAllow24
	static bool ParseClock(const std::string& c_rst, bool bAllow24, int& riMin)
	{
		if (c_rst.size() < 4 || c_rst.size() > 5)
			return false;

		const size_t uColon = c_rst.find(':');
		if (uColon == std::string::npos || uColon == 0 || c_rst.size() - uColon != 3)
			return false;

		for (size_t i = 0; i < c_rst.size(); ++i)
			if (i != uColon && !std::isdigit((unsigned char) c_rst[i]))
				return false;

		const int iHour = std::atoi(c_rst.substr(0, uColon).c_str());
		const int iMinute = std::atoi(c_rst.substr(uColon + 1).c_str());

		if (iMinute > 59)
			return false;

		if (iHour == 24 && iMinute == 0 && bAllow24)
		{
			riMin = 1440;
			return true;
		}

		if (iHour > 23)
			return false;

		riMin = iHour * 60 + iMinute;
		return true;
	}

	bool ParsePhases(const std::string& c_rstValue, std::vector<SPhase>& rvecPhases, std::string& rstError)
	{
		// Eintraege mit Komma getrennt, je "HH:MM-HH:MM typ"
		std::vector<SPhase> vec;
		std::string stEntry;
		std::vector<std::string> vecEntries;

		for (char c : c_rstValue)
		{
			if (c == ',' || c == ';')
			{
				vecEntries.push_back(stEntry);
				stEntry.clear();
			}
			else
				stEntry += c;
		}
		vecEntries.push_back(stEntry);

		for (const std::string& c_rstEntry : vecEntries)
		{
			std::vector<std::string> vecTok = SplitList(c_rstEntry);

			if (vecTok.empty())
				continue;

			if (vecTok.size() != 2)
			{
				rstError = "Eintrag '" + c_rstEntry + "': erwartet 'HH:MM-HH:MM typ'";
				return false;
			}

			const size_t uDash = vecTok[0].find('-');
			SPhase phase;

			if (uDash == std::string::npos
					|| !ParseClock(vecTok[0].substr(0, uDash), false, phase.iStartMin)
					|| !ParseClock(vecTok[0].substr(uDash + 1), true, phase.iEndMin))
			{
				rstError = "Eintrag '" + c_rstEntry + "': Zeit '" + vecTok[0] + "' ungueltig (HH:MM-HH:MM, Ende bis 24:00)";
				return false;
			}

			if (phase.iEndMin <= phase.iStartMin)
			{
				rstError = "Eintrag '" + c_rstEntry + "': Ende muss nach dem Beginn liegen (keine Phase ueber Mitternacht)";
				return false;
			}

			phase.eType = ParsePhaseType(vecTok[1]);
			if (phase.eType == PHASE_NONE)
			{
				rstError = "Eintrag '" + c_rstEntry + "': unbekannter Typ '" + vecTok[1] + "' (fieldboss, dungeonboss, metin)";
				return false;
			}

			vec.push_back(phase);
		}

		if (vec.empty())
		{
			rstError = "keine Phase angegeben";
			return false;
		}

		std::sort(vec.begin(), vec.end(), [](const SPhase& a, const SPhase& b) { return a.iStartMin < b.iStartMin; });

		for (size_t i = 1; i < vec.size(); ++i)
		{
			if (vec[i].iStartMin < vec[i - 1].iEndMin)
			{
				rstError = "Phasen ueberschneiden sich";
				return false;
			}
		}

		rvecPhases.swap(vec);
		return true;
	}

	bool ParseNumberList(const std::string& c_rstValue, long lMin, long lMax, std::set<long>& rsetOut, std::string& rstError)
	{
		std::set<long> setTmp;

		for (const std::string& c_rstTok : SplitList(c_rstValue))
		{
			char* pEnd = nullptr;
			const long lValue = std::strtol(c_rstTok.c_str(), &pEnd, 10);

			if (!pEnd || *pEnd != '\0' || lValue < lMin || lValue > lMax)
			{
				char szBuf[64];
				snprintf(szBuf, sizeof(szBuf), "' (erlaubt %ld..%ld)", lMin, lMax);
				rstError = "ungueltige Zahl '" + c_rstTok + szBuf;
				return false;
			}

			setTmp.insert(lValue);
		}

		rsetOut.swap(setTmp);	// leere Liste erlaubt (Phase wirkt dann nirgends)
		return true;
	}

	bool ParseTimeZone(const std::string& c_rstValue, ETimeZone& reTimeZone, std::string& rstError)
	{
		std::vector<std::string> vec = SplitList(c_rstValue);
		const std::string st = vec.size() == 1 ? ToLower(vec[0]) : std::string();

		if (st == "berlin" || st == "europe/berlin")
			reTimeZone = TZ_BERLIN;
		else if (st == "local")
			reTimeZone = TZ_LOCAL;
		else if (st == "utc")
			reTimeZone = TZ_UTC;
		else
		{
			rstError = "unbekannte Zeitzone '" + c_rstValue + "' (berlin, local, utc)";
			return false;
		}

		return true;
	}

	SActive FindActive(const SSchedule& c_rkSchedule, time_t tUtc)
	{
		SActive active;
		const SLocalTime lt = ToLocal(tUtc, c_rkSchedule.eTimeZone);

		if (!c_rkSchedule.abDays[lt.iWeekDay])
			return active;

		for (size_t i = 0; i < c_rkSchedule.vecPhases.size(); ++i)
		{
			const SPhase& c_rkPhase = c_rkSchedule.vecPhases[i];

			if (lt.iMinute >= c_rkPhase.iStartMin && lt.iMinute < c_rkPhase.iEndMin)
			{
				active.eType = c_rkPhase.eType;
				active.iIndex = (int) i;
				active.llRemainSec = (long long) (c_rkPhase.iEndMin - lt.iMinute) * 60 - lt.iSecond;
				return active;
			}
		}

		return active;
	}

	std::string DaysToString(const bool abDays[7])
	{
		std::string st;

		// Montag zuerst
		for (int k = 1; k <= 7; ++k)
		{
			const int i = k % 7;
			if (!abDays[i])
				continue;
			if (!st.empty())
				st += ",";
			st += s_apszDayNames[i];
		}

		return st.empty() ? std::string("-") : st;
	}

	std::string PhasesToString(const std::vector<SPhase>& c_rvecPhases)
	{
		std::string st;

		for (const SPhase& c_rkPhase : c_rvecPhases)
		{
			char szBuf[64];
			snprintf(szBuf, sizeof(szBuf), "%s%02d:%02d-%02d:%02d %s", st.empty() ? "" : ", ",
					c_rkPhase.iStartMin / 60, c_rkPhase.iStartMin % 60,
					c_rkPhase.iEndMin / 60, c_rkPhase.iEndMin % 60,
					GetPhaseTypeName(c_rkPhase.eType));
			st += szBuf;
		}

		return st.empty() ? std::string("-") : st;
	}
}
