#include "stdafx.h"
#include "DBManager.h"
#include "ClientManager.h"

extern std::string g_stLocale;

CDBManager::CDBManager()
{
	Initialize();
}

CDBManager::~CDBManager()
{
	Destroy();
}

void CDBManager::Initialize()
{
	for (int i = 0; i < SQL_MAX_NUM; ++i)
	{
		m_mainSQL[i].reset();
		m_directSQL[i].reset();
		m_asyncSQL[i].reset();
	}
}

void CDBManager::Destroy()
{
	Clear();
}

void CDBManager::Clear()
{
	for (int i = 0; i < SQL_MAX_NUM; ++i)
	{
		m_mainSQL[i].reset();
		m_directSQL[i].reset();
		m_asyncSQL[i].reset();
	}

	Initialize();
}

void CDBManager::Quit()
{
	// [4c] Erst allen Threads das Ende melden, dann warten: Jeder Thread hat ab seinem Ende-Signal
	// hoechstens CAsyncSQL::SHUTDOWN_GRACE_SECONDS. Nacheinander beendet summierten sich die Fristen
	// bei nicht erreichbarem Server (gemessen: 60 s statt 30 s fuer zwei Threads mit offenen Abfragen).
	for (int i = 0; i < SQL_MAX_NUM; ++i)
	{
		if (m_mainSQL[i])
			m_mainSQL[i]->RequestQuit();

		if (m_asyncSQL[i])
			m_asyncSQL[i]->RequestQuit();
	}

	for (int i = 0; i < SQL_MAX_NUM; ++i)
	{
		if (m_mainSQL[i])
			m_mainSQL[i]->Quit();

		if (m_asyncSQL[i])
			m_asyncSQL[i]->Quit();

		if (m_directSQL[i])
			m_directSQL[i]->Quit();
	}
}

void CDBManager::SetResultNotify(void (*pfn)())
{
	// [5c-13] ReturnQuery results only come from the main slots (PopResult reads only those)
	for (int i = 0; i < SQL_MAX_NUM; ++i)
		if (m_mainSQL[i])
			m_mainSQL[i]->SetResultNotify(pfn);
}

SQLMsg * CDBManager::PopResult()
{
	SQLMsg * p;

	for (int i = 0; i < SQL_MAX_NUM; ++i)
		if (m_mainSQL[i] && m_mainSQL[i]->PopResult(&p))
			return p;

	return NULL;
}

SQLMsg * CDBManager::PopResult(eSQL_SLOT slot)
{
	SQLMsg * p;

	if (m_mainSQL[slot] && m_mainSQL[slot]->PopResult(&p))
			return p;

	return NULL;
}
int CDBManager::Connect(int iSlot, const char * db_address, const int db_port, const char * db_name, const char * user, const char * pwd)
{
	if (db_address == NULL || db_name == NULL)
		return false;

	if (iSlot < 0 || iSlot >= SQL_MAX_NUM)
		return false;

	// [4b] Bei einem Fehlschlag nur DIESEN Slot verwerfen: Clear() schloss frueher auch die bereits
	// hergestellten Verbindungen der anderen Slots (z. B. scheitert SQL_HOTBACKUP -> SQL_PLAYER/ACCOUNT/
	// COMMON weg, die db lief danach mit leeren Slots weiter und stuerzte bei der ersten Abfrage ab).
	auto resetSlot = [this, iSlot]()
	{
		m_mainSQL[iSlot].reset();
		m_directSQL[iSlot].reset();
		m_asyncSQL[iSlot].reset();
	};

	resetSlot();	// erneuter Versuch: alte Objekte (Threads/Verbindungen) des Slots zuerst schliessen

	sys_log(0, "CREATING DIRECT_SQL");
	m_directSQL[iSlot] = std::make_unique<CAsyncSQL2>();
	if (!m_directSQL[iSlot]->Setup(db_address, user, pwd, db_name, g_stLocale.c_str(), true, db_port))
	{
		resetSlot();
		return false;
	}


	sys_log(0, "CREATING MAIN_SQL");
	m_mainSQL[iSlot] = std::make_unique<CAsyncSQL2>();
	if (!m_mainSQL[iSlot]->Setup(db_address, user, pwd, db_name, g_stLocale.c_str(), false, db_port))
	{
		resetSlot();
		return false;
	}

	sys_log(0, "CREATING ASYNC_SQL");
	m_asyncSQL[iSlot] = std::make_unique<CAsyncSQL2>();
	if (!m_asyncSQL[iSlot]->Setup(db_address, user, pwd, db_name, g_stLocale.c_str(), false, db_port))
	{
		resetSlot();
		return false;
	}

	return true;
}

std::unique_ptr<SQLMsg> CDBManager::DirectQuery(const char* c_pszQuery, int iSlot)
{
	//return m_directSQL[iSlot]->DirectQuery(c_pszQuery);

	// DirectQuery LPHeart debuging trace 15/11/2015 06:38AM GMT
	DWORD t = get_dword_time();
	auto msg = m_directSQL[iSlot]->DirectQuery(c_pszQuery);
	DWORD dt = get_dword_time() - t;

	if (dt > 200) {
		sys_err("[SLOW-DB] DirectQuery(%d) took %u ms: %s", iSlot, dt, c_pszQuery);
	}

	return msg;
}

extern CPacketInfo g_query_info;
extern int g_query_count[2];

void CDBManager::ReturnQuery(const char * c_pszQuery, int iType, IDENT dwIdent, void * udata, int iSlot)
{
	assert(iSlot < SQL_MAX_NUM);
	//sys_log(0, "ReturnQuery %s", c_pszQuery);
	CQueryInfo * p = new CQueryInfo;

	p->iType = iType;
	p->dwIdent = dwIdent;
	p->pvData = udata;

	m_mainSQL[iSlot]->ReturnQuery(c_pszQuery, p);

	//g_query_info.Add(iType);
	++g_query_count[0];
}

void CDBManager::AsyncQuery(const char * c_pszQuery, int iSlot)
{
	assert(iSlot < SQL_MAX_NUM);
	m_asyncSQL[iSlot]->AsyncQuery(c_pszQuery);
	++g_query_count[1];
}

void CDBManager::OrderedQuery(const char * c_pszQuery, int iSlot)
{
	// [2b-18] Hauptverbindung ohne Ergebnis: CAsyncSQL arbeitet m_queue_query strikt der Reihe nach ab, ein
	// spaeteres ReturnQuery (z. B. QID_AFFECT beim Laden) sieht diesen Schreibvorgang also sicher.
	assert(iSlot < SQL_MAX_NUM);
	m_mainSQL[iSlot]->AsyncQuery(c_pszQuery);
	++g_query_count[1];
}

unsigned long CDBManager::EscapeString(void *to, const void *from, unsigned long length, int iSlot)
{
	assert(iSlot < SQL_MAX_NUM);
	return mysql_real_escape_string(m_directSQL[iSlot]->GetSQLHandle(), (char *) to, (const char *) from, length);
}

void CDBManager::SetLocale(const char * szLocale)
{
	const std::string stLocale(szLocale);
	sys_log(0, "SetLocale start" );
	for (int n = 0; n < SQL_MAX_NUM; ++n)
	{
		m_mainSQL[n]->SetLocale(stLocale);
		m_directSQL[n]->SetLocale(stLocale);
		m_asyncSQL[n]->SetLocale(stLocale);
	}
	sys_log(0, "End setlocale %s", szLocale);
}

void CDBManager::QueryLocaleSet()
{
	for (int n = 0; n < SQL_MAX_NUM; ++n)
	{
		m_mainSQL[n]->QueryLocaleSet();
		m_directSQL[n]->QueryLocaleSet();
		m_asyncSQL[n]->QueryLocaleSet();
	}
}

