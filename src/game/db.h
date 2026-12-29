#ifndef __INC_METIN_II_DB_MANAGER_H__
#define __INC_METIN_II_DB_MANAGER_H__

#include "libsql/AsyncSQL.h"
#include "any_function.h"

enum
{
	QUERY_TYPE_RETURN = 1,
	QUERY_TYPE_FUNCTION = 2,
	QUERY_TYPE_AFTER_FUNCTION = 3,
};

enum
{
	QID_SAFEBOX_SIZE,
	QID_AUTH_LOGIN,
	QID_LOTTO,
	QID_HIGHSCORE_REGISTER,
	QID_HIGHSCORE_SHOW,

	// BLOCK_CHAT
	QID_BLOCK_CHAT_LIST,
	// END_OF_BLOCK_CHAT

	QID_REGISTER_CHECK,		// [F-05b] account_register.cpp
	QID_REGISTER_INSERT,	// [F-05b]
};

typedef struct SUseTime
{
	uint32_t		dwLoginKey;
	char			szLogin[LOGIN_MAX_LEN+1];
	uint32_t        dwUseSec;
	char			szIP[MAX_HOST_LENGTH+1];
} TUseTime;

class CQueryInfo
{
	public:
		int	iQueryType;
};

class CReturnQueryInfo : public CQueryInfo
{
	public:
		int	iType;
		DWORD	dwIdent;
		void			*	pvData;
};

class CFuncQueryInfo : public CQueryInfo
{
	public:
		any_function f;
};

class CFuncAfterQueryInfo : public CQueryInfo
{
	public:
		any_void_function f;
};

class CLoginData;
struct SAuthPasswordJob;
struct command_login3;
void FreeAuthLoginInfo(command_login3 * pinfo);	// [F-05a] wipes the password, then M2_DELETE


class DBManager : public singleton<DBManager>
{
	public:
		DBManager();
		virtual ~DBManager();

		bool			IsConnected();

		bool			Connect(const char * host, const int port, const char * user, const char * pwd, const char * db);
		void			Query(const char * c_pszFormat, ...) M2_PRINTF_FORMAT(2, 3);

		std::unique_ptr<SQLMsg> DirectQuery(const char* c_pszFormat, ...) M2_PRINTF_FORMAT(2, 3);
		void			ReturnQuery(int iType, DWORD dwIdent, void* pvData, const char * c_pszFormat, ...) M2_PRINTF_FORMAT(5, 6);

		void			Process();
		void			AnalyzeReturnQuery(SQLMsg * pmsg);

		void			SendMoneyLog(BYTE type, DWORD vnum, int gold);

		void			LoginPrepare(LPDESC d, int * paiPremiumTimes = NULL);
		void			SendAuthLogin(LPDESC d);
		void			SendLoginPing(const char * c_pszLogin);

		bool			CheckSchemaMigrations();			// [R2-07] auth start: migrations of the account db
		void			CheckAccountPasswordColumn();		// [F-05a] auth start
		void			ProcessAuthPasswordResults();		// [F-05a] main thread, from Process()
		void			FinishAuthLogin(SAuthPasswordJob & job);

		void			InsertLoginData(CLoginData * pkLD);
		void			DeleteLoginData(CLoginData * pkLD);
		CLoginData *		GetLoginData(DWORD dwKey);

		DWORD			CountQuery()		{ return m_sql.CountQuery(); }
		void			QuitSQL()		{ m_sql.Quit(); m_sql_direct.Quit(); }	// [4c] Threads beenden, offene Abfragen schreiben
		void			RequestQuitSQL()	{ m_sql.RequestQuit(); }
		DWORD			CountQueryResult()	{ return m_sql.CountResult(); }
		void			ResetQueryResult()	{ m_sql.ResetQueryFinished(); }
		void			SetResultNotify(void (*pfn)()) { m_sql.SetResultNotify(pfn); }	// [5c-13]

		template<class Functor> void FuncQuery(Functor f, const char * c_pszFormat, ...) M2_PRINTF_FORMAT(3, 4); // 결과를 f인자로 호출함 (SQLMsg *) 알아서 해제됨
		template<class Functor> void FuncAfterQuery(Functor f, const char * c_pszFormat, ...) M2_PRINTF_FORMAT(3, 4); // 끝나고 나면 f가 호출됨 void			f(void) 형태

		size_t EscapeString(char* dst, size_t dstSize, const char *src, size_t srcSize);

	private:
		SQLMsg *				PopResult();

		CAsyncSQL				m_sql;
		CAsyncSQL				m_sql_direct;
		bool					m_bIsConnect;

		std::map<DWORD, CLoginData *>		m_map_pkLoginData;
		std::vector<TUseTime>			m_vec_kUseTime;
};

template <class Functor> void DBManager::FuncQuery(Functor f, const char* c_pszFormat, ...)
{
	char szQuery[4096];
	va_list args;

	va_start(args, c_pszFormat);
	vsnprintf(szQuery, 4096, c_pszFormat, args);
	va_end(args);

	CFuncQueryInfo * p = M2_NEW CFuncQueryInfo;

	p->iQueryType = QUERY_TYPE_FUNCTION;
	p->f = f;

	m_sql.ReturnQuery(szQuery, p);
}

template <class Functor> void DBManager::FuncAfterQuery(Functor f, const char* c_pszFormat, ...)
{
	char szQuery[4096];
	va_list args;

	va_start(args, c_pszFormat);
	vsnprintf(szQuery, 4096, c_pszFormat, args);
	va_end(args);

	CFuncAfterQueryInfo * p = M2_NEW CFuncAfterQueryInfo;

	p->iQueryType = QUERY_TYPE_AFTER_FUNCTION;
	p->f = f;

	m_sql.ReturnQuery(szQuery, p);
}

////////////////////////////////////////////////////////////////
typedef struct SHighscoreRegisterQueryInfo
{
	char    szBoard[20+1]; 
	DWORD   dwPID;
	int     iValue;
	bool    bOrder;
} THighscoreRegisterQueryInfo;

// ACCOUNT_DB
class AccountDB : public singleton<AccountDB>
{
	public:
		void		QuitSQL()	{ m_sql.Quit(); m_sql_direct.Quit(); }	// [4c]
		void		RequestQuitSQL()	{ m_sql.RequestQuit(); }
		AccountDB();

		bool IsConnected();
		bool Connect(const char * host, const int port, const char * user, const char * pwd, const char * db);
		bool ConnectAsync(const char * host, const int port, const char * user, const char * pwd, const char * db, const char * locale);

		std::unique_ptr<SQLMsg> DirectQuery(const char* query);
		void ReturnQuery(int iType, DWORD dwIdent, void * pvData, const char * c_pszFormat, ...) M2_PRINTF_FORMAT(5, 6);
		void AsyncQuery(const char* query);

		void SetLocale(const std::string & stLocale);

		void Process();
		void SetResultNotify(void (*pfn)()) { m_sql.SetResultNotify(pfn); }	// [5c-13]

	private:
		SQLMsg * PopResult();
		void AnalyzeReturnQuery(SQLMsg * pMsg);

		CAsyncSQL2	m_sql_direct;
		CAsyncSQL2	m_sql;
		bool		m_IsConnect;

};
//END_ACCOUNT_DB

#endif
