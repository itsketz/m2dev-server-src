#pragma once

// [F-07c] Liebespunkte der Ehe (100.000.000 = 100 %). Reine Rechnung ohne Spielobjekte,
// damit sie einzeln testbar ist. Gerechnet wird in 64 Bit: 2000 * EXP passt ab
// 1.073.742 EXP nicht mehr in int.

#include <algorithm>
#include <cstdint>

namespace marriage
{
	// Obergrenze der gespeicherten Liebespunkte (bisher fest in TMarriage::Update)
	inline constexpr int64_t LOVE_POINT_MAX = 2000000000;

	// Punkte fuer einen Kill: 2000 * EXP / Stufe / Stufe / 3, mit PREMIUM_MARRIAGE_FAST x3
	inline uint32_t CalcKillLovePoint(int iExp, int iLevel, bool bFast)
	{
		int64_t llPoint = int64_t{2000} * iExp / iLevel / iLevel / 3;

		if (bFast)
			llPoint *= 3;

		return static_cast<uint32_t>(std::min(llPoint, LOVE_POINT_MAX));
	}

	// Gutschrift auf den Stand, begrenzt auf LOVE_POINT_MAX. uiPoint wird wie bisher
	// als vorzeichenbehafteter Wert verrechnet.
	inline int AddLovePoint(int iLovePoint, uint32_t uiPoint)
	{
		const int64_t llSum = int64_t{iLovePoint} + static_cast<int32_t>(uiPoint);
		return static_cast<int>(std::min(llSum, LOVE_POINT_MAX));
	}
}
