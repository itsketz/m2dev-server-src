#include "stdafx.h"
#include "constants.h"
#include "config.h"
#include "input.h"
#include "desc_client.h"
#include "desc_manager.h"
#include "protocol.h"
#include "locale_service.h"
#include "db.h"
#include "net_guard.h"
#include "auth_password.h"
#include "account_register.h"

extern time_t get_global_time();

// [2d] Login throttle per IP: limits and the table live in net_guard.cpp now
// (LOGIN_FAIL_LIMIT / LOGIN_BLOCK_TIME, periodic cleanup, exempt proxy addresses).
// RecordLoginFailure keeps its name for db.cpp / input_db.cpp. ClearLoginFailure was removed:
// a successful login reset the counter of the address, so with one valid account an attacker
// could reset the limit between guesses. The counter now expires LOGIN_BLOCK_TIME after the
// last failure.
void RecordLoginFailure(const char* hostName)
{
	netguard::RecordLoginFailure(hostName);
}

static bool IsLoginRateLimited(const char* hostName)
{
	return netguard::IsLoginBlocked(hostName);
}

bool FN_IS_VALID_LOGIN_STRING(const char *str)
{
	const char*	tmp;

	if (!str || !*str)
		return false;

	if (strlen(str) < 2)
		return false;

	for (tmp = str; *tmp; ++tmp)
	{
		// 알파벳과 수자만 허용
		if (isdigit(*tmp) || isalpha(*tmp))
			continue;

		// 캐나다는 몇몇 특수문자 허용
		if (LC_IsCanada())
		{
			switch (*tmp)
			{
				case ' ':
				case '_':
				case '-':
				case '.':
				case '!':
				case '@':
				case '#':
				case '$':
				case '%':
				case '^':
				case '&':
				case '*':
				case '(':
				case ')':
					continue;
			}
		}

		if (LC_IsYMIR() == true || LC_IsKorea() == true)
		{
			switch (*tmp)
			{
				case '-' :
				case '_' :
					continue;
			}
		}

		if (LC_IsBrazil() == true)
		{
			switch (*tmp)
			{
				case '_' :
				case '-' :
				case '=' :
					continue;
			}
		}

		if (LC_IsJapan() == true)
		{
			switch (*tmp)
			{
				case '-' :
				case '_' :
				case '@':
				case '#':
					continue;
			}
		}

		return false;
	}

	return true;
}

CInputAuth::CInputAuth()
{
	RegisterHandlers();
}

int CInputAuth::HandlePong(LPDESC d, const char*)
{
	Pong(d);
	return 0;
}

int CInputAuth::HandleLogin3(LPDESC d, const char* c_pData)
{
	Login(d, c_pData);
	return 0;
}

// [F-05b] registration: only here (PHASE_AUTH, i.e. after the key exchange); the handshake phase
// ignores the header ("Handshake phase does not handle packet"), game cores do not register it
int CInputAuth::HandleAccountRegister(LPDESC d, const char* c_pData)
{
	accreg::HandleRequest(d, c_pData);
	return 0;
}

void CInputAuth::RegisterHandlers()
{
	m_handlers[CG::PONG]   = &CInputAuth::HandlePong;
	m_handlers[CG::LOGIN3] = &CInputAuth::HandleLogin3;
	m_handlers[CG::ACCOUNT_REGISTER] = &CInputAuth::HandleAccountRegister;	// [F-05b]
}

void CInputAuth::Login(LPDESC d, const char * c_pData)
{
	TPacketCGLogin3 * pinfo = (TPacketCGLogin3 *) c_pData;

	// [F-05a] the password must not stay in the input buffer of the connection after this handler
	// (the buffer is reused, but its old bytes stay in memory); the copy for the check is wiped
	// by the worker (SAuthPasswordJob) or when it is freed (FreeAuthLoginInfo)
	struct SWipeInput
	{
		TPacketCGLogin3 * p;
		~SWipeInput() { sodium_memzero(p->passwd, sizeof(p->passwd)); }
	} wipeInput{pinfo};

	if (!g_bAuthServer)
	{
		sys_err ("CInputAuth class is not for game server. IP %s might be a hacker.",
			inet_ntoa(d->GetAddr().sin_addr));
		d->DelayedDisconnect(5);
		return;
	}

	// [2d] one password check per connection at a time; the real client waits for the answer
	if (d->IsLoginPending())
	{
		sys_log(0, "InputAuth::Login : %s sent another login while one is pending, ignored", d->GetHostName());
		return;
	}

	// Rate limiting: block IPs with too many failed attempts
	if (IsLoginRateLimited(d->GetHostName()))
	{
		sys_log(0, "InputAuth::Login : RATE LIMITED IP %s", d->GetHostName());
		LoginFailure(d, "BLOCK");
		d->DelayedDisconnect(3);
		return;
	}

	// string 무결성을 위해 복사
	char login[LOGIN_MAX_LEN + 1];
	trim_and_lower(pinfo->login, login, sizeof(login));

	sys_log(0, "InputAuth::Login : %s(%zu) desc %p",
			login, strlen(login), get_pointer(d));

	// check login string
	if (false == FN_IS_VALID_LOGIN_STRING(login))
	{
		sys_log(0, "InputAuth::Login : IS_NOT_VALID_LOGIN_STRING(%s) desc %p",
				login, get_pointer(d));
		LoginFailure(d, "NOID");
		return;
	}

	if (g_bNoMoreClient)
	{
		TPacketGCLoginFailure failurePacket;

		failurePacket.header = GC::LOGIN_FAILURE;
		failurePacket.length = sizeof(failurePacket);
		strlcpy(failurePacket.szStatus, "SHUTDOWN", sizeof(failurePacket.szStatus));

		d->Packet(&failurePacket, sizeof(failurePacket));
		return;
	}

	if (DESC_MANAGER::instance().FindByLoginName(login))
	{
		LoginFailure(d, "ALREADY");
		return;
	}

	// [F-05a] back-pressure: all password workers busy (AUTH_PASSWORD_QUEUE) -> no account query.
	// "FULL" is shown by the client as "too many users"; nothing is counted as a failed login.
	if (authpw::InFlight() >= (size_t) authpw::Config().iQueueMax)
	{
		sys_log(0, "InputAuth::Login : password check queue full (%zu), %s gets FULL", authpw::InFlight(), d->GetHostName());
		LoginFailure(d, "FULL");
		return;
	}

	DWORD dwKey = DESC_MANAGER::instance().CreateLoginKey(d);
	d->SetLoginPending(true);
	if (perf::Enabled())
		d->SetPerfStamp(0, perf::NowUs());	// [5a] Ende: CInputDB::AuthLogin

	sys_log(0, "InputAuth::Login : key %u login %s", dwKey, login);

	TPacketCGLogin3 * p = M2_NEW TPacketCGLogin3;
	thecore_memcpy(p, pinfo, sizeof(TPacketCGLogin3));

	char szLogin[LOGIN_MAX_LEN * 2 + 1];
	DBManager::instance().EscapeString(szLogin, sizeof(szLogin), login, strlen(login));

	// [F-05a] Only the login name goes into the SQL text: the stored hash is checked in this process
	// (worker threads, auth_password.h). Before, the password was sent escaped in
	// "SELECT PASSWORD('<password>'),password,..." (general/slow query log, process list, error logs).
	// The CHANNEL_SERVICE_LOGIN branch (login starting with '[', plaintext comparison in SQL) was
	// removed: FN_IS_VALID_LOGIN_STRING never accepts '[', so it was unreachable.
	// [G-11] Teil 3: the second column used to be social_id (last 7 digits = delete code, plaintext). It went
	// with the login to every core; db now reads the code (hash) from the account row when deleting.
	DBManager::instance().ReturnQuery(QID_AUTH_LOGIN, dwKey, p,
			"SELECT password,'',id,status,availDt - NOW() > 0,"
			"UNIX_TIMESTAMP(silver_expire),"
			"UNIX_TIMESTAMP(gold_expire),"
			"UNIX_TIMESTAMP(safebox_expire),"
			"UNIX_TIMESTAMP(autoloot_expire),"
			"UNIX_TIMESTAMP(fish_mind_expire),"
			"UNIX_TIMESTAMP(marriage_fast_expire),"
			"UNIX_TIMESTAMP(money_drop_rate_expire),"
			"UNIX_TIMESTAMP(create_time)"
			" FROM account WHERE login='%s'",
			szLogin);
}

int CInputAuth::Analyze(LPDESC d, uint16_t wHeader, const char * c_pData)
{
	if (!g_bAuthServer)
	{
		sys_err ("CInputAuth class is not for game server. IP %s might be a hacker.",
			inet_ntoa(d->GetAddr().sin_addr));
		d->DelayedDisconnect(5);
		return 0;
	}

	auto it = m_handlers.find(wHeader);
	if (it == m_handlers.end())
	{
		sys_err("This phase does not handle this header %d (0x%x)(phase: AUTH)", wHeader, wHeader);
		return 0;
	}

	return (this->*(it->second))(d, c_pData);
}
