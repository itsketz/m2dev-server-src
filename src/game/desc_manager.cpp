#include "stdafx.h"
#include "config.h"
#include "utils.h"
#include "crc32.h"
#include "desc.h"
#include "desc_p2p.h"
#include "desc_client.h"
#include "desc_manager.h"
#include "char.h"
#include "protocol.h"
#include "messenger_manager.h"
#include "p2p.h"
#include "net_guard.h"

DESC_MANAGER::DESC_MANAGER() : m_bDestroyed(false)
{
	Initialize();
}

DESC_MANAGER::~DESC_MANAGER()
{
	Destroy();
}

void DESC_MANAGER::Initialize()
{
	m_iSocketsConnected = 0;
	m_iAdminConnections = 0;
	m_dwAdminRateWindow = 0;
	m_iAdminRateCount = 0;
	m_iAdminRateRefused = 0;
	m_iHandleCount = 0;
	m_iLocalUserCount = 0;
	memset(m_aiEmpireUserCount, 0, sizeof(m_aiEmpireUserCount));
	m_bDisconnectInvalidCRC = false;
}

void DESC_MANAGER::Destroy()
{
	if (m_bDestroyed) {
		return;
	}
	m_bDestroyed = true;

	DESC_SET::iterator i = m_set_pkDesc.begin();

	while (i != m_set_pkDesc.end())
	{
		LPDESC d = *i;
		DESC_SET::iterator ci = i;
		++i;

		if (d->GetType() == DESC_TYPE_CONNECTOR)
			continue;

		if (d->IsPhase(PHASE_P2P))
			continue;

		DestroyDesc(d, false);
		m_set_pkDesc.erase(ci);
	}

	i = m_set_pkDesc.begin();

	while (i != m_set_pkDesc.end())
	{
		LPDESC d = *i;
		DESC_SET::iterator ci = i;
		++i;

		DestroyDesc(d, false);
		m_set_pkDesc.erase(ci);
	}

	m_set_pkClientDesc.clear();

	//m_AccountIDMap.clear();
	m_map_loginName.clear();
	m_map_handle.clear();

	Initialize();
}

LPDESC DESC_MANAGER::AcceptDesc(LPFDWATCH fdw, socket_t s)
{
	socket_t                    desc;
	LPDESC						newd;
	static struct sockaddr_in   peer;
	static char					host[MAX_HOST_LENGTH + 1];

	if ((desc = socket_accept(s, &peer)) == INVALID_SOCKET)
		return NULL;

	// [2d-03] per-IP limit for open connections and new connections per time window;
	// refused sockets are closed before any DESC/ping event/key exchange is set up.
	if (!netguard::OnAccept(peer.sin_addr.s_addr))
	{
		socket_close(desc);
		return NULL;
	}

	strlcpy(host, inet_ntoa(peer.sin_addr), sizeof(host));

	newd = M2_NEW DESC;

	if (!newd->Setup(fdw, desc, peer, ++m_iHandleCount))
	{
		netguard::OnClose(peer.sin_addr.s_addr);
		socket_close(desc);
		M2_DELETE(newd);
		return NULL;
	}

	newd->SetCountedByNetGuard();

	m_map_handle.insert(DESC_HANDLE_MAP::value_type(newd->GetHandle(), newd));

	m_set_pkDesc.insert(newd);
	++m_iSocketsConnected;

	return (newd);
}

LPDESC DESC_MANAGER::AcceptP2PDesc(LPFDWATCH fdw, socket_t bind_fd)
{
	socket_t           fd;
	struct sockaddr_in peer;
	char               host[MAX_HOST_LENGTH + 1];

	if ((fd = socket_accept(bind_fd, &peer)) == INVALID_SOCKET)
		return NULL;

	// [2d-02] Only other cores may use the P2P port (GG packets: notices, shutdown, relay,
	// logins ...). Accepted: 127.0.0.0/8, this machine's addresses, PUBLIC_IP/INTERNAL_IP,
	// DB_ADDR, AUTH_MASTER and P2P_ALLOW_IP.
	if (!netguard::IsP2PPeerAllowed(peer.sin_addr.s_addr))
	{
		socket_close(fd);
		return NULL;
	}

	strlcpy(host, inet_ntoa(peer.sin_addr), sizeof(host));

	LPDESC_P2P pkDesc = M2_NEW DESC_P2P;

	if (!pkDesc->Setup(fdw, fd, host, peer.sin_port))
	{     
		sys_err("DESC_MANAGER::AcceptP2PDesc : Setup failed");
		socket_close(fd);
		M2_DELETE(pkDesc);
		return NULL;
	}

	m_set_pkDesc.insert(pkDesc);
	++m_iSocketsConnected;

	sys_log(0, "DESC_MANAGER::AcceptP2PDesc  %s:%u", host, peer.sin_port);
	P2P_MANAGER::instance().RegisterAcceptor(pkDesc);
	return (pkDesc);
}

// [2d-12] Connection on the local admin port (ADMIN_PORT, bound to ADMIN_BIND_IP). Not counted by
// the net guard (per-IP limits of the game port); own limits instead: ADMIN_MAX_CONNECTIONS open
// sessions and ADMIN_CONNECT_RATE_LIMIT new connections per 10 s (per core). The session gets the
// same greeting as the game port and stays in the handshake phase (CInputHandshake, CG::TEXT only).
LPDESC DESC_MANAGER::AcceptAdminDesc(LPFDWATCH fdw, socket_t s)
{
	struct sockaddr_in peer;
	socket_t fd;

	if ((fd = socket_accept(s, &peer)) == INVALID_SOCKET)
		return NULL;

	const DWORD dwNow = get_dword_time();

	if (m_dwAdminRateWindow == 0 || dwNow - m_dwAdminRateWindow >= 10000)
	{
		if (m_iAdminRateRefused > 1)
			sys_log(0, "ADMIN_PORT: %d connections refused in the last window", m_iAdminRateRefused);

		m_dwAdminRateWindow = dwNow;
		m_iAdminRateCount = 0;
		m_iAdminRateRefused = 0;
	}

	++m_iAdminRateCount;

	const char * c_pszReason = NULL;

	if (g_iAdminConnectRateLimit > 0 && m_iAdminRateCount > g_iAdminConnectRateLimit)
		c_pszReason = "ADMIN_CONNECT_RATE_LIMIT";
	else if (m_iAdminConnections >= g_iAdminMaxConnections)
		c_pszReason = "ADMIN_MAX_CONNECTIONS";

	if (c_pszReason)
	{
		// one line per window, further refusals are summarized
		if (m_iAdminRateRefused++ == 0)
			sys_err("ADMIN_PORT: refusing connection from %s (%s: open %d, %d connects in this 10 s window)",
					inet_ntoa(peer.sin_addr), c_pszReason, m_iAdminConnections, m_iAdminRateCount);
		socket_close(fd);
		return NULL;
	}

	LPDESC newd = M2_NEW DESC;
	newd->SetAdminPort();

	if (!newd->Setup(fdw, fd, peer, ++m_iHandleCount))
	{
		socket_close(fd);
		M2_DELETE(newd);
		return NULL;
	}

	sys_log(0, "ADMIN_PORT: connection from %s (fd %d, %d open)", newd->GetHostName(), newd->GetSocket(), m_iAdminConnections + 1);

	m_map_handle.insert(DESC_HANDLE_MAP::value_type(newd->GetHandle(), newd));
	m_set_pkDesc.insert(newd);
	++m_iSocketsConnected;
	++m_iAdminConnections;

	return newd;
}

void DESC_MANAGER::ConnectAccount(const std::string& login, LPDESC d)
{
	sys_log(1, "BBBB ConnectAccount(%s)", login.c_str());
	m_map_loginName.insert(DESC_LOGINNAME_MAP::value_type(login,d));
}

void DESC_MANAGER::DisconnectAccount(const std::string& login)
{
	sys_log(1, "BBBB DisConnectAccount(%s)", login.c_str());
	m_map_loginName.erase(login);
}

void DESC_MANAGER::DestroyDesc(LPDESC d, bool bEraseFromSet)
{
	if (bEraseFromSet)
		m_set_pkDesc.erase(d);

	if (d->GetHandle() != 0)
	{
		m_map_handle.erase(d->GetHandle());
		// [4a] MakeRandomKey() legt je LOGIN_SUCCESS einen Eintrag an, der nie entfernt wurde
		// (die Tabelle wird derzeit nirgends gelesen) -> wuchs mit jedem Login/Warp.
		m_map_handle_random_key.erase(d->GetHandle());
	}
	else
		m_set_pkClientDesc.erase((LPCLIENT_DESC) d);

	if (d->IsCountedByNetGuard())
		netguard::OnClose(d->GetAddr().sin_addr.s_addr);

	if (d->IsAdminPort() && m_iAdminConnections > 0)	// [2d-12]
		--m_iAdminConnections;

	// Explicit call to the virtual function Destroy()
	d->Destroy();

	M2_DELETE(d);
	--m_iSocketsConnected;
}

void DESC_MANAGER::DestroyClosed()
{
	netguard::Sweep();

	const DWORD dwNow = get_dword_time();
	DESC_SET::iterator i = m_set_pkDesc.begin();

	while (i != m_set_pkDesc.end())
	{
		LPDESC d = *i;
		DESC_SET::iterator ci = i;
		++i;

		if (d->IsPhase(PHASE_CLOSE))
		{
			if (d->GetType() == DESC_TYPE_CONNECTOR)
			{
				LPCLIENT_DESC client_desc = (LPCLIENT_DESC)d;

				if (client_desc->IsRetryWhenClosed())
				{
					client_desc->Reset();
					continue;
				}
			}

			DestroyDesc(d, false);
			m_set_pkDesc.erase(ci);
		}
		else if (d->IsInputRateLimited() && d->IsInputStalled(dwNow))
		{
			// [2d-08] a started frame was not completed in time (slowloris-style hold)
			sys_err("NETGUARD: %s: incomplete packet for more than %d s (%zu bytes buffered, phase %d), closing",
					d->GetHostName(), g_netGuard.iIncompletePacketTimeoutSec, d->GetBufferedInputSize(), d->GetPhase());
			d->SetPhase(PHASE_CLOSE);
		}
		else if (d->IsInputRateLimited() && d->GetPhaseTimeLimit(dwNow) > 0)
		{
			// [2d-14] still in the auth/login/select phase after the configured time
			sys_log(0, "NETGUARD: %s: phase %d longer than %d s, closing", d->GetHostName(), d->GetPhase(), d->GetPhaseTimeLimit(dwNow));
			d->SetPhase(PHASE_CLOSE);
		}
		else if (d->IsAdminPort())
		{
			// [2d-12] admin port: ADMIN_IDLE_TIMEOUT instead of HANDSHAKE_TIMEOUT
			if (d->IsAdminIdleExpired(dwNow))
			{
				sys_log(0, "ADMIN_PORT: %s: no line for more than %d s, closing", d->GetHostName(), g_iAdminIdleTimeoutSec);
				d->SetPhase(PHASE_CLOSE);
			}
		}
		else if (d->IsPhase(PHASE_HANDSHAKE))
		{
			if (d->GetType() == DESC_TYPE_ACCEPTOR)
			{
				if (d->IsExpiredHandshake())
				{
					sys_log(0, "[%s]: handshake session has expired!", d->GetHostName());
					DestroyDesc(d, false);
					m_set_pkDesc.erase(ci);
				}
			}
		}
	}
}

LPDESC DESC_MANAGER::FindByLoginName(const std::string& login)
{
	DESC_LOGINNAME_MAP::iterator it = m_map_loginName.find(login);

	if (m_map_loginName.end() == it)
		return NULL;

	return (it->second); 
}

LPDESC DESC_MANAGER::FindByHandle(DWORD handle)
{
	DESC_HANDLE_MAP::iterator it = m_map_handle.find(handle);

	if (m_map_handle.end() == it)
		return NULL;

	return (it->second); 
}

const DESC_MANAGER::DESC_SET & DESC_MANAGER::GetClientSet()
{
	return m_set_pkDesc;
}

struct name_with_desc_func
{
	const char * m_name;

	name_with_desc_func(const char * name) : m_name(name)
	{
	}

	bool operator () (LPDESC d)
	{
		if (d->GetCharacter() && !strcmp(d->GetCharacter()->GetName(), m_name))
			return true;

		return false;
	}
};

LPDESC DESC_MANAGER::FindByCharacterName(const char *name)
{
	DESC_SET::iterator it = std::find_if (m_set_pkDesc.begin(), m_set_pkDesc.end(), name_with_desc_func(name));
	return (it == m_set_pkDesc.end()) ? NULL : (*it);
}

LPCLIENT_DESC DESC_MANAGER::CreateConnectionDesc(LPFDWATCH fdw, const char * host, WORD port, int iPhaseWhenSucceed, bool bRetryWhenClosed)
{
	LPCLIENT_DESC newd;

	newd = M2_NEW CLIENT_DESC;

	newd->Setup(fdw, host, port);
	newd->Connect(iPhaseWhenSucceed);
	newd->SetRetryWhenClosed(bRetryWhenClosed);

	m_set_pkDesc.insert(newd);
	m_set_pkClientDesc.insert(newd);

	++m_iSocketsConnected;
	return (newd);
}

struct FuncTryConnect
{
	void operator () (LPDESC d)
	{
		((LPCLIENT_DESC)d)->Connect();
	}
};

void DESC_MANAGER::TryConnect()
{
	FuncTryConnect f;
	std::for_each(m_set_pkClientDesc.begin(), m_set_pkClientDesc.end(), f);
}

bool DESC_MANAGER::IsP2PDescExist(const char * szHost, WORD wPort)
{
	CLIENT_DESC_SET::iterator it = m_set_pkClientDesc.begin();
	
	while (it != m_set_pkClientDesc.end())
	{
		LPCLIENT_DESC d = *(it++);

		if (!strcmp(d->GetP2PHost(), szHost) && d->GetP2PPort() == wPort)
			return true;
	}

	return false;
}

class FuncWho
{
	public:
		int iTotalCount;
		int aiEmpireUserCount[EMPIRE_MAX_NUM];

		FuncWho()
		{
			iTotalCount = 0;
			memset(aiEmpireUserCount, 0, sizeof(aiEmpireUserCount));
		}

		void operator() (LPDESC d)
		{
			if (d->GetCharacter())
			{
				++iTotalCount;
				++aiEmpireUserCount[d->GetEmpire()];
			}
		}
};

void DESC_MANAGER::UpdateLocalUserCount()
{
	const DESC_SET & c_ref_set = GetClientSet();
	FuncWho f;
	f = std::for_each(c_ref_set.begin(), c_ref_set.end(), f);

	m_iLocalUserCount = f.iTotalCount;
	thecore_memcpy(m_aiEmpireUserCount, f.aiEmpireUserCount, sizeof(m_aiEmpireUserCount));

	m_aiEmpireUserCount[1] += P2P_MANAGER::instance().GetEmpireUserCount(1);
	m_aiEmpireUserCount[2] += P2P_MANAGER::instance().GetEmpireUserCount(2);
	m_aiEmpireUserCount[3] += P2P_MANAGER::instance().GetEmpireUserCount(3);
}

void DESC_MANAGER::GetUserCount(int & iTotal, int ** paiEmpireUserCount, int & iLocalCount)
{
	*paiEmpireUserCount = &m_aiEmpireUserCount[0];
	
	int iCount = P2P_MANAGER::instance().GetCount();
	if (iCount < 0)
	{
		sys_err("P2P_MANAGER::instance().GetCount() == -1");
	}
	iTotal = m_iLocalUserCount + iCount;
	iLocalCount = m_iLocalUserCount;
}


DWORD DESC_MANAGER::MakeRandomKey(DWORD dwHandle)
{ 
	// [2d-16] 0 means "no key"; assign instead of insert: LOGIN_SUCCESS is sent again after
	// the empire selection, insert() kept the old key while the client stored the new one.
	DWORD random_key = number(1, INT_MAX);
	m_map_handle_random_key[dwHandle] = random_key;
	return random_key;
}

DWORD DESC_MANAGER::GetRandomKey(DWORD dwHandle) const
{
	DESC_HANDLE_RANDOM_KEY_MAP::const_iterator it = m_map_handle_random_key.find(dwHandle);
	return it == m_map_handle_random_key.end() ? 0 : it->second;
}

LPDESC DESC_MANAGER::FindByLoginKey(DWORD dwKey)
{
	std::map<DWORD, CLoginKey *>::iterator it = m_map_pkLoginKey.find(dwKey);

	if (it == m_map_pkLoginKey.end())
		return NULL;

	return it->second->m_pkDesc;
}


DWORD DESC_MANAGER::CreateLoginKey(LPDESC d)
{
	DWORD dwKey = 0;

	do
	{
		dwKey = randombytes_uniform(INT_MAX) + 1;

		if (m_map_pkLoginKey.find(dwKey) != m_map_pkLoginKey.end())
			continue;

		CLoginKey * pkKey = M2_NEW CLoginKey(dwKey, d);
		d->SetLoginKey(pkKey);
		m_map_pkLoginKey.insert(std::make_pair(dwKey, pkKey));
		break;
	} while (1);

	return dwKey;
}

void DESC_MANAGER::ProcessExpiredLoginKey()
{
	DWORD dwCurrentTime = get_dword_time();

	std::map<DWORD, CLoginKey *>::iterator it, it2;

	it = m_map_pkLoginKey.begin();

	while (it != m_map_pkLoginKey.end())
	{
		it2 = it++;

		if (it2->second->m_dwExpireTime == 0 && it2->second->m_pkDesc == NULL)
		{
			M2_DELETE(it2->second);
			m_map_pkLoginKey.erase(it2);
			continue;
		}

		if (it2->second->m_dwExpireTime == 0)
			continue;

		if (dwCurrentTime - it2->second->m_dwExpireTime > 15000)
		{
			M2_DELETE(it2->second);
			m_map_pkLoginKey.erase(it2);
		}
	}
}


