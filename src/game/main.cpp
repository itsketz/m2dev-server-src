#include "stdafx.h"
#include "constants.h"
#include "config.h"
#include "event.h"
#include "minilzo.h"
#include "packet_structs.h"
#include "desc.h"
#include "desc_client.h"
#include "desc_manager.h"
#include "item_manager.h"
#include "char.h"
#include "char_manager.h"
#include "mob_manager.h"
#include "motion.h"
#include "sectree_manager.h"
#include "shop_manager.h"
#include "regen.h"
#include "text_file_loader.h"
#include "skill.h"
#include "pvp.h"
#include "party.h"
#include "questmanager.h"
#include "common/perf.h"
#include "lzo_manager.h"
#include "messenger_manager.h"
#include "db.h"
#include "log.h"
#include "p2p.h"
#include "net_guard.h"
#include "guild_manager.h"
#include "dungeon.h"
#include "cmd.h"
#include "refine.h"
#include "banword.h"
#include "priv_manager.h"
#include "war_map.h"
#include "building.h"
#include "target.h"
#include "marriage.h"
#include "wedding.h"
#include "fishing.h"
#include "item_addon.h"
#include "locale_service.h"
#include "arena.h"
#include "OXEvent.h"
#include "polymorph.h"
#include "blend_item.h"
#include "castle.h"
#include "ani.h"
#include "BattleArena.h"
#include "horsename_manager.h"
#include "MarkManager.h"
#include "spam.h"
#include "threeway_war.h"
#include "DragonLair.h"
#include "skill_power.h"
#include "DragonSoul.h"
#include "weekend_event.h"
#include "auth_password.h"
#include "account_register.h"

// #ifndef M2_OS_WINDOWS
// #endif


extern void WriteVersion();
//extern const char * _malloc_options;

// 게임과 연결되는 소켓
BYTE		g_bLogLevel = 0;

socket_t	tcp_socket = 0;
socket_t	p2p_socket = 0;
socket_t	admin_socket = INVALID_SOCKET;	// [2d-12] ADMIN_PORT, INVALID_SOCKET = off

LPFDWATCH	main_fdw = NULL;

int		io_loop(LPFDWATCH fdw, struct timeval * timeout);
bool	g_bMainLoopEventWait = true;	// [5c-05] MAINLOOP_EVENT_WAIT (config.cpp)
bool	g_bMainLoopSqlWake = true;		// [5c-13] MAINLOOP_SQL_WAKE (config.cpp), only with MAINLOOP_EVENT_WAIT
static bool s_bIoLoopFailed = false;
static bool s_bSqlWake = false;			// [5c-13] wake-up socket is watched by main_fdw

// [5c-13] Results of the SQL threads (DBManager, AccountDB) between two pulses: the SQL thread
// writes a byte to the wake-up socket after a ReturnQuery result (thecore_wakeup_signal), io_loop
// sees it and processes the results here - in the main thread, after the network events of that
// io_loop pass, never inside a pulse or a packet handler (same place as the packet handling since
// [5c-05]). The handlers are the same as in heartbeat() ("tick.sql_results"), which still runs at
// every pulse for results that arrived without a wake-up.
static void ProcessSQLResultsBetweenPulses()
{
	PERF_SCOPE("tick.sql_results_wake");
	DBManager::instance().Process();
	AccountDB::instance().Process();
}

// [5c-05] Wait function of the heart (libthecore/heart.cpp): between two pulses wait for network
// events and process them at once instead of sleeping. Same processing as the io_loop after the
// pulse work (accept, read + handle packets, write, close). Game logic (heartbeat, character
// update, SQL results) stays on the pulse.
static bool io_wait(struct timeval * timeout)
{
	PERF_SCOPE("tick.io_wait");	// n = Aufwachen zwischen zwei Pulsen, Zeit = Warten + Verarbeitung
	if (!io_loop(main_fdw, timeout))
	{
		s_bIoLoopFailed = true;
		return false;
	}
	return true;
}

int		start(int argc, char **argv);
int		idle();
void	destroy();

void 	test();

// [5a] Messpunkte (common/perf.h): CONFIG-Schluessel PERF_LOG = Ausgabeintervall in Sekunden, 0 = aus
int g_iPerfLogSeconds = 0;
static void PerfSink(const char* c_pszLine) { sys_log(0, "%s", c_pszLine); }

static size_t s_perfBootWait = (size_t) -1;	// Phase "Warten auf BOOT-Paket der db" (Ende in CInputDB::Boot)
void PerfBootWaitEnd()
{
	if (s_perfBootWait != (size_t) -1)
	{
		perf::PhaseEnd(s_perfBootWait);
		s_perfBootWait = (size_t) -1;
	}
}

bool g_bShutdown=false;

extern void CancelReloadSpamEvent();

void ContinueOnFatalError()
{
	sys_err("FatalError");
}

// [2a-11] Removed the never called ShutdownOnFatalError() with its shutdown pulses and the
// matching g_bShutdown branch in heartbeat(): g_bShutdown is only set after the main loop has
// ended, so heartbeat() never saw it. Orderly shutdown: Shutdown()/do_shutdown (cmd_general.cpp).

extern std::vector<TPlayerTable> g_vec_save;
unsigned int save_idx = 0;

void heartbeat(LPHEART ht, int pulse) 
{
	{
		PERF_SCOPE("tick.event_process");
		event_process(pulse);
	}

	static perf::Stat* s_stPeriodic = perf::Get("tick.heartbeat_periodic");
	perf::Scope perfPeriodic(s_stPeriodic);

	// 1초마다
	if (!(pulse % ht->passes_per_sec))
	{
		if (!g_bAuthServer)
		{
			TPlayerCountPacket pack;
			pack.dwCount = DESC_MANAGER::instance().GetLocalUserCount();
			db_clientdesc->DBPacket(GD::PLAYER_COUNT, 0, &pack, sizeof(TPlayerCountPacket));
		}
		else
		{
			DESC_MANAGER::instance().ProcessExpiredLoginKey();
		}

		// [F-08] Phasenwechsel der Wochenend-Events (Ankuendigung, Anzeige)
		WeekendEvent_Update();

		if (save_idx < g_vec_save.size())
		{
			int count = MIN(100, g_vec_save.size() - save_idx);

			for (int i = 0; i < count; ++i, ++save_idx)
				db_clientdesc->DBPacket(GD::PLAYER_SAVE, 0, &g_vec_save[save_idx], sizeof(TPlayerTable));

			sys_log(0, "SAVE_FLUSH %d", count);
		}
	}

	//
	// 25 PPS(Pulse per second) 라고 가정할 때
	//

	// 약 1.16초마다
	if (!(pulse % (passes_per_sec + 4)))
		CHARACTER_MANAGER::instance().ProcessDelayedSave();

	// 약 5.08초마다
	if (!(pulse % (passes_per_sec * 5 + 2)))
	{
		ITEM_MANAGER::instance().Update();
		DESC_MANAGER::instance().UpdateLocalUserCount();
	}

	perfPeriodic.Stop();

	{
		PERF_SCOPE("tick.sql_results");		// Ergebnisse der SQL-Threads (game: db_manager/account_db)
		DBManager::instance().Process();
		AccountDB::instance().Process();
	}
	{
		PERF_SCOPE("tick.pvp");
		CPVPManager::instance().Process();
	}

}

static void CleanUpForEarlyExit() {
	CancelReloadSpamEvent();
}

int main(int argc, char **argv)
{
	log_init();

	WriteVersion();
	
	SECTREE_MANAGER	sectree_manager;
	CHARACTER_MANAGER	char_manager;
	ITEM_MANAGER	item_manager;
	CShopManager	shop_manager;
	CMobManager		mob_manager;
	CMotionManager	motion_manager;
	CPartyManager	party_manager;
	CSkillManager	skill_manager;
	CPVPManager		pvp_manager;
	LZOManager		lzo_manager;
	DBManager		db_manager;
	AccountDB 		account_db;

	LogManager		log_manager;
	MessengerManager	messenger_manager;
	P2P_MANAGER		p2p_manager;
	CGuildManager	guild_manager;
	CGuildMarkManager mark_manager;
	CDungeonManager	dungeon_manager;
	CRefineManager	refine_manager;
	CBanwordManager	banword_manager;
	CPrivManager	priv_manager;
	CWarMapManager	war_map_manager;
	building::CManager	building_manager;
	CTargetManager	target_manager;
	marriage::CManager	marriage_manager;
	marriage::WeddingManager wedding_manager;
	CItemAddonManager	item_addon_manager;
	CArenaManager arena_manager;
	COXEventManager OXEvent_manager;
	CHorseNameManager horsename_manager;

	DESC_MANAGER	desc_manager;

	CTableBySkill SkillPowerByLevel;
	CPolymorphUtils polymorph_utils;
	CBattleArena	ba;
	SpamManager		spam_mgr;
	CThreeWayWar	threeway_war;
	CDragonLairManager	dl_manager;
	DSManager dsManager;

	{
		PERF_PHASE("start() (Konfiguration, Kern, Sockets, DB-Verbindung)");
		if (!start(argc, argv)) {
			CleanUpForEarlyExit();
			return 0;
		}
	}

	quest::CQuestManager quest_manager;

	{
		PERF_PHASE("Quest-Manager Initialize (Lua, questlib, Quest-Zustaende)");
		if (!quest_manager.Initialize()) {
			CleanUpForEarlyExit();
			return 0;
		}
	}

	{
		PERF_PHASE("Messenger/Guild/Fishing/OXEvent Initialize");
		MessengerManager::instance().Initialize();
		CGuildManager::instance().Initialize();
		fishing::Initialize();
		OXEvent_manager.Initialize();
	}

	{
		PERF_PHASE("Cube_init/Blend_Item_init/ani_init");
		Cube_init();
		Blend_Item_init();
		ani_init();
	}

	sys_log(0, "<boot> main loop entered (%.3f s since process start)", (double) perf::NowUs() / 1e6);
	if (g_bAuthServer)
		perf::DumpBoot("Auth-Kern bereit (kein BOOT-Paket)");
	else
		// Ende dieser Phase: CInputDB::Boot (BOOT-Paket der db trifft ein)
		s_perfBootWait = perf::PhaseBegin("Warten auf BOOT-Paket der db");

	// [5c-05] wait for network events between the pulses (MAINLOOP_EVENT_WAIT, default on)
	if (g_bMainLoopEventWait)
	{
		heart_set_wait_func(thecore_heart, io_wait);

		// [5c-13] SQL results between the pulses (MAINLOOP_SQL_WAKE, default on). Without the event
		// wait (MAINLOOP_EVENT_WAIT: 0) results stay on the pulse as before 5c, no wake-up socket.
		if (g_bMainLoopSqlWake && thecore_wakeup_init())
		{
			fdwatch_add_fd(main_fdw, thecore_wakeup_fd(), NULL, FDW_READ, false);
			s_bSqlWake = true;
			DBManager::instance().SetResultNotify(thecore_wakeup_signal);
			AccountDB::instance().SetResultNotify(thecore_wakeup_signal);
		}
	}
	sys_log(0, "MAINLOOP_EVENT_WAIT: %d", g_bMainLoopEventWait ? 1 : 0);
	sys_log(0, "MAINLOOP_SQL_WAKE: %d", s_bSqlWake ? 1 : 0);

	// [F-05a] password checks of the auth in worker threads; results wake the main loop like SQL
	// results (without the wake-up socket the pulse picks them up)
	if (g_bAuthServer)
	{
		if (sodium_init() < 0 || !authpw::Start(s_bSqlWake ? thecore_wakeup_signal : nullptr))
		{
			sys_err("AUTH_PASSWORD: password workers could not be started - auth cannot check passwords");
			fprintf(stderr, "AUTH_PASSWORD: password workers could not be started\n");
			CleanUpForEarlyExit();
			return 0;
		}
		DBManager::instance().CheckAccountPasswordColumn();
		accreg::LogConfig();	// [F-05b]
	}

	while (idle());

	sys_log(0, "<shutdown> Starting...");
	g_bShutdown = true;
	g_bNoMoreClient = true;

	// [F-05a] before the SQL flush below and before the wake-up socket is destroyed (destroy())
	authpw::Stop();

	if (g_bAuthServer)
	{
		int iLimit = DBManager::instance().CountQuery() / 50;
		int i = 0;

		do
		{
			DWORD dwCount = DBManager::instance().CountQuery();
			sys_log(0, "Queries %u", dwCount);

			if (dwCount == 0)
				break;

			usleep(500000);

			if (++i >= iLimit)
				if (dwCount == DBManager::instance().CountQuery())
					break;
		} while (1);
	}

	sys_log(0, "<shutdown> Destroying CArenaManager...");
	arena_manager.Destroy();
	sys_log(0, "<shutdown> Destroying COXEventManager...");
	OXEvent_manager.Destroy();

	sys_log(0, "<shutdown> Disabling signal timer...");
	signal_timer_disable();

	sys_log(0, "<shutdown> Shutting down CHARACTER_MANAGER...");
	char_manager.GracefulShutdown();
	sys_log(0, "<shutdown> Shutting down ITEM_MANAGER...");
	item_manager.GracefulShutdown();

	sys_log(0, "<shutdown> Flushing db_clientdesc...");
	db_clientdesc->FlushOutput();
	sys_log(0, "<shutdown> Flushing p2p_manager...");
	p2p_manager.FlushOutput();

	sys_log(0, "<shutdown> Destroying CShopManager...");
	shop_manager.Destroy();
	sys_log(0, "<shutdown> Destroying CHARACTER_MANAGER...");
	char_manager.Destroy();
	sys_log(0, "<shutdown> Destroying ITEM_MANAGER...");
	item_manager.Destroy();
	sys_log(0, "<shutdown> Destroying DESC_MANAGER...");
	desc_manager.Destroy();
	sys_log(0, "<shutdown> Destroying quest::CQuestManager...");
	quest_manager.Destroy();
	sys_log(0, "<shutdown> Destroying building::CManager...");
	building_manager.Destroy();

	// [4c] SQL-Threads hier beenden: Quit() schreibt alle noch offenen Abfragen (Logout-Logs, Speicher-
	// Abfragen der Auth usw.; bei nicht erreichbarem Server hoechstens SHUTDOWN_GRACE_SECONDS) und
	// wartet auf die Threads. Frueher geschah das erst in den Destruktoren nach log_destroy(): Meldungen
	// der Threads gingen verloren, und die Threads liefen noch, waehrend das Log geschlossen wurde.
	sys_log(0, "<shutdown> Stopping SQL threads...");
	log_manager.RequestQuitSQL();	// erst alle anfordern (Fristen laufen parallel), dann warten
	account_db.RequestQuitSQL();
	db_manager.RequestQuitSQL();
	log_manager.QuitSQL();
	account_db.QuitSQL();
	db_manager.QuitSQL();
	sys_log(0, "<shutdown> SQL threads stopped.");

	destroy();

	// [4a] Karten erst nach allen Entities und Ereignissen freigeben (Exit-Rest, s. SECTREE_MANAGER::Destroy).
	// Kein sys_log mehr moeglich: thecore_destroy() in destroy() hat das Log bereits geschlossen.
	sectree_manager.Destroy();

	log_destroy();
	return 1;
}

void usage()
{
	printf("Option list\n"
			"-p <port>    : bind port number (port must be over 1024)\n"
			"-l <level>   : sets log level\n"
			"-v           : log to stdout\n"
			"-r           : do not load regen tables\n"
			"-t           : traffic proflie on\n");
}

int start(int argc, char **argv)
{
	std::string st_localeServiceName;

	bool bVerbose = false;
	int ch; // getopt() returns int; with an unsigned char the -1 end marker is never seen

	//_malloc_options = "A";

	char optstring[] = "npverltI";
	while ((ch = getopt(argc, argv, optstring)) != -1)
	{
		char* ep = NULL;

		switch (ch)
		{
			case 'I': // IP
				if (optind >= argc)
				{
					usage();
					return 0;
				}

				strlcpy(g_szPublicIP, argv[optind], sizeof(g_szPublicIP));

				printf("IP %s\n", g_szPublicIP);

				optind++;
				#ifdef M2_OS_FREEBSD
                	optreset = 1;
				#endif
				break;

			case 'p': // port
				if (optind >= argc)
				{
					usage();
					return 0;
				}

				{
					// mother_port is a WORD: range-check before narrowing
					long lPort = strtol(argv[optind], &ep, 10);

					if (lPort <= 1024 || lPort > 65535 || ep == argv[optind] || *ep != '\0')
					{
						usage();
						return 0;
					}

					mother_port = static_cast<WORD>(lPort);
				}

				printf("port %d\n", mother_port);

				optind++;
				#ifdef M2_OS_FREEBSD
                	optreset = 1;
				#endif
				break;

				// LOCALE_SERVICE
			case 'n': 
				{
					if (optind < argc)
					{
						st_localeServiceName = argv[optind++];
						#ifdef M2_OS_FREEBSD
							optreset = 1;
						#endif
					}
				}
				break;
				// END_OF_LOCALE_SERVICE

			case 'v': // verbose
				bVerbose = true;
				break;

			case 'r':
				g_bNoRegen = true;
				break;
		}
	}

	// LOCALE_SERVICE
	{
		PERF_PHASE("config_init (CONFIG, Gruppen, Befehle, SQL-Verbindungen)");
		config_init(st_localeServiceName);
	}
	// END_OF_LOCALE_SERVICE

	// [5a] Messung einschalten (PERF_LOG aus CONFIG); Phasen davor sind schon mitgeschrieben
	perf::Configure(g_bAuthServer ? "auth" : "game", g_iPerfLogSeconds, PerfSink);

	// [F-08] Wochenend-Events: Konfiguration aus game.txt/CONFIG pruefen (bei Fehler aus)
	if (!g_bAuthServer)
		WeekendEvent_Init();

	// [2d] flood/abuse limits and P2P peer list (needs PUBLIC_IP, DB_ADDR from the config)
	{
		PERF_PHASE("NetGuard_Init");
		NetGuard_Init();
	}

#ifdef M2_OS_WINDOWS
	// In Windows dev mode, "verbose" option is [on] by default.
	bVerbose = true;
#endif
	if (!bVerbose)
		freopen("stdout", "a", stdout);

	bool is_thecore_initialized;
	{
		PERF_PHASE("thecore_init");
		is_thecore_initialized = thecore_init(passes_per_sec, heartbeat);
	}

	if (!is_thecore_initialized)
	{
		fprintf(stderr, "Could not initialize thecore, check owner of pid, syslog\n");
		exit(0);
	}

	bool bThreeWayLoaded;
	{
		PERF_PHASE("ThreeWayWar LoadSetting");
		bThreeWayLoaded = CThreeWayWar::instance().LoadSetting("forkedmapindex.txt");
	}
	if (false == bThreeWayLoaded)
	{
		if (false == g_bAuthServer)
		{
			fprintf(stderr, "Could not Load ThreeWayWar Setting file");
			exit(0);
		}
	}

	signal_timer_disable();
	
	main_fdw = fdwatch_new(4096);

	if ((tcp_socket = socket_tcp_bind(g_szPublicIP, mother_port)) == INVALID_SOCKET)
	{
		perror("socket_tcp_bind: tcp_socket");
		return 0;
	}

	// [2d-02] The P2P port stays on the public address (other cores are told to connect to
	// PUBLIC_IP:P2P_PORT by the DB server); DESC_MANAGER::AcceptP2PDesc only accepts peers
	// from known core addresses (netguard::IsP2PPeerAllowed, P2P_ALLOW_IP).
	if ((p2p_socket = socket_tcp_bind(g_szPublicIP, p2p_port)) == INVALID_SOCKET)
	{
		perror("socket_tcp_bind: p2p_socket");
		return 0;
	}

	fdwatch_add_fd(main_fdw, tcp_socket, NULL, FDW_READ, false);
	fdwatch_add_fd(main_fdw, p2p_socket, NULL, FDW_READ, false);

	// [2d-12] local admin port. A refused or failed admin port does not stop the core; the game
	// port stays restricted to IS_SERVER_UP (ADMIN_PORT is set), so nothing opens by mistake.
	if (g_wAdminPort)
	{
		// inet_addr instead of inet_pton: available on all three platforms without extra headers;
		// INADDR_NONE (also 255.255.255.255, never a sensible bind address) = invalid
		const uint32_t dwBindAddr = (uint32_t) inet_addr(g_stAdminBindIP.c_str());
		const bool bLoopback = dwBindAddr != (uint32_t) INADDR_NONE && (ntohl(dwBindAddr) >> 24) == 127;

		if (dwBindAddr == (uint32_t) INADDR_NONE)
			sys_err("ADMIN_PORT: ADMIN_BIND_IP '%s' is no IPv4 address, admin port not opened", g_stAdminBindIP.c_str());
		else if (!bLoopback && !g_bAdminBindAllowRemote)
			sys_err("ADMIN_PORT: ADMIN_BIND_IP %s is not a loopback address (127.x.x.x); refused, admin port not opened "
					"(use an SSH tunnel, or set ADMIN_BIND_ALLOW_REMOTE: 1 for an internal address)", g_stAdminBindIP.c_str());
		else if (g_wAdminPort == mother_port || g_wAdminPort == p2p_port)
			sys_err("ADMIN_PORT %u equals PORT or P2P_PORT, admin port not opened", g_wAdminPort);
		else if ((admin_socket = socket_tcp_bind_exact(g_stAdminBindIP.c_str(), g_wAdminPort)) == INVALID_SOCKET)
			sys_err("ADMIN_PORT: cannot bind %s:%u, admin port not opened", g_stAdminBindIP.c_str(), g_wAdminPort);
		else
		{
			if (!bLoopback)
				sys_err("ADMIN_PORT: WARNING: admin port bound to the non-loopback address %s (ADMIN_BIND_ALLOW_REMOTE); never open it in the firewall", g_stAdminBindIP.c_str());

			fdwatch_add_fd(main_fdw, admin_socket, NULL, FDW_READ, false);
			sys_log(0, "ADMIN_PORT: listening on %s:%u", g_stAdminBindIP.c_str(), g_wAdminPort);
		}
	}

	{
		PERF_PHASE("Verbindung zur db aufbauen");
		db_clientdesc = DESC_MANAGER::instance().CreateConnectionDesc(main_fdw, db_addr, db_port, PHASE_DBCLIENT, true);
	}
	if (!g_bAuthServer) {
		db_clientdesc->UpdateChannelStatus(0, true);
	}

	if (g_bAuthServer)
	{
		if (g_stAuthMasterIP.length() != 0)
		{
			fprintf(stderr, "SlaveAuth");
			g_pkAuthMasterDesc = DESC_MANAGER::instance().CreateConnectionDesc(main_fdw, g_stAuthMasterIP.c_str(), g_wAuthMasterPort, PHASE_P2P, true); 
			P2P_MANAGER::instance().RegisterConnector(g_pkAuthMasterDesc);
			g_pkAuthMasterDesc->SetP2P(g_stAuthMasterIP.c_str(), g_wAuthMasterPort, g_bChannel);

		}
		else
		{
			fprintf(stderr, "MasterAuth %d", LC_GetLocalType());
		}
	}
	else
	{
		extern unsigned int g_uiSpamBlockDuration;
		extern unsigned int g_uiSpamBlockScore;
		extern unsigned int g_uiSpamReloadCycle;

		sys_log(0, "SPAM_CONFIG: duration %u score %u reload cycle %u\n",
			g_uiSpamBlockDuration, g_uiSpamBlockScore, g_uiSpamReloadCycle);

		extern void LoadSpamDB();
		PERF_PHASE("LoadSpamDB");
		LoadSpamDB();
	}

	signal_timer_enable(30);
	return 1;
}

void destroy()
{
	sys_log(0, "<shutdown> Canceling ReloadSpamEvent...");
	CancelReloadSpamEvent();

	sys_log(0, "<shutdown> regen_free()...");
	regen_free();

	sys_log(0, "<shutdown> Closing sockets...");
	socket_close(tcp_socket);
	socket_close(p2p_socket);
	if (admin_socket != INVALID_SOCKET)	// [2d-12]
	{
		fdwatch_del_fd(main_fdw, admin_socket);
		socket_close(admin_socket);
		admin_socket = INVALID_SOCKET;
	}

	// [5c-13] the SQL threads are joined before destroy() (main), nobody signals any more
	if (s_bSqlWake)
	{
		DBManager::instance().SetResultNotify(nullptr);
		AccountDB::instance().SetResultNotify(nullptr);
		fdwatch_del_fd(main_fdw, thecore_wakeup_fd());
		thecore_wakeup_destroy();
		s_bSqlWake = false;
	}

	sys_log(0, "<shutdown> fdwatch_delete()...");
	fdwatch_delete(main_fdw);

	sys_log(0, "<shutdown> event_destroy()...");
	event_destroy();

	sys_log(0, "<shutdown> CTextFileLoader::DestroySystem()...");
	CTextFileLoader::DestroySystem();

	sys_log(0, "<shutdown> thecore_destroy()...");
	thecore_destroy();
}

int idle()
{
	int passed_pulses;

	// [5a] tick.wait = Schlaf bis zum naechsten Puls (thecore_idle schlaeft), tick.work = Arbeit je Durchlauf
	const uint64_t perfWaitStart = perf::Enabled() ? perf::NowUs() : 0;
	if (!(passed_pulses = thecore_idle()))
		return 0;

	if (s_bIoLoopFailed)
		return 0;

	assert(passed_pulses > 0);
	static perf::Stat* s_stWait = perf::Get("tick.wait_sleep");
	if (perf::Enabled())
		perf::Add(s_stWait, perf::NowUs() - perfWaitStart);
	PERF_VALUE("tick.pulses_per_loop", passed_pulses);	// > 1: die Schleife hat Pulse verpasst (Verzug)
	PERF_SCOPE("tick.work");

	DWORD t;

	while (passed_pulses--) {
		{
			PERF_SCOPE("tick.heartbeat");
			heartbeat(thecore_heart, ++thecore_heart->pulse);
		}

		// To reduce the possibility of abort() in checkpointing
		thecore_tick();
	}

	t = get_dword_time();
	{
		PERF_SCOPE("tick.chr_update");
		CHARACTER_MANAGER::instance().Update(thecore_heart->pulse);
	}
	{
		PERF_SCOPE("tick.db_desc_update");
		db_clientdesc->Update(t);
	}

	{
		PERF_SCOPE("tick.io_loop");
		if (!io_loop(main_fdw, NULL)) return 0;
	}

	perf::Tick();

#ifdef M2_OS_WINDOWS
	if (_kbhit()) {
		int c = _getch();
		switch (c) {
			case 0x1b: // Esc
				return 0; // shutdown
				break;
			default:
				break;
		}
	}
#endif

	return 1;
}

int io_loop(LPFDWATCH fdw, struct timeval * timeout)
{
	LPDESC	d;
	int		num_events, event_idx;

	{
		PERF_SCOPE("io.destroy_closed+try_connect");
		DESC_MANAGER::instance().DestroyClosed(); // PHASE_CLOSE인 접속들을 끊어준다.
		DESC_MANAGER::instance().TryConnect();
	}

	{
		PERF_SCOPE("io.fdwatch");
		num_events = fdwatch(fdw, timeout);
	}
	if (num_events < 0)
	{
		// [5c-05] A signal during the wait (SIGTERM, SIGCHLD, SIGVTALRM) is no error; it ended
		// the main loop before (only rarely hit with the zero timeout).
#ifndef M2_OS_WINDOWS
		if (errno == EINTR)
			return 1;
#endif
		sys_err("fdwatch failed: %s", strerror(errno));
		return 0;
	}

	// [5a-04] Anzahl Ereignisse je Durchlauf, getrennt nach Lesen/Schreiben
	int iPerfRead = 0, iPerfWrite = 0, iPerfWriteEmpty = 0;
	bool bSqlResults = false;	// [5c-13]

	for (event_idx = 0; event_idx < num_events; ++event_idx)
	{
		d = (LPDESC) fdwatch_get_client_data(fdw, event_idx);

		if (!d)
		{
			if (FDW_READ == fdwatch_check_event(fdw, tcp_socket, event_idx))
			{
				DESC_MANAGER::instance().AcceptDesc(fdw, tcp_socket);
				fdwatch_clear_event(fdw, tcp_socket, event_idx);
			}
			else if (FDW_READ == fdwatch_check_event(fdw, p2p_socket, event_idx))
			{
				DESC_MANAGER::instance().AcceptP2PDesc(fdw, p2p_socket);
				fdwatch_clear_event(fdw, p2p_socket, event_idx);
			}
			else if (admin_socket != INVALID_SOCKET && FDW_READ == fdwatch_check_event(fdw, admin_socket, event_idx))
			{
				DESC_MANAGER::instance().AcceptAdminDesc(fdw, admin_socket);	// [2d-12]
				fdwatch_clear_event(fdw, admin_socket, event_idx);
			}
			else if (s_bSqlWake && FDW_READ == fdwatch_check_event(fdw, thecore_wakeup_fd(), event_idx))
			{
				// [5c-13] a SQL thread has a result: handled after the other events of this pass
				thecore_wakeup_consume();
				bSqlResults = true;
			}
			continue; 
		}

		int iRet = fdwatch_check_event(fdw, d->GetSocket(), event_idx);

		switch (iRet)
		{
			case FDW_READ:
				++iPerfRead;
				if (db_clientdesc == d)
				{
					PERF_SCOPE("io.read_db");
					int size = d->ProcessInput();

					if (size)
						sys_log(1, "DB_BYTES_READ: %d", size);

					if (size < 0)
					{
						d->SetPhase(PHASE_CLOSE);
					}
				}
				else
				{
					PERF_SCOPE("io.read_client");	// Eingang lesen + alle Pakete dieser Verbindung verarbeiten
					if (d->ProcessInput() < 0)
						d->SetPhase(PHASE_CLOSE);
				}
				break;

			case FDW_WRITE:
				++iPerfWrite;
				if (perf::Enabled() && d->GetOutputBufferSize() == 0)
					++iPerfWriteEmpty;	// [5a-04] Schreibereignis ohne wartende Daten
				if (db_clientdesc == d)
				{
					PERF_SCOPE("io.write_db");
					int buf_size = static_cast<int>(d->GetOutputBufferSize());
					int sock_buf_size = fdwatch_get_buffer_size(fdw, d->GetSocket());

					int ret = d->ProcessOutput();

					if (ret < 0)
					{
						d->SetPhase(PHASE_CLOSE);
					}

					if (buf_size)
						sys_log(1, "DB_BYTES_WRITE: size %d sock_buf %d ret %d", buf_size, sock_buf_size, ret);
				}
				else
				{
					PERF_SCOPE("io.write_client");
					if (d->ProcessOutput() < 0)
						d->SetPhase(PHASE_CLOSE);
				}
				break;

			case FDW_EOF:
				{
					d->SetPhase(PHASE_CLOSE);
				}
				break;

			default:
				sys_err("fdwatch_check_event returned unknown %d", iRet);
				d->SetPhase(PHASE_CLOSE);
				break;
		}
	}

	PERF_VALUE("io.events_per_loop", num_events);
	PERF_VALUE("io.read_events_per_loop", iPerfRead);
	PERF_VALUE("io.write_events_per_loop", iPerfWrite);	// [5a-04]
	PERF_VALUE("io.write_events_empty_per_loop", iPerfWriteEmpty);

	if (bSqlResults)
		ProcessSQLResultsBetweenPulses();

	return 1;
}

