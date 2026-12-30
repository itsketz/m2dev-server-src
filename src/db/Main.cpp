#include "stdafx.h"
#include "Config.h"
#include "Peer.h"
#include "DBManager.h"
#include "ClientManager.h"
#include "GuildManager.h"
#include "ItemAwardManager.h"
#include "HB.h"
#include "PrivManager.h"
#include "MoneyLog.h"
#include "Marriage.h"
#include "ItemIDRangeManager.h"
#include <signal.h>
#include "common/credential_check.h"	// [2d-05]
#include "common/sql_config_line.h"	// [F-03] db.txt SQL_*-Zeilen
#undef M2_OS_FREEBSD
void SetPlayerDBName(const char* c_pszPlayerDBName);
void SetTablePostfix(const char* c_pszTablePostfix);
int Start();

std::string g_stTablePostfix;
std::string g_stLocaleNameColumn = "name";
std::string g_stLocale = "euckr";
std::string g_stPlayerDBName = "";
extern int g_iGuildWarReserveSeconds;	// [B4-09] GuildManager.cpp


bool g_bHotBackup = false;
BOOL g_test_server = false;

//단위 초
int g_iPlayerCacheFlushSeconds = 60*7;
int g_iItemCacheFlushSeconds = 60*5;

//g_iLogoutSeconds 수치는 g_iPlayerCacheFlushSeconds 와 g_iItemCacheFlushSeconds 보다 길어야 한다.
int g_iLogoutSeconds = 60*10;

int g_log = 1;


// MYSHOP_PRICE_LIST
int g_iItemPriceListTableCacheFlushSeconds = 540;
// END_OF_MYSHOP_PRICE_LIST

#ifdef M2_OS_FREEBSD
extern const char * _malloc_options;
#endif

extern void WriteVersion();

void emergency_sig(int sig)
{
	// Only async-signal-safe calls here (no sys_log: it locks and allocates).
#ifndef M2_OS_WINDOWS
	static const char c_szSegv[] = "SIGNAL: SIGSEGV\n";
	static const char c_szUsr1[] = "SIGNAL: SIGUSR1\n";

	if (sig == SIGSEGV)
	{
		ssize_t r = write(STDERR_FILENO, c_szSegv, sizeof(c_szSegv) - 1);
		(void) r;
	}
	else if (sig == SIGUSR1)
	{
		ssize_t r = write(STDERR_FILENO, c_szUsr1, sizeof(c_szUsr1) - 1);
		(void) r;
	}
#endif

	if (sig == SIGSEGV)
		abort();
}

// [5a] Messpunkte: Schluessel PERF_LOG in conf/db.txt = Ausgabeintervall in Sekunden (0/fehlend = aus), Zeilen "PERF ..." in syslog.log
static void PerfSink(const char* c_pszLine) { sys_log(0, "%s", c_pszLine); }

int main()
{
	log_init();

	WriteVersion();

#ifdef M2_OS_FREEBSD
	_malloc_options = "A";
#endif

	CConfig Config;
	CNetPoller poller;
	CDBManager DBManager; 
	CClientManager ClientManager;
	PlayerHB player_hb;
	CGuildManager GuildManager;
	CPrivManager PrivManager;
	CMoneyLog MoneyLog;
	ItemAwardManager ItemAwardManager;
	marriage::CManager MarriageManager;
	CItemIDRangeManager ItemIDRangeManager;

	{
		PERF_PHASE("Start() (Konfiguration, SQL-Verbindungen, Tabellen, Caches)");
		if (!Start())
			return 1;
	}

	{
		PERF_PHASE("GuildManager/MarriageManager/ItemIDRangeManager Initialize");
		GuildManager.Initialize();
		MarriageManager.Initialize();
		ItemIDRangeManager.Build();
	}
	sys_log(0, "<boot> db ready (%.3f s since process start)", (double) perf::NowUs() / 1e6);
	perf::DumpBoot("db bereit (vor MainLoop)");
	
	sys_log(0, "Metin2DBCacheServer Start\n");

	CClientManager::instance().MainLoop();

	signal_timer_disable();

	// [4c-06] Quit() wartet auf alle SQL-Threads; jeder Thread schreibt vorher alle offenen Abfragen
	// (auch die Cache-Flushes aus MainLoop), bei nicht erreichbarem Server hoechstens
	// CAsyncSQL::SHUTDOWN_GRACE_SECONDS lang (Reste werden mit Text in syserr gemeldet).
	// Die fruehere Warteschleife auf CountReturnQuery/CountAsyncQuery(SQL_PLAYER) lief nach Quit() ins
	// Leere bzw. endlos (usleep(1000) + Logzeile je ms), wenn ein Thread vorher geendet hatte.
	sys_log(0, "<shutdown> stopping SQL threads...");
	DBManager.Quit();

	// [5c-13] threads joined: nobody signals any more
	CDBManager::instance().SetResultNotify(nullptr);
	thecore_wakeup_destroy();

	// Ergebnisse der letzten ReturnQuery-Abfragen (z. B. QID_PLAYER_SAVE/QID_ITEM_SAVE aus dem Cache-
	// Flush) werden nicht mehr ausgewertet - die Abfragen selbst sind ausgefuehrt, die Auswertung waere
	// fuer diese Typen leer. Hier nur noch freigeben (frueher blieben CQueryInfo als Exit-Rest liegen).
	{
		int iResults = 0;
		SQLMsg* pMsg;

		while ((pMsg = CDBManager::instance().PopResult()))
		{
			CQueryInfo* qi = static_cast<CQueryInfo*>(pMsg->pvUserData);
			sys_log(0, "<shutdown> result after main loop: type %d (%s)", qi ? qi->iType : -1, pMsg->uiSQLErrno ? "error" : "ok");
			delete qi;
			delete pMsg;
			++iResults;
		}

		sys_log(0, "<shutdown> SQL threads stopped, %d late result(s) released", iResults);
	}

	log_destroy();
	return 1;
}

void emptybeat(LPHEART heart, int pulse)
{
	if (!(pulse % heart->passes_per_sec))	// 1초에 한번
	{
	}
}

//
// @version	05/06/13 Bang2ni - 아이템 가격정보 캐시 flush timeout 설정 추가.
//
int Start()
{
	if (!CConfig::instance().LoadFile("conf/db.txt"))
	{
		fprintf(stderr, "Loading conf/db.txt failed.\n");
		return false;
	}

	{
		int iPerfLog = 0;
		CConfig::instance().GetValue("PERF_LOG", &iPerfLog);
		perf::Configure("db", iPerfLog < 0 ? 0 : iPerfLog, PerfSink);
	}

	if (!CConfig::instance().GetValue("TEST_SERVER", &g_test_server))
	{
		fprintf(stderr, "Real Server\n");
	}
	else
		fprintf(stderr, "Test Server\n");

	if (!CConfig::instance().GetValue("LOG", &g_log))
	{
		fprintf(stderr, "Log Off");
		g_log= 0;
	}
	else
	{
		g_log = 1;
		fprintf(stderr, "Log On");
	}
	
	
	int heart_beat = 50;
	if (!CConfig::instance().GetValue("CLIENT_HEART_FPS", &heart_beat))
	{
		fprintf(stderr, "Cannot find CLIENT_HEART_FPS configuration.\n");
		return false;
	}

	thecore_init(heart_beat, emptybeat);
	signal_timer_enable(60);

	char szBuf[256+1];

	if (CConfig::instance().GetValue("LOCALE", szBuf, 256))
	{
		g_stLocale = szBuf;
		sys_log(0, "LOCALE set to %s", g_stLocale.c_str());

		// CHINA_DISABLE_HOTBACKUP
		if ("gb2312" == g_stLocale)
		{
			sys_log(0, "CIBN_LOCALE: DISABLE_HOTBACKUP");
			g_bHotBackup = false;
		}
		// END_OF_CHINA_DISABLE_HOTBACKUP
	}

	// [B4-09] Reservierungsphase (Wettfenster) eines Gildenkriegs; ohne Angabe 30 s (Europa-Locales 180 s)
	int iReserveSeconds = 0;
	if (CConfig::instance().GetValue("GUILD_WAR_RESERVE_SECONDS", &iReserveSeconds))
	{
		if (iReserveSeconds >= 5 && iReserveSeconds <= 3600)
		{
			g_iGuildWarReserveSeconds = iReserveSeconds;
			sys_log(0, "GUILD_WAR_RESERVE_SECONDS: %d", g_iGuildWarReserveSeconds);
		}
		else
			sys_err("GUILD_WAR_RESERVE_SECONDS: %d outside 5..3600, using default", iReserveSeconds);
	}

	int iDisableHotBackup;
	if (CConfig::instance().GetValue("DISABLE_HOTBACKUP", &iDisableHotBackup))
	{
		if (iDisableHotBackup)
		{	
			sys_log(0, "CONFIG: DISABLE_HOTBACKUP");
			g_bHotBackup = false;
		}
	}


	if (!CConfig::instance().GetValue("TABLE_POSTFIX", szBuf, 256))
	{
		sys_err("TABLE_POSTFIX not configured use default");
		szBuf[0] = '\0';
	}

	SetTablePostfix(szBuf);

	if (CConfig::instance().GetValue("PLAYER_CACHE_FLUSH_SECONDS", szBuf, 256))
	{
		str_to_number(g_iPlayerCacheFlushSeconds, szBuf);
		sys_log(0, "PLAYER_CACHE_FLUSH_SECONDS: %d", g_iPlayerCacheFlushSeconds);
	}

	if (CConfig::instance().GetValue("ITEM_CACHE_FLUSH_SECONDS", szBuf, 256))
	{
		str_to_number(g_iItemCacheFlushSeconds, szBuf);
		sys_log(0, "ITEM_CACHE_FLUSH_SECONDS: %d", g_iItemCacheFlushSeconds);
	}

	// MYSHOP_PRICE_LIST
	if (CConfig::instance().GetValue("ITEM_PRICELIST_CACHE_FLUSH_SECONDS", szBuf, 256)) 
	{
		str_to_number(g_iItemPriceListTableCacheFlushSeconds, szBuf);
		sys_log(0, "ITEM_PRICELIST_CACHE_FLUSH_SECONDS: %d", g_iItemPriceListTableCacheFlushSeconds);
	}
	// END_OF_MYSHOP_PRICE_LIST
	//
	if (CConfig::instance().GetValue("CACHE_FLUSH_LIMIT_PER_SECOND", szBuf, 256))
	{
		DWORD dwVal = 0; str_to_number(dwVal, szBuf);
		CClientManager::instance().SetCacheFlushCountLimit(dwVal);
	}

	int iIDStart;
	if (!CConfig::instance().GetValue("PLAYER_ID_START", &iIDStart))
	{
		sys_err("PLAYER_ID_START not configured");
		return false;
	}

	CClientManager::instance().SetPlayerIDStart(iIDStart);

	if (CConfig::instance().GetValue("NAME_COLUMN", szBuf, 256))
	{
		fprintf(stderr, "%s %s", g_stLocaleNameColumn.c_str(), szBuf);
		g_stLocaleNameColumn = szBuf;
	}

	// [F-03] SQL_*-Zeilen laengengeprueft zerlegen (common/sql_config_line.h) - vorher sscanf("%s") ohne
	// Feldbreite in 64-Byte-Puffer (Stapelueberlauf bei Feldern ab 64 Zeichen). Werte werden nie ausgegeben.
	char line[sqlcfg::kMaxLineLength + 1];
	sqlcfg::SSqlLine sql;
	auto ParseSqlLine = [&](const char* c_pszKey) -> bool
	{
		std::string stError;
		if (sqlcfg::Parse(line, sqlcfg::EOrder::DB_TXT, sql, stError))
			return true;
		sys_err("db.txt %s: %s (Syntax: %s = \"host datenbank benutzer passwort [port]\", Wert wird nicht ausgegeben)", c_pszKey, stError.c_str(), c_pszKey);
		fprintf(stderr, "db.txt %s: %s\n", c_pszKey, stError.c_str());
		return false;
	};

	if (CConfig::instance().GetValue("SQL_PLAYER", line, sizeof(line)))
	{
		if (!ParseSqlLine("SQL_PLAYER"))
			return false;
		credcheck::WarnSqlCredentials("SQL_PLAYER", sql.stUser.c_str(), sql.stPassword.c_str());	// [2d-05]
		sys_log(0, "connecting to MySQL server (player)");

		int iRetry = 5;

		do
		{
			if ([&] { PERF_PHASE("SQL-Verbindung SQL_PLAYER"); return CDBManager::instance().Connect(SQL_PLAYER, sql.stHost.c_str(), sql.iPort, sql.stDB.c_str(), sql.stUser.c_str(), sql.stPassword.c_str()); }())
			{
				sys_log(0, "   OK");
				break;
			}

			sys_log(0, "   failed, retrying in 5 seconds");
			fprintf(stderr, "   failed, retrying in 5 seconds");
			sleep(5);
		} while (iRetry--);
		if (!CDBManager::instance().IsConnected(SQL_PLAYER))	// [4b] alle Versuche gescheitert -> nicht mit leerem Slot weiterlaufen
		{
			sys_err("cannot connect to MySQL server (player), giving up");
			return false;
		}
		fprintf(stderr, "Success PLAYER\n");
		SetPlayerDBName(sql.stDB.c_str());
	}
	else
	{
		sys_err("SQL_PLAYER not configured");
		return false;
	}

	if (CConfig::instance().GetValue("SQL_ACCOUNT", line, sizeof(line)))
	{
		if (!ParseSqlLine("SQL_ACCOUNT"))
			return false;
		credcheck::WarnSqlCredentials("SQL_ACCOUNT", sql.stUser.c_str(), sql.stPassword.c_str());	// [2d-05]
		sys_log(0, "connecting to MySQL server (account)");

		int iRetry = 5;

		do
		{
			if ([&] { PERF_PHASE("SQL-Verbindung SQL_ACCOUNT"); return CDBManager::instance().Connect(SQL_ACCOUNT, sql.stHost.c_str(), sql.iPort, sql.stDB.c_str(), sql.stUser.c_str(), sql.stPassword.c_str()); }())
			{
				sys_log(0, "   OK");
				break;
			}

			sys_log(0, "   failed, retrying in 5 seconds");
			fprintf(stderr, "   failed, retrying in 5 seconds");
			sleep(5);
		} while (iRetry--);
		if (!CDBManager::instance().IsConnected(SQL_ACCOUNT))	// [4b] alle Versuche gescheitert -> nicht mit leerem Slot weiterlaufen
		{
			sys_err("cannot connect to MySQL server (account), giving up");
			return false;
		}
		fprintf(stderr, "Success ACCOUNT\n");
	}
	else
	{
		sys_err("SQL_ACCOUNT not configured");
		return false;
	}

	if (CConfig::instance().GetValue("SQL_COMMON", line, sizeof(line)))
	{
		if (!ParseSqlLine("SQL_COMMON"))
			return false;
		credcheck::WarnSqlCredentials("SQL_COMMON", sql.stUser.c_str(), sql.stPassword.c_str());	// [2d-05]
		sys_log(0, "connecting to MySQL server (common)");

		int iRetry = 5;

		do
		{
			if ([&] { PERF_PHASE("SQL-Verbindung SQL_COMMON"); return CDBManager::instance().Connect(SQL_COMMON, sql.stHost.c_str(), sql.iPort, sql.stDB.c_str(), sql.stUser.c_str(), sql.stPassword.c_str()); }())
			{
				sys_log(0, "   OK");
				break;
			}

			sys_log(0, "   failed, retrying in 5 seconds");
			fprintf(stderr, "   failed, retrying in 5 seconds");
			sleep(5);
		} while (iRetry--);
		if (!CDBManager::instance().IsConnected(SQL_COMMON))	// [4b] alle Versuche gescheitert -> nicht mit leerem Slot weiterlaufen
		{
			sys_err("cannot connect to MySQL server (common), giving up");
			return false;
		}
		fprintf(stderr, "Success COMMON\n");
	}
	else
	{
		sys_err("SQL_COMMON not configured");
		return false;
	}

	if (CConfig::instance().GetValue("SQL_HOTBACKUP", line, sizeof(line)))
	{
		if (!ParseSqlLine("SQL_HOTBACKUP"))
			return false;
		credcheck::WarnSqlCredentials("SQL_HOTBACKUP", sql.stUser.c_str(), sql.stPassword.c_str());	// [2d-05]
		sys_log(0, "connecting to MySQL server (hotbackup)");

		int iRetry = 5;

		do
		{
			if ([&] { PERF_PHASE("SQL-Verbindung SQL_HOTBACKUP"); return CDBManager::instance().Connect(SQL_HOTBACKUP, sql.stHost.c_str(), sql.iPort, sql.stDB.c_str(), sql.stUser.c_str(), sql.stPassword.c_str()); }())
			{
				sys_log(0, "   OK");
				break;
			}

			sys_log(0, "   failed, retrying in 5 seconds");
			fprintf(stderr, "   failed, retrying in 5 seconds");
			sleep(5);
		}
		while (iRetry--);

		if (!CDBManager::instance().IsConnected(SQL_HOTBACKUP))	// [4b] alle Versuche gescheitert -> nicht mit leerem Slot weiterlaufen
		{
			sys_err("cannot connect to MySQL server (hotbackup), giving up");
			return false;
		}
		fprintf(stderr, "Success HOTBACKUP\n");
	}
	else
	{
		sys_err("SQL_HOTBACKUP not configured");
		return false;
	}
	
	if (!([&] { PERF_PHASE("CNetPoller::Create"); return CNetPoller::instance().Create(); }()))
	{
		sys_err("Cannot create network poller");
		return false;
	}

	sys_log(0, "ClientManager initialization.. ");

	if (!([&] { PERF_PHASE("CClientManager::Initialize"); return CClientManager::instance().Initialize(); }()))
	{
		sys_log(0, "   failed"); 
		return false;
	}

	sys_log(0, "   OK");

	if (!([&] { PERF_PHASE("PlayerHB::Initialize"); return PlayerHB::instance().Initialize(); }()))
	{
		sys_err("cannot initialize player hotbackup");
		return false;
	}

#ifndef M2_OS_WINDOWS
	signal(SIGUSR1, emergency_sig);
#endif
	signal(SIGSEGV, emergency_sig);
	return true;
}

void SetTablePostfix(const char* c_pszTablePostfix)
{
	if (!c_pszTablePostfix || !*c_pszTablePostfix)
		g_stTablePostfix = "";
	else
		g_stTablePostfix = c_pszTablePostfix;
}

const char * GetTablePostfix()
{
	return g_stTablePostfix.c_str();
}

void SetPlayerDBName(const char* c_pszPlayerDBName)
{
	if (! c_pszPlayerDBName || ! *c_pszPlayerDBName)
		g_stPlayerDBName = "";
	else
	{
		g_stPlayerDBName = c_pszPlayerDBName;
		g_stPlayerDBName += ".";
	}
}

const char * GetPlayerDBName()
{
	return g_stPlayerDBName.c_str();
}

