// [F-05a] pwhash - Argon2id-Hash fuer account.password erzeugen (neue Konten, Passwort setzen).
//
// Das Passwort wird nie als Programmargument angenommen (stuende sonst in der Shell-Historie und
// in der Prozessliste), sondern von der Konsole ohne Echo (zweimal) oder aus stdin gelesen.
//
//   pwhash                         Hash ausgeben ($argon2id$...)
//   pwhash --sql <login> [--delete-code <ziffern>]
//                                  fertige INSERT-Zeile fuer die Tabelle account ausgeben
//   pwhash --update <login>        UPDATE-Zeile (neues Passwort fuer ein bestehendes Konto)
//   pwhash --confirm <login>       [F-05b] SQL zum Bestaetigen eines registrierten Kontos (status
//                                  UNCONF -> OK, offene Bestaetigungsmails 'cancelled'), kein Passwort
//   pwhash --verify                stdin: Zeile 1 gespeicherter Wert, Zeile 2 Passwort
//                                  (Exit 0 = passt, 1 = falsch, 2 = Fehler; auch Altformat PASSWORD())
//   --opslimit <n> --memlimit-mb <n>   Argon2id-Parameter (Standard 2 / 64 = wie die Auth)
//   --stdin                        Passwort aus stdin lesen, auch wenn stdin eine Konsole ist
//
// Ausgabe nur auf stdout, Hinweise auf stderr. Dokumentation: Documents/db.md Abschnitt 4.

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

#include <sodium.h>

#include "common/password_hash.h"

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
	enum class EMode { HASH, SQL_INSERT, SQL_UPDATE, VERIFY, CONFIRM } eMode = EMode::HASH;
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
			char szCode[16];
			if (c_pszDeleteCode)
				snprintf(szCode, sizeof(szCode), "%s", c_pszDeleteCode);
			else
			{
				snprintf(szCode, sizeof(szCode), "%07u", (unsigned) randombytes_uniform(10000000));
				fprintf(stderr, "Hinweis: Charakter-Loeschcode (social_id) zufaellig: %s\n", szCode);
			}
			printf("INSERT INTO account (login, password, social_id, create_time, status) VALUES ('%s', '%s', '%s', NOW(), 'OK');\n",
					stLogin.c_str(), szHash, szCode);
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
	return 0;
}
