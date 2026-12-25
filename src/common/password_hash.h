#pragma once

// [F-05a] Passwort-Hashes der Spielerkonten (account.password).
//
// Formate in account.password:
//   - "$argon2id$v=19$m=<KiB>,t=<ops>,p=1$<salt>$<hash>"  aktuelles Format (libsodium
//     crypto_pwhash_str, Argon2id, Salz und Parameter stehen im String). Gleiches Format wie
//     PHP password_hash(..., PASSWORD_ARGON2ID) - fuer eine spaetere Website.
//   - "$argon2i$..."  wird ebenfalls geprueft (libsodium kann es), beim Login auf Argon2id umgestellt.
//   - "*" + 40 Hex-Zeichen  Altformat von MySQL/MariaDB PASSWORD() = "*" + HEX(SHA1(SHA1(pw))).
//     Wird nur noch lokal nachgerechnet (kein PASSWORD() in SQL mehr) und beim ersten
//     erfolgreichen Login auf Argon2id umgestellt.
//
// Alles hier ist ohne globalen Zustand und thread-sicher (Worker-Threads der Auth, Werkzeug pwhash).
// libsodium muss vorher initialisiert sein (sodium_init, macht der Server beim Start; Werkzeug selbst).

#include <cstddef>
#include <cstdint>
#include <cstring>

#include <sodium.h>

namespace pwhash
{
	// Grenzen und Standardwerte der Argon2id-Parameter (CONFIG-Schluessel AUTH_PASSWORD_*,
	// Werkzeug pwhash --opslimit/--memlimit-mb). Standard = libsodium INTERACTIVE
	// (crypto_pwhash_OPSLIMIT_INTERACTIVE = 2, crypto_pwhash_MEMLIMIT_INTERACTIVE = 64 MiB).
	inline constexpr unsigned long long kDefaultOpsLimit = 2;
	inline constexpr unsigned long long kMinOpsLimit = 1;
	inline constexpr unsigned long long kMaxOpsLimit = 10;
	inline constexpr std::size_t kDefaultMemLimitMB = 64;
	inline constexpr std::size_t kMinMemLimitMB = 8;
	inline constexpr std::size_t kMaxMemLimitMB = 1024;

	// Feldgroessen wie common/length.h (PASSWD_MAX_LEN, LOGIN_MAX_LEN); hier
	// eigens, damit das Werkzeug pwhash length.h (braucht libthecore-Typen) nicht einbinden muss.
	// auth_password.cpp prueft die Gleichheit per static_assert.
	inline constexpr std::size_t kPasswordMaxLen = 16;
	inline constexpr std::size_t kLoginMaxLen = 30;

	// Laenge des Altformats "*" + 40 Hex
	inline constexpr std::size_t kLegacyLength = 41;

	// Mindestbreite der Spalte account.password fuer Argon2id-Strings (crypto_pwhash_STRBYTES - 1
	// = 127 ist die Obergrenze von libsodium; Migration f05a setzt varchar(255)).
	inline constexpr std::size_t kMinColumnWidth = crypto_pwhash_STRBYTES - 1;

	enum class EFormat
	{
		ARGON2ID,
		ARGON2I,
		LEGACY_MYSQL,
		UNKNOWN,	// leer oder nicht erkannt -> Login abgelehnt
	};

	inline bool IsHexDigit(char c)
	{
		return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F');
	}

	inline EFormat DetectFormat(const char* c_pszStored)
	{
		if (!c_pszStored)
			return EFormat::UNKNOWN;

		if (strncmp(c_pszStored, "$argon2id$", 10) == 0)
			return EFormat::ARGON2ID;

		if (strncmp(c_pszStored, "$argon2i$", 9) == 0)
			return EFormat::ARGON2I;

		if (c_pszStored[0] == '*' && strlen(c_pszStored) == kLegacyLength)
		{
			for (std::size_t i = 1; i < kLegacyLength; ++i)
				if (!IsHexDigit(c_pszStored[i]))
					return EFormat::UNKNOWN;
			return EFormat::LEGACY_MYSQL;
		}

		return EFormat::UNKNOWN;
	}

	// ---- SHA-1 (FIPS 180-4), nur fuer das Altformat; libsodium enthaelt kein SHA-1 ----
	struct SSha1
	{
		uint32_t h[5];
		uint64_t qwBits;
		unsigned char abBlock[64];
		std::size_t uFill;
	};

	inline uint32_t Sha1Rol(uint32_t v, int n) { return (v << n) | (v >> (32 - n)); }

	inline void Sha1Block(SSha1& s, const unsigned char* p)
	{
		uint32_t w[80];
		for (int i = 0; i < 16; ++i)
			w[i] = (uint32_t) p[i * 4] << 24 | (uint32_t) p[i * 4 + 1] << 16 | (uint32_t) p[i * 4 + 2] << 8 | (uint32_t) p[i * 4 + 3];
		for (int i = 16; i < 80; ++i)
			w[i] = Sha1Rol(w[i - 3] ^ w[i - 8] ^ w[i - 14] ^ w[i - 16], 1);

		uint32_t a = s.h[0], b = s.h[1], c = s.h[2], d = s.h[3], e = s.h[4];
		for (int i = 0; i < 80; ++i)
		{
			uint32_t f, k;
			if (i < 20)			{ f = (b & c) | (~b & d);			k = 0x5A827999; }
			else if (i < 40)	{ f = b ^ c ^ d;					k = 0x6ED9EBA1; }
			else if (i < 60)	{ f = (b & c) | (b & d) | (c & d);	k = 0x8F1BBCDC; }
			else				{ f = b ^ c ^ d;					k = 0xCA62C1D6; }
			uint32_t t = Sha1Rol(a, 5) + f + e + k + w[i];
			e = d; d = c; c = Sha1Rol(b, 30); b = a; a = t;
		}
		s.h[0] += a; s.h[1] += b; s.h[2] += c; s.h[3] += d; s.h[4] += e;
		sodium_memzero(w, sizeof(w));
	}

	inline void Sha1(const void* pvData, std::size_t uLen, unsigned char abOut[20])
	{
		SSha1 s;
		s.h[0] = 0x67452301; s.h[1] = 0xEFCDAB89; s.h[2] = 0x98BADCFE; s.h[3] = 0x10325476; s.h[4] = 0xC3D2E1F0;
		s.qwBits = (uint64_t) uLen * 8;
		s.uFill = 0;

		const unsigned char* p = (const unsigned char*) pvData;
		while (uLen >= 64)
		{
			Sha1Block(s, p);
			p += 64;
			uLen -= 64;
		}

		memcpy(s.abBlock, p, uLen);
		s.uFill = uLen;
		s.abBlock[s.uFill++] = 0x80;
		if (s.uFill > 56)
		{
			memset(s.abBlock + s.uFill, 0, 64 - s.uFill);
			Sha1Block(s, s.abBlock);
			s.uFill = 0;
		}
		memset(s.abBlock + s.uFill, 0, 56 - s.uFill);
		for (int i = 0; i < 8; ++i)
			s.abBlock[56 + i] = (unsigned char) (s.qwBits >> (56 - 8 * i));
		Sha1Block(s, s.abBlock);

		for (int i = 0; i < 5; ++i)
		{
			abOut[i * 4] = (unsigned char) (s.h[i] >> 24);
			abOut[i * 4 + 1] = (unsigned char) (s.h[i] >> 16);
			abOut[i * 4 + 2] = (unsigned char) (s.h[i] >> 8);
			abOut[i * 4 + 3] = (unsigned char) s.h[i];
		}
		sodium_memzero(&s, sizeof(s));
	}

	// MySQL/MariaDB PASSWORD() (mysql_native_password): "*" + HEX(SHA1(SHA1(pw))), Grossbuchstaben.
	// szOut: mindestens kLegacyLength + 1 Byte.
	inline void LegacyMySQLPassword(const char* c_pszPassword, std::size_t uLen, char* szOut)
	{
		static const char kHex[] = "0123456789ABCDEF";
		unsigned char abStage1[20], abStage2[20];

		Sha1(c_pszPassword, uLen, abStage1);
		Sha1(abStage1, sizeof(abStage1), abStage2);

		szOut[0] = '*';
		for (int i = 0; i < 20; ++i)
		{
			szOut[1 + i * 2] = kHex[abStage2[i] >> 4];
			szOut[2 + i * 2] = kHex[abStage2[i] & 0x0F];
		}
		szOut[kLegacyLength] = '\0';

		sodium_memzero(abStage1, sizeof(abStage1));
		sodium_memzero(abStage2, sizeof(abStage2));
	}

	// Altformat pruefen, Vergleich in konstanter Zeit (sodium_memcmp); gespeicherte Hex-Ziffern
	// werden vorher auf Grossbuchstaben gebracht (PASSWORD() liefert Grossbuchstaben).
	inline bool VerifyLegacyMySQL(const char* c_pszStored, const char* c_pszPassword, std::size_t uLen)
	{
		if (DetectFormat(c_pszStored) != EFormat::LEGACY_MYSQL)
			return false;

		char szStored[kLegacyLength + 1];
		char szComputed[kLegacyLength + 1];
		for (std::size_t i = 0; i < kLegacyLength; ++i)
		{
			char c = c_pszStored[i];
			szStored[i] = (c >= 'a' && c <= 'f') ? (char) (c - 'a' + 'A') : c;
		}
		szStored[kLegacyLength] = '\0';

		LegacyMySQLPassword(c_pszPassword, uLen, szComputed);
		bool bOk = sodium_memcmp(szStored, szComputed, kLegacyLength) == 0;

		sodium_memzero(szComputed, sizeof(szComputed));
		sodium_memzero(szStored, sizeof(szStored));
		return bOk;
	}

	// Neuer Argon2id-String (crypto_pwhash_str_alg). szOut: crypto_pwhash_STRBYTES Byte.
	// false: zu wenig Speicher o. Ae. (libsodium-Fehler).
	inline bool HashArgon2id(const char* c_pszPassword, std::size_t uLen, unsigned long long ullOps, std::size_t uMemBytes, char* szOut)
	{
		return crypto_pwhash_str_alg(szOut, c_pszPassword, uLen, ullOps, uMemBytes, crypto_pwhash_ALG_ARGON2ID13) == 0;
	}

	enum class EVerify
	{
		OK,				// Passwort richtig, Hash passt zu den aktuellen Parametern
		OK_REHASH,		// Passwort richtig, Hash soll neu berechnet werden (Altformat, Argon2i, andere Parameter)
		WRONG,			// Passwort falsch
		UNSUPPORTED,	// gespeicherter Wert in keinem bekannten Format
	};

	inline EVerify Verify(const char* c_pszStored, const char* c_pszPassword, std::size_t uLen, unsigned long long ullOps, std::size_t uMemBytes)
	{
		switch (DetectFormat(c_pszStored))
		{
			case EFormat::ARGON2ID:
				if (crypto_pwhash_str_verify(c_pszStored, c_pszPassword, uLen) != 0)
					return EVerify::WRONG;
				return crypto_pwhash_str_needs_rehash(c_pszStored, ullOps, uMemBytes) == 0 ? EVerify::OK : EVerify::OK_REHASH;

			case EFormat::ARGON2I:
				if (crypto_pwhash_str_verify(c_pszStored, c_pszPassword, uLen) != 0)
					return EVerify::WRONG;
				return EVerify::OK_REHASH;

			case EFormat::LEGACY_MYSQL:
				return VerifyLegacyMySQL(c_pszStored, c_pszPassword, uLen) ? EVerify::OK_REHASH : EVerify::WRONG;

			case EFormat::UNKNOWN:
			default:
				return EVerify::UNSUPPORTED;
		}
	}

	inline const char* FormatName(EFormat e)
	{
		switch (e)
		{
			case EFormat::ARGON2ID:		return "argon2id";
			case EFormat::ARGON2I:		return "argon2i";
			case EFormat::LEGACY_MYSQL:	return "legacy-mysql";
			default:					return "unknown";
		}
	}
}
