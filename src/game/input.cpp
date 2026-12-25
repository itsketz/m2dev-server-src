#include "stdafx.h"
#include "locale_text.h"	// [F-04a]
#include <sstream>

#include "desc.h"
#include "desc_client.h"
#include "desc_manager.h"
#include "char.h"
#include "buffer_manager.h"
#include "config.h"
#include "common/perf.h"
#include "p2p.h"
#include "log.h"
#include "db.h"
#include "questmanager.h"
#include "fishing.h"
#include "priv_manager.h"
#include "castle.h"
#include "net_guard.h"

extern time_t get_global_time();

bool IsEmptyAdminPage()
{
	return g_stAdminPageIP.empty();
}

bool IsAdminPage(const char * ip)
{
	for (size_t n = 0; n < g_stAdminPageIP.size(); ++n)
	{
		if (g_stAdminPageIP[n] == ip)
			return 1; 
	}	
	return 0;
}

CInputProcessor::CInputProcessor() : m_pPacketInfo(NULL), m_iBufferLeft(0), m_iPacketLen(0)
{
	if (!m_pPacketInfo)
		BindPacketInfo(&m_packetInfoCG);
}

void CInputProcessor::BindPacketInfo(CPacketInfo * pPacketInfo)
{
	m_pPacketInfo = pPacketInfo;
}

bool CInputProcessor::Process(LPDESC lpDesc, const void * c_pvOrig, int iBytes, int & r_iBytesProceed)
{
	const char * c_pData = (const char *) c_pvOrig;

	uint16_t	wLastHeader = 0;
	int		iLastPacketLen = 0;
	int		iPacketLen;

	if (!m_pPacketInfo)
	{
		sys_err("No packet info has been binded to");
		return true;
	}

	for (m_iBufferLeft = iBytes; m_iBufferLeft > 0;)
	{
		uint16_t wHeader;
		const char * c_pszName;
		int iRegisteredSize;

		// 2-byte header + 2-byte wire length
		if (m_iBufferLeft < (int)sizeof(uint16_t))
			return true;

		wHeader = *(uint16_t*)(c_pData);

		if (wHeader == 0)
		{
			// [2d-04] Zero headers used to be skipped without limit. The client does not send
			// them; a few are tolerated, a run of them closes the connection. Each word also
			// counts against the packet rate.
			if (lpDesc->IsInputRateLimited())
			{
				if (!lpDesc->CountZeroPadding())
				{
					sys_err("NETGUARD: %s: more than %d zero headers in a row, closing (fd %d)",
							lpDesc->GetHostName(), (int) NETGUARD_MAX_ZERO_PADDING_WORDS, lpDesc->GetSocket());
					lpDesc->SetPhase(PHASE_CLOSE);
					return true;
				}

				if (!lpDesc->ConsumeInputBudget(sizeof(uint16_t)))
				{
					lpDesc->SetPhase(PHASE_CLOSE);
					return true;
				}
			}

			// Skip zero-padding (2 bytes)
			c_pData += sizeof(uint16_t);
			m_iBufferLeft -= sizeof(uint16_t);
			r_iBytesProceed += sizeof(uint16_t);
			continue;
		}

		// Need at least 4 bytes (header + length) to read the framing
		if (m_iBufferLeft < (int)PACKET_HEADER_SIZE)
			return true;

		// Read wire length from packet frame
		iPacketLen = *(uint16_t*)(c_pData + 2);

		if (iPacketLen < (int)PACKET_HEADER_SIZE || iPacketLen > MAX_INPUT_LEN)
		{
			LPCHARACTER ch = lpDesc->GetCharacter();
			sys_err("INVALID PACKET LENGTH: header 0x%04X length %d (min %d, max %d), recv_seq %u, CHAR: %s, fd: %d host: %s",
				wHeader, iPacketLen, (int)PACKET_HEADER_SIZE, MAX_INPUT_LEN,
				lpDesc->GetRecvPacketSeq(),
				ch ? ch->GetName() : "<none>",
				lpDesc->GetSocket(), lpDesc->GetHostName()
			);
			lpDesc->DumpRecentPackets();
			lpDesc->SetPhase(PHASE_CLOSE);
			return true;
		}

		// [2d] Before the login no client packet is larger than a few hundred bytes. Reject a
		// large length right away instead of buffering up to 64 KB of an unauthenticated frame.
		if (iPacketLen > NETGUARD_MAX_PREAUTH_PACKET_LEN
			&& (lpDesc->IsPhase(PHASE_HANDSHAKE) || lpDesc->IsPhase(PHASE_AUTH))
			&& lpDesc->IsInputRateLimited())
		{
			sys_err("NETGUARD: %s: packet header 0x%04X length %d exceeds %d bytes before login (phase %d), closing",
					lpDesc->GetHostName(), wHeader, iPacketLen, (int) NETGUARD_MAX_PREAUTH_PACKET_LEN, lpDesc->GetPhase());
			lpDesc->SetPhase(PHASE_CLOSE);
			return true;
		}

		// Validate the header is registered
		if (!m_pPacketInfo->Get(wHeader, &iRegisteredSize, &c_pszName))
		{
			LPCHARACTER ch = lpDesc->GetCharacter();

			sys_err("UNKNOWN HEADER: 0x%04X (recv_seq #%u), LAST: 0x%04X[%u], REMAIN: %d, CHAR: %s, PHASE: %d, fd: %d host: %s",
				wHeader, lpDesc->GetRecvPacketSeq(),
				wLastHeader, iLastPacketLen, m_iBufferLeft,
				ch ? ch->GetName() : "<none>",
				lpDesc->GetPhase(), lpDesc->GetSocket(), lpDesc->GetHostName()
			);

			lpDesc->DumpRecentPackets();

#if defined(_DEBUG) && defined(_WIN32)
			printdata((uint8_t*)c_pvOrig, m_iBufferLeft);
#endif
			lpDesc->SetPhase(PHASE_CLOSE);
			return true;
		}

		// The handler casts the data to the registered struct: a frame shorter than
		// that struct would make it read past the end of this packet.
		if (iPacketLen < iRegisteredSize)
		{
			LPCHARACTER ch = lpDesc->GetCharacter();
			sys_err("SHORT PACKET: header 0x%04X (%s) length %d < registered size %d, recv_seq %u, CHAR: %s, fd: %d host: %s",
				wHeader, c_pszName, iPacketLen, iRegisteredSize,
				lpDesc->GetRecvPacketSeq(),
				ch ? ch->GetName() : "<none>",
				lpDesc->GetSocket(), lpDesc->GetHostName()
			);
			lpDesc->DumpRecentPackets();
			lpDesc->SetPhase(PHASE_CLOSE);
			return true;
		}

		if (m_iBufferLeft < iPacketLen)
		{
			return true;
		}

		// [2d-01] packet and byte rate per connection (token buckets, PACKET_RATE_LIMIT/_BURST,
		// INPUT_BYTE_RATE_LIMIT/_BURST); flooding clients are disconnected.
		if (!lpDesc->ConsumeInputBudget(iPacketLen))
		{
			// one log line (ConsumeInputBudget), no packet dump: a flood would fill syserr
			lpDesc->SetPhase(PHASE_CLOSE);
			return true;
		}

		lpDesc->ResetZeroPadding();

		// Log this packet in the sequence tracker
		lpDesc->LogRecvPacket(wHeader, static_cast<uint16_t>(iPacketLen));

		if (wHeader)
		{
			m_pPacketInfo->Start();

			// Variable-length handlers validate their payload against this frame only
			// (they used to get m_iBufferLeft, i.e. this frame plus all following frames).
			m_iPacketLen = iPacketLen;

			int iExtraPacketSize;
			{
				// [5a] Zeit je Paket (Verarbeitungsart + Paketname); nachgeschlagen nur bei eingeschalteter Messung
				static const char* const s_apszProc[] = { "close", "handshake", "login", "main", "dead", "db", "p2p", "auth" };
				perf::Stat* perfPkt = nullptr;
				if (perf::Enabled())
				{
					static std::unordered_map<uint32_t, perf::Stat*> s_cache;	// nur Hauptthread
					const uint32_t perfKey = ((uint32_t) GetType() << 16) | wHeader;
					auto itCache = s_cache.find(perfKey);
					if (itCache == s_cache.end())
					{
						char szName[160];
						snprintf(szName, sizeof(szName), "pkt.%s.%s", GetType() < 8 ? s_apszProc[GetType()] : "?", c_pszName);
						itCache = s_cache.emplace(perfKey, perf::Get(szName)).first;
					}
					perfPkt = itCache->second;
				}
				perf::DynScope perfPktScope(perfPkt);
				// [F-04a] LC_TEXT waehrend der Verarbeitung in der Sprache des Absenders
				// (P2P-/DB-Verbindungen: Standardsprache)
				locale_text::ScopedLanguage kLanguageScope(lpDesc->GetLanguage());
				iExtraPacketSize = Analyze(lpDesc, wHeader, c_pData);
			}

			if (iExtraPacketSize < 0)
			{
				LPCHARACTER ch = lpDesc->GetCharacter();
				sys_err("Failed to analyze header(0x%04X) recv_seq #%u, size: %d phase: %d host %s from %s (%u) in: %ld",
					wHeader, lpDesc->GetRecvPacketSeq() - 1,
					iPacketLen, lpDesc->GetPhase(), lpDesc->GetHostName(),
					ch ? ch->GetName() : "NO_CHAR", ch ? ch->GetPlayerID() : 0, ch ? ch->GetMapIndex() : 0
				);
				lpDesc->DumpRecentPackets();
				// The frame is complete, so a negative result means a malformed packet. Returning
				// without consuming it left the same frame in the buffer to be re-parsed forever.
				lpDesc->SetPhase(PHASE_CLOSE);
				return true;
			}

			lpDesc->Log("%s %d", c_pszName, iPacketLen);

			m_pPacketInfo->End();
		}

		c_pData	+= iPacketLen;
		m_iBufferLeft -= iPacketLen;
		r_iBytesProceed += iPacketLen;

		iLastPacketLen = iPacketLen;
		wLastHeader	= wHeader;

		if (GetType() != lpDesc->GetInputProcessor()->GetType())
			return false;
	}

	return true;
}

void CInputProcessor::Pong(LPDESC d)
{
	d->SetPong(true);
}

void CInputProcessor::Version(LPCHARACTER ch, const char* c_pData)
{
	if (!ch)
		return;

	TPacketCGClientVersion * p = (TPacketCGClientVersion *) c_pData;

	// [2d-20] Beide Felder kommen ungeprueft vom Client: nur bis zur Feldgroesse lesen (kein abschliessendes
	// NUL erzwungen -> vorher Lesen ueber das Paketende hinaus) und nur [0-9A-Za-z._-] annehmen (der Client
	// sendet "1215955205" bzw. seit cl:[A-02] "1215955205-<build>-<commit>"; die Pruefung nutzt atoi davon).
	// Andere Versionstexte werden verworfen: die Version bleibt leer bzw. beim vorherigen Wert -> Versionspruefung
	// greift. Der Dateiname (Name der .exe, frei umbenennbar) steht nur im Log: andere Zeichen dort als '?'.
	auto allowed = [](char c) {
		return (c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || c == '.' || c == '_' || c == '-';
	};

	char szVersion[sizeof(p->timestamp)];
	char szFile[sizeof(p->filename)];
	const size_t lenVersion = strnlen(p->timestamp, sizeof(p->timestamp) - 1);
	const size_t lenFile = strnlen(p->filename, sizeof(p->filename) - 1);
	memcpy(szVersion, p->timestamp, lenVersion); szVersion[lenVersion] = '\0';
	for (size_t i = 0; i < lenFile; ++i)
		szFile[i] = allowed(p->filename[i]) ? p->filename[i] : '?';
	szFile[lenFile] = '\0';

	bool bValid = true;
	for (size_t i = 0; i < lenVersion; ++i)
		if (!allowed(szVersion[i]))
			bValid = false;

	if (!bValid)
	{
		sys_err("VERSION: invalid characters in client version from %s (%s), ignored", ch->GetName(), ch->GetDesc()->GetHostName());
		return;
	}

	sys_log(0, "VERSION: %s %s %s", ch->GetName(), szVersion, szFile);
	ch->GetDesc()->SetClientVersion(szVersion);
}

void LoginFailure(LPDESC d, const char * c_pszStatus)
{
	if (!d)
		return;

	TPacketGCLoginFailure failurePacket;

	failurePacket.header = GC::LOGIN_FAILURE;
	failurePacket.length = sizeof(failurePacket);
	strlcpy(failurePacket.szStatus, c_pszStatus, sizeof(failurePacket.szStatus));

	d->Packet(&failurePacket, sizeof(failurePacket));
}

CInputHandshake::CInputHandshake()
{
	CPacketInfoCG * pkPacketInfo = M2_NEW CPacketInfoCG;

	m_pMainPacketInfo = m_pPacketInfo;
	BindPacketInfo(pkPacketInfo);
	RegisterHandlers();
}

CInputHandshake::~CInputHandshake()
{
	if( NULL != m_pPacketInfo )
	{
		M2_DELETE(m_pPacketInfo);
		m_pPacketInfo = NULL;
	}
}


std::vector<TPlayerTable> g_vec_save;

// BLOCK_CHAT
ACMD(do_block_chat);
// END_OF_BLOCK_CHAT

// [2d-07] Admin text interface (CG::TEXT in the handshake phase, used by external tools).
//  - IS_SERVER_UP is answered for everybody (status checks).
//  - Every other line needs a source address from ADMINPAGE_IP; an empty list (or no
//    ADMINPAGE_PASSWORD) disables the interface. Before 2d an empty list meant "any address"
//    and USER_COUNT, CHECK_P2P_CONNECTIONS, PACKET_INFO, PROFILE and DELETE_AWARDID were
//    open to everybody.
//  - Admin commands additionally need the password (constant-time comparison); a wrong
//    password or unknown command ends the session, so one connection = one attempt.
//  - Passwords and unknown lines are never written to the log.
// [2d-12] Local admin port (ADMIN_PORT, variant B):
//  - On the admin port every command except IS_SERVER_UP needs the password first (also
//    USER_COUNT, CHECK_P2P_CONNECTIONS, PACKET_INFO, DELETE_AWARDID); ADMINPAGE_IP still applies
//    (connections through an SSH tunnel come from 127.0.0.1).
//  - Once ADMIN_PORT is set, the game port answers only IS_SERVER_UP; every other line there is
//    answered with UNKNOWN and the session ends (as for a foreign address).
//  - Without ADMIN_PORT the game port behaves as before.
static bool AdminText_IsAllowedAddress(LPDESC d)
{
	return !g_stAdminPagePassword.empty() && !IsEmptyAdminPage() && IsAdminPage(d->GetHostName());
}

static bool AdminText_PasswordMatches(const std::string & stLine)
{
	if (g_stAdminPagePassword.empty())
		return false;

	unsigned char abLine[crypto_generichash_BYTES];
	unsigned char abPassword[crypto_generichash_BYTES];

	crypto_generichash(abLine, sizeof(abLine), (const unsigned char *) stLine.data(), stLine.size(), NULL, 0);
	crypto_generichash(abPassword, sizeof(abPassword), (const unsigned char *) g_stAdminPagePassword.data(), g_stAdminPagePassword.size(), NULL, 0);

	return 0 == sodium_memcmp(abLine, abPassword, sizeof(abLine));
}

// Name of a known command for the log; anything else (e.g. a password) is not logged.
static const char * AdminText_LogName(const std::string & stLine)
{
	static const char * s_apszCommands[] =
	{
		"IS_SERVER_UP", "USER_COUNT", "CHECK_P2P_CONNECTIONS", "PACKET_INFO", "DELETE_AWARDID",
		"NOTICE", "SHUTDOWN_ONLY", "SHUTDOWN", "DC", "RELOAD_CRC", "CHECK_CLIENT_VERSION", "RELOAD",
		"EVENT", "BLOCK_CHAT", "PRIV_EMPIRE",
	};

	for (const char * c_pszCommand : s_apszCommands)
	{
		const size_t len = strlen(c_pszCommand);

		if (!stLine.compare(0, len, c_pszCommand) && (stLine.size() == len || stLine[len] == ' '))
			return c_pszCommand;
	}

	return "<not logged>";
}

int CInputHandshake::HandleText(LPDESC d, const char * c_pData)
{
	if (d->IsAdminTextLocked())
		return 0;

	// The line is taken from this frame only (it used to be searched with strchr up to the next
	// '\n' anywhere in the input buffer, past the end of the packet).
	const char * c_pLine = c_pData + PACKET_HEADER_SIZE; // skip [header:2][length:2]
	size_t lineLen = m_iPacketLen > (int) PACKET_HEADER_SIZE ? m_iPacketLen - PACKET_HEADER_SIZE : 0;

	if (const char * c_pSep = (const char *) memchr(c_pLine, '\n', lineLen))
		lineLen = c_pSep - c_pLine;

	if (const char * c_pNul = (const char *) memchr(c_pLine, '\0', lineLen))
		lineLen = c_pNul - c_pLine;

	if (lineLen > 0 && c_pLine[lineLen - 1] == '\r')
		--lineLen;

	std::string stResult;
	std::string stBuf(c_pLine, lineLen);

	const bool bAdminPort = d->IsAdminPort();
	const bool bGamePortRestricted = !bAdminPort && g_wAdminPort != 0;	// [2d-12]
	const bool bAllowedAddress = AdminText_IsAllowedAddress(d);
	const char * c_pszLogName = AdminText_LogName(stBuf);

	if (bAdminPort)
		d->TouchAdminActivity();

	sys_log(0, "SOCKET_CMD: FROM(%s) CMD(%s)%s%s", d->GetHostName(), c_pszLogName,
			bAdminPort ? " (admin port)" : (bGamePortRestricted ? " (game port, ADMIN_PORT set)" : ""),
			bAllowedAddress ? "" : " (not an ADMINPAGE_IP address)");

	if (!stBuf.compare("IS_SERVER_UP"))
	{
		if (g_bNoMoreClient)
			stResult = "NO";
		else
			stResult = "YES";
	}
	else if (!bAllowedAddress || bGamePortRestricted)
	{
		// interface disabled, foreign address or [2d-12] game port while ADMIN_PORT is set:
		// answer like an unknown command and end the session
		stResult = "UNKNOWN";
		d->LockAdminText();
		d->DelayedDisconnect(1);
	}
	else if (AdminText_PasswordMatches(stBuf))
	{
		sys_log(0, "SOCKET_CMD: admin mode granted for %s%s", d->GetHostName(), bAdminPort ? " (admin port)" : "");
		d->SetAdminMode();
		stResult = "UNKNOWN";
	}
	else if (bAdminPort && !d->IsAdminMode())
	{
		// [2d-12] admin port: password first, also for USER_COUNT, CHECK_P2P_CONNECTIONS,
		// PACKET_INFO and DELETE_AWARDID; wrong password = one attempt per connection
		sys_log(0, "SOCKET_CMD: rejected line from %s on the admin port (no or wrong password), closing", d->GetHostName());
		stResult = "UNKNOWN";
		d->LockAdminText();
		d->DelayedDisconnect(1);
	}
	else if (!stBuf.compare("USER_COUNT"))
	{
		char szTmp[64];
		int iTotal;
		int * paiEmpireUserCount;
		int iLocal;
		DESC_MANAGER::instance().GetUserCount(iTotal, &paiEmpireUserCount, iLocal);
		snprintf(szTmp, sizeof(szTmp), "%d %d %d %d %d", iTotal, paiEmpireUserCount[1], paiEmpireUserCount[2], paiEmpireUserCount[3], iLocal);
		stResult += szTmp;
	}
	else if (!stBuf.compare("CHECK_P2P_CONNECTIONS"))
	{
		std::ostringstream oss(std::ostringstream::out);
		
		oss << "P2P CONNECTION NUMBER : " << P2P_MANAGER::instance().GetDescCount() << "\n";
		std::string hostNames;
		P2P_MANAGER::Instance().GetP2PHostNames(hostNames);
		oss << hostNames;
		stResult = oss.str();
		TPacketGGCheckAwakeness packet;
		packet.header = GG::CHECK_AWAKENESS;
		packet.length = sizeof(packet);

		P2P_MANAGER::instance().Send(&packet, sizeof(packet));
	}
	else if (!stBuf.compare("PACKET_INFO"))
	{
		m_pMainPacketInfo->Log("packet_info.txt");
		stResult = "OK";
	}
	//gift notify delete command
	else if (!stBuf.compare(0,15,"DELETE_AWARDID "))
		{
			char szTmp[64];
			std::string msg = stBuf.substr(15,26);	// item_award의 id범위?
			
			TPacketDeleteAwardID p;
			p.dwID = (DWORD)(atoi(msg.c_str()));
			snprintf(szTmp,sizeof(szTmp),"Sent to DB cache to delete ItemAward, id: %d",p.dwID);
			//sys_log(0,"%d",p.dwID);
			// strlcpy(p.login, msg.c_str(), sizeof(p.login));
			db_clientdesc->DBPacket(GD::DELETE_AWARDID, 0, &p, sizeof(p));
			stResult += szTmp;
		}
	else if (!d->IsAdminMode())
	{
		// wrong password or unknown command: one attempt per connection
		sys_log(0, "SOCKET_CMD: rejected line from %s (wrong password or unknown command), closing", d->GetHostName());
		stResult = "UNKNOWN";
		d->LockAdminText();
		d->DelayedDisconnect(1);
	}
	else
	{
		stResult = "UNKNOWN";
		
		if (d->IsAdminMode())
		{
			// 어드민 명령들
			if (!stBuf.compare(0, 7, "NOTICE "))
			{
				std::string msg = stBuf.substr(7, 50);
				LogManager::instance().CharLog(0, 0, 0, 1, "NOTICE", msg.c_str(), d->GetHostName());
				BroadcastNotice(msg.c_str());
			}
			else if (!stBuf.compare("SHUTDOWN"))
			{
				LogManager::instance().CharLog(0, 0, 0, 2, "SHUTDOWN", "", d->GetHostName());
				TPacketGGShutdown p;
				p.header = GG::SHUTDOWN; p.length = sizeof(p);
				P2P_MANAGER::instance().Send(&p, sizeof(TPacketGGShutdown));
				sys_err("Accept shutdown command from %s.", d->GetHostName());
				Shutdown(10);
			}
			else if (!stBuf.compare("SHUTDOWN_ONLY"))
			{
				LogManager::instance().CharLog(0, 0, 0, 2, "SHUTDOWN", "", d->GetHostName());
				sys_err("Accept shutdown only command from %s.", d->GetHostName());
				Shutdown(10);
			}
			else if (!stBuf.compare(0, 3, "DC "))
			{
				std::string msg = stBuf.substr(3, LOGIN_MAX_LEN);

				sys_log(1, "DC : '%s'", msg.c_str());

				TPacketGGDisconnect pgg;

				pgg.header = GG::DISCONNECT; pgg.length = sizeof(pgg);
				strlcpy(pgg.szLogin, msg.c_str(), sizeof(pgg.szLogin));

				P2P_MANAGER::instance().Send(&pgg, sizeof(TPacketGGDisconnect));

				// delete login key
				{
					TPacketDC p;
					strlcpy(p.login, msg.c_str(), sizeof(p.login));
					db_clientdesc->DBPacket(GD::DC, 0, &p, sizeof(p));
				}
			}
			else if (!stBuf.compare(0, 10, "RELOAD_CRC"))
			{
				LoadValidCRCList();

				struct { uint16_t header; uint16_t length; } pReloadCRC;
				pReloadCRC.header = GG::RELOAD_CRC_LIST;
				pReloadCRC.length = sizeof(pReloadCRC);
				P2P_MANAGER::instance().Send(&pReloadCRC, sizeof(pReloadCRC));
				stResult = "OK";
			}
			else if (!stBuf.compare(0, 20, "CHECK_CLIENT_VERSION"))
			{
				CheckClientVersion();

				struct { uint16_t header; uint16_t length; } pCheckVer;
				pCheckVer.header = GG::CHECK_CLIENT_VERSION;
				pCheckVer.length = sizeof(pCheckVer);
				P2P_MANAGER::instance().Send(&pCheckVer, sizeof(pCheckVer));
				stResult = "OK";
			}
			else if (!stBuf.compare(0, 6, "RELOAD"))
			{
				if (stBuf.size() == 6)
				{
					LoadStateUserCount();
					db_clientdesc->DBPacket(GD::RELOAD_PROTO, 0, NULL, 0);
				}
				else
				{
					char c = stBuf[7];

					switch (LOWER(c))
					{
						case 'u':
							LoadStateUserCount();
							break;

						case 'p':
							db_clientdesc->DBPacket(GD::RELOAD_PROTO, 0, NULL, 0);
							break;

						case 'q':
							quest::CQuestManager::instance().Reload();
							break;

						case 'f':
							fishing::Initialize();
							break;

						case 'a':
							db_clientdesc->DBPacket(GD::RELOAD_ADMIN, 0, NULL, 0);
							sys_log(0, "Reloading admin infomation.");
							break;
					}
				}
			}
			else if (!stBuf.compare(0, 6, "EVENT "))
			{
				std::istringstream is(stBuf);
				std::string strEvent, strFlagName;
				long lValue;
				is >> strEvent >> strFlagName >> lValue;

				if (!is.fail())
				{
					sys_log(0, "EXTERNAL EVENT FLAG name %s value %ld", strFlagName.c_str(), lValue);
					quest::CQuestManager::instance().RequestSetEventFlag(strFlagName, lValue);
					stResult = "EVENT FLAG CHANGE ";
					stResult += strFlagName;
				}
				else
				{
					stResult = "EVENT FLAG FAIL";
				}
			}
			// BLOCK_CHAT
			else if (!stBuf.compare(0, 11, "BLOCK_CHAT "))
			{
				std::istringstream is(stBuf);
				std::string strBlockChat, strCharName;
				long lDuration;
				is >> strBlockChat >> strCharName >> lDuration;

				if (!is.fail())
				{
					sys_log(0, "EXTERNAL BLOCK_CHAT name %s duration %ld", strCharName.c_str(), lDuration);

					do_block_chat(NULL, const_cast<char*>(stBuf.c_str() + 11), 0, 0);

					stResult = "BLOCK_CHAT ";
					stResult += strCharName;
				}
				else
				{
					stResult = "BLOCK_CHAT FAIL";
				}
			}
			// END_OF_BLOCK_CHAT
			else if (!stBuf.compare(0, 12, "PRIV_EMPIRE "))
			{
				int	empire, type, value, duration;
				std::istringstream is(stBuf);
				std::string strPrivEmpire;
				is >> strPrivEmpire >> empire >> type >> value >> duration;

				// 최대치 10배
				value = MINMAX(0, value, 1000);
				stResult = "PRIV_EMPIRE FAIL";

				if (!is.fail())
				{
					// check parameter
					if (empire < 0 || 3 < empire);
					else if (type < 1 || 4 < type);
					else if (value < 0);
					else if (duration < 0);
					else
					{
						stResult = "PRIV_EMPIRE SUCCEED";

						// 시간 단위로 변경
						duration = duration * (60 * 60);

						sys_log(0, "_give_empire_privileage(empire=%d, type=%d, value=%d, duration=%d) by web", 
								empire, type, value, duration);
						CPrivManager::instance().RequestGiveEmpirePriv(empire, type, value, duration);
					}
				}
			}
		}
	}

	sys_log(1, "TEXT %s RESULT %s", c_pszLogName, stResult.c_str());
	stResult += "\n";
	d->Packet(stResult.c_str(), stResult.length());
	return 0;
}

int CInputHandshake::HandleMarkLogin(LPDESC d, const char*)
{
	// [2d-16] The client sends MARK_LOGIN only after the key exchange (GuildMarkUploader/
	// GuildMarkDownloader: after KEY_COMPLETE, i.e. in PHASE_LOGIN -> CInputLogin). Here it
	// switched to PHASE_LOGIN without key exchange and without any check: refuse.
	sys_err("MARK_SERVER: %s: MARK_LOGIN before the key exchange, closing", d->GetHostName());
	d->SetPhase(PHASE_CLOSE);
	return 0;
}

int CInputHandshake::HandleStateChecker(LPDESC d, const char*)
{
	if (d->isChannelStatusRequested()) {
		return 0;
	}
	d->SetChannelStatusRequested(true);
	db_clientdesc->DBPacket(GD::REQUEST_CHANNELSTATUS, d->GetHandle(), NULL, 0);
	return 0;
}

int CInputHandshake::HandlePong(LPDESC d, const char*)
{
	Pong(d);
	return 0;
}

int CInputHandshake::HandleKeyResponse(LPDESC d, const char* c_pData)
{
	TPacketCGKeyResponse* p = (TPacketCGKeyResponse*)c_pData;

	if (!d->GetSecureCipher().IsInitialized())
	{
		sys_err("SecureCipher not initialized. %s maybe a Hacker.", inet_ntoa(d->GetAddr().sin_addr));
		d->DelayedDisconnect(5);
		return 0;
	}

	if (d->HandleKeyResponse(p->client_pk, p->challenge_response))
	{
		d->SendKeyComplete();

		if (g_bAuthServer) {
			sys_log(0, "[HANDSHAKE] Key exchange complete for %s, transitioning to PHASE_AUTH", d->GetHostName());
			d->SetPhase(PHASE_AUTH);
		} else {
			sys_log(0, "[HANDSHAKE] Key exchange complete for %s, transitioning to PHASE_LOGIN", d->GetHostName());
			d->SetPhase(PHASE_LOGIN);
		}
	}
	else
	{
		sys_err("[HANDSHAKE] Secure key response verification FAILED for %s",
			inet_ntoa(d->GetAddr().sin_addr));
		d->SetPhase(PHASE_CLOSE);
	}
	return 0;
}

void CInputHandshake::RegisterHandlers()
{
	m_handlers[CG::TEXT]          = &CInputHandshake::HandleText;
	m_handlers[CG::MARK_LOGIN]   = &CInputHandshake::HandleMarkLogin;
	m_handlers[CG::STATE_CHECKER] = &CInputHandshake::HandleStateChecker;
	m_handlers[CG::PONG]         = &CInputHandshake::HandlePong;
	m_handlers[CG::KEY_RESPONSE] = &CInputHandshake::HandleKeyResponse;
}

int CInputHandshake::Analyze(LPDESC d, uint16_t wHeader, const char * c_pData)
{
	// [2d-12] the admin port accepts admin text lines only (no key exchange, no game protocol)
	if (d->IsAdminPort() && wHeader != CG::TEXT)
	{
		sys_log(0, "ADMIN_PORT: %s: packet 0x%04X is not an admin text line, closing", d->GetHostName(), wHeader);
		d->SetPhase(PHASE_CLOSE);
		return 0;
	}

	auto it = m_handlers.find(wHeader);
	if (it == m_handlers.end())
	{
		sys_err("Handshake phase does not handle packet %d (fd %d)", wHeader, d->GetSocket());
		return 0;
	}

	return (this->*(it->second))(d, c_pData);
}
