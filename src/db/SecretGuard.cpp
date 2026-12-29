#include "stdafx.h"

#include <chrono>
#include <unordered_map>

#include "DBManager.h"
#include "Main.h"
#include "SecretGuard.h"

// [R2-02] siehe SecretGuard.h

namespace
{
	using TClock = std::chrono::steady_clock;

	struct TState
	{
		int					iCount = 0;
		int					iBlockSec = 0;		// Sperr-/Merkzeit des letzten Fehlversuchs
		TClock::time_point	tLastFail{};		// epoch = kein Fehlversuch
		TClock::time_point	tLockUntil{};		// epoch = keine Sperre
	};

	std::unordered_map<uint64_t, TState> s_map;
	TClock::time_point s_tLastSweep{};
	TClock::time_point s_tLastRowCleanup{};

	uint64_t Key(BYTE bSecret, DWORD dwAccountID)
	{
		return ((uint64_t) bSecret << 32) | dwAccountID;
	}

	const char * SecretName(BYTE bSecret)
	{
		switch (bSecret)
		{
			case SECRET_KIND_SAFEBOX_PASSWORD:	return "safebox password";
			case SECRET_KIND_DELETE_CODE:		return "character delete code";
			default:							return "secret";
		}
	}

	bool IsSet(TClock::time_point t)
	{
		return t != TClock::time_point{};
	}
}

namespace secretguard
{
	void Boot()
	{
		char szQuery[256];
		snprintf(szQuery, sizeof(szQuery),
				"SELECT account_id, secret, TIMESTAMPDIFF(SECOND, NOW(), locked_until) FROM secret_lock%s WHERE locked_until > NOW()",
				GetTablePostfix());

		auto pMsg = CDBManager::instance().DirectQuery(szQuery);
		SQLResult * pRes = pMsg->Get();
		int iLoaded = 0;

		if (pMsg->uiSQLErrno == 0 && pRes && pRes->pSQLResult)
		{
			const TClock::time_point tNow = TClock::now();

			while (MYSQL_ROW row = mysql_fetch_row(pRes->pSQLResult))
			{
				DWORD dwAccountID = 0, dwSecret = 0;
				int iRemain = 0;
				str_to_number(dwAccountID, row[0]);
				str_to_number(dwSecret, row[1]);
				str_to_number(iRemain, row[2]);

				if (dwSecret >= SECRET_KIND_MAX || iRemain <= 0)
					continue;

				TState & r = s_map[Key((BYTE) dwSecret, dwAccountID)];
				r.iBlockSec = iRemain;
				r.tLastFail = tNow;
				r.tLockUntil = tNow + std::chrono::seconds(iRemain);
				++iLoaded;
			}
		}
		else
			sys_err("[R2-02] cannot read secret_lock%s (errno %u) - running locks are not restored", GetTablePostfix(), pMsg->uiSQLErrno);

		snprintf(szQuery, sizeof(szQuery), "DELETE FROM secret_lock%s WHERE locked_until <= NOW()", GetTablePostfix());
		CDBManager::instance().AsyncQuery(szQuery);

		sys_log(0, "[R2-02] second secret locks: counted in db for all cores, %d running lock(s) restored", iLoaded);
	}

	int LockRemaining(BYTE bSecret, DWORD dwAccountID)
	{
		auto it = s_map.find(Key(bSecret, dwAccountID));

		if (it == s_map.end() || !IsSet(it->second.tLockUntil))
			return 0;

		const TClock::time_point tNow = TClock::now();

		if (tNow >= it->second.tLockUntil)
		{
			// abgelaufen: von vorn zaehlen (Zeile in secret_lock raeumt Update auf)
			s_map.erase(it);
			return 0;
		}

		const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(it->second.tLockUntil - tNow).count();
		return (int) ((ms + 999) / 1000);
	}

	bool RecordFailure(BYTE bSecret, DWORD dwAccountID, const TSecretGuardLimits & c_rLimits, int * piRemainSec, int * piCount)
	{
		if (c_rLimits.dwFailLimit == 0 || bSecret >= SECRET_KIND_MAX)
			return false;

		const int iBlockSec = (int) MINMAX(1u, c_rLimits.dwBlockSec, 604800u);
		const TClock::time_point tNow = TClock::now();
		TState & r = s_map[Key(bSecret, dwAccountID)];

		if (IsSet(r.tLastFail) && tNow - r.tLastFail >= std::chrono::seconds(r.iBlockSec))
			r.iCount = 0;

		r.tLastFail = tNow;
		r.iBlockSec = iBlockSec;

		if (++r.iCount < (int) MIN(c_rLimits.dwFailLimit, 1000000u))
			return false;

		r.tLockUntil = tNow + std::chrono::seconds(iBlockSec);
		*piRemainSec = iBlockSec;
		*piCount = r.iCount;

		sys_err("SECRETGUARD: account %u: %s locked for %d s after %d wrong entries (all cores)", dwAccountID, SecretName(bSecret), iBlockSec, r.iCount);

		char szQuery[256];
		snprintf(szQuery, sizeof(szQuery),
				"REPLACE INTO secret_lock%s (account_id, secret, locked_until) VALUES (%u, %u, NOW() + INTERVAL %d SECOND)",
				GetTablePostfix(), dwAccountID, (unsigned) bSecret, iBlockSec);
		CDBManager::instance().AsyncQuery(szQuery);
		return true;
	}

	void Clear(BYTE bSecret, DWORD dwAccountID)
	{
		s_map.erase(Key(bSecret, dwAccountID));
	}

	void Update()
	{
		const TClock::time_point tNow = TClock::now();

		if (IsSet(s_tLastSweep) && tNow - s_tLastSweep < std::chrono::seconds(60))
			return;

		s_tLastSweep = tNow;

		for (auto it = s_map.begin(); it != s_map.end();)
		{
			const TState & r = it->second;
			const bool bLocked = IsSet(r.tLockUntil) && tNow < r.tLockUntil;
			const bool bFailOld = !IsSet(r.tLastFail) || tNow - r.tLastFail >= std::chrono::seconds(r.iBlockSec);

			if (!bLocked && bFailOld)
				it = s_map.erase(it);
			else
				++it;
		}

		if (!IsSet(s_tLastRowCleanup) || tNow - s_tLastRowCleanup >= std::chrono::seconds(600))
		{
			s_tLastRowCleanup = tNow;
			char szQuery[128];
			snprintf(szQuery, sizeof(szQuery), "DELETE FROM secret_lock%s WHERE locked_until <= NOW()", GetTablePostfix());
			CDBManager::instance().AsyncQuery(szQuery);
		}
	}
}
