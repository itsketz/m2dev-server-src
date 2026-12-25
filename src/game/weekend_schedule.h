#pragma once

// [F-08] Wochenend-Events: Zeitplan und Konfigurations-Parser (ohne Spielabhaengigkeiten,
// deshalb auch einzeln testbar). Die Anbindung an Spiel, Drop, Anzeige und GM-Befehl steht in
// weekend_event.h/.cpp.
//
// Zeitplan = Wochentage (WEEKEND_DAYS) x Tagesphasen (WEEKEND_PHASES). Eine Phase gilt an jedem
// eingetragenen Tag von "von" bis "bis" (Minuten seit Mitternacht, bis = 24:00 erlaubt).
// Die Uhrzeit ist die deutsche Ortszeit (Europe/Berlin, MEZ/MESZ nach EU-Regel), unabhaengig
// von der Zeitzone des Servers (WEEKEND_TIMEZONE: berlin, Standard), wahlweise die Ortszeit des
// Rechners (local) oder UTC (utc).

#include <ctime>
#include <set>
#include <string>
#include <vector>

namespace weekend
{
	enum EPhaseType
	{
		PHASE_NONE = -1,
		PHASE_FIELD_BOSS,		// Feldbosse (Rang BOSS/KING, Typ MONSTER) auf Feldboss-Karten
		PHASE_DUNGEON_BOSS,		// Dungeon-Endbosse (Vnum-Liste)
		PHASE_METIN,			// Metinsteine (Typ STONE) auf Farm-Karten
		PHASE_TYPE_MAX
	};

	enum ETimeZone
	{
		TZ_BERLIN,
		TZ_LOCAL,
		TZ_UTC,
	};

	struct SPhase
	{
		int iStartMin = 0;			// 0..1439
		int iEndMin = 0;			// iStartMin+1..1440
		EPhaseType eType = PHASE_NONE;
	};

	struct SSchedule
	{
		bool abDays[7] = { false, false, false, false, false, false, false };	// 0 = Sonntag ... 6 = Samstag (wie tm_wday)
		std::vector<SPhase> vecPhases;	// nach Beginn sortiert, ohne Ueberschneidung
		ETimeZone eTimeZone = TZ_BERLIN;
	};

	// Ortszeit fuer die Zeitplan-Pruefung
	struct SLocalTime
	{
		int iWeekDay;	// 0 = Sonntag
		int iMinute;	// Minute des Tages 0..1439
		int iSecond;	// Sekunde der Minute 0..59
		int iUtcOffsetSec;
	};

	// Aktive Phase: Typ, Index in vecPhases, Restsekunden bis Phasenende
	struct SActive
	{
		EPhaseType eType = PHASE_NONE;
		int iIndex = -1;
		long long llRemainSec = 0;
	};

	const char* GetPhaseTypeName(EPhaseType eType);	// "fieldboss" | "dungeonboss" | "metin"
	EPhaseType ParsePhaseType(const std::string& c_rstName);

	// true, wenn tUtc in Berlin Sommerzeit (MESZ) ist: letzter Sonntag im Maerz 01:00 UTC bis
	// letzter Sonntag im Oktober 01:00 UTC (EU-Regel seit 1996)
	bool IsBerlinSummerTime(time_t tUtc);
	SLocalTime ToLocal(time_t tUtc, ETimeZone eTimeZone);

	// Parser: false + Fehlermeldung (ohne Abbruch); bei Erfolg Ergebnis gesetzt
	bool ParseDays(const std::string& c_rstValue, bool abDays[7], std::string& rstError);
	bool ParsePhases(const std::string& c_rstValue, std::vector<SPhase>& rvecPhases, std::string& rstError);
	bool ParseNumberList(const std::string& c_rstValue, long lMin, long lMax, std::set<long>& rsetOut, std::string& rstError);
	bool ParseTimeZone(const std::string& c_rstValue, ETimeZone& reTimeZone, std::string& rstError);

	// Aktive Phase zum Zeitpunkt tUtc (eType PHASE_NONE, wenn keine)
	SActive FindActive(const SSchedule& c_rkSchedule, time_t tUtc);

	// Text fuer Status/Doku, z. B. "fri,sat,sun"
	std::string DaysToString(const bool abDays[7]);
	std::string PhasesToString(const std::vector<SPhase>& c_rvecPhases);
}
