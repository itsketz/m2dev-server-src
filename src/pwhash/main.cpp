// [F-05a] pwhash - Argon2id-Hash fuer account.password erzeugen (neue Konten, Passwort setzen).
//
// Das Passwort wird nie als Programmargument angenommen (stuende sonst in der Shell-Historie und
// in der Prozessliste), sondern von der Konsole ohne Echo (zweimal) oder aus stdin gelesen.
//
//   pwhash                         Hash ausgeben ($argon2id$...)
//   pwhash --sql <login> [--delete-code <ziffern>]
//                                  fertige INSERT-Zeile fuer die Tabelle account ausgeben
//                                  ([G-11] Teil 3: Loeschcode nur als delete_code_hash, social_id leer)
//   pwhash --update <login>        UPDATE-Zeile (neues Passwort fuer ein bestehendes Konto)
//   pwhash --confirm <login>       [F-05b] SQL zum Bestaetigen eines registrierten Kontos (status
//                                  UNCONF -> OK, offene Bestaetigungsmails 'cancelled'), kein Passwort
//   pwhash --verify                stdin: Zeile 1 gespeicherter Wert, Zeile 2 Passwort
//                                  (Exit 0 = passt, 1 = falsch, 2 = Fehler; auch Altformat PASSWORD())
//   --opslimit <n> --memlimit-mb <n>   Argon2id-Parameter (Standard 2 / 64 = wie die Auth)
//   --stdin                        Passwort aus stdin lesen, auch wenn stdin eine Konsole ist
//   pwhash --reset-delete-code <login>
//                                  [G-11] Teil 3: neuer zufaelliger Loeschcode, einmal auf stderr angezeigt,
//                                  UPDATE-Zeile (nur Hash) auf stdout; kein Passwort
//   pwhash --key-id                Schluessel-ID des Peppers (Vergleich mit dem db-/Auth-syslog)
//   Pepper fuer den Loeschcode-Hash (gleicher Wert wie db.txt DELETE_CODE_PEPPER):
//     --pepper-file <datei>        Datei mit der Zeile DELETE_CODE_PEPPER = <wert> (z. B. db.txt) oder nur dem Wert
//     sonst Umgebungsvariable DELETE_CODE_PEPPER; ohne Pepper Warnung (Schluessel-ID 00000000)
//
// Ausgabe nur auf stdout, Hinweise auf stderr. Dokumentation: Documents/db.md Abschnitt 4.

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

#include <sodium.h>

#include "common/password_hash.h"
#include "common/delete_code.h"	// [G-11] Teil 3

#ifdef _WIN32
#include <windows.h>
#include <io.h>
#define PW_ISATTY(fd) _isatty(fd)
#else
#include <termios.h>
#include <unistd.h>
#define PW_ISATTY(fd) isatty(fd)
#endif

namespace
{
	void Usage()
	{
		fprintf(stderr,
			"pwhash - Argon2id-Hash fuer account.password ([F-05a])\n"
			"  pwhash [--opslimit N] [--memlimit-mb N] [--stdin]\n"
			"  pwhash --sql <login> [--delete-code <7+ Ziffern>] [...]\n"
			"  pwhash --update <login> [...]\n"
			"  pwhash --confirm <login>   (SQL: registriertes Konto ohne Mail bestaetigen, [F-05b])\n"
			"  pwhash --reset-delete-code <login>   (neuer Loeschcode, SQL nur mit Hash, [G-11])\n"
			"  pwhash --key-id   (Schluessel-ID von DELETE_CODE_PEPPER)\n"
			"  Pepper: --pepper-file <db.txt oder Datei mit dem Wert> oder Umgebung DELETE_CODE_PEPPER\n"
			"  pwhash --verify   (stdin: Zeile 1 Hash, Zeile 2 Passwort)\n"
			"Das Passwort wird ohne Echo von der Konsole gelesen (oder aus stdin), nie als Argument.\n");
	}

	void SetEcho(bool bOn)
	{
#ifdef _WIN32
		HANDLE h = GetStdHandle(STD_INPUT_HANDLE);
		DWORD mode = 0;
		if (!GetConsoleMode(h, &mode))
			return;
		if (bOn)
			mode |= ENABLE_ECHO_INPUT;
		else
			mode &= ~ENABLE_ECHO_INPUT;
		SetConsoleMode(h, mode);
#else
		struct termios t;
		if (tcgetattr(STDIN_FILENO, &t) != 0)
			return;
		if (bOn)
			t.c_lflag |= ECHO;
		else
			t.c_lflag &= ~ECHO;
		tcsetattr(STDIN_FILENO, TCSANOW, &t);
#endif
	}

	// eine Zeile ohne Zeilenende; false bei EOF/zu lang. Puffer wird vom Aufrufer geloescht.
	bool ReadLine(char* szBuf, size_t uSize)
	{
		if (!fgets(szBuf, (int) uSize, stdin))
			return false;
		size_t n = strlen(szBuf);
		bool bComplete = n > 0 && szBuf[n - 1] == '\n';
		while (n > 0 && (szBuf[n - 1] == '\n' || szBuf[n - 1] == '\r'))
			szBuf[--n] = '\0';
		if (!bComplete && !feof(stdin))
		{
			// Zeile laenger als der Puffer: Rest verwerfen, Fehler
			int c;
			while ((c = fgetc(stdin)) != EOF && c != '\n')
				;
			return false;
		}
		return true;
	}

	// Passwort lesen und pruefen (1..PASSWD_MAX_LEN Byte: der Client sendet hoechstens 16)
	bool ReadPassword(char* szPw, size_t uSize, bool bPrompt)
	{
		char szLine[256];
		char szAgain[256];
		bool bOk = false;

		if (bPrompt)
		{
			fprintf(stderr, "Passwort: ");
			SetEcho(false);
		}
		bool bRead = ReadLine(szLine, sizeof(szLine));
		if (bPrompt)
		{
			fprintf(stderr, "\nPasswort wiederholen: ");
			bool bRead2 = bRead && ReadLine(szAgain, sizeof(szAgain));
			SetEcho(true);
			fprintf(stderr, "\n");
			if (bRead && (!bRead2 || strcmp(szLine, szAgain) != 0))
			{
				fprintf(stderr, "Fehler: die beiden Eingaben sind verschieden.\n");
				bRead = false;
			}
		}

		size_t n = bRead ? strlen(szLine) : 0;
		if (!bRead)
			fprintf(stderr, "Fehler: kein Passwort gelesen (oder Zeile zu lang).\n");
		else if (n == 0)
			fprintf(stderr, "Fehler: leeres Passwort.\n");
		else if (n > pwhash::kPasswordMaxLen)
			fprintf(stderr, "Fehler: Passwort laenger als %d Zeichen - der Client sendet hoechstens %d (PASSWD_MAX_LEN).\n",
					(int) pwhash::kPasswordMaxLen, (int) pwhash::kPasswordMaxLen);
		else
		{
			bool bAscii = true;
			for (size_t i = 0; i < n; ++i)
				if ((unsigned char) szLine[i] < 0x20 || (unsigned char) szLine[i] > 0x7E)
					bAscii = false;
			if (!bAscii)
				fprintf(stderr, "Hinweis: Passwort enthaelt Zeichen ausserhalb von ASCII - die Konsole kodiert sie evtl. anders "
						"als der Client (Login moeglicherweise nicht moeglich).\n");
			if (n < 8)
				fprintf(stderr, "Hinweis: Passwort kuerzer als 8 Zeichen.\n");
			strncpy(szPw, szLine, uSize - 1);
			szPw[uSize - 1] = '\0';
			bOk = true;
		}

		sodium_memzero(szLine, sizeof(szLine));
		sodium_memzero(szAgain, sizeof(szAgain));
		return bOk;
	}

	// Login wie die Auth: Kleinbuchstaben, nur a-z/0-9 (FN_IS_VALID_LOGIN_STRING), 2..LOGIN_MAX_LEN
	bool NormalizeLogin(const char* c_pszIn, std::string& rOut)
	{
		rOut.clear();
		for (const char* p = c_pszIn; *p; ++p)
		{
			char c = *p;
			if (c >= 'A' && c <= 'Z')
				c = (char) (c - 'A' + 'a');
			if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9')))
				return false;
			rOut += c;
		}
		return rOut.size() >= 2 && rOut.size() <= pwhash::kLoginMaxLen;
	}

	// account.social_id ist varchar(13) (sql/account.sql); SOCIAL_ID_MAX_LEN (18) waere zu lang
	constexpr size_t kSocialIdColumnWidth = 13;

	bool IsDigits(const char* c_psz, size_t uMin, size_t uMax)
	{
		size_t n = strlen(c_psz);
		if (n < uMin || n > uMax)
			return false;
		for (size_t i = 0; i < n; ++i)
			if (c_psz[i] < '0' || c_psz[i] > '9')
				return false;
		return true;
	}

	std::string Trim(const std::string& st)
	{
		size_t a = 0, b = st.size();
		while (a < b && (st[a] == ' ' || st[a] == '\t' || st[a] == '\r' || st[a] == '\n'))
			++a;
		while (b > a && (st[b - 1] == ' ' || st[b - 1] == '\t' || st[b - 1] == '\r' || st[b - 1] == '\n'))
			--b;
		return st.substr(a, b - a);
	}

	std::string Unquote(const std::string& st)
	{
		if (st.size() >= 2 && st.front() == '"' && st.back() == '"')
			return st.substr(1, st.size() - 2);
		return st;
	}

	bool StartsWithNoCase(const std::string& st, const char* c_pszPrefix)
	{
		for (size_t i = 0; c_pszPrefix[i]; ++i)
		{
			if (i >= st.size())
				return false;
			char c = st[i];
			if (c >= 'a' && c <= 'z')
				c = (char) (c - 'a' + 'A');
			if (c != c_pszPrefix[i])
				return false;
		}
		return true;
	}

	// [G-11] Teil 3: DELETE_CODE_PEPPER aus einer Datei (db.txt-Zeile "DELETE_CODE_PEPPER = <wert>" bzw.
	// game.txt "DELETE_CODE_PEPPER: <wert>", sonst die einzige nicht leere Zeile). Wert nie ausgeben.
	bool ReadPepperFile(const char* c_pszPath, std::string& rOut)
	{
		FILE* fp = fopen(c_pszPath, "r");
		if (!fp)
			return false;
		static const char kKey[] = "DELETE_CODE_PEPPER";
		char szLine[1024];
		std::string stOnly;
		int iLines = 0;
		bool bFound = false;
		while (fgets(szLine, sizeof(szLine), fp))
		{
			std::string st = Trim(szLine);
			if (st.empty() || st[0] == '#' || st[0] == ';' || (st.size() > 1 && st[0] == '/' && st[1] == '/'))
				continue;
			++iLines;
			if (st.size() > sizeof(kKey) - 1 && StartsWithNoCase(st, kKey))
			{
				const char c = st[sizeof(kKey) - 1];
				if (c == ' ' || c == '\t' || c == '=' || c == ':')
				{
					std::string v = Trim(st.substr(sizeof(kKey) - 1));
					if (!v.empty() && (v[0] == '=' || v[0] == ':'))
						v = Trim(v.substr(1));
					rOut = Unquote(v);
					bFound = true;
				}
			}
			else if (iLines == 1)
				stOnly = st;
			sodium_memzero(&st[0], st.size());
		}
		sodium_memzero(szLine, sizeof(szLine));
		fclose(fp);
		if (!bFound && iLines == 1 && stOnly.find('=') == std::string::npos)
		{
			rOut = Unquote(stOnly);
			bFound = true;
		}
		sodium_memzero(&stOnly[0], stOnly.size());
		return bFound;
	}

	bool ParseULL(const char* c_psz, unsigned long long& r)
	{
		if (!c_psz || !*c_psz)
			return false;
		char* pEnd = nullptr;
		r = strtoull(c_psz, &pEnd, 10);
		return pEnd && *pEnd == '\0';
	}
}

int main(int argc, char** argv)
{
	enum class EMode { HASH, SQL_INSERT, SQL_UPDATE, VERIFY, CONFIRM, RESET_DELETE_CODE, KEY_ID } eMode = EMode::HASH;
	const char* c_pszPepperFile = nullptr;
	std::string stLogin;
	const char* c_pszDeleteCode = nullptr;
	unsigned long long ullOps = pwhash::kDefaultOpsLimit;
	unsigned long long ullMemMB = pwhash::kDefaultMemLimitMB;
	bool bForceStdin = false;

	for (int i = 1; i < argc; ++i)
	{
		const char* a = argv[i];
		auto NeedValue = [&](const char* c_pszOpt) -> const char*
		{
			if (i + 1 >= argc)
			{
				fprintf(stderr, "Fehler: %s braucht einen Wert.\n", c_pszOpt);
				exit(2);
			}
			return argv[++i];
		};

		if (!strcmp(a, "--sql") || !strcmp(a, "--update"))
		{
			eMode = !strcmp(a, "--sql") ? EMode::SQL_INSERT : EMode::SQL_UPDATE;
			const char* v = NeedValue(a);
			if (!NormalizeLogin(v, stLogin))
			{
				fprintf(stderr, "Fehler: Login nur aus a-z und 0-9, 2 bis %d Zeichen.\n", (int) pwhash::kLoginMaxLen);
				return 2;
			}
		}
		else if (!strcmp(a, "--confirm"))
		{
			eMode = EMode::CONFIRM;
			const char* v = NeedValue(a);
			if (!NormalizeLogin(v, stLogin))
			{
				fprintf(stderr, "Fehler: Login nur aus a-z und 0-9, 2 bis %d Zeichen.\n", (int) pwhash::kLoginMaxLen);
				return 2;
			}
		}
		else if (!strcmp(a, "--reset-delete-code"))
		{
			eMode = EMode::RESET_DELETE_CODE;
			const char* v = NeedValue(a);
			if (!NormalizeLogin(v, stLogin))
			{
				fprintf(stderr, "Fehler: Login nur aus a-z und 0-9, 2 bis %d Zeichen.\n", (int) pwhash::kLoginMaxLen);
				return 2;
			}
		}
		else if (!strcmp(a, "--key-id"))
			eMode = EMode::KEY_ID;
		else if (!strcmp(a, "--pepper-file"))
			c_pszPepperFile = NeedValue(a);
		else if (!strcmp(a, "--delete-code"))
		{
			c_pszDeleteCode = NeedValue(a);
			if (!IsDigits(c_pszDeleteCode, 7, kSocialIdColumnWidth))
			{
				fprintf(stderr, "Fehler: --delete-code braucht 7 bis %d Ziffern (Charakter-Loeschcode = letzte 7 Ziffern).\n",
						(int) kSocialIdColumnWidth);
				return 2;
			}
		}
		else if (!strcmp(a, "--verify"))
			eMode = EMode::VERIFY;
		else if (!strcmp(a, "--opslimit"))
		{
			if (!ParseULL(NeedValue(a), ullOps) || ullOps < pwhash::kMinOpsLimit || ullOps > pwhash::kMaxOpsLimit)
			{
				fprintf(stderr, "Fehler: --opslimit %llu bis %llu.\n", pwhash::kMinOpsLimit, pwhash::kMaxOpsLimit);
				return 2;
			}
		}
		else if (!strcmp(a, "--memlimit-mb"))
		{
			if (!ParseULL(NeedValue(a), ullMemMB) || ullMemMB < pwhash::kMinMemLimitMB || ullMemMB > pwhash::kMaxMemLimitMB)
			{
				fprintf(stderr, "Fehler: --memlimit-mb %zu bis %zu.\n", pwhash::kMinMemLimitMB, pwhash::kMaxMemLimitMB);
				return 2;
			}
		}
		else if (!strcmp(a, "--stdin"))
			bForceStdin = true;
		else if (!strcmp(a, "-h") || !strcmp(a, "--help"))
		{
			Usage();
			return 0;
		}
		else
		{
			fprintf(stderr, "Fehler: unbekannte Option %s\n", a);
			Usage();
			return 2;
		}
	}

	if (c_pszDeleteCode && eMode != EMode::SQL_INSERT)
	{
		fprintf(stderr, "Fehler: --delete-code nur zusammen mit --sql.\n");
		return 2;
	}

	// [F-05b] Konto von Hand bestaetigen (bis die Website mit Mailer existiert); Login ist geprueft (a-z0-9)
	if (eMode == EMode::CONFIRM)
	{
		printf("UPDATE account SET status='OK' WHERE login='%s' AND status='UNCONF';\n", stLogin.c_str());
		printf("UPDATE account_mail_queue q JOIN account a ON a.id=q.account_id SET q.status='cancelled'"
				" WHERE a.login='%s' AND q.type='verify' AND q.status IN ('pending','sending');\n", stLogin.c_str());
		fprintf(stderr, "Hinweis: wirkt nur auf Konten mit status 'UNCONF' (gesperrte Konten bleiben gesperrt).\n");
		return 0;
	}

	if (sodium_init() < 0)
	{
		fprintf(stderr, "Fehler: libsodium nicht initialisierbar.\n");
		return 2;
	}

	// [G-11] Teil 3: Pepper fuer den Loeschcode-Hash (nur --sql, --reset-delete-code, --key-id)
	std::string stPepper;
	if (eMode == EMode::SQL_INSERT || eMode == EMode::RESET_DELETE_CODE || eMode == EMode::KEY_ID)
	{
		if (c_pszPepperFile)
		{
			if (!ReadPepperFile(c_pszPepperFile, stPepper))
			{
				fprintf(stderr, "Fehler: --pepper-file: Datei nicht lesbar oder ohne Zeile DELETE_CODE_PEPPER.\n");
				return 2;
			}
		}
		else if (const char* c_pszEnv = getenv("DELETE_CODE_PEPPER"))
			stPepper = Unquote(Trim(c_pszEnv));

		if (stPepper.empty())
			fprintf(stderr, "WARNUNG: kein DELETE_CODE_PEPPER (--pepper-file oder Umgebung) - Loeschcode-Hash ohne Server-Geheimnis "
					"(Schluessel-ID 00000000). db stellt ihn beim ersten richtigen Loeschen um, wenn dort ein Pepper gesetzt ist.\n");
		else if (stPepper.size() < dcode::kMinPepperLength)
			fprintf(stderr, "WARNUNG: DELETE_CODE_PEPPER ist kuerzer als %zu Zeichen.\n", dcode::kMinPepperLength);
	}

	if (eMode == EMode::KEY_ID)
	{
		char szKeyId[dcode::kKeyIdBytes * 2 + 1];
		dcode::KeyId(stPepper, szKeyId);
		sodium_memzero(&stPepper[0], stPepper.size());
		printf("%s\n", szKeyId);
		return 0;
	}

	if (eMode == EMode::RESET_DELETE_CODE)
	{
		char szCode[dcode::kCodeLen + 1];
		dcode::Generate(szCode, sizeof(szCode));
		const std::string stCodeHash = dcode::Hash(stPepper, stLogin.c_str(), szCode);
		sodium_memzero(&stPepper[0], stPepper.size());
		if (stCodeHash.size() != dcode::kStoredLength)
		{
			sodium_memzero(szCode, sizeof(szCode));
			fprintf(stderr, "Fehler: Hash konnte nicht berechnet werden.\n");
			return 2;
		}
		printf("UPDATE account SET delete_code_hash='%s', social_id='' WHERE login='%s';\n", stCodeHash.c_str(), stLogin.c_str());
		fprintf(stderr, "Neuer Charakter-Loeschcode fuer %s (nur jetzt sichtbar, dem Spieler mitteilen): %s\n", stLogin.c_str(), szCode);
		sodium_memzero(szCode, sizeof(szCode));
		return 0;
	}

	const size_t uMemBytes = (size_t) ullMemMB * 1024 * 1024;

	if (eMode == EMode::VERIFY)
	{
		char szStored[256];
		char szPw[256];
		int iRet = 2;
		if (ReadLine(szStored, sizeof(szStored)) && ReadLine(szPw, sizeof(szPw)))
		{
			pwhash::EVerify e = pwhash::Verify(szStored, szPw, strlen(szPw), ullOps, uMemBytes);
			switch (e)
			{
				case pwhash::EVerify::OK:			fprintf(stderr, "OK (%s)\n", pwhash::FormatName(pwhash::DetectFormat(szStored))); iRet = 0; break;
				case pwhash::EVerify::OK_REHASH:	fprintf(stderr, "OK (%s, wird beim Login neu gehasht)\n", pwhash::FormatName(pwhash::DetectFormat(szStored))); iRet = 0; break;
				case pwhash::EVerify::WRONG:		fprintf(stderr, "FALSCH\n"); iRet = 1; break;
				default:							fprintf(stderr, "Fehler: unbekanntes Format\n"); iRet = 2; break;
			}
		}
		else
			fprintf(stderr, "Fehler: zwei Zeilen erwartet (Hash, Passwort).\n");
		sodium_memzero(szStored, sizeof(szStored));
		sodium_memzero(szPw, sizeof(szPw));
		return iRet;
	}

	const bool bPrompt = !bForceStdin && PW_ISATTY(0);
	char szPw[pwhash::kPasswordMaxLen + 1];
	if (!ReadPassword(szPw, sizeof(szPw), bPrompt))
	{
		sodium_memzero(szPw, sizeof(szPw));
		return 2;
	}

	char szHash[crypto_pwhash_STRBYTES];
	const bool bHashed = pwhash::HashArgon2id(szPw, strlen(szPw), ullOps, uMemBytes, szHash);
	sodium_memzero(szPw, sizeof(szPw));
	if (!bHashed)
	{
		fprintf(stderr, "Fehler: Hash konnte nicht berechnet werden (zu wenig Speicher fuer --memlimit-mb %llu?).\n", ullMemMB);
		return 2;
	}

	// Hash, Login und Loeschcode enthalten keine Anfuehrungszeichen oder Backslashes (geprueft bzw. Base64)
	switch (eMode)
	{
		case EMode::SQL_INSERT:
		{
			// [G-11] Teil 3: nur der Hash in die Datenbank (social_id leer); bei 8-13 Ziffern zaehlen die letzten 7
			char szCode[dcode::kCodeLen + 1];
			if (c_pszDeleteCode)
				snprintf(szCode, sizeof(szCode), "%s", c_pszDeleteCode + strlen(c_pszDeleteCode) - dcode::kCodeLen);
			else
			{
				dcode::Generate(szCode, sizeof(szCode));
				fprintf(stderr, "Hinweis: Charakter-Loeschcode zufaellig (nur jetzt sichtbar, notieren): %s\n", szCode);
			}
			const std::string stCodeHash = dcode::Hash(stPepper, stLogin.c_str(), szCode);
			sodium_memzero(szCode, sizeof(szCode));
			if (stCodeHash.size() != dcode::kStoredLength)
			{
				fprintf(stderr, "Fehler: Loeschcode-Hash konnte nicht berechnet werden.\n");
				sodium_memzero(szHash, sizeof(szHash));
				return 2;
			}
			printf("INSERT INTO account (login, password, social_id, delete_code_hash, create_time, status) VALUES ('%s', '%s', '', '%s', NOW(), 'OK');\n",
					stLogin.c_str(), szHash, stCodeHash.c_str());
			break;
		}
		case EMode::SQL_UPDATE:
			printf("UPDATE account SET password='%s' WHERE login='%s';\n", szHash, stLogin.c_str());
			break;
		default:
			printf("%s\n", szHash);
			break;
	}

	sodium_memzero(szHash, sizeof(szHash));
	sodium_memzero(&stPepper[0], stPepper.size());
	return 0;
}
