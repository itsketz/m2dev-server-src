#pragma once

// [G-11] Teil 3 - Charakter-Loeschcode gehasht (account.delete_code_hash) statt im Klartext (social_id).
//
// Verfahren (gleich in db, Auth-Registrierung, pwhash und Website/PHP):
//     MAC = HMAC-SHA-256(Schluessel = DELETE_CODE_PEPPER,
//                        "m2dc1" | 0x00 | login (klein) | 0x00 | Salz (16 Byte) | Code (7 ASCII-Ziffern))
//     gespeichert: "dc1$<Schluessel-ID 8 hex>$<Salz 32 hex>$<MAC 64 hex>"  (110 Zeichen, ascii)
//     Schluessel-ID = erste 4 Byte von HMAC(Pepper, "m2dc key id") als hex; "00000000" = ohne Pepper.
// PHP: hash_hmac('sha256', "m2dc1\0" . strtolower($login) . "\0" . $salt . $code, $pepper, true).
// Testvektor: tests/unit/test_delete_code.cpp und Website tests/dc_vector.php (gleiche Werte).
//
// Gebunden an den Login-Namen (nicht an account.id): Registrierung (Auth, Website) und pwhash --sql
// kennen die id vor dem INSERT nicht; der Login ist eindeutig und wird nie geaendert.
// Warum HMAC statt Argon2id und warum ein eigener Pepper: Documents/db.md Abschnitt 4b.
// Nichts hier schreibt Codes, Hashes oder den Pepper in ein Log.

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>

#include <sodium.h>

namespace dcode
{
	inline constexpr size_t kCodeLen = 7;
	inline constexpr size_t kKeyIdBytes = 4;
	inline constexpr size_t kSaltBytes = 16;
	inline constexpr size_t kMacBytes = crypto_auth_hmacsha256_BYTES;	// 32
	inline constexpr char kPrefix[] = "dc1$";
	inline constexpr size_t kPrefixLen = sizeof(kPrefix) - 1;
	inline constexpr size_t kStoredLength = kPrefixLen + kKeyIdBytes * 2 + 1 + kSaltBytes * 2 + 1 + kMacBytes * 2;	// 110
	inline constexpr size_t kMinColumnWidth = kStoredLength;	// Migration g11c: varchar(128)
	inline constexpr size_t kMinPepperLength = 32;				// Empfehlung: openssl rand -hex 32
	inline constexpr char kNoPepperId[] = "00000000";

	static_assert(kStoredLength == 110, "format length");

	enum class EVerify
	{
		MATCH,			// richtig
		MISMATCH,		// falsch oder kein Code gesetzt (zaehlt als Fehlversuch, wie bisher)
		SERVER_ERROR,	// nicht pruefbar (anderer Pepper, unbekanntes Format) - zaehlt nicht
	};

	namespace detail
	{
		inline void ToHex(const unsigned char * p, size_t n, char * out)
		{
			static const char kHex[] = "0123456789abcdef";
			for (size_t i = 0; i < n; ++i)
			{
				out[i * 2] = kHex[p[i] >> 4];
				out[i * 2 + 1] = kHex[p[i] & 0x0f];
			}
			out[n * 2] = '\0';
		}

		inline bool FromHex(const char * c_psz, size_t nChars, unsigned char * out)
		{
			for (size_t i = 0; i < nChars; ++i)
			{
				const char c = c_psz[i];
				if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f')))
					return false;
			}
			size_t nBin = 0;
			return sodium_hex2bin(out, nChars / 2, c_psz, nChars, NULL, &nBin, NULL) == 0 && nBin == nChars / 2;
		}

		inline std::string LowerLogin(const char * c_pszLogin)
		{
			std::string st;
			for (const char * p = c_pszLogin ? c_pszLogin : ""; *p && st.size() < 64; ++p)
				st += (*p >= 'A' && *p <= 'Z') ? (char) (*p - 'A' + 'a') : *p;
			return st;
		}
	}

	// genau 7 ASCII-Ziffern
	inline bool IsValidCode(const char * c_pszCode)
	{
		if (!c_pszCode)
			return false;
		for (size_t i = 0; i < kCodeLen; ++i)
			if (c_pszCode[i] < '0' || c_pszCode[i] > '9')
				return false;
		return c_pszCode[kCodeLen] == '\0';
	}

	// zufaelliger 7-stelliger Code (mit fuehrenden Nullen), szOut mindestens 8 Byte
	inline void Generate(char * szOut, size_t uSize)
	{
		snprintf(szOut, uSize, "%07u", (unsigned) randombytes_uniform(10000000));
	}

	// Schluessel-ID des Peppers ("00000000" = ohne Pepper), szOut mindestens 9 Byte
	inline void KeyId(const std::string & c_rstPepper, char * szOut)
	{
		if (c_rstPepper.empty())
		{
			memcpy(szOut, kNoPepperId, sizeof(kNoPepperId));
			return;
		}
		unsigned char abId[crypto_auth_hmacsha256_BYTES];
		static const char kIdLabel[] = "m2dc key id";
		crypto_auth_hmacsha256_state st;
		crypto_auth_hmacsha256_init(&st, reinterpret_cast<const unsigned char *>(c_rstPepper.data()), c_rstPepper.size());
		crypto_auth_hmacsha256_update(&st, reinterpret_cast<const unsigned char *>(kIdLabel), sizeof(kIdLabel) - 1);
		crypto_auth_hmacsha256_final(&st, abId);
		sodium_memzero(&st, sizeof(st));
		detail::ToHex(abId, kKeyIdBytes, szOut);
		if (!strcmp(szOut, kNoPepperId))	// reserviert fuer "ohne Pepper" (Wahrscheinlichkeit 2^-32)
			szOut[7] = '1';
	}

	// MAC ueber "m2dc1" 0 login 0 Salz Code
	inline void Mac(const std::string & c_rstKey, const char * c_pszLogin, const unsigned char * pSalt, const char * c_pszCode, unsigned char * pOut)
	{
		const std::string stLogin = detail::LowerLogin(c_pszLogin);
		static const unsigned char kDomain[] = { 'm', '2', 'd', 'c', '1', 0 };
		static const unsigned char kZero = 0;

		crypto_auth_hmacsha256_state st;
		crypto_auth_hmacsha256_init(&st, reinterpret_cast<const unsigned char *>(c_rstKey.data()), c_rstKey.size());
		crypto_auth_hmacsha256_update(&st, kDomain, sizeof(kDomain));
		crypto_auth_hmacsha256_update(&st, reinterpret_cast<const unsigned char *>(stLogin.data()), stLogin.size());
		crypto_auth_hmacsha256_update(&st, &kZero, 1);
		crypto_auth_hmacsha256_update(&st, pSalt, kSaltBytes);
		crypto_auth_hmacsha256_update(&st, reinterpret_cast<const unsigned char *>(c_pszCode), kCodeLen);
		crypto_auth_hmacsha256_final(&st, pOut);
		sodium_memzero(&st, sizeof(st));
	}

	// gespeicherter Wert mit festem Salz (nur fuer Testvektoren); leer, wenn der Code ungueltig ist
	inline std::string HashWithSalt(const std::string & c_rstPepper, const char * c_pszLogin, const char * c_pszCode, const unsigned char * pSalt)
	{
		if (!IsValidCode(c_pszCode))
			return std::string();

		unsigned char abMac[kMacBytes];
		Mac(c_rstPepper, c_pszLogin, pSalt, c_pszCode, abMac);

		char szId[kKeyIdBytes * 2 + 1];
		char szSalt[kSaltBytes * 2 + 1];
		char szMac[kMacBytes * 2 + 1];
		KeyId(c_rstPepper, szId);
		detail::ToHex(pSalt, kSaltBytes, szSalt);
		detail::ToHex(abMac, kMacBytes, szMac);
		sodium_memzero(abMac, sizeof(abMac));

		std::string st;
		st.reserve(kStoredLength);
		st += kPrefix;
		st += szId;
		st += '$';
		st += szSalt;
		st += '$';
		st += szMac;
		sodium_memzero(szMac, sizeof(szMac));
		return st;
	}

	// neuer gespeicherter Wert (zufaelliges Salz); leer bei ungueltigem Code
	inline std::string Hash(const std::string & c_rstPepper, const char * c_pszLogin, const char * c_pszCode)
	{
		unsigned char abSalt[kSaltBytes];
		randombytes_buf(abSalt, sizeof(abSalt));
		return HashWithSalt(c_rstPepper, c_pszLogin, c_pszCode, abSalt);
	}

	// Prueft die Eingabe (erste 7 Zeichen von c_pszInput, Rest muss leer sein) gegen
	//   c_pszStoredHash  account.delete_code_hash (NULL/leer = noch nicht umgestellt)
	//   c_pszLegacy      account.social_id (Altbestand: letzte 7 Ziffern = Code, Klartext)
	// *pbUpgrade = true: richtig, aber Klartext oder ohne Pepper gespeichert -> neu hashen.
	// pszStoredKeyId (optional, 9 Byte): Schluessel-ID des gespeicherten Hashes (fuer Meldungen).
	inline EVerify Verify(const std::string & c_rstPepper, const char * c_pszConfiguredKeyId, const char * c_pszStoredHash,
			const char * c_pszLegacy, const char * c_pszLogin, const char * c_pszInput, bool * pbUpgrade, char * pszStoredKeyId = nullptr)
	{
		*pbUpgrade = false;
		if (pszStoredKeyId)
			pszStoredKeyId[0] = '\0';

		char szInput[kCodeLen + 1] = {};
		bool bInputOk = c_pszInput && strnlen(c_pszInput, kCodeLen + 1) == kCodeLen;
		if (bInputOk)
		{
			memcpy(szInput, c_pszInput, kCodeLen);
			bInputOk = IsValidCode(szInput);
		}

		if (c_pszStoredHash && *c_pszStoredHash)
		{
			const char * p = c_pszStoredHash;
			const size_t len = strnlen(p, kStoredLength + 1);

			if (len != kStoredLength || strncmp(p, kPrefix, kPrefixLen) || p[kPrefixLen + kKeyIdBytes * 2] != '$'
					|| p[kPrefixLen + kKeyIdBytes * 2 + 1 + kSaltBytes * 2] != '$')
				return EVerify::SERVER_ERROR;

			char szId[kKeyIdBytes * 2 + 1];
			memcpy(szId, p + kPrefixLen, kKeyIdBytes * 2);
			szId[kKeyIdBytes * 2] = '\0';
			if (pszStoredKeyId)
				memcpy(pszStoredKeyId, szId, sizeof(szId));

			const bool bNoPepper = !strcmp(szId, kNoPepperId);
			if (!bNoPepper && strcmp(szId, c_pszConfiguredKeyId))
				return EVerify::SERVER_ERROR;

			unsigned char abSalt[kSaltBytes];
			unsigned char abMac[kMacBytes];
			if (!detail::FromHex(p + kPrefixLen + kKeyIdBytes * 2 + 1, kSaltBytes * 2, abSalt)
					|| !detail::FromHex(p + kPrefixLen + kKeyIdBytes * 2 + 1 + kSaltBytes * 2 + 1, kMacBytes * 2, abMac))
				return EVerify::SERVER_ERROR;

			if (!bInputOk)
				return EVerify::MISMATCH;

			unsigned char abCalc[kMacBytes];
			Mac(bNoPepper ? std::string() : c_rstPepper, c_pszLogin, abSalt, szInput, abCalc);
			const bool bMatch = sodium_memcmp(abCalc, abMac, kMacBytes) == 0;
			sodium_memzero(abCalc, sizeof(abCalc));
			sodium_memzero(szInput, sizeof(szInput));

			if (!bMatch)
				return EVerify::MISMATCH;

			*pbUpgrade = bNoPepper && !c_rstPepper.empty();
			return EVerify::MATCH;
		}

		// Altbestand: letzte 7 Zeichen von social_id, Vergleich ohne fruehen Abbruch
		const size_t lenLegacy = c_pszLegacy ? strnlen(c_pszLegacy, 64) : 0;
		if (lenLegacy < kCodeLen || !bInputOk)
		{
			sodium_memzero(szInput, sizeof(szInput));
			return EVerify::MISMATCH;
		}

		const bool bMatch = sodium_memcmp(c_pszLegacy + lenLegacy - kCodeLen, szInput, kCodeLen) == 0;
		sodium_memzero(szInput, sizeof(szInput));
		if (!bMatch)
			return EVerify::MISMATCH;

		*pbUpgrade = true;
		return EVerify::MATCH;
	}
}
