#pragma once

// [F-03] SQL-Zeilen aus share/conf/db.txt (SQL_ACCOUNT/SQL_PLAYER/SQL_COMMON/SQL_HOTBACKUP) und
// share/conf/game.txt (ACCOUNT_SQL/PLAYER_SQL/COMMON_SQL/LOG_SQL) laengengeprueft zerlegen.
//
// Vorher: db las die Zeilen mit sscanf("%s %s %s %s %d") ohne Feldbreite in 64-Byte-Puffer
// (Stapelueberlauf ab 64 Zeichen je Feld, fehlende Felder blieben uninitialisiert); game kuerzte
// still auf 63 Zeichen, der Rest des Feldes rutschte ins naechste Feld (falsches Passwort,
// falscher Datenbankname, Port 0). Jetzt: std::string je Feld, feste Hoechstlaengen, ein zu
// langes oder fehlendes Feld ist ein Startfehler mit Meldung, die nur den Namen des Feldes nennt.
// Es wird NIE ein Wert (Host, Benutzer, Passwort, Datenbank) ausgegeben.
//
// Hoechstlaengen (Zeichen = Bytes, die Zugangsdaten sind ASCII):
//   Host 255     - MariaDB mysql.global_priv.Host char(255)
//   Benutzer 128 - MariaDB 10.11 mysql.global_priv.User char(128)
//   Datenbank 64 - MariaDB-Grenze fuer Datenbanknamen
//   Passwort 255 - von uns gewaehlte Grenze (MariaDB nennt fuer mysql_native_password keine)
// Die ganze Zeile darf bis kMaxLineLength Zeichen lang sein (db: Config.cpp, game: config.cpp).

#include <cstddef>
#include <cstdlib>
#include <cerrno>
#include <string>

namespace sqlcfg
{
	inline constexpr std::size_t kMaxHostLength = 255;
	inline constexpr std::size_t kMaxUserLength = 128;
	inline constexpr std::size_t kMaxPasswordLength = 255;
	inline constexpr std::size_t kMaxDbNameLength = 64;
	inline constexpr std::size_t kMaxLineLength = 1023;	// Puffer 1024 inkl. '\0'

	// Reihenfolge der Felder: db.txt "host db user password [port]", game.txt "host user password db [port]".
	enum class EOrder { DB_TXT, GAME_TXT };

	struct SSqlLine
	{
		std::string stHost, stDB, stUser, stPassword;
		int iPort = 0;	// 0 = Standardport des Connectors (wie bisher bei fehlendem Port in game.txt)
	};

	inline bool IsBlank(char c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n'; }

	// Naechstes Feld. bQuotes: "..." fasst wie game one_argument zusammen (Anfuehrungszeichen entfallen).
	inline bool NextToken(const char*& p, std::string& stOut, bool bQuotes)
	{
		stOut.clear();
		while (*p && IsBlank(*p))
			++p;
		if (!*p)
			return false;

		bool bInQuote = false;
		while (*p)
		{
			if (bQuotes && *p == '"')
			{
				bInQuote = !bInQuote;
				++p;
				continue;
			}
			if (!bInQuote && IsBlank(*p))
				break;
			stOut += *p++;
		}
		return true;
	}

	// Zerlegt c_pszLine. Bei Fehler: false, stError nennt das Feld (nie den Wert).
	inline bool Parse(const char* c_pszLine, EOrder eOrder, SSqlLine& out, std::string& stError)
	{
		out = SSqlLine();
		stError.clear();

		if (!c_pszLine)
		{
			stError = "leer";
			return false;
		}

		struct SField { std::string* pst; const char* c_pszName; std::size_t nMax; };
		const SField fHost{ &out.stHost, "Host", kMaxHostLength };
		const SField fDB{ &out.stDB, "Datenbank", kMaxDbNameLength };
		const SField fUser{ &out.stUser, "Benutzer", kMaxUserLength };
		const SField fPassword{ &out.stPassword, "Passwort", kMaxPasswordLength };
		const SField aDbTxt[4] = { fHost, fDB, fUser, fPassword };
		const SField aGameTxt[4] = { fHost, fUser, fPassword, fDB };
		const SField* aFields = eOrder == EOrder::DB_TXT ? aDbTxt : aGameTxt;
		const bool bQuotes = eOrder == EOrder::GAME_TXT;
		const char* p = c_pszLine;

		for (int i = 0; i < 4; ++i)
		{
			const SField& f = aFields[i];
			if (!NextToken(p, *f.pst, bQuotes) || f.pst->empty())
			{
				stError = std::string("Feld ") + f.c_pszName + " fehlt";
				return false;
			}
			if (f.pst->size() > f.nMax)
			{
				stError = std::string("Feld ") + f.c_pszName + " zu lang (hoechstens " + std::to_string(f.nMax) + " Zeichen)";
				return false;
			}
		}

		std::string stPort;
		if (NextToken(p, stPort, bQuotes))
		{
			char* pEnd = nullptr;
			errno = 0;
			const long lPort = std::strtol(stPort.c_str(), &pEnd, 10);
			if (stPort.empty() || errno != 0 || !pEnd || *pEnd != '\0' || lPort < 0 || lPort > 65535)
			{
				stError = "Feld Port ungueltig (0-65535)";
				return false;
			}
			out.iPort = static_cast<int>(lPort);

			std::string stExtra;
			if (NextToken(p, stExtra, bQuotes))
			{
				stError = "zu viele Felder (Leerzeichen im Passwort?)";
				return false;
			}
		}

		return true;
	}
}
