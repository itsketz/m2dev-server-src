#include "stdafx.h"
#ifndef M2_OS_WINDOWS
#include <ifaddrs.h>
#endif

#include "config.h"
#include "net_guard.h"

// [2d] See net_guard.h. Everything here runs in the single game main thread.

TNetGuardConfig g_netGuard;

namespace
{
	std::set<uint32_t>	s_setExemptIP;		// CONNECT_LIMIT_EXEMPT_IP + PROXY_IP
	std::set<uint32_t>	s_setP2PAllowIP;	// P2P_ALLOW_IP + own/local addresses
	std::vector<std::string>	s_vecP2PAllowConfigured;	// for the start log only

	struct TIPState
	{
		int		iOpen = 0;			// open client connections
		DWORD	dwWindowStart = 0;	// start of the current CONNECT_RATE_WINDOW
		int		iWindowCount = 0;	// connection attempts in the window (refused ones included)
		int		iRejected = 0;		// refused in the window
	};

	std::unordered_map<uint32_t, TIPState>	s_mapIP;
	std::unordered_map<uint32_t, DWORD>		s_mapP2PRejectLog;	// last log time per refused P2P address

	struct TLoginFail
	{
		int		iCount = 0;
		DWORD	dwLast = 0;
	};

	std::unordered_map<std::string, TLoginFail>	s_mapLoginFail;

	// [G-01]/[R2-02] second secrets per account: locks reported by the db, attempt interval
	struct TSecretFail
	{
		DWORD	dwLockStart = 0;	// 0 = no lock known
		DWORD	dwLockMs = 0;		// lock length from dwLockStart
		DWORD	dwLastAttempt = 0;	// 0 = no attempt recorded (SecretAttemptWait)
	};

	static_assert((int) netguard::SECRET_SAFEBOX_PASSWORD == (int) SECRET_KIND_SAFEBOX_PASSWORD
			&& (int) netguard::SECRET_DELETE_CODE == (int) SECRET_KIND_DELETE_CODE
			&& (int) netguard::SECRET_MAX == (int) SECRET_KIND_MAX, "netguard::ESecret must match ESecretKind (common/tables.h)");

	std::unordered_map<DWORD, TSecretFail>	s_mapSecretFail[netguard::SECRET_MAX];

	void GetSecretLimits(netguard::ESecret eSecret, int & riLimit, int & riBlockSec)
	{
		switch (eSecret)
		{
			case netguard::SECRET_SAFEBOX_PASSWORD:
				riLimit = g_netGuard.iSafeboxPwFailLimit;
				riBlockSec = g_netGuard.iSafeboxPwBlockSec;
				return;

			case netguard::SECRET_DELETE_CODE:
				riLimit = g_netGuard.iDeleteCodeFailLimit;
				riBlockSec = g_netGuard.iDeleteCodeBlockSec;
				return;

			default:
				riLimit = 0;
				riBlockSec = 0;
				return;
		}
	}

	const char * GetSecretName(netguard::ESecret eSecret)
	{
		switch (eSecret)
		{
			case netguard::SECRET_SAFEBOX_PASSWORD:	return "safebox password";
			case netguard::SECRET_DELETE_CODE:		return "character delete code";
			default:								return "secret";
		}
	}

	DWORD	s_dwLastSweep = 0;

	const char * IPToString(uint32_t dwAddr)
	{
		struct in_addr in;
		in.s_addr = dwAddr;
		return inet_ntoa(in);
	}

	bool IsLoopback(uint32_t dwAddr)
	{
		return (ntohl(dwAddr) >> 24) == 127;
	}

	// Space/tab separated list of dotted IPv4 addresses. Invalid entries are reported and skipped.
	void ParseIPList(const char * c_pszValue, const char * c_pszKey, std::set<uint32_t> & rSet, std::vector<std::string> * pvecNames = NULL)
	{
		char szBuf[256];
		strlcpy(szBuf, c_pszValue, sizeof(szBuf));

		char * last = NULL;
		for (char * v = strtok_r(szBuf, " \t\r\n", &last); v; v = strtok_r(NULL, " \t\r\n", &last))
		{
			uint32_t dwAddr = inet_addr(v);

			if (dwAddr == INADDR_NONE)
			{
				fprintf(stderr, "%s: '%s' is not an IPv4 address, ignored\n", c_pszKey, v);
				continue;
			}

			rSet.insert(dwAddr);

			if (pvecNames)
				pvecNames->push_back(v);
		}
	}

	void AddAddressString(std::set<uint32_t> & rSet, const char * c_pszAddr)
	{
		if (!c_pszAddr || !*c_pszAddr || !strcmp(c_pszAddr, "0"))
			return;

		uint32_t dwAddr = inet_addr(c_pszAddr);

		if (dwAddr != INADDR_NONE)
			rSet.insert(dwAddr);
	}

	// All IPv4 addresses of this machine: cores on the same host connect from one of them.
	void AddLocalAddresses(std::set<uint32_t> & rSet)
	{
#ifndef M2_OS_WINDOWS
		struct ifaddrs * ifaddrp = NULL;

		if (0 != getifaddrs(&ifaddrp))
			return;

		for (struct ifaddrs * ifap = ifaddrp; ifap; ifap = ifap->ifa_next)
		{
			if (!ifap->ifa_addr || ifap->ifa_addr->sa_family != AF_INET)
				continue;

			rSet.insert(((struct sockaddr_in *) ifap->ifa_addr)->sin_addr.s_addr);
		}

		freeifaddrs(ifaddrp);
#else
		WSADATA wsa_data;

		if (WSAStartup(0x0101, &wsa_data))
			return;

		char szHostName[256];

		if (0 == gethostname(szHostName, sizeof(szHostName)))
		{
			HOSTENT * pHostEnt = gethostbyname(szHostName);

			if (pHostEnt && pHostEnt->h_addrtype == AF_INET)
			{
				for (int n = 0; pHostEnt->h_addr_list[n]; ++n)
				{
					uint32_t dwAddr;
					memcpy(&dwAddr, pHostEnt->h_addr_list[n], sizeof(dwAddr));
					rSet.insert(dwAddr);
				}
			}
		}

		WSACleanup();
#endif
	}

	int ParseInt(const char * c_pszValue, int iMin, int iMax)
	{
		int iValue = atoi(c_pszValue);
		return MINMAX(iMin, iValue, iMax);
	}
}

bool NetGuard_ParseConfigToken(const char * token_string, const char * value_string)
{
	TOKEN("max_connections_per_ip")		{ g_netGuard.iMaxConnectionsPerIP = ParseInt(value_string, 0, 65535); return true; }
	TOKEN("connect_rate_limit")			{ g_netGuard.iConnectRateLimit = ParseInt(value_string, 0, 1000000); return true; }
	TOKEN("connect_rate_window")		{ g_netGuard.iConnectRateWindowSec = ParseInt(value_string, 1, 3600); return true; }
	TOKEN("handshake_timeout")			{ g_netGuard.iHandshakeTimeoutSec = ParseInt(value_string, 1, 300); return true; }
	TOKEN("incomplete_packet_timeout")	{ g_netGuard.iIncompletePacketTimeoutSec = ParseInt(value_string, 0, 3600); return true; }
	TOKEN("packet_rate_limit")			{ g_netGuard.iPacketRateLimit = ParseInt(value_string, 0, 1000000); return true; }
	TOKEN("packet_rate_burst")			{ g_netGuard.iPacketRateBurst = ParseInt(value_string, 1, 10000000); return true; }
	TOKEN("input_byte_rate_limit")		{ g_netGuard.iByteRateLimit = ParseInt(value_string, 0, 1 << 30); return true; }
	TOKEN("input_byte_rate_burst")		{ g_netGuard.iByteRateBurst = ParseInt(value_string, 65536, 1 << 30); return true; }
	TOKEN("login_fail_limit")			{ g_netGuard.iLoginFailLimit = ParseInt(value_string, 0, 1000000); return true; }
	TOKEN("login_block_time")			{ g_netGuard.iLoginBlockSec = ParseInt(value_string, 1, 86400); return true; }
	TOKEN("command_rate_limit")			{ g_netGuard.iCommandRateLimit = ParseInt(value_string, 0, 100000); return true; }
	TOKEN("command_rate_burst")			{ g_netGuard.iCommandRateBurst = ParseInt(value_string, 1, 1000000); return true; }
	TOKEN("speedhack_disconnect")		{ g_netGuard.iSpeedHackDisconnect = ParseInt(value_string, 0, 1); return true; }
	TOKEN("speedhack_disconnect_count")	{ g_netGuard.iSpeedHackDisconnectCount = ParseInt(value_string, 1, 1000); return true; }
	TOKEN("speedhack_disconnect_window")	{ g_netGuard.iSpeedHackDisconnectWindowSec = ParseInt(value_string, 1, 3600); return true; }
	TOKEN("safebox_password_fail_limit")	{ g_netGuard.iSafeboxPwFailLimit = ParseInt(value_string, 0, 1000000); return true; }
	TOKEN("safebox_password_block_time")	{ g_netGuard.iSafeboxPwBlockSec = ParseInt(value_string, 1, 604800); return true; }
	TOKEN("safebox_password_change_interval")	{ g_netGuard.iSafeboxPwChangeIntervalSec = ParseInt(value_string, 0, 3600); return true; }
	TOKEN("delete_code_fail_limit")		{ g_netGuard.iDeleteCodeFailLimit = ParseInt(value_string, 0, 1000000); return true; }
	TOKEN("delete_code_block_time")		{ g_netGuard.iDeleteCodeBlockSec = ParseInt(value_string, 1, 604800); return true; }
	TOKEN("auth_phase_timeout")			{ g_netGuard.iAuthPhaseTimeoutSec = ParseInt(value_string, 0, 86400); return true; }
	TOKEN("login_phase_timeout")		{ g_netGuard.iLoginPhaseTimeoutSec = ParseInt(value_string, 0, 86400); return true; }
	TOKEN("select_phase_timeout")		{ g_netGuard.iSelectPhaseTimeoutSec = ParseInt(value_string, 0, 604800); return true; }
	TOKEN("connect_limit_exempt_ip")	{ ParseIPList(value_string, "CONNECT_LIMIT_EXEMPT_IP", s_setExemptIP); return true; }
	TOKEN("p2p_allow_ip")				{ ParseIPList(value_string, "P2P_ALLOW_IP", s_setP2PAllowIP, &s_vecP2PAllowConfigured); return true; }

	return false;
}

void NetGuard_Init()
{
	// Burst values below the rate would make the sustained rate unreachable.
	if (g_netGuard.iPacketRateLimit > 0)
		g_netGuard.iPacketRateBurst = MAX(g_netGuard.iPacketRateBurst, g_netGuard.iPacketRateLimit);

	if (g_netGuard.iByteRateLimit > 0)
		g_netGuard.iByteRateBurst = MAX(g_netGuard.iByteRateBurst, g_netGuard.iByteRateLimit);

	if (g_netGuard.iCommandRateLimit > 0)
		g_netGuard.iCommandRateBurst = MAX(g_netGuard.iCommandRateBurst, g_netGuard.iCommandRateLimit);

#ifdef ENABLE_PROXY_IP
	// Behind a proxy every client has the proxy address: per-IP limits would hit everybody.
	if (!g_stProxyIP.empty())
		AddAddressString(s_setExemptIP, g_stProxyIP.c_str());
#endif

	// P2P peers: explicitly configured + this machine + the core/DB/auth master addresses
	// from the configuration. Other hosts must be listed in P2P_ALLOW_IP.
	AddLocalAddresses(s_setP2PAllowIP);
	AddAddressString(s_setP2PAllowIP, g_szPublicIP);
	AddAddressString(s_setP2PAllowIP, g_szInternalIP);
	AddAddressString(s_setP2PAllowIP, db_addr);
	AddAddressString(s_setP2PAllowIP, g_stAuthMasterIP.c_str());

	sys_log(0, "NETGUARD: max_connections_per_ip %d, connect_rate %d/%ds, handshake_timeout %ds, incomplete_packet_timeout %ds",
			g_netGuard.iMaxConnectionsPerIP, g_netGuard.iConnectRateLimit, g_netGuard.iConnectRateWindowSec,
			g_netGuard.iHandshakeTimeoutSec, g_netGuard.iIncompletePacketTimeoutSec);
	sys_log(0, "NETGUARD: packet_rate %d/s burst %d, input_bytes %d/s burst %d, login_fail_limit %d block %ds, exempt ips %zu",
			g_netGuard.iPacketRateLimit, g_netGuard.iPacketRateBurst, g_netGuard.iByteRateLimit, g_netGuard.iByteRateBurst,
			g_netGuard.iLoginFailLimit, g_netGuard.iLoginBlockSec, s_setExemptIP.size());
	sys_log(0, "NETGUARD: phase timeouts auth %ds, login %ds, select %ds (0 = off)",
			g_netGuard.iAuthPhaseTimeoutSec, g_netGuard.iLoginPhaseTimeoutSec, g_netGuard.iSelectPhaseTimeoutSec);

	sys_log(0, "NETGUARD: command_rate %d/s burst %d (players, 0 = off)", g_netGuard.iCommandRateLimit, g_netGuard.iCommandRateBurst);
	sys_log(0, "NETGUARD: speedhack disconnect %d after %d detections in %ds",
			g_netGuard.iSpeedHackDisconnect, g_netGuard.iSpeedHackDisconnectCount, g_netGuard.iSpeedHackDisconnectWindowSec);
	sys_log(0, "NETGUARD: safebox password fail_limit %d block %ds change_interval %ds (0 = off)",
			g_netGuard.iSafeboxPwFailLimit, g_netGuard.iSafeboxPwBlockSec, g_netGuard.iSafeboxPwChangeIntervalSec);

	sys_log(0, "NETGUARD: delete code fail_limit %d block %ds (0 = off)", g_netGuard.iDeleteCodeFailLimit, g_netGuard.iDeleteCodeBlockSec);

	std::string stAllowed;
	for (uint32_t dwAddr : s_setP2PAllowIP)
	{
		if (!stAllowed.empty())
			stAllowed += ' ';
		stAllowed += IPToString(dwAddr);
	}
	sys_log(0, "NETGUARD: P2P peers allowed from 127.0.0.0/8 %s (configured P2P_ALLOW_IP entries: %zu)",
			stAllowed.c_str(), s_vecP2PAllowConfigured.size());
}

namespace netguard
{
	bool IsExempt(uint32_t dwAddr)
	{
		return s_setExemptIP.find(dwAddr) != s_setExemptIP.end();
	}

	bool OnAccept(uint32_t dwAddr)
	{
		if (IsExempt(dwAddr))
			return true;

		if (g_netGuard.iMaxConnectionsPerIP <= 0 && g_netGuard.iConnectRateLimit <= 0)
			return true;

		const DWORD dwNow = get_dword_time();
		TIPState & r = s_mapIP[dwAddr];

		if (r.dwWindowStart == 0 || dwNow - r.dwWindowStart >= (DWORD) g_netGuard.iConnectRateWindowSec * 1000)
		{
			if (r.iRejected > 1)
				sys_log(0, "NETGUARD: %s: %d connections refused in the last window", IPToString(dwAddr), r.iRejected);

			r.dwWindowStart = dwNow;
			r.iWindowCount = 0;
			r.iRejected = 0;
		}

		// Refused attempts count as well, so a client that keeps flooding stays refused.
		++r.iWindowCount;

		const char * c_pszReason = NULL;

		if (g_netGuard.iConnectRateLimit > 0 && r.iWindowCount > g_netGuard.iConnectRateLimit)
			c_pszReason = "CONNECT_RATE_LIMIT";
		else if (g_netGuard.iMaxConnectionsPerIP > 0 && r.iOpen >= g_netGuard.iMaxConnectionsPerIP)
			c_pszReason = "MAX_CONNECTIONS_PER_IP";

		if (c_pszReason)
		{
			// one line per incident (= window); the summary follows when the window ends
			if (r.iRejected++ == 0)
				sys_err("NETGUARD: refusing connections from %s (%s: open %d, %d attempts in %d s); further refusals are summarized",
						IPToString(dwAddr), c_pszReason, r.iOpen, r.iWindowCount, g_netGuard.iConnectRateWindowSec);
			return false;
		}

		++r.iOpen;
		return true;
	}

	void OnClose(uint32_t dwAddr)
	{
		auto it = s_mapIP.find(dwAddr);

		if (it != s_mapIP.end() && it->second.iOpen > 0)
			--it->second.iOpen;
	}

	bool IsP2PPeerAllowed(uint32_t dwAddr)
	{
		if (IsLoopback(dwAddr) || s_setP2PAllowIP.find(dwAddr) != s_setP2PAllowIP.end())
			return true;

		const DWORD dwNow = get_dword_time();

		if (s_mapP2PRejectLog.size() > 4096)
			s_mapP2PRejectLog.clear();

		auto it = s_mapP2PRejectLog.find(dwAddr);

		if (it == s_mapP2PRejectLog.end() || dwNow - it->second >= 600 * 1000)
		{
			sys_err("NETGUARD: P2P connection from %s refused (not a known core address; add it to P2P_ALLOW_IP if it is a core of this server)",
					IPToString(dwAddr));
			s_mapP2PRejectLog[dwAddr] = dwNow;
		}

		return false;
	}

	bool IsLoginBlocked(const char * c_pszHost)
	{
		if (g_netGuard.iLoginFailLimit <= 0)
			return false;

		if (IsExempt(inet_addr(c_pszHost)))
			return false;

		auto it = s_mapLoginFail.find(c_pszHost);

		if (it == s_mapLoginFail.end())
			return false;

		if (get_dword_time() - it->second.dwLast >= (DWORD) g_netGuard.iLoginBlockSec * 1000)
		{
			s_mapLoginFail.erase(it);
			return false;
		}

		return it->second.iCount >= g_netGuard.iLoginFailLimit;
	}

	void RecordLoginFailure(const char * c_pszHost)
	{
		if (g_netGuard.iLoginFailLimit <= 0 || IsExempt(inet_addr(c_pszHost)))
			return;

		const DWORD dwNow = get_dword_time();
		TLoginFail & r = s_mapLoginFail[c_pszHost];

		if (r.dwLast && dwNow - r.dwLast >= (DWORD) g_netGuard.iLoginBlockSec * 1000)
			r.iCount = 0;

		r.dwLast = dwNow;

		if (++r.iCount == g_netGuard.iLoginFailLimit)
			sys_err("NETGUARD: %s blocked for logins for %d s after %d failed attempts", c_pszHost, g_netGuard.iLoginBlockSec, r.iCount);
	}

	int SecretLockRemaining(ESecret eSecret, DWORD dwAccountID)
	{
		if (eSecret >= SECRET_MAX)
			return 0;

		auto & rMap = s_mapSecretFail[eSecret];
		auto it = rMap.find(dwAccountID);

		if (it == rMap.end() || !it->second.dwLockStart)
			return 0;

		const DWORD dwElapsed = get_dword_time() - it->second.dwLockStart;

		if (dwElapsed >= it->second.dwLockMs)
		{
			it->second.dwLockStart = 0;
			it->second.dwLockMs = 0;
			return 0;
		}

		return (int) ((it->second.dwLockMs - dwElapsed + 999) / 1000);
	}

	TSecretGuardLimits SecretLimits(ESecret eSecret)
	{
		int iLimit, iBlockSec;
		GetSecretLimits(eSecret, iLimit, iBlockSec);

		TSecretGuardLimits limits{};
		limits.dwFailLimit = (uint32_t) MAX(0, iLimit);
		limits.dwBlockSec = (uint32_t) MAX(1, iBlockSec);
		return limits;
	}

	void OnSecretLock(ESecret eSecret, DWORD dwAccountID, int iRemainSec, int iStartedCount)
	{
		if (eSecret >= SECRET_MAX || iRemainSec <= 0)
			return;

		TSecretFail & r = s_mapSecretFail[eSecret][dwAccountID];
		r.dwLockStart = get_dword_time();
		if (!r.dwLockStart)
			r.dwLockStart = 1;
		r.dwLockMs = (DWORD) MIN(iRemainSec, 604800) * 1000;

		if (iStartedCount > 0)
			sys_err("NETGUARD: account %u: %s locked for %d s after %d wrong entries", dwAccountID, GetSecretName(eSecret), iRemainSec, iStartedCount);
	}

	void ClearSecretLock(ESecret eSecret, DWORD dwAccountID)
	{
		if (eSecret >= SECRET_MAX)
			return;

		auto & rMap = s_mapSecretFail[eSecret];
		auto it = rMap.find(dwAccountID);

		if (it == rMap.end())
			return;

		it->second.dwLockStart = 0;
		it->second.dwLockMs = 0;
	}

	int SecretAttemptWait(ESecret eSecret, DWORD dwAccountID, int iIntervalSec)
	{
		if (iIntervalSec <= 0 || eSecret >= SECRET_MAX)
			return 0;

		const DWORD dwNow = get_dword_time();
		TSecretFail & r = s_mapSecretFail[eSecret][dwAccountID];
		const DWORD dwInterval = (DWORD) iIntervalSec * 1000;

		if (r.dwLastAttempt && dwNow - r.dwLastAttempt < dwInterval)
			return (int) ((dwInterval - (dwNow - r.dwLastAttempt) + 999) / 1000);

		r.dwLastAttempt = dwNow;
		return 0;
	}

	void Sweep()
	{
		const DWORD dwNow = get_dword_time();

		if (dwNow - s_dwLastSweep < 1000)
			return;

		s_dwLastSweep = dwNow;

		const DWORD dwWindow = (DWORD) g_netGuard.iConnectRateWindowSec * 1000;

		for (auto it = s_mapIP.begin(); it != s_mapIP.end();)
		{
			TIPState & r = it->second;

			if (dwNow - r.dwWindowStart >= dwWindow)
			{
				if (r.iRejected > 1)
					sys_log(0, "NETGUARD: %s: %d connections refused in the last window", IPToString(it->first), r.iRejected);

				r.iRejected = 0;
				r.iWindowCount = 0;
				r.dwWindowStart = dwNow;

				if (r.iOpen == 0)
				{
					it = s_mapIP.erase(it);
					continue;
				}
			}

			++it;
		}

		const DWORD dwBlock = (DWORD) g_netGuard.iLoginBlockSec * 1000;

		for (auto it = s_mapLoginFail.begin(); it != s_mapLoginFail.end();)
		{
			if (dwNow - it->second.dwLast >= dwBlock)
				it = s_mapLoginFail.erase(it);
			else
				++it;
		}

		// [G-01] forget accounts without a running lock and without a recent attempt
		for (int i = 0; i < SECRET_MAX; ++i)
		{
			const DWORD dwAttemptKeep = 3600 * 1000;

			for (auto it = s_mapSecretFail[i].begin(); it != s_mapSecretFail[i].end();)
			{
				const TSecretFail & r = it->second;
				const bool bLockOver = !r.dwLockStart || dwNow - r.dwLockStart >= r.dwLockMs;
				const bool bAttemptOld = !r.dwLastAttempt || dwNow - r.dwLastAttempt >= dwAttemptKeep;

				if (bLockOver && bAttemptOld)
					it = s_mapSecretFail[i].erase(it);
				else
					++it;
			}
		}
	}
}
