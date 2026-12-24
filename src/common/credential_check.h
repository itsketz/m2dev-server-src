#pragma once

// [2d-05] Startwarnung bei schwachen oder ausgelieferten Zugangsdaten (game und db).
//
// Prueft die SQL-Passwoerter aus share/conf/game.txt bzw. db.txt und ADMINPAGE_PASSWORD und
// schreibt eine Warnung nach syserr UND syslog. Es wird NIE ein Passwort (auch nicht teilweise
// oder seine Laenge) ausgegeben. Der Vergleich mit dem im Repository m2dev-server ausgelieferten
// Beispielwert laeuft ueber SHA-256, im Code steht nur der Hash. Die Zugangsdaten selbst setzt
// der Betreiber (Documents/db.md Abschnitt 2); der Server startet trotz Warnung wie bisher.
//
// Benutzt libsodium (crypto_hash_sha256) - game und db linken "sodium".

#include <cstddef>
#include <cstring>
#include <string>

#include <sodium.h>

#include "libthecore/log.h"	// sys_err/sys_log

namespace credcheck
{
	// SHA-256 (hex) des Beispiel-SQL-Passworts in m2dev-server share/conf/game.txt
	// (ACCOUNT_SQL/PLAYER_SQL/COMMON_SQL/LOG_SQL) und db.txt (SQL_ACCOUNT/SQL_PLAYER/
	// SQL_COMMON/SQL_HOTBACKUP), Stand main baece27 = ki 7c51aee (alle acht Eintraege gleich).
	inline constexpr char kShippedSqlPasswordSha256[] =
		"568c7a192e910aba11c23a3d6ce54b6a29e4d48b13a8cc04edeb8d3f4bce707e";

	// SHA-256 (hex) des Beispielwerts von ADMINPAGE_PASSWORD in m2dev-server share/conf/game.txt.
	inline constexpr char kShippedAdminPagePasswordSha256[] =
		"a9c38ffb795c8a22b9997551011403e17b18f43259ce62436db853e10795c8c8";

	inline constexpr std::size_t kMinSqlPasswordLength = 12;

	inline std::string Sha256Hex(const char* c_pszText)
	{
		static const char kHex[] = "0123456789abcdef";
		unsigned char digest[crypto_hash_sha256_BYTES];

		if (sodium_init() < 0)
			return std::string();

		crypto_hash_sha256(digest, reinterpret_cast<const unsigned char*>(c_pszText), std::strlen(c_pszText));

		std::string stHex;
		stHex.reserve(sizeof(digest) * 2);
		for (unsigned char c : digest)
		{
			stHex += kHex[c >> 4];
			stHex += kHex[c & 0x0f];
		}

		sodium_memzero(digest, sizeof(digest));
		return stHex;
	}

	inline bool EqualsShipped(const char* c_pszPassword, const char* c_pszShippedSha256)
	{
		return Sha256Hex(c_pszPassword) == c_pszShippedSha256;
	}

	// c_pszWhat: Name des Konfigurationseintrags (z. B. "PLAYER_SQL"); c_pszUser darf leer sein.
	// Rueckgabe true, wenn gewarnt wurde.
	inline bool WarnSqlCredentials(const char* c_pszWhat, const char* c_pszUser, const char* c_pszPassword)
	{
		const char* c_pszUserSafe = c_pszUser ? c_pszUser : "";
		const char* c_pszPasswordSafe = c_pszPassword ? c_pszPassword : "";
		std::string stReasons;

		auto add = [&stReasons](const char* c_pszReason)
		{
			if (!stReasons.empty())
				stReasons += ", ";
			stReasons += c_pszReason;
		};

		if (!*c_pszPasswordSafe)
			add("empty");
		else
		{
			if (std::strlen(c_pszPasswordSafe) < kMinSqlPasswordLength)
				add("shorter than 12 characters");

			if (!std::strcmp(c_pszPasswordSafe, c_pszUserSafe))
				add("equal to the user name");

			if (EqualsShipped(c_pszPasswordSafe, kShippedSqlPasswordSha256))
				add("equal to the example value shipped in share/conf");
		}

		bool bWarned = false;

		if (!stReasons.empty())
		{
			sys_err("SECURITY WARNING: %s: SQL password is %s - set your own password (Documents/db.md, section 2)",
				c_pszWhat, stReasons.c_str());
			sys_log(0, "SECURITY WARNING: %s: SQL password is %s - set your own password (Documents/db.md, section 2)",
				c_pszWhat, stReasons.c_str());
			bWarned = true;
		}

		if (!std::strcmp(c_pszUserSafe, "root"))
		{
			sys_err("SECURITY WARNING: %s: SQL user is root - use a user with rights on the game databases only (Documents/db.md, section 2)",
				c_pszWhat);
			sys_log(0, "SECURITY WARNING: %s: SQL user is root - use a user with rights on the game databases only (Documents/db.md, section 2)",
				c_pszWhat);
			bWarned = true;
		}

		return bWarned;
	}
}
