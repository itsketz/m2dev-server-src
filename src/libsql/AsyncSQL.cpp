#ifndef M2_OS_WINDOWS
#include <sys/time.h>
#endif

#include <cstdlib>
#include <cstring>
#include <chrono>
#include <algorithm>

#include "AsyncSQL.h"

CAsyncSQL::CAsyncSQL()
	: m_stHost(""), m_stUser(""), m_stPassword(""), m_stDB(""), m_stLocale(""),
	m_iPort(0), m_bInitialized(false), m_thread(nullptr), m_bEnd(false), m_bConnected(false),
	m_iMsgCount(0), m_iQueryFinished(0), m_iCopiedQuery(0), m_ulThreadID(0)
{
	memset(&m_hDB, 0, sizeof(m_hDB));
}

CAsyncSQL::~CAsyncSQL()
{
	Quit();
	Destroy();
}

void CAsyncSQL::Destroy()
{
	// [4b-02] Nach Quit() (Thread beendet) liegen evtl. noch Ergebnisse, die das Spiel/die db nicht mehr
	// abgeholt hat, oder Abfragen, die nach einem Verbindungsfehler in der Kopie-Warteschlange stehen
	// geblieben sind. Sie werden hier ausdruecklich VOR mysql_close freigegeben (MYSQL_RES zuerst,
	// dann die Verbindung) und gezaehlt; pvUserData gehoert dem Aufrufer und ist hier unbekannt.
	size_t nResults = 0, nQueries = 0;
	{
		std::lock_guard<std::mutex> lock(m_mtxResult);
		nResults = m_queue_result.size();
		std::queue<std::unique_ptr<SQLMsg>>().swap(m_queue_result);
	}
	{
		std::lock_guard<std::mutex> lock(m_mtxQuery);
		nQueries = m_queue_query.size() + m_queue_query_copy.size();
		std::queue<std::unique_ptr<SQLMsg>>().swap(m_queue_query);
		std::queue<std::unique_ptr<SQLMsg>>().swap(m_queue_query_copy);
	}

	if (nResults || nQueries)
	{
		sys_err("AsyncSQL: %zu unfetched result(s) and %zu unsent query(s) discarded at close (db %s)",
			nResults, nQueries, m_stDB.c_str());
		fprintf(stderr, "AsyncSQL: %zu unfetched result(s) and %zu unsent query(s) discarded at close (db %s)\n",
			nResults, nQueries, m_stDB.c_str());
	}

	// [4b] Auch nach fehlgeschlagenem mysql_real_connect schliessen: mysql_init hat Optionen/Puffer
	// angelegt (m_hDB.host ist dann noch leer, frueher blieb das liegen).
	if (m_bInitialized)
	{
		sys_log(0, "AsyncSQL: closing mysql connection.");
		mysql_close(&m_hDB);
		m_hDB.host = nullptr;
		m_bInitialized = false;
	}
}

std::string CAsyncSQL::GetLocale()
{
	std::lock_guard<std::mutex> lock(m_mtxLocale);
	return m_stLocale;
}

bool CAsyncSQL::QueryLocaleSet()
{
	// [4b] Die MYSQL-Verbindung eines Objekts mit eigenem Thread gehoert allein diesem Thread. Frueher
	// rief die db (CDBManager::SetLocale beim Start) mysql_set_character_set aus dem Hauptthread auf,
	// waehrend der Thread noch in mysql_real_connect steckte oder Abfragen ausfuehrte: zwei Threads auf
	// einem Socket -> "Got packets out of order" / "Server has gone away" beim Start, ASan:
	// heap-use-after-free im Connector. Jetzt wird die Aenderung nur vorgemerkt und vom Thread selbst
	// vor der naechsten Abfrage ausgefuehrt (Reihenfolge zu spaeteren Abfragen bleibt erhalten).
	if (m_bThreaded && std::this_thread::get_id() != m_workerId.load(std::memory_order_acquire))
	{
		m_bLocalePending.store(true, std::memory_order_release);
		return true;
	}

	const std::string stLocale = GetLocale();

	if (stLocale.empty())
	{
		sys_err("m_stLocale == 0");
		return true;
	}

	if (stLocale == "ascii")
	{
		sys_err("m_stLocale == ascii");
		return true;
	}

	if (mysql_set_character_set(&m_hDB, stLocale.c_str()))
	{
		sys_err("cannot set locale %s by 'mysql_set_character_set', errno %u %s",
			stLocale.c_str(), mysql_errno(&m_hDB), mysql_error(&m_hDB));
		return false;
	}

	sys_log(0, "\t--mysql_set_character_set(%s)", stLocale.c_str());
	return true;
}

// [4b-12] Connector/C oeffnet seine Sockets ohne close-on-exec. Nach Connect und nach jeder
// Abfrage pruefen: der automatische Reconnect (MYSQL_OPT_RECONNECT) laeuft unbemerkt in
// mysql_real_query und liefert einen neuen Socket (oft mit derselben fd-Nummer, nach einem
// MariaDB-Neustart evtl. auch mit derselben Thread-ID - daher Flag statt Thread-ID pruefen;
// socket_cloexec kostet bei schon gesetztem Flag einen fcntl-Aufruf).
// Ohne offene Verbindung (Reconnect gescheitert) liefert mysql_get_socket INVALID_SOCKET.
static void SqlSocketCloseOnExec(MYSQL* pHandle)
{
	const my_socket s = mysql_get_socket(pHandle);
	if (s != INVALID_SOCKET)
		socket_cloexec(s);
}

bool CAsyncSQL::Connect()
{
	if (m_bInitialized)	// [4b] kein zweites mysql_init auf einer offenen Verbindung
	{
		mysql_close(&m_hDB);
		m_bInitialized = false;
	}

	if (mysql_init(&m_hDB) == nullptr)
	{
		fprintf(stderr, "mysql_init failed\n");
		return false;
	}

	m_bInitialized = true;

	const std::string stLocale = GetLocale();
	if (!stLocale.empty())
	{
		if (mysql_options(&m_hDB, MYSQL_SET_CHARSET_NAME, stLocale.c_str()) != 0)
		{
			fprintf(stderr, "mysql_option failed : MYSQL_SET_CHARSET_NAME %s ", mysql_error(&m_hDB));
		}
	}

	if (!mysql_real_connect(&m_hDB, m_stHost.c_str(), m_stUser.c_str(),
		m_stPassword.c_str(), m_stDB.c_str(), m_iPort, nullptr, CLIENT_MULTI_STATEMENTS))
	{
		fprintf(stderr, "mysql_real_connect: %s\n", mysql_error(&m_hDB));
		return false;
	}

	my_bool reconnect = true;
	if (mysql_options(&m_hDB, MYSQL_OPT_RECONNECT, &reconnect) != 0)
	{
		fprintf(stderr, "mysql_option: %s\n", mysql_error(&m_hDB));
	}

	fprintf(stdout, "AsyncSQL: connected to %s (reconnect %d)\n", m_stHost.c_str(), reconnect);

	SqlSocketCloseOnExec(&m_hDB);	// [4b-12] Connector/C setzt kein close-on-exec

	m_ulThreadID.store(mysql_thread_id(&m_hDB), std::memory_order_release);
	m_bConnected.store(true, std::memory_order_release);
	return true;
}

bool CAsyncSQL::Setup(CAsyncSQL* sql, bool bNoThread)
{
	return Setup(sql->m_stHost.c_str(),
		sql->m_stUser.c_str(),
		sql->m_stPassword.c_str(),
		sql->m_stDB.c_str(),
		sql->GetLocale().c_str(),
		bNoThread,
		sql->m_iPort);
}

bool CAsyncSQL::Setup(const char* c_pszHost, const char* c_pszUser, const char* c_pszPassword,
	const char* c_pszDB, const char* c_pszLocale, bool bNoThread, int iPort)
{
	m_stHost = c_pszHost;
	m_stUser = c_pszUser;
	m_stPassword = c_pszPassword;
	m_stDB = c_pszDB;
	m_iPort = iPort;

	if (c_pszLocale)
	{
		std::lock_guard<std::mutex> lock(m_mtxLocale);
		m_stLocale = c_pszLocale;
		sys_log(0, "AsyncSQL: locale %s", m_stLocale.c_str());
	}

	if (!bNoThread)
	{
		m_bThreaded = true;	// [4b] vor dem Thread-Start gesetzt (s. QueryLocaleSet)

		// Create worker thread using modern C++ thread
		// [4c] Der Thread baut die Verbindung in ChildLoop selbst auf und wiederholt den Versuch, bis
		// er gelingt oder Quit() kommt (frueher endete der Thread beim ersten Fehlschlag, alle spaeteren
		// Abfragen dieses Objekts blieben fuer immer in der Warteschlange, [4c-04]).
		m_thread = std::make_unique<std::thread>([this]() {
			m_workerId.store(std::this_thread::get_id(), std::memory_order_release);
			ChildLoop();
		});

		return true;
	}
	else
	{
		return Connect();
	}
}

void CAsyncSQL::Quit()
{
	RequestQuit();

	if (m_thread && m_thread->joinable())
	{
		m_thread->join();
		m_thread.reset();
	}
}

void CAsyncSQL::RequestQuit()
{
	{
		// [4c] unter dem Lock: sonst kann die Benachrichtigung zwischen Pruefung und Warten des Threads
		// verloren gehen (der Thread schliefe dann bis zur naechsten Abfrage, die nie mehr kommt).
		std::lock_guard<std::mutex> lock(m_mtxQuery);
		if (!m_bEnd.load(std::memory_order_acquire))
			m_tQuitDeadline = std::chrono::steady_clock::now() + std::chrono::seconds(SHUTDOWN_GRACE_SECONDS);
		m_bEnd.store(true, std::memory_order_release);
	}
	m_cvQuery.notify_all();
}

// [F-05a] Query text for logs: the value after password= (account.password, Argon2id/old hash) is
// replaced by *** - error, slow-query, flush and "not written" lines never show a password hash.
// Since [F-05a] no query carries a plaintext account password any more.
static std::string QueryForLog(const std::string& q)
{
	static const char kKey[] = "password=";
	const size_t uKeyLen = sizeof(kKey) - 1;
	std::string out;
	out.reserve(q.size());
	size_t i = 0;
	auto MatchKey = [&](size_t at)
	{
		if (at + uKeyLen + 1 > q.size() || q[at + uKeyLen] != '\'')
			return false;
		for (size_t k = 0; k < uKeyLen; ++k)
		{
			char c = q[at + k];
			if (c >= 'A' && c <= 'Z')
				c = (char) (c - 'A' + 'a');
			if (c != kKey[k])
				return false;
		}
		return true;
	};
	while (i < q.size())
	{
		if (MatchKey(i))
		{
			out.append(q, i, uKeyLen + 1);
			i += uKeyLen + 1;
			while (i < q.size() && q[i] != '\'')
				i += (q[i] == '\\' && i + 1 < q.size()) ? 2 : 1;
			out += "***";
			continue;
		}
		out += q[i++];
	}
	return out;
}

// [5a] Abfrage grob normalisieren (Anfang bis zum ersten Anfuehrungszeichen bzw. ( oder Ziffer, hoechstens 48 Zeichen): Gruppe fuer "sql.q."
static std::string PerfQueryKey(const std::string& q)
{
	std::string key;
	for (size_t i = 0; i < q.size() && key.size() < 48; ++i)
	{
		const char c = q[i];
		// Literale nie uebernehmen (keine Spielerdaten/Geheimnisse im Log): Anfuehrungszeichen brechen immer ab
		if (c == '\'' || c == '"' || (key.size() >= 12 && (c == '(' || (c >= '0' && c <= '9'))))
			break;
		key += (c == '\n' || c == '\t') ? ' ' : c;
	}
	while (!key.empty() && key.back() == ' ')
		key.pop_back();
	return key;
}

std::unique_ptr<SQLMsg> CAsyncSQL::DirectQuery(const char* c_pszQuery)
{
	// [5a] blockiert den aufrufenden Thread (Hauptschleife) bis zum Ergebnis
	if (perf::Enabled() && !m_pPerfDirect)
		m_pPerfDirect = perf::Get(("sql." + m_stDB + ".direct").c_str());
	perf::Scope perfDirect(m_pPerfDirect);
	unsigned long currentThreadID = mysql_thread_id(&m_hDB);
	if (m_ulThreadID.load(std::memory_order_acquire) != currentThreadID)
	{
		// [4c-02] Ein Versuch statt while (!QueryLocaleSet()); (kreiste ohne Pause, solange der Server
		// nicht erreichbar oder der Zeichensatz ungueltig war). Scheitert er wegen der Verbindung, wird es
		// beim naechsten Aufruf erneut versucht; die Abfrage selbst meldet den Fehler wie bisher.
		sys_err("MySQL connection was reconnected. querying locale set");
		if (QueryLocaleSet() || !IsConnectionError(mysql_errno(&m_hDB)))
			m_ulThreadID.store(currentThreadID, std::memory_order_release);
	}

	auto p = std::make_unique<SQLMsg>();
	p->m_pkSQL = &m_hDB;
	p->iID = m_iMsgCount.fetch_add(1, std::memory_order_acq_rel) + 1;
	p->stQuery = c_pszQuery;

	const int iQueryError = mysql_real_query(&m_hDB, p->stQuery.c_str(), p->stQuery.length());
	SqlSocketCloseOnExec(&m_hDB);	// [4b-12] evtl. neuer Socket nach automatischem Reconnect

	if (iQueryError)
	{
		char buf[1024];
		snprintf(buf, sizeof(buf),
			"AsyncSQL::DirectQuery : mysql_query error: %s\nquery: %s",
			mysql_error(&m_hDB), QueryForLog(p->stQuery).c_str());

		sys_err("%s", buf);
		p->uiSQLErrno = mysql_errno(&m_hDB);
	}

	p->Store();
	return p;
}

void CAsyncSQL::AsyncQuery(const char* c_pszQuery)
{
	auto p = std::make_unique<SQLMsg>();
	p->m_pkSQL = &m_hDB;
	p->iID = m_iMsgCount.fetch_add(1, std::memory_order_acq_rel) + 1;
	p->stQuery = c_pszQuery;

	PushQuery(std::move(p));
}

void CAsyncSQL::ReturnQuery(const char* c_pszQuery, void* pvUserData)
{
	auto p = std::make_unique<SQLMsg>();
	p->m_pkSQL = &m_hDB;
	p->iID = m_iMsgCount.fetch_add(1, std::memory_order_acq_rel) + 1;
	p->stQuery = c_pszQuery;
	p->bReturn = true;
	p->pvUserData = pvUserData;

	PushQuery(std::move(p));
}

void CAsyncSQL::PushResult(std::unique_ptr<SQLMsg> p)
{
	{
		std::lock_guard<std::mutex> lock(m_mtxResult);
		m_queue_result.push(std::move(p));
	}

	// [5c-13] after the result is visible in the queue (outside the lock)
	if (auto pfnNotify = m_pfnResultNotify.load(std::memory_order_acquire))
		pfnNotify();
}

bool CAsyncSQL::PopResult(std::unique_ptr<SQLMsg>& p)
{
	std::lock_guard<std::mutex> lock(m_mtxResult);

	if (m_queue_result.empty())
		return false;

	p = std::move(m_queue_result.front());
	m_queue_result.pop();
	return true;
}

// Legacy API for backward compatibility
bool CAsyncSQL::PopResult(SQLMsg** pp)
{
	std::lock_guard<std::mutex> lock(m_mtxResult);

	if (m_queue_result.empty())
		return false;

	*pp = m_queue_result.front().release();
	m_queue_result.pop();
	return true;
}

void CAsyncSQL::PushQuery(std::unique_ptr<SQLMsg> p)
{
	if (perf::Enabled())
		p->uiPerfEnqueue = perf::NowUs();

	{
		std::lock_guard<std::mutex> lock(m_mtxQuery);
		m_queue_query.push(std::move(p));
		if (perf::Enabled())
		{
			if (!m_pPerfQueue)
				m_pPerfQueue = perf::Get(("sql." + m_stDB + ".queue_depth").c_str(), true);
			perf::Add(m_pPerfQueue, m_queue_query.size() + m_queue_query_copy.size());	// Warteschlange beim Einreihen
		}
	}
	m_cvQuery.notify_one();
}

int CAsyncSQL::GetCopiedQueryCount() const
{
	return m_iCopiedQuery.load(std::memory_order_acquire);
}

void CAsyncSQL::ResetCopiedQueryCount()
{
	m_iCopiedQuery.store(0, std::memory_order_release);
}

void CAsyncSQL::AddCopiedQueryCount(int iCopiedQuery)
{
	m_iCopiedQuery.fetch_add(iCopiedQuery, std::memory_order_acq_rel);
}

DWORD CAsyncSQL::CountQuery()
{
	std::lock_guard<std::mutex> lock(m_mtxQuery);
	return static_cast<DWORD>(m_queue_query.size());
}

DWORD CAsyncSQL::CountResult()
{
	std::lock_guard<std::mutex> lock(m_mtxResult);
	return static_cast<DWORD>(m_queue_result.size());
}

// Modern profiler using chrono
class cProfiler
{
	public:
		cProfiler(int nInterval = 500000)
			: m_nInterval(nInterval)
		{
			Start();
		}

		void Start()
		{
			m_start = std::chrono::steady_clock::now();
		}

		void Stop()
		{
			m_end = std::chrono::steady_clock::now();
		}

		bool IsOk() const
		{
			auto duration = std::chrono::duration_cast<std::chrono::microseconds>(m_end - m_start);
			return duration.count() <= m_nInterval;
		}

		long GetResultSec() const
		{
			auto duration = std::chrono::duration_cast<std::chrono::seconds>(m_end - m_start);
			return static_cast<long>(duration.count());
		}

		long GetResultUSec() const
		{
			auto duration = std::chrono::duration_cast<std::chrono::microseconds>(m_end - m_start);
			return static_cast<long>(duration.count() % 1000000);
		}

	private:
		int m_nInterval;
		std::chrono::steady_clock::time_point m_start;
		std::chrono::steady_clock::time_point m_end;
};

bool CAsyncSQL::IsConnectionError(unsigned int uiErrno)
{
	switch (uiErrno)
	{
	case CR_SOCKET_CREATE_ERROR:
	case CR_CONNECTION_ERROR:
	case CR_IPSOCK_ERROR:
	case CR_UNKNOWN_HOST:
	case CR_SERVER_GONE_ERROR:
	case CR_CONN_HOST_ERROR:
	case ER_NOT_KEYFILE:
	case ER_CRASHED_ON_USAGE:
	case ER_CANT_OPEN_FILE:
	case ER_HOST_NOT_PRIVILEGED:
	case ER_HOST_IS_BLOCKED:
	case ER_PASSWORD_NOT_ALLOWED:
	case ER_PASSWORD_NO_MATCH:
	case ER_CANT_CREATE_THREAD:
	case ER_INVALID_USE_OF_NULL:
		return true;
	}

	return false;
}

void CAsyncSQL::UpdateEscapeInfo()
{
	m_pEscapeCharset.store(m_hDB.charset, std::memory_order_release);
	m_bEscapeNoBackslash.store((m_hDB.server_status & SERVER_STATUS_NO_BACKSLASH_ESCAPES) != 0, std::memory_order_release);
}

void CAsyncSQL::ResetRetry()
{
	if (m_uiRetryCount)
		sys_err("AsyncSQL: connection to db %s usable again after %u retries", m_stDB.c_str(), m_uiRetryCount);

	m_uiRetryCount = 0;
	m_iRetryDelayMs = 0;
}

bool CAsyncSQL::WaitBeforeRetry()
{
	++m_uiRetryCount;

	if (m_bEnd.load(std::memory_order_acquire))
	{
		std::chrono::steady_clock::time_point deadline;
		{
			std::lock_guard<std::mutex> lock(m_mtxQuery);
			deadline = m_tQuitDeadline;
		}

		if (std::chrono::steady_clock::now() >= deadline)
			return false;
	}

	// 100 ms, verdoppelt bis 1 s; Log beim ersten und dann bei jedem 30. Versuch (keine Logflut)
	m_iRetryDelayMs = m_iRetryDelayMs ? std::min(m_iRetryDelayMs * 2, 1000) : 100;

	if (m_uiRetryCount == 1 || m_uiRetryCount % 30 == 0)
		sys_err("AsyncSQL: no connection to db %s (%s), retry %u in %d ms, %zu query(s) waiting",
			m_stDB.c_str(), mysql_error(&m_hDB), m_uiRetryCount, m_iRetryDelayMs, m_queue_query_copy.size());

	std::this_thread::sleep_for(std::chrono::milliseconds(m_iRetryDelayMs));
	return true;
}

bool CAsyncSQL::CheckReconnectLocale()
{
	// [4b] vom Hauptthread vorgemerkte Zeichensatz-Aenderung hier im eigenen Thread ausfuehren
	if (m_bLocalePending.exchange(false, std::memory_order_acq_rel))
	{
		if (!QueryLocaleSet() && IsConnectionError(mysql_errno(&m_hDB)))
		{
			m_bLocalePending.store(true, std::memory_order_release);	// nach dem Reconnect erneut
			return false;
		}
	}

	const unsigned long currentThreadID = mysql_thread_id(&m_hDB);
	if (m_ulThreadID.load(std::memory_order_acquire) == currentThreadID)
		return true;

	// [4c-02] Frueher while (!QueryLocaleSet()); -> kreiste ohne Pause (CPU + Logflut, Quit blockiert),
	// solange der Server weg oder der Zeichensatz ungueltig war. Jetzt: Verbindungsfehler -> spaeter
	// erneut (mit Wartezeit, Abfrage bleibt vorn); anderer Fehler (z. B. unbekannter Zeichensatz) wird
	// einmal gemeldet und nicht wiederholt (wie beim Start).
	sys_err("MySQL connection was reconnected. querying locale set");
	if (!QueryLocaleSet())
	{
		const unsigned int uiErrno = mysql_errno(&m_hDB);
		if (IsConnectionError(uiErrno) || uiErrno == CR_SERVER_LOST)
			return false;
	}

	m_ulThreadID.store(currentThreadID, std::memory_order_release);
	UpdateEscapeInfo();
	return true;
}

bool CAsyncSQL::ExecuteFrontQuery()
{
	SQLMsg* p = m_queue_query_copy.front().get();

	if (!CheckReconnectLocale())
		return false;

	cProfiler profiler(500000); // 0.5 seconds
	p->uiSQLErrno = 0;

	// [5a] Wartezeit in der Warteschlange + Ausfuehrungszeit je Datenbank, Gruppen je Abfrageanfang
	const bool bPerf = perf::Enabled() && p->uiPerfEnqueue;
	uint64_t uiPerfStart = 0;
	if (bPerf)
	{
		if (!m_pPerfWait)
		{
			m_pPerfWait = perf::Get(("sql." + m_stDB + ".wait").c_str());
			m_pPerfExec = perf::Get(("sql." + m_stDB + ".exec").c_str());
			m_pPerfStore = perf::Get(("sql." + m_stDB + ".store_result").c_str());
		}
		uiPerfStart = perf::NowUs();
		perf::Add(m_pPerfWait, uiPerfStart - p->uiPerfEnqueue);
	}

	const int iQueryError = mysql_real_query(&m_hDB, p->stQuery.c_str(), p->stQuery.length());
	SqlSocketCloseOnExec(&m_hDB);	// [4b-12] evtl. neuer Socket nach automatischem Reconnect

	if (iQueryError)
	{
		p->uiSQLErrno = mysql_errno(&m_hDB);

		if (IsConnectionError(p->uiSQLErrno))
		{
			// Abfrage bleibt vorn und wird nach der Wartezeit wiederholt (nur der erste Fehler mit Text)
			if (m_uiRetryCount == 0)
				sys_err("AsyncSQL: query failed: %s (query: %s errno: %d), retrying",
					mysql_error(&m_hDB), QueryForLog(p->stQuery).c_str(), p->uiSQLErrno);
			return false;
		}

		sys_err("AsyncSQL: query failed: %s (query: %s errno: %d)",
			mysql_error(&m_hDB), QueryForLog(p->stQuery).c_str(), p->uiSQLErrno);
	}

	profiler.Stop();

	if (bPerf)
	{
		const uint64_t uiPerfDur = perf::NowUs() - uiPerfStart;
		perf::Add(m_pPerfExec, uiPerfDur);
		perf::Add(perf::Get(("sql.q." + m_stDB + ": " + PerfQueryKey(p->stQuery)).c_str()), uiPerfDur);
	}

	// Log slow queries (> 0.5 seconds)
	if (!profiler.IsOk())
	{
		sys_log(0, "[QUERY : LONG INTERVAL(OverSec %ld.%ld)] : %s",
			profiler.GetResultSec(), profiler.GetResultUSec(), QueryForLog(p->stQuery).c_str());
	}

	if (m_bEnd.load(std::memory_order_acquire))
		sys_log(0, "QUERY_FLUSH: %s", QueryForLog(p->stQuery).c_str());

	auto pMsg = std::move(m_queue_query_copy.front());
	m_queue_query_copy.pop();

	if (p->bReturn)
	{
		const uint64_t uiPerfStore = bPerf ? perf::NowUs() : 0;
		p->Store();
		if (bPerf)
			perf::Add(m_pPerfStore, perf::NowUs() - uiPerfStore);
		PushResult(std::move(pMsg));
	}
	// else: pMsg will be automatically deleted when it goes out of scope

	m_iQueryFinished.fetch_add(1, std::memory_order_acq_rel);
	UpdateEscapeInfo();
	ResetRetry();
	return true;
}

void CAsyncSQL::DiscardPendingQueries(const char* c_pszReason)
{
	// Der Thread gibt auf (Beenden angefordert, Frist SHUTDOWN_GRACE_SECONDS abgelaufen, Server weiter
	// nicht erreichbar). Jede nicht geschriebene Abfrage wird mit Text gemeldet, damit sie von Hand
	// nachgeholt werden kann; freigegeben/gezaehlt werden sie in Destroy().
	std::lock_guard<std::mutex> lock(m_mtxQuery);

	while (!m_queue_query.empty())
	{
		m_queue_query_copy.push(std::move(m_queue_query.front()));
		m_queue_query.pop();
	}

	const size_t n = m_queue_query_copy.size();
	for (size_t i = 0; i < n; ++i)
	{
		auto pMsg = std::move(m_queue_query_copy.front());
		m_queue_query_copy.pop();
		const std::string stLog = QueryForLog(pMsg->stQuery);	// [F-05a]
		sys_err("AsyncSQL: %s - query NOT written (db %s): %s", c_pszReason, m_stDB.c_str(), stLog.c_str());
		fprintf(stderr, "AsyncSQL: %s - query NOT written (db %s): %s\n", c_pszReason, m_stDB.c_str(), stLog.c_str());
		m_queue_query_copy.push(std::move(pMsg));
	}
}

void CAsyncSQL::ChildLoop()
{
	// [4c] Ablauf: Verbindung aufbauen (mit Wiederholung, [4c-04]), neue Abfragen unter dem Lock
	// uebernehmen ([4c-05]: frueher m_queue_query.empty() ohne Lock), der Reihe nach ausfuehren.
	// Bei einem Verbindungsfehler bleibt die Abfrage vorn und wird nach 100 ms .. 1 s erneut versucht -
	// ohne auf eine neue Abfrage zu warten ([4c-03]). Nach Quit() werden alle offenen Abfragen noch
	// geschrieben (auch die nach einem Fehler liegengebliebenen, frueher verworfen); ist der Server
	// weg, hoechstens SHUTDOWN_GRACE_SECONDS lang, danach Meldung je Abfrage.
	bool bGaveUp = false;

	while (!bGaveUp)
	{
		size_t nNew = 0;
		{
			std::unique_lock<std::mutex> lock(m_mtxQuery);

			if (m_queue_query_copy.empty() && m_bConnected.load(std::memory_order_acquire))
			{
				m_cvQuery.wait(lock, [this] {
					return !m_queue_query.empty() || m_bEnd.load(std::memory_order_acquire);
				});
			}

			if (m_bEnd.load(std::memory_order_acquire) && m_queue_query.empty() && m_queue_query_copy.empty())
				break;

			while (!m_queue_query.empty())
			{
				m_queue_query_copy.push(std::move(m_queue_query.front()));
				m_queue_query.pop();
				++nNew;
			}
		}

		if (nNew)
			AddCopiedQueryCount(static_cast<int>(nNew));

		if (!m_bConnected.load(std::memory_order_acquire))
		{
			if (!Connect())
			{
				if (!WaitBeforeRetry())
					bGaveUp = true;
				continue;
			}

			ResetRetry();
			UpdateEscapeInfo();
		}

		while (!m_queue_query_copy.empty())
		{
			if (!ExecuteFrontQuery())
			{
				if (!WaitBeforeRetry())
					bGaveUp = true;
				break;	// danach neue Abfragen anhaengen und vorn weitermachen
			}
		}
	}

	if (bGaveUp)
		DiscardPendingQueries("no connection at shutdown");
}

int CAsyncSQL::CountQueryFinished() const
{
	return m_iQueryFinished.load(std::memory_order_acquire);
}

void CAsyncSQL::ResetQueryFinished()
{
	m_iQueryFinished.store(0, std::memory_order_release);
}

MYSQL* CAsyncSQL::GetSQLHandle()
{
	return &m_hDB;
}

size_t CAsyncSQL::EscapeString(char* dst, size_t dstSize, const char* src, size_t srcSize)
{
	if (srcSize == 0)
	{
		memset(dst, 0, dstSize);
		return 0;
	}

	if (dstSize == 0)
		return 0;

	if (dstSize < srcSize * 2 + 1)
	{
		char tmp[256];
		size_t tmpLen = sizeof(tmp) > srcSize ? srcSize : sizeof(tmp);
		strlcpy(tmp, src, tmpLen);

		sys_err("FATAL ERROR!! not enough buffer size (dstSize %u srcSize %u src%s: %s)",
			static_cast<unsigned int>(dstSize), static_cast<unsigned int>(srcSize),
			tmpLen != srcSize ? "(trimmed to 255 characters)" : "", tmp);

		dst[0] = '\0';
		return 0;
	}

	// [4c-05] Bei Objekten mit eigenem Thread gehoert m_hDB dem Thread (er setzt charset/server_status
	// bei jeder Abfrage bzw. jedem Reconnect); mysql_real_escape_string las beides aus dem Hauptthread
	// (LogManager) -> Datenrennen. Jetzt mit dem Stand, den der Thread zuletzt gemeldet hat - dieselben
	// Funktionen, die mysql_real_escape_string intern aufruft (Connector/C).
	if (m_bThreaded && std::this_thread::get_id() != m_workerId.load(std::memory_order_acquire))
	{
		const MARIADB_CHARSET_INFO* cs = m_pEscapeCharset.load(std::memory_order_acquire);
		if (!cs)	// noch keine Verbindung: Zeichensatz der Einstellung
		{
			cs = mariadb_get_charset_by_name(GetLocale().c_str());
			if (!cs)
				cs = mariadb_get_charset_by_name("utf8mb4");
		}

		if (m_bEscapeNoBackslash.load(std::memory_order_acquire))
			return mysql_cset_escape_quotes(cs, dst, src, srcSize);

		return mysql_cset_escape_slashes(cs, dst, src, srcSize);
	}

	return mysql_real_escape_string(GetSQLHandle(), dst, src, srcSize);
}

void CAsyncSQL2::SetLocale(const std::string& stLocale)
{
	{
		std::lock_guard<std::mutex> lock(m_mtxLocale);
		m_stLocale = stLocale;
	}
	QueryLocaleSet();	// bei Objekten mit eigenem Thread nur vorgemerkt (s. dort)
}
