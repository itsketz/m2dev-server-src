#include "stdafx.h"
#include <sstream>
#include "common/length.h"
#include "common/schema_migrations.h"	// [R2-07]

#include "db.h"

#include "config.h"
#include "desc_client.h"
#include "desc_manager.h"
#include "char.h"
#include "char_manager.h"
#include "item.h"
#include "item_manager.h"
#include "p2p.h"
#include "log.h"
#include "input.h"
#include "login_data.h"
#include "locale_service.h"
#include "spam.h"
#include "auth_password.h"
#include "account_register.h"

extern std::string g_stBlockDate;

DBManager::DBManager() : m_bIsConnect(false)
{
}

DBManager::~DBManager()
{
}

bool DBManager::Connect(const char * host, const int port, const char * user, const char * pwd, const char * db)
{
	if (m_sql.Setup(host, user, pwd, db, g_stLocale.c_str(), false, port))
		m_bIsConnect = true;

	if (!m_sql_direct.Setup(host, user, pwd, db, g_stLocale.c_str(), true, port))
		sys_err("cannot open direct sql connection to host %s", host);

	return m_bIsConnect;
}

void DBManager::Query(const char * c_pszFormat, ...)
{
	char szQuery[4096];
	va_list args;

	va_start(args, c_pszFormat);
	vsnprintf(szQuery, sizeof(szQuery), c_pszFormat, args);
	va_end(args);

	m_sql.AsyncQuery(szQuery);
}

std::unique_ptr<SQLMsg> DBManager::DirectQuery(const char* c_pszFormat, ...)
{
	char szQuery[4096];
	va_list args;

	va_start(args, c_pszFormat);
	vsnprintf(szQuery, sizeof(szQuery), c_pszFormat, args);
	va_end(args);

	//return m_sql_direct.DirectQuery(szQuery);

	// DirectQuery LPHeart debuging trace 15/11/2015 06:38AM GMT
	DWORD t = get_dword_time();
	auto msg = m_sql_direct.DirectQuery(szQuery);
	DWORD dt = get_dword_time() - t;

	if (dt > 200) {
		sys_err("[SLOW-GAME] DirectQuery took %u ms: %s", dt, szQuery);
	}

	return msg;
}

bool DBManager::IsConnected()
{
	return m_bIsConnect;
}

void DBManager::ReturnQuery(int iType, DWORD dwIdent, void * pvData, const char * c_pszFormat, ...)
{
	//sys_log(0, "ReturnQuery %s", c_pszQuery);
	char szQuery[4096];
	va_list args;

	va_start(args, c_pszFormat);
	vsnprintf(szQuery, sizeof(szQuery), c_pszFormat, args);
	va_end(args);

	CReturnQueryInfo * p = M2_NEW CReturnQueryInfo;

	p->iQueryType = QUERY_TYPE_RETURN;
	p->iType = iType;
	p->dwIdent = dwIdent;
	p->pvData = pvData;

	m_sql.ReturnQuery(szQuery, p);
}

SQLMsg * DBManager::PopResult()
{
	SQLMsg * p;

	if (m_sql.PopResult(&p))
		return p;

	return NULL;
}

void DBManager::Process()
{
	SQLMsg* pMsg = NULL;

	while ((pMsg = PopResult()))
	{
		if( NULL != pMsg->pvUserData )
		{
			switch( reinterpret_cast<CQueryInfo*>(pMsg->pvUserData)->iQueryType )
			{
				case QUERY_TYPE_RETURN:
					AnalyzeReturnQuery(pMsg);
					break;

				case QUERY_TYPE_FUNCTION:
					{
						CFuncQueryInfo* qi = reinterpret_cast<CFuncQueryInfo*>( pMsg->pvUserData );
						qi->f(pMsg);
						M2_DELETE(qi);
					}
					break;

				case QUERY_TYPE_AFTER_FUNCTION:
					{
						CFuncAfterQueryInfo* qi = reinterpret_cast<CFuncAfterQueryInfo*>( pMsg->pvUserData );
						qi->f();
						M2_DELETE(qi);
					}
					break;
			}
		}

		delete pMsg;
	}

	ProcessAuthPasswordResults();	// [F-05a] password checks of the auth (worker threads)
}

CLoginData * DBManager::GetLoginData(DWORD dwKey)
{
	std::map<DWORD, CLoginData *>::iterator it = m_map_pkLoginData.find(dwKey);

	if (it == m_map_pkLoginData.end())
		return NULL;

	return it->second;
}

void DBManager::InsertLoginData(CLoginData * pkLD)
{
	m_map_pkLoginData.insert(std::make_pair(pkLD->GetKey(), pkLD));
}

void DBManager::DeleteLoginData(CLoginData * pkLD)
{
	std::map<DWORD, CLoginData *>::iterator it = m_map_pkLoginData.find(pkLD->GetKey());

	if (it == m_map_pkLoginData.end())
		return;

	sys_log(0, "DeleteLoginData %s %p", pkLD->GetLogin(), pkLD);

	M2_DELETE(it->second);
	m_map_pkLoginData.erase(it);
}

void DBManager::SendLoginPing(const char * c_pszLogin)
{
	TPacketGGLoginPing ptog;

	ptog.header = GG::LOGIN_PING; ptog.length = sizeof(ptog);
	strlcpy(ptog.szLogin, c_pszLogin, sizeof(ptog.szLogin));

	if (!g_pkAuthMasterDesc)  // If I am master, broadcast to others
	{
		P2P_MANAGER::instance().Send(&ptog, sizeof(TPacketGGLoginPing));
	}
	else // If I am slave send login ping to master
	{
		g_pkAuthMasterDesc->Packet(&ptog, sizeof(TPacketGGLoginPing));
	}
}

void DBManager::SendAuthLogin(LPDESC d)
{
	const TAccountTable & r = d->GetAccountTable();

	CLoginData * pkLD = GetLoginData(d->GetLoginKey());

	if (!pkLD)
		return;

	TPacketGDAuthLogin ptod;
	ptod.dwID = r.id;
	
	trim_and_lower(r.login, ptod.szLogin, sizeof(ptod.szLogin));
	strlcpy(ptod.szSocialID, r.social_id, sizeof(ptod.szSocialID));
	ptod.dwLoginKey = d->GetLoginKey();

	thecore_memcpy(ptod.iPremiumTimes, pkLD->GetPremiumPtr(), sizeof(ptod.iPremiumTimes));

	if (perf::Enabled())
		d->SetPerfStamp(1, perf::NowUs());
	db_clientdesc->DBPacket(GD::AUTH_LOGIN, d->GetHandle(), &ptod, sizeof(TPacketGDAuthLogin));
	sys_log(0, "SendAuthLogin %s key %u", ptod.szLogin, ptod.dwID);

	SendLoginPing(r.login);
}

void DBManager::LoginPrepare(LPDESC d, int * paiPremiumTimes)
{
	const TAccountTable & r = d->GetAccountTable();

	CLoginData * pkLD = M2_NEW CLoginData;

	pkLD->SetKey(d->GetLoginKey());
	pkLD->SetLogin(r.login);
	pkLD->SetIP(d->GetHostName());

	if (paiPremiumTimes)
		pkLD->SetPremium(paiPremiumTimes);

	InsertLoginData(pkLD);

	SendAuthLogin(d);

	// [4a] Die Login-Daten werden auf dem Auth-Server nur fuer SendAuthLogin() gebraucht
	// (Premium-Zeiten -> GD::AUTH_LOGIN); danach las sie niemand mehr und niemand gab sie frei
	// (DeleteLoginData hatte keinen Aufrufer) -> je erfolgreichem Login ein CLoginData + Map-Eintrag.
	// Die db verwaltet ihre eigene Kopie (CClientManager, Freigabe beim Logout).
	DeleteLoginData(pkLD);
}

// [F-05a] Login packet copy of CInputAuth::Login (carries the password): wipe before freeing
void FreeAuthLoginInfo(TPacketCGLogin3 * pinfo)
{
	if (!pinfo)
		return;
	sodium_memzero(pinfo->passwd, sizeof(pinfo->passwd));
	M2_DELETE(pinfo);
}

// [R2-07] Auth start: all mandatory migrations of the database account must be registered in
// account.schema_migration (common/schema_migrations.h). Without them logins or registrations fail only
// at runtime. The player database is checked by the db process.
bool DBManager::CheckSchemaMigrations()
{
	auto pMsg = DirectQuery("%s", schema::kSelectApplied);
	SQLResult * pRes = pMsg ? pMsg->Get() : nullptr;

	std::set<std::string> setApplied;

	if (pMsg && pMsg->uiSQLErrno == 0 && pRes && pRes->pSQLResult)
	{
		while (MYSQL_ROW row = mysql_fetch_row(pRes->pSQLResult))
		{
			if (row[0])
				setApplied.insert(row[0]);
		}
	}

	const std::string stMissing = schema::Missing(schema::kAccountMigrations,
			[&setApplied](const char * c_szName) { return setApplied.count(c_szName) != 0; });

	if (!stMissing.empty())
	{
		sys_err("[R2-07] database account: mandatory migration(s) not registered in schema_migration (SQL error %u): %s",
				pMsg ? pMsg->uiSQLErrno : 0, stMissing.c_str());
		sys_err("[R2-07] Stop the server, back up, run sql/migration/register_existing.sql (registers what is already "
				"applied), then the scripts of sql/migration/ that are still missing (order: README.md).");
		return false;
	}

	sys_log(0, "[R2-07] schema_migration (account): all %zu mandatory migrations present",
			std::size(schema::kAccountMigrations));
	return true;
}

// [F-05a] Auth start: account.password must hold Argon2id strings (up to 127 characters). With the old
// column (varchar(45), before sql/migration/f05a_account_password_argon2id.sql) logins with old and
// Argon2id hashes keep working, but no hash is upgraded - otherwise the new value would be cut off.
void DBManager::CheckAccountPasswordColumn()
{
	auto pMsg = DirectQuery("SELECT CHARACTER_MAXIMUM_LENGTH FROM information_schema.COLUMNS"
			" WHERE TABLE_SCHEMA=DATABASE() AND TABLE_NAME='account' AND COLUMN_NAME='password'");

	unsigned long long ullWidth = 0;
	if (pMsg && pMsg->Get() && pMsg->Get()->uiNumRows > 0)
	{
		MYSQL_ROW row = mysql_fetch_row(pMsg->Get()->pSQLResult);
		if (row && row[0])
			ullWidth = strtoull(row[0], nullptr, 10);
	}

	if (ullWidth >= pwhash::kMinColumnWidth)
	{
		authpw::SetUpgradeAllowed(true);
		sys_log(0, "AUTH_PASSWORD: account.password width %llu - old hashes are upgraded to argon2id at login", ullWidth);
	}
	else
	{
		authpw::SetUpgradeAllowed(false);
		sys_err("AUTH_PASSWORD: account.password is too narrow for argon2id (width %llu, need %zu) - logins work, "
				"but no hash is upgraded. Run sql/migration/f05a_account_password_argon2id.sql (Documents/db.md section 4).",
				ullWidth, pwhash::kMinColumnWidth);
	}
}

// [F-05a] results of the password workers (main thread, called from Process)
void DBManager::ProcessAuthPasswordResults()
{
	if (!authpw::IsRunning())
		return;

	std::vector<std::unique_ptr<SAuthPasswordJob>> vecDone;
	authpw::PopResults(vecDone);

	for (auto& job : vecDone)
	{
		if (job->bRegister)
			accreg::OnHashDone(*job);	// [F-05b] new account: hash done
		else
			FinishAuthLogin(*job);
	}
}

void DBManager::FinishAuthLogin(SAuthPasswordJob & job)
{
	PERF_RECORD("auth.password_wait", job.qwStartUs - job.qwSubmitUs);	// Warteschlange
	PERF_RECORD("auth.password_verify", job.qwDoneUs - job.qwStartUs);	// Pruefen (+ ggf. neuer Hash)

	const bool bPasswordOk = job.eVerify == pwhash::EVerify::OK || job.eVerify == pwhash::EVerify::OK_REHASH;

	// Upgrade-on-login: also when the client has gone in the meantime (the password was right).
	// The WHERE on the old value keeps a newer value (e.g. a password change on a website) intact.
	if (bPasswordOk && job.bNewHash)
	{
		char szNew[sizeof(job.szNewHash) * 2 + 1];
		char szOld[sizeof(job.szStored) * 2 + 1];
		EscapeString(szNew, sizeof(szNew), job.szNewHash, strlen(job.szNewHash));
		EscapeString(szOld, sizeof(szOld), job.szStored, strlen(job.szStored));
		Query("UPDATE account SET password='%s' WHERE id=%u AND password='%s'", szNew, job.dwID, szOld);
		sodium_memzero(szNew, sizeof(szNew));
		sodium_memzero(szOld, sizeof(szOld));
		sys_log(0, "AUTH_PASSWORD: account %u password hash upgraded (%s -> argon2id)", job.dwID, pwhash::FormatName(job.eFormat));
	}
	else if (bPasswordOk && job.eVerify == pwhash::EVerify::OK_REHASH && job.bHashError)
		sys_err("AUTH_PASSWORD: account %u: new argon2id hash could not be computed (memory?), old %s hash kept",
				job.dwID, pwhash::FormatName(job.eFormat));

	LPDESC d = DESC_MANAGER::instance().FindByLoginKey(job.dwLoginKey);

	if (!bPasswordOk)
	{
		// counted also when the client has disconnected during the check ([2d-10])
		RecordLoginFailure(job.szHost);
		if (job.eVerify == pwhash::EVerify::UNSUPPORTED)
			sys_err("AUTH_PASSWORD: account %u: stored password has no known format (empty or not argon2id/PASSWORD()) - login refused", job.dwID);

		if (d)
		{
			d->SetLoginPending(false);
			LoginFailure(d, "WRONGPWD");
		}
		sys_log(0, "   WRONGPWD%s", d ? "" : " (client gone)");
		return;
	}

	if (!d)
	{
		sys_log(0, "QID_AUTH_LOGIN: client gone during the password check (key %u)", job.dwLoginKey);
		return;
	}

	d->SetLoginPending(false);	// [2d] answer for this connection's pending login

	if (job.bNotAvail)
	{
		LoginFailure(d, "NOTAVAIL");
		sys_log(0, "   NOTAVAIL");
	}
	else if (DESC_MANAGER::instance().FindByLoginName(job.szLogin))
	{
		LoginFailure(d, "ALREADY");
		sys_log(0, "   ALREADY");
	}
	else if (strcmp(job.szStatus, "OK") && !(accreg::AllowsUnconfirmedLogin() && !strcmp(job.szStatus, "UNCONF")))
	{
		// [F-05b] "UNCONF" = e-mail not confirmed yet (client: confirm your e-mail first); allowed only
		// with REGISTER_EMAIL_CONFIRM: 0
		LoginFailure(d, job.szStatus);
		sys_log(0, "   STATUS: %s", job.szStatus);
	}
	else
	{
		if (LC_IsEurope())
		{
			//stBlockData >= 0 == 날짜가 BlockDate 보다 미래 
			if (strncmp(job.szCreateDate, g_stBlockDate.c_str(), 8) >= 0)
			{
				LoginFailure(d, "BLKLOGIN");
				sys_log(0, "   BLKLOGIN");
				return;
			}

			// [5c-07] asynchronous (SQL thread of the account connection) instead of
			// DirectQuery in the main loop (1 ms, with a slow MariaDB up to 200+ ms for the
			// whole auth). Nothing in the login reads account.last_play; the queue of
			// m_sql is FIFO, so a later auth query of the same connection sees the update.
			DBManager::instance().Query("UPDATE account SET last_play=NOW() WHERE id=%u", job.dwID);
		}

		TAccountTable & r = d->GetAccountTable();

		r.id = job.dwID;
		trim_and_lower(job.szLogin, r.login, sizeof(r.login));
		// [F-05a] the plaintext password is no longer kept in the account table of the auth connection
		// (nothing on the auth reads it; the cores get "TEMP" from the db process)
		r.passwd[0] = '\0';
		strlcpy(r.social_id, job.szSocialID, sizeof(r.social_id));
		DESC_MANAGER::instance().ConnectAccount(r.login, d);

		LoginPrepare(d, job.aiPremiumTimes);

		sys_log(0, "QID_AUTH_LOGIN: SUCCESS %s", job.szLogin);
	}
}

void DBManager::AnalyzeReturnQuery(SQLMsg * pMsg)
{
	CReturnQueryInfo * qi = (CReturnQueryInfo *) pMsg->pvUserData;

	switch (qi->iType)
	{
		case QID_AUTH_LOGIN:
			{
				TPacketCGLogin3 * pinfo = (TPacketCGLogin3 *) qi->pvData;
				LPDESC d = DESC_MANAGER::instance().FindByLoginKey(qi->dwIdent);

				if (!d)
				{
					FreeAuthLoginInfo(pinfo);
					break;
				}
				if (d->GetPerfStamp(0))
					PERF_RECORD("auth.stage1_account_sql", perf::NowUs() - d->GetPerfStamp(0));	// [5a] Konto-Abfrage (account-DB)

				//위치 변경 - By SeMinZ
				d->SetLogin(pinfo->login);

				sys_log(0, "QID_AUTH_LOGIN: START %u %p", qi->dwIdent, get_pointer(d));

				if (pMsg->Get()->uiNumRows == 0)
				{
					d->SetLoginPending(false);	// [2d] answer for this connection's pending login
					sys_log(0, "   NOID");
					RecordLoginFailure(d->GetHostName());
					LoginFailure(d, "NOID");
					FreeAuthLoginInfo(pinfo);
					break;
				}

				MYSQL_ROW row = mysql_fetch_row(pMsg->Get()->pSQLResult);
				int col = 0;

				// [F-05a] password (stored hash), social_id, id, status, availDt, premium times, create_time.
				// The password check runs in a worker thread (auth_password.h); FinishAuthLogin does the rest.
				auto job = std::make_unique<SAuthPasswordJob>();
				job->dwLoginKey = qi->dwIdent;
				job->dwAddr = d->GetAddr().sin_addr.s_addr;
				strlcpy(job->szHost, d->GetHostName(), sizeof(job->szHost));
				strlcpy(job->szLogin, pinfo->login, sizeof(job->szLogin));

				bool bColumnError = false;
				for (int i = 0; i < 4; ++i)
				{
					if (!row[i])
					{
						sys_err("error column %d", i);
						bColumnError = true;
						break;
					}
				}
				if (bColumnError)
				{
					d->SetLoginPending(false);
					FreeAuthLoginInfo(pinfo);
					break;
				}

				strlcpy(job->szStored, row[col++], sizeof(job->szStored));
				strlcpy(job->szSocialID, row[col++], sizeof(job->szSocialID));
				str_to_number(job->dwID, row[col++]);
				strlcpy(job->szStatus, row[col++], sizeof(job->szStatus));
				str_to_number(job->bNotAvail, row[col++]);

				str_to_number(job->aiPremiumTimes[PREMIUM_EXP], row[col++]);
				str_to_number(job->aiPremiumTimes[PREMIUM_ITEM], row[col++]);
				str_to_number(job->aiPremiumTimes[PREMIUM_SAFEBOX], row[col++]);
				str_to_number(job->aiPremiumTimes[PREMIUM_AUTOLOOT], row[col++]);
				str_to_number(job->aiPremiumTimes[PREMIUM_FISH_MIND], row[col++]);
				str_to_number(job->aiPremiumTimes[PREMIUM_MARRIAGE_FAST], row[col++]);
				str_to_number(job->aiPremiumTimes[PREMIUM_GOLD], row[col++]);

				if (g_iUseLocale && (LC_IsEurope() || test_server))
				{
					long retValue = 0;
					str_to_number(retValue, row[col]);

					time_t create_time = retValue;
					struct tm * tm1;
					tm1 = localtime(&create_time);
					char szCreateDate[256] = "00000000";
					strftime(szCreateDate, 255, "%Y%m%d", tm1);
					strlcpy(job->szCreateDate, szCreateDate, sizeof(job->szCreateDate));

					sys_log(0, "Create_Time %ld %s", retValue, job->szCreateDate);
					sys_log(0, "Block Time %d ", strncmp(job->szCreateDate, g_stBlockDate.c_str(), 8));
				}

				strlcpy(job->szPassword, pinfo->passwd, sizeof(job->szPassword));
				FreeAuthLoginInfo(pinfo);

				switch (authpw::Submit(job))
				{
					case authpw::ESubmit::OK:
						break;	// connection stays "login pending" until FinishAuthLogin

					case authpw::ESubmit::QUEUE_FULL:
					case authpw::ESubmit::PER_IP_LIMIT:
					case authpw::ESubmit::NOT_RUNNING:
					default:
						d->SetLoginPending(false);
						sys_log(0, "   FULL (password check %s)", authpw::IsRunning() ? "queue full or too many logins from this address" : "not running");
						if (!authpw::IsRunning())
							sys_err("QID_AUTH_LOGIN: password workers are not running");
						LoginFailure(d, "FULL");
						break;
				}
			}
			break;

		case QID_REGISTER_CHECK:	// [F-05b]
			accreg::OnCheckResult(pMsg, qi);
			break;

		case QID_REGISTER_INSERT:	// [F-05b]
			accreg::OnInsertResult(pMsg, qi);
			break;

		case QID_SAFEBOX_SIZE:
			{
				LPCHARACTER ch = CHARACTER_MANAGER::instance().FindByPID(qi->dwIdent);

				if (ch)
				{
					if (pMsg->Get()->uiNumRows > 0)
					{
						MYSQL_ROW row = mysql_fetch_row(pMsg->Get()->pSQLResult);
						int	size = 0;
						str_to_number(size, row[0]);
						ch->SetSafeboxSize(SAFEBOX_PAGE_SIZE * size);
					}
				}
			}
			break;

		case QID_LOTTO:
			{
				LPCHARACTER ch = CHARACTER_MANAGER::instance().FindByPID(qi->dwIdent);
				DWORD * pdw = (DWORD *) qi->pvData;

				if (ch)
				{
					if (pMsg->Get()->uiAffectedRows == 0 || pMsg->Get()->uiAffectedRows == (uint32_t)-1)
					{
						sys_log(0, "GIVE LOTTO FAIL TO pid %u", ch->GetPlayerID());
					}
					else
					{
						LPITEM pkItem = ch->AutoGiveItem(pdw[0], pdw[1]);

						if (pkItem)
						{
							sys_log(0, "GIVE LOTTO SUCCESS TO %s (pid %u)", ch->GetName(), qi->dwIdent);
							//ch->ChatPacket(CHAT_TYPE_INFO, LC_TEXT("아이템 획득: %s"), pkItem->GetName());

							pkItem->SetSocket(0, pMsg->Get()->uiInsertID);
							pkItem->SetSocket(1, pdw[2]);
						}
						else
							sys_log(0, "GIVE LOTTO FAIL2 TO pid %u", ch->GetPlayerID());
					}
				}

				M2_DELETE_ARRAY(pdw);
			}
			break;

		case QID_HIGHSCORE_REGISTER:
			{
				THighscoreRegisterQueryInfo * info = (THighscoreRegisterQueryInfo *) qi->pvData;
				bool bQuery = true;

				if (pMsg->Get()->uiNumRows)
				{
					MYSQL_ROW row = mysql_fetch_row(pMsg->Get()->pSQLResult);

					if (row && row[0])
					{
						int iCur = 0;
						str_to_number(iCur, row[0]);

						if ((info->bOrder && iCur >= info->iValue) ||
								(!info->bOrder && iCur <= info->iValue))
							bQuery = false;
					}
				}

				if (bQuery)
				{
					// [2d-18 Durchsicht] Tafelname aus der Quest (highscore_register): maskieren
					char szBoard[sizeof(info->szBoard) * 2 + 1];
					EscapeString(szBoard, sizeof(szBoard), info->szBoard, strlen(info->szBoard));
					Query("REPLACE INTO highscore%s VALUES('%s', %u, %d)",
							get_table_postfix(), szBoard, info->dwPID, info->iValue);
				}

				M2_DELETE(info);
			}
			break;

		case QID_HIGHSCORE_SHOW:
			{
				// [2c-15] Ergebnis von highscore.show (questlua.cpp highscore_show: SELECT h.pid, p.name, h.value
				// ... LIMIT 10) dem anfragenden Spieler (qi->dwIdent = PID) als Chatzeilen "Platz. Name - Wert"
				// ausgeben; bisher verworfen. Leere Tafel: keine Zeile. Spieler offline: nichts.
				LPCHARACTER ch = CHARACTER_MANAGER::instance().FindByPID(qi->dwIdent);

				if (!ch || !pMsg->Get()->uiNumRows || !pMsg->Get()->pSQLResult)
					break;

				MYSQL_ROW row;
				unsigned int uiRank = 0;

				while ((row = mysql_fetch_row(pMsg->Get()->pSQLResult)))
				{
					ch->ChatPacket(CHAT_TYPE_INFO, "%u. %s - %s", ++uiRank, row[1] ? row[1] : "", row[2] ? row[2] : "0");
				}
			}
			break;

			// BLOCK_CHAT
		case QID_BLOCK_CHAT_LIST:
			{
				LPCHARACTER ch = CHARACTER_MANAGER::instance().FindByPID(qi->dwIdent);
				
				if (ch == NULL)
					break;
				if (pMsg->Get()->uiNumRows)
				{
					MYSQL_ROW row;
					while ((row = mysql_fetch_row(pMsg->Get()->pSQLResult)))
					{
						ch->ChatPacket(CHAT_TYPE_INFO, "%s %s sec", row[0], row[1]);
					}
				}
				else
				{
					ch->ChatPacket(CHAT_TYPE_INFO, "No one currently blocked.");
				}
			}
			break;
			// END_OF_BLOCK_CHAT

		default:
			sys_err("FATAL ERROR!!! Unhandled return query id %d", qi->iType);
			break;
	}

	M2_DELETE(qi);
}

void DBManager::SendMoneyLog(BYTE type, DWORD vnum, int gold)
{
	if (!gold)
		return;
	TPacketMoneyLog p;
	p.type = type;
	p.vnum = vnum;
	p.gold = gold;
	db_clientdesc->DBPacket(GD::MONEY_LOG, 0, &p, sizeof(p));
}

size_t DBManager::EscapeString(char* dst, size_t dstSize, const char *src, size_t srcSize)
{
	return m_sql_direct.EscapeString(dst, dstSize, src, srcSize);
}

//
// Common SQL 
//
AccountDB::AccountDB() :
	m_IsConnect(false)
{
}

bool AccountDB::IsConnected()
{
	return m_IsConnect;
}

bool AccountDB::Connect(const char * host, const int port, const char * user, const char * pwd, const char * db)
{
	m_IsConnect = m_sql_direct.Setup(host, user, pwd, db, "", true, port);

	if (false == m_IsConnect)
	{
		fprintf(stderr, "cannot open direct sql connection to host: %s user: %s db: %s\n", host, user, db);
		return false;
	}

	return m_IsConnect;
}

bool AccountDB::ConnectAsync(const char * host, const int port, const char * user, const char * pwd, const char * db, const char * locale)
{
	m_sql.Setup(host, user, pwd, db, locale, false, port);
	return true;
}

void AccountDB::SetLocale(const std::string & stLocale)
{
	m_sql_direct.SetLocale(stLocale);
	m_sql_direct.QueryLocaleSet();
}

std::unique_ptr<SQLMsg> AccountDB::DirectQuery(const char* query)
{
	return m_sql_direct.DirectQuery(query);
}

void AccountDB::AsyncQuery(const char* query)
{
	m_sql.AsyncQuery(query);
}

void AccountDB::ReturnQuery(int iType, DWORD dwIdent, void * pvData, const char * c_pszFormat, ...)
{
	char szQuery[4096];
	va_list args;

	va_start(args, c_pszFormat);
	vsnprintf(szQuery, sizeof(szQuery), c_pszFormat, args);
	va_end(args);

	CReturnQueryInfo * p = M2_NEW CReturnQueryInfo;

	p->iQueryType = QUERY_TYPE_RETURN;
	p->iType = iType;
	p->dwIdent = dwIdent;
	p->pvData = pvData;

	m_sql.ReturnQuery(szQuery, p);
}

SQLMsg * AccountDB::PopResult()
{
	SQLMsg * p;

	if (m_sql.PopResult(&p))
		return p;

	return NULL;
}

void AccountDB::Process()
{
	SQLMsg* pMsg = NULL;

	while ((pMsg = PopResult()))
	{
		CQueryInfo* qi = (CQueryInfo *) pMsg->pvUserData;

		switch (qi->iQueryType)
		{
			case QUERY_TYPE_RETURN:
				AnalyzeReturnQuery(pMsg);
				break;
		}

		// [4a] Ergebnis je Durchlauf freigeben (wie DBManager::Process). Vorher stand das
		// delete hinter der Schleife (pMsg dort immer NULL): jedes Ergebnis der Spam-Liste
		// (Start + alle SPAM_RELOAD_CYCLE Sekunden) blieb samt MySQL-Result-Set liegen.
		delete pMsg;
	}
}

extern unsigned int g_uiSpamReloadCycle;

enum EAccountQID
{
	QID_SPAM_DB,
};

// 10분마다 리로드
static LPEVENT s_pkReloadSpamEvent = NULL;

EVENTINFO(reload_spam_event_info)
{
	// used to send command
	DWORD empty;
};

EVENTFUNC(reload_spam_event)
{
	AccountDB::instance().ReturnQuery(QID_SPAM_DB, 0, NULL, "SELECT word, score FROM spam_db WHERE type='SPAM'");
	return PASSES_PER_SEC(g_uiSpamReloadCycle);
}

void LoadSpamDB()
{
	AccountDB::instance().ReturnQuery(QID_SPAM_DB, 0, NULL, "SELECT word, score FROM spam_db WHERE type='SPAM'");

	if (NULL == s_pkReloadSpamEvent)
	{
		reload_spam_event_info* info = AllocEventInfo<reload_spam_event_info>();
		s_pkReloadSpamEvent = event_create(reload_spam_event, info, PASSES_PER_SEC(g_uiSpamReloadCycle));
	}
}

void CancelReloadSpamEvent() {
	s_pkReloadSpamEvent = NULL;
}

void AccountDB::AnalyzeReturnQuery(SQLMsg * pMsg)
{
	CReturnQueryInfo * qi = (CReturnQueryInfo *) pMsg->pvUserData;

	switch (qi->iType)
	{
		case QID_SPAM_DB:
			{
				if (pMsg->Get()->uiNumRows > 0)
				{
					MYSQL_ROW row;

					SpamManager::instance().Clear();

					while ((row = mysql_fetch_row(pMsg->Get()->pSQLResult)))
						SpamManager::instance().Insert(row[0], atoi(row[1]));
				}
			}
			break;
	}

	M2_DELETE(qi);
}
