#include "stdafx.h"

#include <sodium.h>

#include "Config.h"
#include "SafeboxPassword.h"

// [G-11] siehe SafeboxPassword.h. Laeuft nur im Hauptthread von db.

namespace
{
	constexpr char kPrefix[] = "sb1$";
	constexpr size_t kPrefixLen = sizeof(kPrefix) - 1;
	constexpr size_t kKeyIdBytes = 4;
	constexpr size_t kSaltBytes = 16;
	constexpr size_t kMacBytes = crypto_auth_hmacsha256_BYTES;	// 32
	constexpr char kNoPepperId[] = "00000000";

	static_assert(kPrefixLen + kKeyIdBytes * 2 + 1 + kSaltBytes * 2 + 1 + kMacBytes * 2 == sbpw::kStoredLength, "format length");

	std::string s_stPepper;			// Schluessel (nie ausgeben)
	char s_szKeyId[kKeyIdBytes * 2 + 1] = "00000000";

	void ToHex(const unsigned char * p, size_t n, char * out)
	{
		static const char kHex[] = "0123456789abcdef";
		for (size_t i = 0; i < n; ++i)
		{
			out[i * 2] = kHex[p[i] >> 4];
			out[i * 2 + 1] = kHex[p[i] & 0x0f];
		}
		out[n * 2] = '\0';
	}

	bool FromHex(const char * c_psz, size_t nChars, unsigned char * out)
	{
		size_t nBin = 0;
		return sodium_hex2bin(out, nChars / 2, c_psz, nChars, NULL, &nBin, NULL) == 0 && nBin == nChars / 2;
	}

	// HMAC(Schluessel, "m2sb1" | account_id LE | Salz | Passwort)
	void Mac(const std::string & c_rstKey, DWORD dwAccountID, const unsigned char * pSalt, const char * c_pszPassword, unsigned char * pOut)
	{
		crypto_auth_hmacsha256_state st;
		crypto_auth_hmacsha256_init(&st, reinterpret_cast<const unsigned char *>(c_rstKey.data()), c_rstKey.size());

		static const unsigned char kDomain[] = { 'm', '2', 's', 'b', '1' };
		const unsigned char abAccount[4] = {
			(unsigned char) (dwAccountID & 0xff), (unsigned char) ((dwAccountID >> 8) & 0xff),
			(unsigned char) ((dwAccountID >> 16) & 0xff), (unsigned char) ((dwAccountID >> 24) & 0xff) };

		crypto_auth_hmacsha256_update(&st, kDomain, sizeof(kDomain));
		crypto_auth_hmacsha256_update(&st, abAccount, sizeof(abAccount));
		crypto_auth_hmacsha256_update(&st, pSalt, kSaltBytes);
		crypto_auth_hmacsha256_update(&st, reinterpret_cast<const unsigned char *>(c_pszPassword), strnlen(c_pszPassword, SAFEBOX_PASSWORD_MAX_LEN));
		crypto_auth_hmacsha256_final(&st, pOut);
		sodium_memzero(&st, sizeof(st));
	}

	// Klartext-Vergleich des Altbestands ohne fruehen Abbruch ([G-01]), exakt
	bool PlainEquals(const char * c_pszStored, const char * c_pszInput)
	{
		enum { CMP_LEN = 32 };

		const size_t lenStored = strnlen(c_pszStored, CMP_LEN);
		const size_t lenInput = strnlen(c_pszInput, CMP_LEN);

		if (lenStored >= CMP_LEN || lenInput >= CMP_LEN)
			return false;

		unsigned char diff = (unsigned char) (lenStored != lenInput);

		for (size_t i = 0; i < CMP_LEN; ++i)
		{
			const unsigned char a = i < lenStored ? (unsigned char) c_pszStored[i] : 0;
			const unsigned char b = i < lenInput ? (unsigned char) c_pszInput[i] : 0;
			diff |= (unsigned char) (a ^ b);
		}

		return diff == 0;
	}
}

namespace sbpw
{
	bool Init()
	{
		if (sodium_init() < 0)
		{
			sys_err("[G-11] libsodium could not be initialized");
			return false;
		}

		char szPepper[512] = {};
		s_stPepper.clear();

		if (CConfig::instance().GetValue("SAFEBOX_PASSWORD_PEPPER", szPepper, sizeof(szPepper)))
			s_stPepper = szPepper;

		sodium_memzero(szPepper, sizeof(szPepper));

		if (s_stPepper.empty())
		{
			strlcpy(s_szKeyId, kNoPepperId, sizeof(s_szKeyId));
			sys_err("SECURITY WARNING: SAFEBOX_PASSWORD_PEPPER is not set in db.txt - safebox passwords are hashed without a server secret, a leaked player database allows guessing them offline (Documents/db.md, section 4)");
			sys_log(0, "SECURITY WARNING: SAFEBOX_PASSWORD_PEPPER is not set in db.txt - safebox passwords are hashed without a server secret, a leaked player database allows guessing them offline (Documents/db.md, section 4)");
			return true;
		}

		if (s_stPepper.size() < kMinPepperLength)
		{
			sys_err("SECURITY WARNING: SAFEBOX_PASSWORD_PEPPER is shorter than %zu characters - use a random value, e.g. openssl rand -hex 32 (Documents/db.md, section 4)", kMinPepperLength);
			sys_log(0, "SECURITY WARNING: SAFEBOX_PASSWORD_PEPPER is shorter than %zu characters - use a random value, e.g. openssl rand -hex 32 (Documents/db.md, section 4)", kMinPepperLength);
		}

		unsigned char abId[crypto_auth_hmacsha256_BYTES];
		static const char kIdLabel[] = "m2sb key id";
		crypto_auth_hmacsha256_state st;
		crypto_auth_hmacsha256_init(&st, reinterpret_cast<const unsigned char *>(s_stPepper.data()), s_stPepper.size());
		crypto_auth_hmacsha256_update(&st, reinterpret_cast<const unsigned char *>(kIdLabel), sizeof(kIdLabel) - 1);
		crypto_auth_hmacsha256_final(&st, abId);
		ToHex(abId, kKeyIdBytes, s_szKeyId);

		// "00000000" ist fuer "ohne Pepper" reserviert (Wahrscheinlichkeit 2^-32)
		if (!strcmp(s_szKeyId, kNoPepperId))
			s_szKeyId[7] = '1';

		sys_log(0, "[G-11] safebox passwords: HMAC-SHA-256 with SAFEBOX_PASSWORD_PEPPER (key id %s)", s_szKeyId);
		return true;
	}

	bool HasPepper()
	{
		return !s_stPepper.empty();
	}

	EVerify Verify(const char * c_pszStored, DWORD dwAccountID, const char * c_pszInput, bool * pbUpgrade)
	{
		*pbUpgrade = false;

		if (!c_pszInput || strnlen(c_pszInput, SAFEBOX_PASSWORD_MAX_LEN + 1) > SAFEBOX_PASSWORD_MAX_LEN)
			return EVerify::MISMATCH;

		const char * c_pszStoredValue = (c_pszStored && *c_pszStored) ? c_pszStored : NULL;

		// leer/NULL: Standardpasswort, nichts gespeichert -> kein Upgrade (bleibt "ohne Passwort")
		if (!c_pszStoredValue)
			return PlainEquals(kDefaultPassword, c_pszInput) ? EVerify::MATCH : EVerify::MISMATCH;

		const size_t len = strnlen(c_pszStoredValue, kStoredLength + 1);

		// Altbestand: Klartext
		if (len <= SAFEBOX_PASSWORD_MAX_LEN)
		{
			if (!PlainEquals(c_pszStoredValue, c_pszInput))
				return EVerify::MISMATCH;

			*pbUpgrade = true;
			return EVerify::MATCH;
		}

		// sb1$<id>$<salt>$<mac>
		const char * p = c_pszStoredValue;
		if (len != kStoredLength || strncmp(p, kPrefix, kPrefixLen) || p[kPrefixLen + kKeyIdBytes * 2] != '$'
				|| p[kPrefixLen + kKeyIdBytes * 2 + 1 + kSaltBytes * 2] != '$')
		{
			sys_err("[G-11] account %u: safebox password column has an unknown format (not checked)", dwAccountID);
			return EVerify::SERVER_ERROR;
		}

		char szId[kKeyIdBytes * 2 + 1];
		memcpy(szId, p + kPrefixLen, kKeyIdBytes * 2);
		szId[kKeyIdBytes * 2] = '\0';

		const bool bNoPepper = !strcmp(szId, kNoPepperId);

		if (!bNoPepper && strcmp(szId, s_szKeyId))
		{
			sys_err("[G-11] account %u: safebox password was hashed with another SAFEBOX_PASSWORD_PEPPER (key id %s, configured %s) - not checked",
					dwAccountID, szId, s_szKeyId);
			return EVerify::SERVER_ERROR;
		}

		unsigned char abSalt[kSaltBytes];
		unsigned char abMac[kMacBytes];

		if (!FromHex(p + kPrefixLen + kKeyIdBytes * 2 + 1, kSaltBytes * 2, abSalt)
				|| !FromHex(p + kPrefixLen + kKeyIdBytes * 2 + 1 + kSaltBytes * 2 + 1, kMacBytes * 2, abMac))
		{
			sys_err("[G-11] account %u: safebox password column has an unknown format (not checked)", dwAccountID);
			return EVerify::SERVER_ERROR;
		}

		unsigned char abCalc[kMacBytes];
		Mac(bNoPepper ? std::string() : s_stPepper, dwAccountID, abSalt, c_pszInput, abCalc);

		const bool bMatch = sodium_memcmp(abCalc, abMac, kMacBytes) == 0;
		sodium_memzero(abCalc, sizeof(abCalc));

		if (!bMatch)
			return EVerify::MISMATCH;

		// ohne Pepper gespeichert, inzwischen ist einer gesetzt -> umstellen
		*pbUpgrade = bNoPepper && HasPepper();
		return EVerify::MATCH;
	}

	std::string Hash(DWORD dwAccountID, const char * c_pszPassword)
	{
		unsigned char abSalt[kSaltBytes];
		unsigned char abMac[kMacBytes];
		randombytes_buf(abSalt, sizeof(abSalt));
		Mac(s_stPepper, dwAccountID, abSalt, c_pszPassword, abMac);

		char szSalt[kSaltBytes * 2 + 1];
		char szMac[kMacBytes * 2 + 1];
		ToHex(abSalt, kSaltBytes, szSalt);
		ToHex(abMac, kMacBytes, szMac);
		sodium_memzero(abMac, sizeof(abMac));

		std::string st;
		st.reserve(kStoredLength);
		st += kPrefix;
		st += HasPepper() ? s_szKeyId : kNoPepperId;
		st += '$';
		st += szSalt;
		st += '$';
		st += szMac;
		return st;
	}
}
