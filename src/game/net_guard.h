#ifndef __INC_METIN_II_GAME_NET_GUARD_H__
#define __INC_METIN_II_GAME_NET_GUARD_H__

// [2d] Flood and abuse limits for client connections.
//
// All limits are read from conf/game.txt and can be overridden per process in CONFIG
// (same key, CONFIG is read later). A value of 0 disables the respective limit.
// Keys, defaults and rationale: Documents/STRUKTUR.md (section "Netzwerk-Schutz").
//
// Scope: connections accepted on the client port (DESC acceptors). P2P peers, the DB
// connection and other outgoing connectors are never rate limited.

struct TNetGuardConfig
{
	// accept (per remote IPv4 address, per process)
	int iMaxConnectionsPerIP		= 32;	// MAX_CONNECTIONS_PER_IP: open client connections at the same time
	int iConnectRateLimit			= 30;	// CONNECT_RATE_LIMIT: new connections per CONNECT_RATE_WINDOW
	int iConnectRateWindowSec		= 10;	// CONNECT_RATE_WINDOW (seconds)

	// per connection
	int iHandshakeTimeoutSec		= 5;	// HANDSHAKE_TIMEOUT: key exchange must be finished in time (was fixed 5 s)
	int iIncompletePacketTimeoutSec	= 20;	// INCOMPLETE_PACKET_TIMEOUT: a started frame must be complete in time
	int iPacketRateLimit			= 300;	// PACKET_RATE_LIMIT: packets per second (sustained)
	int iPacketRateBurst			= 1000;	// PACKET_RATE_BURST: packets allowed at once
	int iByteRateLimit				= 65536;	// INPUT_BYTE_RATE_LIMIT: bytes per second (sustained)
	int iByteRateBurst				= 262144;	// INPUT_BYTE_RATE_BURST: bytes allowed at once

	// [2d-14] time limit per phase after the key exchange (seconds since the phase was entered,
	// pings do not reset it). The client sends its login packet at once when the phase starts
	// (LOGIN3 on the auth server, LOGIN2 on a core); after a failure it keeps the connection open
	// until the next try (new connection) - a close does not disturb it. 0 = no limit.
	int iAuthPhaseTimeoutSec		= 60;	// AUTH_PHASE_TIMEOUT: auth server, PHASE_AUTH
	int iLoginPhaseTimeoutSec		= 60;	// LOGIN_PHASE_TIMEOUT: core, PHASE_LOGIN (before the character list)
	int iSelectPhaseTimeoutSec		= 0;	// SELECT_PHASE_TIMEOUT: core, character selection (off: players may stay)

	// login (auth server: LOGIN3, game core: LOGIN2), per remote IP
	int iLoginFailLimit				= 10;	// LOGIN_FAIL_LIMIT: failed logins before the IP is blocked
	int iLoginBlockSec				= 60;	// LOGIN_BLOCK_TIME: block/forget time after the last failure (seconds)
};

extern TNetGuardConfig g_netGuard;

// Zero headers were skipped as 2-byte padding without any bound; the client never sends
// them. A few are tolerated between two frames, more close the connection.
enum { NETGUARD_MAX_ZERO_PADDING_WORDS = 16 };

// Frames in the handshake and auth phase are small (key response, login, admin text line);
// anything larger is not a client packet and is rejected before it is buffered completely.
enum { NETGUARD_MAX_PREAUTH_PACKET_LEN = 1024 };

// Config parsing: returns true if the token belonged to the net guard.
bool NetGuard_ParseConfigToken(const char * token_string, const char * value_string);
// Called once after config_init (needs PUBLIC_IP/INTERNAL_IP/DB_ADDR); logs the active limits.
void NetGuard_Init();

namespace netguard
{
	// Exempt addresses (CONNECT_LIMIT_EXEMPT_IP and PROXY_IP): no accept/login limits.
	bool IsExempt(uint32_t dwAddr);

	// Client port accept. Returns false if the connection must be refused.
	bool OnAccept(uint32_t dwAddr);
	void OnClose(uint32_t dwAddr);

	// P2P port accept: only configured or local core addresses.
	bool IsP2PPeerAllowed(uint32_t dwAddr);

	// Login throttle per IP (replaces the fixed 5-in-60-s table of input_auth.cpp).
	bool IsLoginBlocked(const char * c_pszHost);
	void RecordLoginFailure(const char * c_pszHost);

	// Periodic cleanup and "once per incident" summary logs; cheap, may be called often.
	void Sweep();
}

#endif
