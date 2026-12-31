#include "stdafx.h"

#include <climits>
#include <deque>
#include <set>
#include <string>
#include <unordered_map>

#include <sodium.h>

#include "common/account_rules.h"
#include "common/delete_code.h"	// [G-11] Teil 3
#include "config.h"
#include "desc.h"
#include "desc_manager.h"
#include "db.h"
#include "protocol.h"
#include "net_guard.h"
#include "auth_password.h"
#include "locale_text.h"
#include "account_register.h"

// [F-05b] see account_register.h

extern time_t get_global_time();

static_assert(accrules::kPasswordMaxLen == PASSWD_MAX_LEN, "account_rules.h: kPasswordMaxLen != PASSWD_MAX_LEN");
static_assert(accrules::kEmailMaxLen == EMAIL_MAX_LEN, "account_rules.h: kEmailMaxLen != EMAIL_MAX_LEN");
static_assert(accrules::kLoginMaxLen <= LOGIN_MAX_LEN, "account_rules.h: kLoginMaxLen > LOGIN_MAX_LEN");
static_assert(sizeof(TPacketCGAccountRegister) == 125, "TPacketCGAccountRegister: wire size changed (client Packet.h)");
static_assert(sizeof(TPacketGCAccountRegisterResult) == 9, "TPacketGCAccountRegisterResult: wire size changed (client Packet.h)");

namespace accreg
{
	namespace
	{
		constexpr int kAccountsWindow = 24 * 60 * 60;	// REGISTER_IP_ACCOUNTS gilt fuer 24 h
		constexpr unsigned int kErrDupKey = 1062;		// ER_DUP_ENTRY

		SConfig s_cfg;
		std::string s_stDeleteCodePepper;	// [G-11] Teil 3: DELETE_CODE_PEPPER (never logged)

		// main thread only
		struct SIPState
		{
			std::deque<time_t> dqAttempts;
			std::deque<time_t> dqCreated;
		};
		std::unordered_map<uint32_t, SIPState> s_mapIP;
		std::deque<time_t> s_dqGlobal;
		time_t s_tLastSweep = 0;

		// Login/E-Mail laufender Registrierungen (gleichzeitige Anfragen mit demselben Namen)
		std::set<std::string> s_setLogin;
		std::set<std::string> s_setEmail;

		struct SRegisterPending
		{
			uint32_t	dwHandle = 0;
			uint32_t	dwAddr = 0;
			char		szHost[MAX_HOST_LENGTH + 1] = {};
			char		szLogin[LOGIN_MAX_LEN + 1] = {};
			char		szEmail[EMAIL_MAX_LEN + 1] = {};
			char		szLanguage[8] = {};
			char		szPassword[PASSWD_MAX_LEN + 1] = {};	// nur bis zur Uebergabe an den Worker
			char		szDeleteCode[8] = {};
			bool		bAfterInsert = false;					// Pruefung nach Fehler 1062

			SRegisterPending() = default;
			SRegisterPending(const SRegisterPending&) = delete;
			SRegisterPending& operator=(const SRegisterPending&) = delete;
			~SRegisterPending() { sodium_memzero(szPassword, sizeof(szPassword)); sodium_memzero(szDeleteCode, sizeof(szDeleteCode)); }
		};

		const char* ResultName(uint8_t b)
		{
			static const char* const s_apsz[] = { "OK", "OK_NO_CONFIRM", "DISABLED", "INVALID_LOGIN", "INVALID_PASSWORD",
				"INVALID_EMAIL", "LOGIN_TAKEN", "EMAIL_TAKEN", "RATE_LIMIT", "BUSY", "ERROR" };
			return b < sizeof(s_apsz) / sizeof(s_apsz[0]) ? s_apsz[b] : "?";
		}

		bool ParseInt(const char* c_pszValue, long long& rValue)
		{
			if (!c_pszValue || !*c_pszValue)
				return false;
			char* pEnd = nullptr;
			long long v = strtoll(c_pszValue, &pEnd, 10);
			while (pEnd && (*pEnd == ' ' || *pEnd == '\t' || *pEnd == '\r' || *pEnd == '\n'))
				++pEnd;
			if (!pEnd || *pEnd)
				return false;
			rValue = v;
			return true;
		}

		void Clamp(const char* c_pszKey, int& rValue, int iMin, int iMax)
		{
			if (rValue < iMin || rValue > iMax)
			{
				const int iNew = rValue < iMin ? iMin : iMax;
				sys_err("%s: %d outside %d-%d, using %d", c_pszKey, rValue, iMin, iMax, iNew);
				rValue = iNew;
			}
		}

		void Prune(SIPState& st, time_t now)
		{
			while (!st.dqAttempts.empty() && st.dqAttempts.front() <= now - s_cfg.iIPWindow)
				st.dqAttempts.pop_front();
			while (!st.dqCreated.empty() && st.dqCreated.front() <= now - kAccountsWindow)
				st.dqCreated.pop_front();
		}

		void Sweep(time_t now)
		{
			if (now - s_tLastSweep < 60)
				return;
			s_tLastSweep = now;
			for (auto it = s_mapIP.begin(); it != s_mapIP.end();)
			{
				Prune(it->second, now);
				if (it->second.dqAttempts.empty() && it->second.dqCreated.empty())
					it = s_mapIP.erase(it);
				else
					++it;
			}
		}

		void Release(const SRegisterPending& p)
		{
			s_setLogin.erase(p.szLogin);
			s_setEmail.erase(p.szEmail);
		}

		// Antwort an die Verbindung (falls noch da); Login-Sperre der Verbindung aufheben
		void Reply(uint32_t dwHandle, const char* c_pszHost, const char* c_pszLogin, uint8_t bResult, uint32_t dwDeleteCode = 0)
		{
			LPDESC d = DESC_MANAGER::instance().FindByHandle(dwHandle);

			sys_log(0, "ACCOUNT_REGISTER: %s login %s -> %s%s", c_pszHost, c_pszLogin && *c_pszLogin ? c_pszLogin : "-",
					ResultName(bResult), d ? "" : " (client gone)");

			if (!d)
				return;

			d->SetLoginPending(false);

			TPacketGCAccountRegisterResult p{};
			p.header = GC::ACCOUNT_REGISTER_RESULT;
			p.length = sizeof(p);
			p.bResult = bResult;
			p.dwDeleteCode = dwDeleteCode;
			d->Packet(&p, sizeof(p));
		}

		void Finish(SRegisterPending* p, uint8_t bResult, uint32_t dwDeleteCode = 0)
		{
			Reply(p->dwHandle, p->szHost, p->szLogin, bResult, dwDeleteCode);
			Release(*p);
			delete p;
		}

		void SendCheckQuery(SRegisterPending* p)
		{
			char szLogin[LOGIN_MAX_LEN * 2 + 1];
			char szEmail[EMAIL_MAX_LEN * 2 + 1];
			DBManager::instance().EscapeString(szLogin, sizeof(szLogin), p->szLogin, strlen(p->szLogin));
			DBManager::instance().EscapeString(szEmail, sizeof(szEmail), p->szEmail, strlen(p->szEmail));
			DBManager::instance().ReturnQuery(QID_REGISTER_CHECK, p->dwHandle, p,
					"SELECT login, email FROM account WHERE login='%s' OR email='%s' LIMIT 2", szLogin, szEmail);
		}
	}

	bool AllowsUnconfirmedLogin()
	{
		return !s_cfg.bEmailConfirm;
	}

	bool ParseConfigToken(const char* c_pszToken, const char* c_pszValue)
	{
		// [G-11] Teil 3: pepper for the delete code hash (string, same value as db.txt DELETE_CODE_PEPPER)
		if (strcasecmp(c_pszToken, "DELETE_CODE_PEPPER") == 0)
		{
			std::string st = c_pszValue ? c_pszValue : "";
			while (!st.empty() && (st.back() == ' ' || st.back() == '\t' || st.back() == '\r' || st.back() == '\n'))
				st.pop_back();
			if (st.size() >= 2 && st.front() == '"' && st.back() == '"')
				st = st.substr(1, st.size() - 2);
			sodium_memzero(&s_stDeleteCodePepper[0], s_stDeleteCodePepper.size());
			s_stDeleteCodePepper = st;
			sodium_memzero(&st[0], st.size());
			return true;
		}

		struct SKey { const char* name; int which; };
		static const SKey kKeys[] = {
			{ "REGISTER_ENABLE", 0 },
			{ "REGISTER_EMAIL_CONFIRM", 1 },
			{ "REGISTER_IP_ATTEMPTS", 2 },
			{ "REGISTER_IP_WINDOW", 3 },
			{ "REGISTER_IP_ACCOUNTS", 4 },
			{ "REGISTER_GLOBAL_PER_MINUTE", 5 },
		};

		for (const SKey& k : kKeys)
		{
			if (strcasecmp(c_pszToken, k.name) != 0)
				continue;

			long long v = 0;
			if (!ParseInt(c_pszValue, v))
			{
				sys_err("%s: value is not a number, keeping the default", k.name);
				return true;
			}

			const int iValue = (int) std::max<long long>(std::min<long long>(v, INT_MAX), INT_MIN);
			switch (k.which)
			{
				case 0: s_cfg.bEnable = v != 0; break;
				case 1: s_cfg.bEmailConfirm = v != 0; break;
				case 2: s_cfg.iIPAttempts = iValue; break;
				case 3: s_cfg.iIPWindow = iValue; break;
				case 4: s_cfg.iIPAccounts = iValue; break;
				case 5: s_cfg.iGlobalPerMinute = iValue; break;
			}
			return true;
		}
		return false;
	}

	void LogConfig()
	{
		Clamp("REGISTER_IP_ATTEMPTS", s_cfg.iIPAttempts, 0, 1000);
		Clamp("REGISTER_IP_WINDOW", s_cfg.iIPWindow, 10, 86400);
		Clamp("REGISTER_IP_ACCOUNTS", s_cfg.iIPAccounts, 0, 1000);
		Clamp("REGISTER_GLOBAL_PER_MINUTE", s_cfg.iGlobalPerMinute, 0, 10000);

		sys_log(0, "ACCOUNT_REGISTER: %s, e-mail confirmation %s, per IP %d request(s)/%d s and %d account(s)/24 h, global %d/min",
				s_cfg.bEnable ? "enabled" : "disabled", s_cfg.bEmailConfirm ? "required (new accounts UNCONF)" : "off (new accounts OK, UNCONF may log in)",
				s_cfg.iIPAttempts, s_cfg.iIPWindow, s_cfg.iIPAccounts, s_cfg.iGlobalPerMinute);

		// [G-11] Teil 3: key id must match the one db logs at start ("delete codes: ... key id")
		char szKeyId[dcode::kKeyIdBytes * 2 + 1];
		dcode::KeyId(s_stDeleteCodePepper, szKeyId);
		if (s_stDeleteCodePepper.empty())
		{
			if (s_cfg.bEnable)
			{
				sys_err("SECURITY WARNING: DELETE_CODE_PEPPER is not set in game.txt of the auth - delete codes of new accounts are hashed without a server secret (Documents/db.md, section 4b)");
				sys_log(0, "SECURITY WARNING: DELETE_CODE_PEPPER is not set in game.txt of the auth - delete codes of new accounts are hashed without a server secret (Documents/db.md, section 4b)");
			}
		}
		else
		{
			if (s_stDeleteCodePepper.size() < dcode::kMinPepperLength)
			{
				sys_err("SECURITY WARNING: DELETE_CODE_PEPPER is shorter than %zu characters - use a random value, e.g. openssl rand -hex 32 (Documents/db.md, section 4b)", dcode::kMinPepperLength);
				sys_log(0, "SECURITY WARNING: DELETE_CODE_PEPPER is shorter than %zu characters - use a random value, e.g. openssl rand -hex 32 (Documents/db.md, section 4b)", dcode::kMinPepperLength);
			}
			sys_log(0, "ACCOUNT_REGISTER: delete codes hashed with DELETE_CODE_PEPPER (key id %s, must match db)", szKeyId);
		}
	}

	void HandleRequest(LPDESC d, const char* c_pData)
	{
		TPacketCGAccountRegister* pinfo = (TPacketCGAccountRegister*) c_pData;

		// the password must not stay in the input buffer of the connection
		struct SWipeInput
		{
			TPacketCGAccountRegister* p;
			~SWipeInput() { sodium_memzero(p->passwd, sizeof(p->passwd)); }
		} wipeInput{pinfo};

		const uint32_t dwHandle = d->GetHandle();
		const char* c_pszHost = d->GetHostName();

		// one registration per connection; a second one (or one during a login) closes it
		if (d->IsRegisterUsed() || d->IsLoginPending())
		{
			sys_log(0, "ACCOUNT_REGISTER: %s sent a second registration/login on one connection, closing", c_pszHost);
			d->DelayedDisconnect(1);
			return;
		}
		d->SetRegisterUsed();

		if (!s_cfg.bEnable)
		{
			Reply(dwHandle, c_pszHost, nullptr, ACCOUNT_REGISTER_DISABLED);
			return;
		}

		if (g_bNoMoreClient)
		{
			Reply(dwHandle, c_pszHost, nullptr, ACCOUNT_REGISTER_BUSY);
			return;
		}

		// rate limits: per address (all requests) and the login failure block ([2d-10])
		const time_t now = get_global_time();
		Sweep(now);

		const uint32_t dwAddr = d->GetAddr().sin_addr.s_addr;
		const bool bExempt = netguard::IsExempt(dwAddr);
		SIPState* pIP = nullptr;
		if (!bExempt)
		{
			pIP = &s_mapIP[dwAddr];
			Prune(*pIP, now);

			if (netguard::IsLoginBlocked(c_pszHost)
				|| (s_cfg.iIPAttempts > 0 && (int) pIP->dqAttempts.size() >= s_cfg.iIPAttempts)
				|| (s_cfg.iIPAccounts > 0 && (int) pIP->dqCreated.size() >= s_cfg.iIPAccounts))
			{
				Reply(dwHandle, c_pszHost, nullptr, ACCOUNT_REGISTER_RATE_LIMIT);
				return;
			}
			pIP->dqAttempts.push_back(now);
		}

		// input (fields must be NUL-terminated inside the packet)
		auto pending = std::make_unique<SRegisterPending>();
		pending->dwHandle = dwHandle;
		pending->dwAddr = dwAddr;
		strlcpy(pending->szHost, c_pszHost, sizeof(pending->szHost));

		const size_t uLoginLen = accrules::FieldLen(pinfo->login, sizeof(pinfo->login));
		const size_t uPassLen = accrules::FieldLen(pinfo->passwd, sizeof(pinfo->passwd));
		const size_t uEmailLen = accrules::FieldLen(pinfo->email, sizeof(pinfo->email));

		if (uLoginLen >= sizeof(pinfo->login)
			|| !accrules::NormalizeLogin(pinfo->login, uLoginLen, pending->szLogin, sizeof(pending->szLogin)))
		{
			Reply(dwHandle, c_pszHost, nullptr, ACCOUNT_REGISTER_INVALID_LOGIN);
			return;
		}

		if (uPassLen >= sizeof(pinfo->passwd) || !accrules::IsValidPassword(pinfo->passwd, uPassLen, pending->szLogin))
		{
			Reply(dwHandle, c_pszHost, pending->szLogin, ACCOUNT_REGISTER_INVALID_PASSWORD);
			return;
		}

		if (uEmailLen >= sizeof(pinfo->email)
			|| !accrules::NormalizeEmail(pinfo->email, uEmailLen, pending->szEmail, sizeof(pending->szEmail)))
		{
			Reply(dwHandle, c_pszHost, pending->szLogin, ACCOUNT_REGISTER_INVALID_EMAIL);
			return;
		}

		// global limit: valid requests that reach the database
		if (s_cfg.iGlobalPerMinute > 0)
		{
			while (!s_dqGlobal.empty() && s_dqGlobal.front() <= now - 60)
				s_dqGlobal.pop_front();
			if ((int) s_dqGlobal.size() >= s_cfg.iGlobalPerMinute)
			{
				Reply(dwHandle, c_pszHost, pending->szLogin, ACCOUNT_REGISTER_RATE_LIMIT);
				return;
			}
		}

		if (s_setLogin.count(pending->szLogin))
		{
			Reply(dwHandle, c_pszHost, pending->szLogin, ACCOUNT_REGISTER_LOGIN_TAKEN);
			return;
		}
		if (s_setEmail.count(pending->szEmail))
		{
			Reply(dwHandle, c_pszHost, pending->szLogin, ACCOUNT_REGISTER_EMAIL_TAKEN);
			return;
		}

		// back-pressure like the login: all password workers busy
		if (authpw::InFlight() >= (size_t) authpw::Config().iQueueMax || !authpw::IsRunning())
		{
			Reply(dwHandle, c_pszHost, pending->szLogin, ACCOUNT_REGISTER_BUSY);
			return;
		}

		if (s_cfg.iGlobalPerMinute > 0)
			s_dqGlobal.push_back(now);

		memcpy(pending->szPassword, pinfo->passwd, uPassLen);
		pending->szPassword[uPassLen] = '\0';

		locale_text::LangId lang = locale_text::GetDefaultLanguage();
		locale_text::FindLanguage(pinfo->language, sizeof(pinfo->language), lang);
		strlcpy(pending->szLanguage, locale_text::GetLanguageCode(lang), sizeof(pending->szLanguage));

		s_setLogin.insert(pending->szLogin);
		s_setEmail.insert(pending->szEmail);
		d->SetLoginPending(true);	// no login and no second request while this one runs

		sys_log(0, "ACCOUNT_REGISTER: %s login %s: checking", c_pszHost, pending->szLogin);
		SendCheckQuery(pending.release());
	}

	void OnCheckResult(SQLMsg* pMsg, CReturnQueryInfo* qi)
	{
		SRegisterPending* p = (SRegisterPending*) qi->pvData;

		if (pMsg->uiSQLErrno || !pMsg->Get())
		{
			Finish(p, ACCOUNT_REGISTER_ERROR);
			return;
		}

		bool bLoginTaken = false, bEmailTaken = false;
		for (uint32_t i = 0; i < pMsg->Get()->uiNumRows; ++i)
		{
			MYSQL_ROW row = mysql_fetch_row(pMsg->Get()->pSQLResult);
			if (!row)
				break;
			if (row[0] && !strcasecmp(row[0], p->szLogin))
				bLoginTaken = true;
			if (row[1] && !strcasecmp(row[1], p->szEmail))
				bEmailTaken = true;
		}

		if (bLoginTaken || bEmailTaken)
		{
			Finish(p, bLoginTaken ? ACCOUNT_REGISTER_LOGIN_TAKEN : ACCOUNT_REGISTER_EMAIL_TAKEN);
			return;
		}

		if (p->bAfterInsert)
		{
			// 1062 without a matching row: should not happen
			sys_err("ACCOUNT_REGISTER: login %s: duplicate key on insert, but no matching account found", p->szLogin);
			Finish(p, ACCOUNT_REGISTER_ERROR);
			return;
		}

		// client gone in the meantime: no hash, no account
		if (!DESC_MANAGER::instance().FindByHandle(p->dwHandle))
		{
			Finish(p, ACCOUNT_REGISTER_ERROR);
			return;
		}

		auto job = std::make_unique<SAuthPasswordJob>();
		job->bRegister = true;
		job->dwHandle = p->dwHandle;
		job->dwAddr = p->dwAddr;
		strlcpy(job->szHost, p->szHost, sizeof(job->szHost));
		strlcpy(job->szLogin, p->szLogin, sizeof(job->szLogin));
		strlcpy(job->szEmail, p->szEmail, sizeof(job->szEmail));
		strlcpy(job->szLanguage, p->szLanguage, sizeof(job->szLanguage));
		memcpy(job->szPassword, p->szPassword, sizeof(job->szPassword));
		sodium_memzero(p->szPassword, sizeof(p->szPassword));

		if (authpw::Submit(job) != authpw::ESubmit::OK)
		{
			Finish(p, ACCOUNT_REGISTER_BUSY);
			return;	// job (if not taken) wipes itself
		}

		// reservations stay until the insert result; the job carries the data from here on
		delete p;
	}

	void OnHashDone(SAuthPasswordJob& job)
	{
		auto p = std::make_unique<SRegisterPending>();
		p->dwHandle = job.dwHandle;
		p->dwAddr = job.dwAddr;
		strlcpy(p->szHost, job.szHost, sizeof(p->szHost));
		strlcpy(p->szLogin, job.szLogin, sizeof(p->szLogin));
		strlcpy(p->szEmail, job.szEmail, sizeof(p->szEmail));
		strlcpy(p->szLanguage, job.szLanguage, sizeof(p->szLanguage));

		if (!job.bNewHash)
		{
			sys_err("ACCOUNT_REGISTER: login %s: argon2id hash could not be computed (memory?)", p->szLogin);
			Finish(p.release(), ACCOUNT_REGISTER_ERROR);
			return;
		}

		if (!DESC_MANAGER::instance().FindByHandle(p->dwHandle))
		{
			Finish(p.release(), ACCOUNT_REGISTER_ERROR);	// client gone during the hash: no account
			return;
		}

		dcode::Generate(p->szDeleteCode, sizeof(p->szDeleteCode));

		// [G-11] Teil 3: only the hash is stored (bound to the login); the code goes to the client once
		const std::string stCodeHash = dcode::Hash(s_stDeleteCodePepper, p->szLogin, p->szDeleteCode);
		if (stCodeHash.size() != dcode::kStoredLength)
		{
			sys_err("ACCOUNT_REGISTER: login %s: delete code hash could not be computed", p->szLogin);
			Finish(p.release(), ACCOUNT_REGISTER_ERROR);
			return;
		}

		char szLogin[LOGIN_MAX_LEN * 2 + 1];
		char szEmail[EMAIL_MAX_LEN * 2 + 1];
		char szHash[sizeof(job.szNewHash) * 2 + 1];
		DBManager::instance().EscapeString(szLogin, sizeof(szLogin), p->szLogin, strlen(p->szLogin));
		DBManager::instance().EscapeString(szEmail, sizeof(szEmail), p->szEmail, strlen(p->szEmail));
		DBManager::instance().EscapeString(szHash, sizeof(szHash), job.szNewHash, strlen(job.szNewHash));

		// "password='...'"/"delete_code_hash='...'" form: AsyncSQL log lines mask the values ([F-05a] QueryForLog)
		SRegisterPending* pRaw = p.release();
		DBManager::instance().ReturnQuery(QID_REGISTER_INSERT, pRaw->dwHandle, pRaw,
				"INSERT INTO account SET login='%s', password='%s', email='%s', social_id='', delete_code_hash='%s', status='%s', create_time=NOW()",
				szLogin, szHash, szEmail, stCodeHash.c_str(), s_cfg.bEmailConfirm ? "UNCONF" : "OK");
		sodium_memzero(szHash, sizeof(szHash));
	}

	void OnInsertResult(SQLMsg* pMsg, CReturnQueryInfo* qi)
	{
		SRegisterPending* p = (SRegisterPending*) qi->pvData;

		if (pMsg->uiSQLErrno == kErrDupKey)
		{
			// taken in the meantime (e.g. website): find out which one for the answer
			p->bAfterInsert = true;
			SendCheckQuery(p);
			return;
		}

		if (pMsg->uiSQLErrno || !pMsg->Get() || pMsg->Get()->uiAffectedRows != 1 || !pMsg->Get()->uiInsertID)
		{
			Finish(p, ACCOUNT_REGISTER_ERROR);
			return;
		}

		const uint32_t dwAccountID = pMsg->Get()->uiInsertID;

		if (s_cfg.bEmailConfirm)
		{
			char szEmail[EMAIL_MAX_LEN * 2 + 1];
			char szLanguage[sizeof(p->szLanguage) * 2 + 1];
			DBManager::instance().EscapeString(szEmail, sizeof(szEmail), p->szEmail, strlen(p->szEmail));
			DBManager::instance().EscapeString(szLanguage, sizeof(szLanguage), p->szLanguage, strlen(p->szLanguage));
			DBManager::instance().Query("INSERT INTO account_mail_queue SET account_id=%u, type='verify', email='%s', language='%s'",
					dwAccountID, szEmail, szLanguage);
		}

		if (!netguard::IsExempt(p->dwAddr))
			s_mapIP[p->dwAddr].dqCreated.push_back(get_global_time());

		sys_log(0, "ACCOUNT_REGISTER: account %u created (login %s, status %s)", dwAccountID, p->szLogin, s_cfg.bEmailConfirm ? "UNCONF" : "OK");

		const uint32_t dwCode = (uint32_t) strtoul(p->szDeleteCode, nullptr, 10);
		Finish(p, s_cfg.bEmailConfirm ? ACCOUNT_REGISTER_OK : ACCOUNT_REGISTER_OK_NO_CONFIRM, dwCode);
	}
}
