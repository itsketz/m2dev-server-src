#include "stdafx.h"
#include <sstream>
#ifndef M2_OS_WINDOWS
#include <ifaddrs.h>
#endif

#include "constants.h"
#include "utils.h"
#include "log.h"
#include "desc.h"
#include "desc_manager.h"
#include "item_manager.h"
#include "p2p.h"
#include "char.h"
#include "war_map.h"
#include "locale_service.h"
#include "config.h"
#include "db.h"
#include "skill_power.h"
#include "net_guard.h"
#include "base_bonus.h"
#include "weekend_event.h"
#include "auth_password.h"
#include "account_register.h"
#include "locale_text.h"	// [F-04a]
#include "common/credential_check.h"	// [2d-05]
#include "common/sql_config_line.h"	// [F-03] SQL-Zeilen in game.txt

using std::string;

BYTE	g_bChannel = 0;
WORD	mother_port = 50080;
int		passes_per_sec = 25;
WORD	db_port = 0;
WORD	p2p_port = 50900;
char	db_addr[ADDRESS_MAX_LEN + 1];
int		save_event_second_cycle = passes_per_sec * 120;	// 3분
int		ping_event_second_cycle = passes_per_sec * 60;
bool	g_bNoMoreClient = false;
bool	g_bNoRegen = false;

int			test_server = 0;
bool		china_event_server = false;
bool		guild_mark_server = true;
bool		no_wander = false;
int		g_iUserLimit = 32768;

char		g_szPublicIP[16] = "0";
char		g_szInternalIP[16] = "0";

#ifdef ENABLE_PROXY_IP
std::string	g_stProxyIP = "";
#endif

bool		g_bSkillDisable = false;
int			g_iFullUserCount = 1200;
int			g_iBusyUserCount = 650;
//Canada
//int			g_iFullUserCount = 600;
//int			g_iBusyUserCount = 350;
//Brazil
//int			g_iFullUserCount = 650;
//int			g_iBusyUserCount = 450;
bool		g_bEmpireWhisper = true;
BYTE		g_bAuthServer = false;

bool		g_bCheckClientVersion = true;
string	g_stClientVersion = "1215955205";

string	g_stAuthMasterIP;
WORD		g_wAuthMasterPort = 0;

static std::set<DWORD> s_set_dwFileCRC;
static std::set<DWORD> s_set_dwProcessCRC;

string g_stHostname = "";
string g_table_postfix = "";

string g_stQuestDir = "./quest";
//string g_stQuestObjectDir = "./quest/object";
string g_stDefaultQuestObjectDir = "./quest/object";
std::set<string> g_setQuestObjectDir;

std::vector<std::string>	g_stAdminPageIP;
// [2d-07] No built-in default any more: the admin text interface stays disabled
// unless ADMINPAGE_PASSWORD and ADMINPAGE_IP are configured (see input.cpp HandleText).
std::string	g_stAdminPagePassword = "";

// [2d-12] Local admin port (variant B). ADMIN_PORT (CONFIG, per core, 0 = off): own listen socket
// for the admin text lines, bound to ADMIN_BIND_IP (default 127.0.0.1; any other address only with
// ADMIN_BIND_ALLOW_REMOTE: 1). Once ADMIN_PORT is set the game port answers only IS_SERVER_UP.
// Limits of the admin port (conf/game.txt or CONFIG): ADMIN_IDLE_TIMEOUT (seconds without a line,
// 5..3600, default 60), ADMIN_MAX_CONNECTIONS (open admin sessions per core, 1..64, default 8),
// ADMIN_CONNECT_RATE_LIMIT (new admin connections per 10 s per core, 0 = off, default 50).
WORD		g_wAdminPort = 0;
std::string	g_stAdminBindIP = "127.0.0.1";
bool		g_bAdminBindAllowRemote = false;
int		g_iAdminIdleTimeoutSec = 60;
int		g_iAdminMaxConnections = 8;
int		g_iAdminConnectRateLimit = 50;

string g_stBlockDate = "30000705";

extern string g_stLocale;

int SPEEDHACK_LIMIT_COUNT   = 50;
int SPEEDHACK_LIMIT_BONUS   = 80;
int g_iSyncHackLimitCount = 20; // 10 -> 20 2013 09 11 CYH

//시야 = VIEW_RANGE + VIEW_BONUS_RANGE
//VIEW_BONUSE_RANGE : 클라이언트와 시야 처리에서너무 딱 떨어질경우 문제가 발생할수있어 500CM의 여분을 항상준다.
int VIEW_RANGE = 12000;
int VIEW_BONUS_RANGE = 500;

int g_server_id = 0;
string g_strWebMallURL = "www.metin2.de";

unsigned int g_uiSpamBlockDuration = 60 * 15; // 기본 15분
unsigned int g_uiSpamBlockScore = 100; // 기본 100점
unsigned int g_uiSpamReloadCycle = 60 * 10; // 기본 10분

bool		g_bCheckMultiHack = true;

int			g_iSpamBlockMaxLevel = 10;

void		LoadStateUserCount();
void		LoadValidCRCList();
bool            g_protectNormalPlayer   = false;        // 범법자가 "평화모드" 인 일반유저를 공격하지 못함
bool            g_noticeBattleZone      = false;        // 중립지대에 입장하면 안내메세지를 알려줌

int gPlayerMaxLevel = 99;
bool g_BlockCharCreation = false;

bool is_string_true(const char * string)
{
	int	result = 0;
	if (isnhdigit(*string))
	{
		str_to_number(result, string);
		return result > 0;
	}
	else if (LOWER(*string) == 't')
		return true;
	else
		return false;
}

static std::set<int> s_set_map_allows;

bool map_allow_find(int index)
{
	if (g_bAuthServer)
		return false;

	if (s_set_map_allows.find(index) == s_set_map_allows.end())
		return false;

	return true;
}

void map_allow_log()
{
	std::set<int>::iterator i;

	for (i = s_set_map_allows.begin(); i != s_set_map_allows.end(); ++i)
		sys_log(0, "MAP_ALLOW: %d", *i);
}

void map_allow_add(int index)
{
	if (map_allow_find(index) == true)
	{
		fprintf(stdout, "!!! FATAL ERROR !!! multiple MAP_ALLOW setting!!\n");
		exit(1);
	}

	fprintf(stdout, "MAP ALLOW %d\n", index);
	s_set_map_allows.insert(index);
}

void map_allow_copy(int32_t* pl, int size)
{
	int iCount = 0;
	std::set<int>::iterator it = s_set_map_allows.begin();

	while (it != s_set_map_allows.end())
	{
		int i = *(it++);
		*(pl++) = i;

		if (++iCount > size)
			break;
	}
}

static void FN_add_adminpageIP(char *line)
{
	char	*last;
	const char *delim = " \t\r\n";
	char *v = strtok_r(line, delim, &last);

	while (v)
	{
		g_stAdminPageIP.push_back(v);
		v = strtok_r(NULL, delim, &last);
	}
}

// [2d-12] admin port limits; ADMIN_PORT itself only from CONFIG (bConfig)
static bool AdminPort_ParseConfigToken(const char * c_pszToken, const char * c_pszValue, bool bConfig)
{
	if (!strcasecmp(c_pszToken, "admin_port"))
	{
		if (!bConfig)
		{
			fprintf(stderr, "ADMIN_PORT belongs into the CONFIG of each core (own port per core), ignored in conf/game.txt\n");
			return true;
		}

		long lPort = 0;
		str_to_number(lPort, c_pszValue);

		if (lPort < 0 || lPort > 65535)
		{
			fprintf(stderr, "ADMIN_PORT: invalid port %ld, admin port stays off\n", lPort);
			lPort = 0;
		}

		g_wAdminPort = static_cast<WORD>(lPort);
		return true;
	}

	if (!strcasecmp(c_pszToken, "admin_bind_ip"))
	{
		char szIP[64];
		one_argument(c_pszValue, szIP, sizeof(szIP));
		g_stAdminBindIP = szIP;
		return true;
	}

	if (!strcasecmp(c_pszToken, "admin_bind_allow_remote"))
	{
		int iValue = 0;
		str_to_number(iValue, c_pszValue);
		g_bAdminBindAllowRemote = (iValue != 0);
		return true;
	}

	if (!strcasecmp(c_pszToken, "admin_idle_timeout"))
	{
		str_to_number(g_iAdminIdleTimeoutSec, c_pszValue);
		g_iAdminIdleTimeoutSec = MINMAX(5, g_iAdminIdleTimeoutSec, 3600);
		return true;
	}

	if (!strcasecmp(c_pszToken, "admin_max_connections"))
	{
		str_to_number(g_iAdminMaxConnections, c_pszValue);
		g_iAdminMaxConnections = MINMAX(1, g_iAdminMaxConnections, 64);
		return true;
	}

	if (!strcasecmp(c_pszToken, "admin_connect_rate_limit"))
	{
		str_to_number(g_iAdminConnectRateLimit, c_pszValue);
		if (g_iAdminConnectRateLimit < 0)
			g_iAdminConnectRateLimit = 0;
		return true;
	}

	return false;
}

static void FN_log_adminpage()
{
	itertype(g_stAdminPageIP) iter = g_stAdminPageIP.begin();

	while (iter != g_stAdminPageIP.end())
	{
		sys_log(1, "ADMIN_PAGE_IP = %s", (*iter).c_str());
		++iter;
	}

	// [2d-07] never write the password itself into the log
	// [2d-05] ausgelieferter Beispielwert: auch bei abgeschalteter Admin-Seite warnen (ein spaeter
	// gesetztes ADMINPAGE_IP wuerde ihn sofort scharf schalten); Vergleich nur ueber SHA-256
	if (!g_stAdminPagePassword.empty() &&
		credcheck::EqualsShipped(g_stAdminPagePassword.c_str(), credcheck::kShippedAdminPagePasswordSha256))
	{
		sys_err("SECURITY WARNING: ADMINPAGE_PASSWORD is the example value shipped in share/conf/game.txt - set your own value (at least 16 characters) or remove it");
		sys_log(0, "SECURITY WARNING: ADMINPAGE_PASSWORD is the example value shipped in share/conf/game.txt - set your own value (at least 16 characters) or remove it");
	}

	if (g_stAdminPagePassword.empty() || g_stAdminPageIP.empty())
		sys_log(0, "ADMIN_PAGE: disabled (needs ADMINPAGE_PASSWORD and ADMINPAGE_IP); only IS_SERVER_UP is answered");
	else
	{
		sys_log(0, "ADMIN_PAGE: enabled for %zu address(es), password configured", g_stAdminPageIP.size());

		if (g_stAdminPagePassword.length() < 16)
		{
			sys_err("ADMIN_PAGE: WARNING: ADMINPAGE_PASSWORD is shorter than 16 characters, use a long random value");	// [2d-05] auch syserr
			sys_log(0, "ADMIN_PAGE: WARNING: ADMINPAGE_PASSWORD is shorter than 16 characters, use a long random value");
		}
	}

	// [2d-12]
	if (g_wAdminPort)
		sys_log(0, "ADMIN_PAGE: admin port %s:%u (password required for every command except IS_SERVER_UP, idle timeout %d s, max %d sessions, %d connects/10 s); game port answers only IS_SERVER_UP",
				g_stAdminBindIP.c_str(), g_wAdminPort, g_iAdminIdleTimeoutSec, g_iAdminMaxConnections, g_iAdminConnectRateLimit);
	else
		sys_log(0, "ADMIN_PAGE: HINT: admin lines are accepted on the game port (ADMIN_PORT not set); recommended: ADMIN_PORT in CONFIG (local admin port, only 127.0.0.1, see Documents/STRUKTUR.md)");
}


bool GetIPInfo()
{
#ifndef M2_OS_WINDOWS
	struct ifaddrs* ifaddrp = NULL;

	if (0 != getifaddrs(&ifaddrp))
		return false;

	for( struct ifaddrs* ifap=ifaddrp ; NULL != ifap ; ifap = ifap->ifa_next )
	{
		struct sockaddr_in * sai = (struct sockaddr_in *) ifap->ifa_addr;

		if (!ifap->ifa_netmask ||  // ignore if no netmask
				sai->sin_addr.s_addr == 0 || // ignore if address is 0.0.0.0
				sai->sin_addr.s_addr == 16777343) // ignore if address is 127.0.0.1
			continue;
#else
	WSADATA wsa_data;
	char host_name[100];
	HOSTENT* host_ent;
	int n = 0;

	if (WSAStartup(0x0101, &wsa_data)) {
		return false;
	}

	gethostname(host_name, sizeof(host_name));
	host_ent = gethostbyname(host_name);
	if (host_ent == NULL) {
		WSACleanup();	// [4b] WSAStartup ohne Gegenstueck
		return false;
	}
	for ( ; host_ent->h_addr_list[n] != NULL; ++n) {
		struct sockaddr_in addr;
		struct sockaddr_in* sai = &addr;
		memcpy(&sai->sin_addr.s_addr, host_ent->h_addr_list[n], host_ent->h_length);
#endif

		char * netip = inet_ntoa(sai->sin_addr);

		if (!strncmp(netip, "192.168", 7)) // ignore if address is starting with 192
		{
			strlcpy(g_szInternalIP, netip, sizeof(g_szInternalIP));
#ifndef M2_OS_WINDOWS
			fprintf(stderr, "INTERNAL_IP: %s interface %s\n", netip, ifap->ifa_name);
#else
			fprintf(stderr, "INTERNAL_IP: %s\n", netip);
#endif
		}
		else if (!strncmp(netip, "10.", 3))
		{
			strlcpy(g_szInternalIP, netip, sizeof(g_szInternalIP));
#ifndef M2_OS_WINDOWS
			fprintf(stderr, "INTERNAL_IP: %s interface %s\n", netip, ifap->ifa_name);
#else
			fprintf(stderr, "INTERNAL_IP: %s\n", netip);
#endif
		}
		else if (g_szPublicIP[0] == '0')
		{
			strlcpy(g_szPublicIP, netip, sizeof(g_szPublicIP));
#ifndef M2_OS_WINDOWS
			fprintf(stderr, "PUBLIC_IP: %s interface %s\n", netip, ifap->ifa_name);
#else
			fprintf(stderr, "PUBLIC_IP: %s\n", netip);
#endif
		}
	}

#ifndef M2_OS_WINDOWS
	freeifaddrs( ifaddrp );
#else
	WSACleanup();
#endif

	if (g_szPublicIP[0] != '0')
	{
		return true;
	}
	else
	{
#ifdef ENABLE_AUTODETECT_INTERNAL_IP
		if (g_szInternalIP[0] == '0')
		{
			return false;
		}
		else
		{
			strlcpy(g_szPublicIP, g_szInternalIP, sizeof(g_szPublicIP));
			fprintf(stderr, "PUBLIC_IP: %s (from INTERNAL_IP)\n", g_szPublicIP);
			return true;
		}
#else
		return false;
#endif
	}
}

// [5a] PERF_LOG: <Sekunden> - Ausgabeintervall der Messpunkte, 0 oder fehlend = aus; Zeilen "PERF ..." in syslog.log
static bool Perf_ParseConfigToken(const char* c_pszToken, const char* c_pszValue)
{
	// [5c-05] MAINLOOP_EVENT_WAIT: 1 (Standard) = zwischen zwei Pulsen auf Netzwerkereignisse warten,
	// 0 = bis zum naechsten Puls schlafen wie vor 5c (Rueckfallebene)
	if (strcasecmp(c_pszToken, "mainloop_event_wait") == 0)
	{
		extern bool g_bMainLoopEventWait;
		int iValue = 1;
		str_to_number(iValue, c_pszValue);
		g_bMainLoopEventWait = (iValue != 0);
		return true;
	}

	// [5c-13] MAINLOOP_SQL_WAKE: 1 (Standard) = SQL-Ergebnisse zwischen zwei Pulsen verarbeiten (Weck-Socket),
	// 0 = nur am Puls wie vor F-12c. Wirkt nur mit MAINLOOP_EVENT_WAIT: 1.
	if (strcasecmp(c_pszToken, "mainloop_sql_wake") == 0)
	{
		extern bool g_bMainLoopSqlWake;
		int iValue = 1;
		str_to_number(iValue, c_pszValue);
		g_bMainLoopSqlWake = (iValue != 0);
		return true;
	}

	if (strcasecmp(c_pszToken, "perf_log") != 0)
		return false;

	extern int g_iPerfLogSeconds;
	str_to_number(g_iPerfLogSeconds, c_pszValue);
	if (g_iPerfLogSeconds < 0)
		g_iPerfLogSeconds = 0;
	return true;
}

bool validateIpAddress(const std::string &ipAddress)
{
#ifndef WIN32
	struct sockaddr_in sa;
	int result = inet_pton(AF_INET, ipAddress.c_str(), &(sa.sin_addr));
	return result != 0;
#else
	return true;
#endif
}

// [2d-17] GM-Rechtedatei CMD. Bisher nur "CMD" im Arbeitsordner (Kern-/Auth-Ordner) gelesen;
// install.py legt dort aber nur conf/, data/, locale/, mark/ an -> share/conf/CMD wurde nie
// geladen (ohne Meldung), es galten die Stufen aus cmd_info. Jetzt zuerst conf/CMD (wie
// conf/game.txt), Rueckfall auf CMD im Arbeitsordner (bestehende Einrichtungen mit eigener
// Datei/Verknuepfung dort). Fehlt beides: Warnung in syserr, Stufen aus dem Code gelten.
// Syntax und Verhalten je Zeile unveraendert (Syntaxfehler beendet wie bisher).
static void LoadCommandPrivileges()
{
	static const char* const s_apszPaths[] = { "conf/CMD", "CMD" };

	FILE* fp = NULL;
	const char* pszPath = NULL;

	for (const char* pszCandidate : s_apszPaths)
	{
		if ((fp = fopen(pszCandidate, "r")))
		{
			pszPath = pszCandidate;
			break;
		}
	}

	if (!fp)
	{
		sys_err("CMD: neither conf/CMD nor CMD found - command privileges from code (cmd_info) apply");
		fprintf(stderr, "CMD: neither conf/CMD nor CMD found - command privileges from code apply\n");
		return;
	}

	// Liegt zusaetzlich eine eigene CMD im Arbeitsordner (frueherer Behelf), gilt sie nicht mehr.
	if (pszPath == s_apszPaths[0])
	{
		if (FILE* fpOld = fopen(s_apszPaths[1], "r"))
		{
			fclose(fpOld);
			sys_log(0, "CMD: %s in working directory ignored, %s is used", s_apszPaths[1], pszPath);
		}
	}

	char buf[256];
	int iLines = 0;
	int iSet = 0;

	while (fgets(buf, 256, fp))
	{
		char cmd[32], levelname[32];
		int level;

		two_arguments(buf, cmd, sizeof(cmd), levelname, sizeof(levelname));

		if (!*cmd || !*levelname)
		{
			fprintf(stderr, "CMD syntax error: <cmd> <DISABLE | LOW_WIZARD | WIZARD | HIGH_WIZARD | GOD>\n");
			exit(1);
		}

		if (!strcasecmp(levelname, "LOW_WIZARD"))
			level = GM_LOW_WIZARD;
		else if (!strcasecmp(levelname, "WIZARD"))
			level = GM_WIZARD;
		else if (!strcasecmp(levelname, "HIGH_WIZARD"))
			level = GM_HIGH_WIZARD;
		else if (!strcasecmp(levelname, "GOD"))
			level = GM_GOD;
		else if (!strcasecmp(levelname, "IMPLEMENTOR"))
			level = GM_IMPLEMENTOR;
		else if (!strcasecmp(levelname, "DISABLE"))
			level = GM_IMPLEMENTOR + 1;
		else
		{
			fprintf(stderr, "CMD syntax error: <cmd> <DISABLE | LOW_WIZARD | WIZARD | HIGH_WIZARD | GOD>\n");
			exit(1);
		}

		++iLines;

		if (interpreter_set_privilege(cmd, level))
			++iSet;
	}

	fclose(fp);

	sys_log(0, "CMD: loaded %s - %d lines, %d privileges set, %d unknown", pszPath, iLines, iSet, iLines - iSet);
	fprintf(stdout, "CMD: loaded %s - %d privileges set, %d unknown\n", pszPath, iSet, iLines - iSet);
}

void config_init(const string& st_localeServiceName)
{
	FILE	*fp;

	// [F-03] 1024 statt 256: SQL-Zeilen mit langen Passwoertern (common/sql_config_line.h) passen in eine Zeile
	char	buf[sqlcfg::kMaxLineLength + 1];
	char	token_string[sqlcfg::kMaxLineLength + 1];
	char	value_string[sqlcfg::kMaxLineLength + 1];

	// LOCALE_SERVICE
	string	st_configFileName;

	st_configFileName.reserve(32);
	st_configFileName = "CONFIG";

	if (!st_localeServiceName.empty())
	{
		st_configFileName += ".";
		st_configFileName += st_localeServiceName;
	}
	// END_OF_LOCALE_SERVICE

	if (!(fp = fopen(st_configFileName.c_str(), "r")))
	{
		fprintf(stderr, "Can not open [%s]\n", st_configFileName.c_str());
		exit(1);
	}

	if (!GetIPInfo())
	{
		fprintf(stderr, "Can not get public ip address\n");
		exit(1);
	}

	// [F-03] Groessen aus common/sql_config_line.h; vorher 64 und stilles Kuerzen durch one_argument
	char db_host[3][sqlcfg::kMaxHostLength + 1], db_user[3][sqlcfg::kMaxUserLength + 1], db_pwd[3][sqlcfg::kMaxPasswordLength + 1], db_db[3][sqlcfg::kMaxDbNameLength + 1];
	// ... 아... db_port는 이미 있는데... 네이밍 어찌해야함...
	int mysql_db_port[3];

	for (int n = 0; n < 3; ++n)
	{
		*db_host[n]	= '\0';
		*db_user[n] = '\0';
		*db_pwd[n]= '\0';
		*db_db[n]= '\0';
		mysql_db_port[n] = 0;
	}

	char log_host[sqlcfg::kMaxHostLength + 1], log_user[sqlcfg::kMaxUserLength + 1], log_pwd[sqlcfg::kMaxPasswordLength + 1], log_db[sqlcfg::kMaxDbNameLength + 1];

	// [F-03] game.txt-SQL-Zeile laengengeprueft zerlegen; zu langes/fehlendes Feld -> Startabbruch mit
	// Meldung, die nur das Feld nennt (nie den Wert). Vorher kuerzte one_argument still auf 63 Zeichen
	// und der Rest landete im naechsten Feld.
	auto ParseSqlToken = [](const char* c_pszKey, const char* c_pszValue, char* pszHost, char* pszUser, char* pszPwd, char* pszDB, int& riPort)
	{
		sqlcfg::SSqlLine sql;
		std::string stError;
		if (!sqlcfg::Parse(c_pszValue, sqlcfg::EOrder::GAME_TXT, sql, stError))
		{
			sys_err("game.txt %s: %s (Syntax: %s: host benutzer passwort datenbank [port], Wert wird nicht ausgegeben)", c_pszKey, stError.c_str(), c_pszKey);
			fprintf(stderr, "game.txt %s: %s (Syntax: %s: host benutzer passwort datenbank [port])\n", c_pszKey, stError.c_str(), c_pszKey);
			exit(1);
		}
		strlcpy(pszHost, sql.stHost.c_str(), sqlcfg::kMaxHostLength + 1);
		strlcpy(pszUser, sql.stUser.c_str(), sqlcfg::kMaxUserLength + 1);
		strlcpy(pszPwd, sql.stPassword.c_str(), sqlcfg::kMaxPasswordLength + 1);
		strlcpy(pszDB, sql.stDB.c_str(), sqlcfg::kMaxDbNameLength + 1);
		riPort = sql.iPort;
		sodium_memzero(&sql.stPassword[0], sql.stPassword.size());
	};
	int log_port = 0;

	*log_host = '\0';
	*log_user = '\0';
	*log_pwd = '\0';
	*log_db = '\0';


	// DB에서 로케일정보를 세팅하기위해서는 다른 세팅값보다 선행되어서
	// DB정보만 읽어와 로케일 세팅을 한후 다른 세팅을 적용시켜야한다.
	// 이유는 로케일관련된 초기화 루틴이 곳곳에 존재하기 때문.

	bool isCommonSQL = false;	
	bool isPlayerSQL = false;

	FILE* fp_common;
	if (!(fp_common = fopen("conf/game.txt", "r")))
	{
		fprintf(stderr, "Can not open [conf/game.txt]\n");
		exit(1);
	}

	while (fgets(buf, sizeof(buf), fp_common)) {
		parse_token(buf, token_string, value_string);

		// [2d] flood/abuse limits (net_guard.h)
		if (NetGuard_ParseConfigToken(token_string, value_string))
			continue;

		// [5a] Messpunkte (common/perf.h), Standard fuer alle Kerne
		if (Perf_ParseConfigToken(token_string, value_string))
			continue;

		// [2a-21] BONUS_EXP_PCT / BONUS_GOLD_PCT / BONUS_DROP_PCT (Grundbonus, Standard 50)
		if (BaseBonus_ParseConfigToken(token_string, value_string))
			continue;

		// [F-08] WEEKEND_* (Wochenend-Events), Pruefung in WeekendEvent_Init()
		if (WeekendEvent_ParseConfigToken(token_string, value_string))
			continue;

		// [F-04a] LOCALE_LANGUAGES / LOCALE_DEFAULT_LANGUAGE (Mehrsprachigkeit je Spieler)
		if (locale_text::ParseConfigToken(token_string, value_string))
			continue;

		// [2d-12] admin port limits (ADMIN_PORT itself only in CONFIG)
		if (AdminPort_ParseConfigToken(token_string, value_string, false))
			continue;

		// [F-05a] AUTH_PASSWORD_* (Passwortpruefung der Auth, auth_password.h; nur die Auth wertet sie aus)
		if (authpw::ParseConfigToken(token_string, value_string))
			continue;

		// [F-05b] REGISTER_* (Registrierung im Client, account_register.h; nur die Auth wertet sie aus)
		if (accreg::ParseConfigToken(token_string, value_string))
			continue;

		TOKEN("account_sql")
		{
			ParseSqlToken("ACCOUNT_SQL", value_string, db_host[0], db_user[0], db_pwd[0], db_db[0], mysql_db_port[0]);	// [F-03]
			credcheck::WarnSqlCredentials("ACCOUNT_SQL", db_user[0], db_pwd[0]);	// [2d-05]
			isPlayerSQL = true;
			continue;
		}

		TOKEN("player_sql")
		{
			ParseSqlToken("PLAYER_SQL", value_string, db_host[1], db_user[1], db_pwd[1], db_db[1], mysql_db_port[1]);	// [F-03]
			credcheck::WarnSqlCredentials("PLAYER_SQL", db_user[1], db_pwd[1]);	// [2d-05]
			isPlayerSQL = true;
			continue;
		}

		TOKEN("common_sql")
		{
			ParseSqlToken("COMMON_SQL", value_string, db_host[2], db_user[2], db_pwd[2], db_db[2], mysql_db_port[2]);	// [F-03]
			credcheck::WarnSqlCredentials("COMMON_SQL", db_user[2], db_pwd[2]);	// [2d-05]
			isCommonSQL = true;
			continue;
		}

		TOKEN("log_sql")
		{
			ParseSqlToken("LOG_SQL", value_string, log_host, log_user, log_pwd, log_db, log_port);	// [F-03]
			credcheck::WarnSqlCredentials("LOG_SQL", log_user, log_pwd);	// [2d-05]
			continue;
		}

		TOKEN("adminpage_ip")
		{
			FN_add_adminpageIP(value_string);
			//g_stAdminPageIP[0] = value_string;
		}

		TOKEN("adminpage_ip1")
		{
			FN_add_adminpageIP(value_string);
			//g_stAdminPageIP[0] = value_string;
		}

		TOKEN("adminpage_ip2")
		{
			FN_add_adminpageIP(value_string);
			//g_stAdminPageIP[1] = value_string;
		}

		TOKEN("adminpage_ip3")
		{
			FN_add_adminpageIP(value_string);
			//g_stAdminPageIP[2] = value_string;
		}

		TOKEN("adminpage_password")
		{
			g_stAdminPagePassword = value_string;
		}

		TOKEN("empire_whisper")
		{
			bool b_value = 0;
			str_to_number(b_value, value_string);
			g_bEmpireWhisper = !!b_value;
			continue;
		}

		TOKEN("mark_server")
		{
			guild_mark_server = is_string_true(value_string);
			continue;
		}

		TOKEN("mark_min_level")
		{
			// [2d-16] removed: every guild may upload a mark (only the guild master checks)
			fprintf(stderr, "MARK_MIN_LEVEL is no longer supported and ignored (every guild may upload a mark)\n");
			continue;
		}

		TOKEN("passes_per_sec")
		{
			str_to_number(passes_per_sec, value_string);
			continue;
		}

		TOKEN("db_port")
		{
			str_to_number(db_port, value_string);
			continue;
		}

		TOKEN("db_addr")
		{
			strlcpy(db_addr, value_string, sizeof(db_addr));

			for (int n = 0; n < ADDRESS_MAX_LEN; ++n)
			{
				if (db_addr[n] == ' ')
					db_addr[n] = '\0';
			}

			continue;
		}

		TOKEN("save_event_second_cycle")
		{
			int	cycle = 0;
			str_to_number(cycle, value_string);
			save_event_second_cycle = cycle * passes_per_sec;
			continue;
		}

		TOKEN("ping_event_second_cycle")
		{
			int	cycle = 0;
			str_to_number(cycle, value_string);
			ping_event_second_cycle = cycle * passes_per_sec;
			continue;
		}

		TOKEN("table_postfix")
		{
			g_table_postfix = value_string;
			continue;
		}

		TOKEN("test_server")
		{
			printf("-----------------------------------------------\n");
			printf("TEST_SERVER\n");
			printf("-----------------------------------------------\n");
			str_to_number(test_server, value_string);
			continue;
		}

		TOKEN("china_event_server")
		{
			str_to_number(china_event_server, value_string);
			continue;
		}

		TOKEN("shutdowned")
		{
			g_bNoMoreClient = true;
			continue;
		}

		TOKEN("no_regen")
		{
			g_bNoRegen = true;
			continue;
		}

		TOKEN("no_wander")
		{
			no_wander = true;
			continue;
		}

		TOKEN("user_limit")
		{
			str_to_number(g_iUserLimit, value_string);
			continue;
		}

		TOKEN("skill_disable")
		{
			str_to_number(g_bSkillDisable, value_string);
			continue;
		}

		TOKEN("quest_dir")
		{
			sys_log(0, "QUEST_DIR SETTING : %s", value_string);
			g_stQuestDir = value_string;
		}

		TOKEN("quest_object_dir")
		{
			//g_stQuestObjectDir = value_string;
			std::istringstream is(value_string);
			sys_log(0, "QUEST_OBJECT_DIR SETTING : %s", value_string);
			string dir;
			while (!is.eof())
			{
				is >> dir;
				if (is.fail())
					break;
				g_setQuestObjectDir.insert(dir);
				sys_log(0, "QUEST_OBJECT_DIR INSERT : %s", dir.c_str());
			}
		}

		TOKEN("synchack_limit_count")
		{
			str_to_number(g_iSyncHackLimitCount, value_string);
		}

		TOKEN("speedhack_limit_count")
		{
			str_to_number(SPEEDHACK_LIMIT_COUNT, value_string);
		}

		TOKEN("speedhack_limit_bonus")
		{
			str_to_number(SPEEDHACK_LIMIT_BONUS, value_string);
		}

		TOKEN("mall_url")
		{
			g_strWebMallURL = value_string;
		}

		TOKEN("bind_ip")
		{
			strlcpy(g_szPublicIP, value_string, sizeof(g_szPublicIP));
		}

		TOKEN("view_range")
		{
			str_to_number(VIEW_RANGE, value_string);
		}

		TOKEN("spam_block_duration")
		{
			str_to_number(g_uiSpamBlockDuration, value_string);
		}

		TOKEN("spam_block_score")
		{
			str_to_number(g_uiSpamBlockScore, value_string);
			g_uiSpamBlockScore = MAX(1, g_uiSpamBlockScore);
		}

		TOKEN("spam_block_reload_cycle")
		{
			str_to_number(g_uiSpamReloadCycle, value_string);
			g_uiSpamReloadCycle = MAX(60, g_uiSpamReloadCycle); // 최소 1분
		}

		TOKEN("check_multihack")
		{
			str_to_number(g_bCheckMultiHack, value_string);
		}

		TOKEN("spam_block_max_level")
		{
			str_to_number(g_iSpamBlockMaxLevel, value_string);
		}

		TOKEN("protect_normal_player")
		{
			str_to_number(g_protectNormalPlayer, value_string);
		}
		TOKEN("notice_battle_zone")
		{
			str_to_number(g_noticeBattleZone, value_string);
		}

		TOKEN("pk_protect_level")
		{
			str_to_number(PK_PROTECT_LEVEL, value_string);
			fprintf(stderr, "PK_PROTECT_LEVEL: %d", PK_PROTECT_LEVEL);
		}

		TOKEN("max_level")
		{
			str_to_number(gPlayerMaxLevel, value_string);

			gPlayerMaxLevel = MINMAX(1, gPlayerMaxLevel, PLAYER_MAX_LEVEL_CONST);

			fprintf(stderr, "PLAYER_MAX_LEVEL: %d\n", gPlayerMaxLevel);
		}

		TOKEN("block_char_creation")
		{
			int tmp = 0;

			str_to_number(tmp, value_string);

			if (0 == tmp)
				g_BlockCharCreation = false;
			else
				g_BlockCharCreation = true;

			continue;
		}

#ifdef ENABLE_PROXY_IP
		TOKEN("proxy_ip")
		{
#ifndef WIN32
			if (validateIpAddress(value_string))
				g_stProxyIP = value_string;
			else {
				struct hostent* host = gethostbyname(value_string);
				g_stProxyIP = inet_ntoa(*(struct in_addr*)host->h_addr_list[0]);
				fprintf(stderr, "PROXY_IP: [%s] resolves to [%s]\n", value_string, g_stProxyIP.c_str());
			}
#else
			g_stProxyIP = value_string;
#endif
			fprintf(stderr, "PROXY_IP: %s\n", g_stProxyIP.c_str());
		}
#endif
	}
	fclose(fp_common);

	FILE* fpOnlyForDB;

	if (!(fpOnlyForDB = fopen(st_configFileName.c_str(), "r")))
	{
		fprintf(stderr, "Can not open [%s]\n", st_configFileName.c_str());
		exit(1);
	}

	while (fgets(buf, sizeof(buf), fpOnlyForDB))
	{
		parse_token(buf, token_string, value_string);

		TOKEN("BLOCK_LOGIN")
		{
			g_stBlockDate = value_string;
		}

		TOKEN("hostname")
		{
			g_stHostname = value_string;
			fprintf(stdout, "HOSTNAME: %s\n", g_stHostname.c_str());
			continue;
		}

		TOKEN("channel")
		{
			str_to_number(g_bChannel, value_string);
			continue;
		}

		TOKEN("auth_server")
		{
			char szIP[32];
			char szPort[32];

			two_arguments(value_string, szIP, sizeof(szIP), szPort, sizeof(szPort));

			if (!*szIP || (!*szPort && strcasecmp(szIP, "master")))
			{
				fprintf(stderr, "AUTH_SERVER: syntax error: <ip|master> <port>\n");
				exit(1);
			}

			g_bAuthServer = true;

			if (!strcasecmp(szIP, "master"))
				fprintf(stdout, "AUTH_SERVER: I am the master\n");
			else
			{
				g_stAuthMasterIP = szIP;
				str_to_number(g_wAuthMasterPort, szPort);

				fprintf(stdout, "AUTH_SERVER: master %s %u\n", g_stAuthMasterIP.c_str(), g_wAuthMasterPort);
			}
			continue;
		}
	}

	//처리가 끝났으니 파일을 닫자.
	fclose(fpOnlyForDB);

	// CONFIG_SQL_INFO_ERROR
	if (!isCommonSQL)
	{
		puts("LOAD_COMMON_SQL_INFO_FAILURE:");
		puts("");
		puts("CONFIG:");
		puts("------------------------------------------------");
		puts("COMMON_SQL: HOST USER PASSWORD DATABASE");
		puts("");
		exit(1);
	}

	if (!isPlayerSQL)
	{
		puts("LOAD_PLAYER_SQL_INFO_FAILURE:");
		puts("");
		puts("CONFIG:");
		puts("------------------------------------------------");
		puts("PLAYER_SQL: HOST USER PASSWORD DATABASE");
		puts("");
		exit(1);
	}

	// Common DB 가 Locale 정보를 가지고 있기 때문에 가장 먼저 접속해야 한다.
	AccountDB::instance().Connect(db_host[2], mysql_db_port[2], db_user[2], db_pwd[2], db_db[2]);

	if (false == AccountDB::instance().IsConnected())
	{
		fprintf(stderr, "cannot start server while no common sql connected\n");
		exit(1);
	}

	fprintf(stdout, "CommonSQL connected\n");

	// 로케일 정보를 가져오자 
	// <경고> 쿼리문에 절대 조건문(WHERE) 달지 마세요. (다른 지역에서 문제가 생길수 있습니다)
	{
		char szQuery[512];
		snprintf(szQuery, sizeof(szQuery), "SELECT mKey, mValue FROM locale");

		auto pMsg = AccountDB::instance().DirectQuery(szQuery);

		if (pMsg->Get()->uiNumRows == 0)
		{
			fprintf(stderr, "COMMON_SQL: DirectQuery failed : %s\n", szQuery);
			exit(1);
		}

		MYSQL_ROW row; 

		while (NULL != (row = mysql_fetch_row(pMsg->Get()->pSQLResult)))
		{
			// 로케일 세팅
			if (strcasecmp(row[0], "LOCALE") == 0)
			{
				if (LocaleService_Init(row[1]) == false)
				{
					fprintf(stderr, "COMMON_SQL: invalid locale key %s\n", row[1]);
					exit(1);
				}
			}
		}
	}

	// 로케일 정보를 COMMON SQL에 세팅해준다.
	// 참고로 g_stLocale 정보는 LocaleService_Init() 내부에서 세팅된다.
	fprintf(stdout, "Setting DB to locale %s\n", g_stLocale.c_str());

	AccountDB::instance().SetLocale(g_stLocale);

	AccountDB::instance().ConnectAsync(db_host[2], mysql_db_port[2], db_user[2], db_pwd[2], db_db[2], g_stLocale.c_str());

	// Player DB 접속
	if (g_bAuthServer)
		DBManager::instance().Connect(db_host[0], mysql_db_port[0], db_user[0], db_pwd[0], db_db[0]);
	else
		DBManager::instance().Connect(db_host[1], mysql_db_port[1], db_user[1], db_pwd[1], db_db[1]);

	if (!DBManager::instance().IsConnected())
	{
		fprintf(stderr, "PlayerSQL.ConnectError\n");
		exit(1);
	}

	fprintf(stdout, "PlayerSQL connected\n");

	// [R2-07] The auth uses this connection for the database account: missing mandatory migrations
	// would only show up at the first login or registration.
	if (g_bAuthServer && !DBManager::instance().CheckSchemaMigrations())
	{
		fprintf(stderr, "Mandatory account migration missing (see syserr). Exit auth server\n");
		exit(1);
	}

	if (false == g_bAuthServer) // 인증 서버가 아닐 경우
	{
		// Log DB 접속
		LogManager::instance().Connect(log_host, log_port, log_user, log_pwd, log_db);

		if (!LogManager::instance().IsConnected())
		{
			fprintf(stderr, "LogSQL.ConnectError\n");
			exit(1);
		}

		fprintf(stdout, "LogSQL connected\n");

		LogManager::instance().BootLog(g_stHostname.c_str(), g_bChannel);
	}

	// SKILL_POWER_BY_LEVEL
	// 스트링 비교의 문제로 인해서 AccountDB::instance().SetLocale(g_stLocale) 후부터 한다.
	// 물론 국내는 별로 문제가 안된다(해외가 문제)
	{
		char szQuery[256];
		snprintf(szQuery, sizeof(szQuery), "SELECT mValue FROM locale WHERE mKey='SKILL_POWER_BY_LEVEL'");
		auto pMsg = AccountDB::instance().DirectQuery(szQuery);

		if (pMsg->Get()->uiNumRows == 0)
		{
			fprintf(stderr, "[SKILL_PERCENT] Query failed: %s", szQuery);
			exit(1);
		}

		MYSQL_ROW row; 

		row = mysql_fetch_row(pMsg->Get()->pSQLResult);

		const char * p = row[0];
		int cnt = 0;
		char num[128];
		int aiBaseSkillPowerByLevelTable[SKILL_MAX_LEVEL+1];

		fprintf(stdout, "SKILL_POWER_BY_LEVEL %s\n", p);
		while (*p != '\0' && cnt < (SKILL_MAX_LEVEL + 1))
		{
			p = one_argument(p, num, sizeof(num));
			aiBaseSkillPowerByLevelTable[cnt++] = atoi(num);

			//fprintf(stdout, "%d %d\n", cnt - 1, aiBaseSkillPowerByLevelTable[cnt - 1]);
			if (*p == '\0')
			{
				if (cnt != (SKILL_MAX_LEVEL + 1))
				{
					fprintf(stderr, "[SKILL_PERCENT] locale table has not enough skill information! (count: %d query: %s)", cnt, szQuery);
					exit(1);
				}

				fprintf(stdout, "SKILL_POWER_BY_LEVEL: Done! (count %d)\n", cnt);
				break;
			}
		}

		// 종족별 스킬 세팅
		for (int job = 0; job < JOB_MAX_NUM * 2; ++job)
		{
			snprintf(szQuery, sizeof(szQuery), "SELECT mValue from locale where mKey='SKILL_POWER_BY_LEVEL_TYPE%d' ORDER BY CAST(mValue AS unsigned)", job);
			auto pMsgType = AccountDB::instance().DirectQuery(szQuery);

			// 세팅이 안되어있으면 기본테이블을 사용한다.
			if (pMsgType->Get()->uiNumRows == 0)
			{
				CTableBySkill::instance().SetSkillPowerByLevelFromType(job, aiBaseSkillPowerByLevelTable);
				continue;
			}

			row = mysql_fetch_row(pMsgType->Get()->pSQLResult);
			cnt = 0;
			p = row[0];
			int aiSkillTable[SKILL_MAX_LEVEL + 1];

			fprintf(stdout, "SKILL_POWER_BY_JOB %d %s\n", job, p);
			while (*p != '\0' && cnt < (SKILL_MAX_LEVEL + 1))
			{			
				p = one_argument(p, num, sizeof(num));
				aiSkillTable[cnt++] = atoi(num);

				//fprintf(stdout, "%d %d\n", cnt - 1, aiBaseSkillPowerByLevelTable[cnt - 1]);
				if (*p == '\0')
				{
					if (cnt != (SKILL_MAX_LEVEL + 1))
					{
						fprintf(stderr, "[SKILL_PERCENT] locale table has not enough skill information! (count: %d query: %s)", cnt, szQuery);
						exit(1);
					}

					fprintf(stdout, "SKILL_POWER_BY_JOB: Done! (job: %d count: %d)\n", job, cnt);
					break;
				}
			}

			CTableBySkill::instance().SetSkillPowerByLevelFromType(job, aiSkillTable);
		}		
	}
	// END_SKILL_POWER_BY_LEVEL

	while (fgets(buf, sizeof(buf), fp))
	{
		parse_token(buf, token_string, value_string);

		// [2d] per-process override of the limits from conf/game.txt
		if (NetGuard_ParseConfigToken(token_string, value_string))
			continue;

		// [5a] je Prozess (CONFIG) ueberschreibbar
		if (Perf_ParseConfigToken(token_string, value_string))
			continue;

		// [2a-21] Grundbonus je Kern ueberschreibbar
		if (BaseBonus_ParseConfigToken(token_string, value_string))
			continue;

		// [F-08] Wochenend-Events je Kern ueberschreibbar
		if (WeekendEvent_ParseConfigToken(token_string, value_string))
			continue;

		// [F-04a] Sprachliste je Kern ueberschreibbar (vor dem Laden der Texte gelesen)
		if (locale_text::ParseConfigToken(token_string, value_string))
			continue;

		// [2d-12] ADMIN_PORT, ADMIN_BIND_IP and the admin port limits
		if (AdminPort_ParseConfigToken(token_string, value_string, true))
			continue;

		// [F-05a] AUTH_PASSWORD_* je Prozess (CONFIG der Auth) ueberschreibbar
		if (authpw::ParseConfigToken(token_string, value_string))
			continue;

		// [F-05b] REGISTER_* (Registrierung im Client, account_register.h; nur die Auth wertet sie aus)
		if (accreg::ParseConfigToken(token_string, value_string))
			continue;

		TOKEN("port")
		{
			str_to_number(mother_port, value_string);
			continue;
		}

		TOKEN("p2p_port")
		{
			str_to_number(p2p_port, value_string);
			continue;
		}

		TOKEN("map_allow")
		{
			char * p = value_string;
			string stNum;

			for (; *p; p++)
			{   
				if (isnhspace(*p))
				{
					if (stNum.length())
					{
						int	index = 0;
						str_to_number(index, stNum.c_str());
						map_allow_add(index);
						stNum.clear();
					}
				}
				else
					stNum += *p;
			}

			if (stNum.length())
			{
				int	index = 0;
				str_to_number(index, stNum.c_str());
				map_allow_add(index);
			}

			continue;
		}

		TOKEN("server_id")
		{
			str_to_number(g_server_id, value_string);
			continue;
		}
	}

	if (g_setQuestObjectDir.empty())
		g_setQuestObjectDir.insert(g_stDefaultQuestObjectDir);

	if (0 == db_port)
	{
		fprintf(stderr, "DB_PORT not configured\n");
		exit(1);
	}

	if (0 == g_bChannel)
	{
		fprintf(stderr, "CHANNEL not configured\n");
		exit(1);
	}

	if (g_stHostname.empty())
	{
		fprintf(stderr, "HOSTNAME must be configured.\n");
		exit(1);
	}

	// LOCALE_SERVICE 
	LocaleService_LoadLocaleStringFile();
	LocaleService_TransferDefaultSetting();
	LocaleService_LoadEmpireTextConvertTables();
	// END_OF_LOCALE_SERVICE

	fclose(fp);

	LoadCommandPrivileges(); // [2d-17]

	LoadValidCRCList();
	LoadStateUserCount();

	CWarMapManager::instance().LoadWarMapInfo(NULL);

	FN_log_adminpage();
}

const char* get_table_postfix()
{
	return g_table_postfix.c_str();
}

void LoadValidCRCList()
{
	s_set_dwProcessCRC.clear();
	s_set_dwFileCRC.clear();

	FILE * fp;
	char buf[256];

	if ((fp = fopen("CRC", "r")))
	{
		while (fgets(buf, 256, fp))
		{
			if (!*buf)
				continue;

			DWORD dwValidClientProcessCRC;
			DWORD dwValidClientFileCRC;

			sscanf(buf, " %u %u ", &dwValidClientProcessCRC, &dwValidClientFileCRC);

			s_set_dwProcessCRC.insert(dwValidClientProcessCRC);
			s_set_dwFileCRC.insert(dwValidClientFileCRC);

			fprintf(stderr, "CLIENT_CRC: %u %u\n", dwValidClientProcessCRC, dwValidClientFileCRC);
		}

		fclose(fp);
	}
}

void CheckClientVersion()
{
	g_bCheckClientVersion = true;

	const DESC_MANAGER::DESC_SET & set = DESC_MANAGER::instance().GetClientSet();
	DESC_MANAGER::DESC_SET::const_iterator it = set.begin();

	while (it != set.end())
	{
		LPDESC d = *(it++);

		if (!d->GetCharacter())
			continue;


		int version = atoi(g_stClientVersion.c_str());
		int date	= atoi(d->GetClientVersion() );

		//if (0 != g_stClientVersion.compare(d->GetClientVersion()) )
		// if (version > date)
		if (version != date) // Fix
		{
			d->GetCharacter()->ChatPacket(CHAT_TYPE_NOTICE, LC_TEXT("클라이언트 버전이 틀려 로그아웃 됩니다. 정상적으로 패치 후 접속하세요."));
			d->DelayedDisconnect(10);
		}
	}
}

void LoadStateUserCount()
{
	FILE * fp = fopen("state_user_count", "r");

	if (!fp)
		return;

	if (!LC_IsHongKong())
		fscanf(fp, " %d %d ", &g_iFullUserCount, &g_iBusyUserCount);

	fclose(fp);
}


