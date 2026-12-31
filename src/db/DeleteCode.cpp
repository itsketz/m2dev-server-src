#include "stdafx.h"

#include <sodium.h>

#include "Config.h"
#include "DeleteCode.h"

// [G-11] Teil 3, siehe DeleteCode.h

namespace
{
	std::string s_stPepper;			// Schluessel (nie ausgeben)
	char s_szKeyId[dcode::kKeyIdBytes * 2 + 1] = "00000000";
}

namespace dcpw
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

		if (CConfig::instance().GetValue("DELETE_CODE_PEPPER", szPepper, sizeof(szPepper)))
			s_stPepper = szPepper;

		sodium_memzero(szPepper, sizeof(szPepper));
		dcode::KeyId(s_stPepper, s_szKeyId);

		if (s_stPepper.empty())
		{
			sys_err("SECURITY WARNING: DELETE_CODE_PEPPER is not set in db.txt - character delete codes are hashed without a server secret, a leaked account database allows guessing them offline (Documents/db.md, section 4b)");
			sys_log(0, "SECURITY WARNING: DELETE_CODE_PEPPER is not set in db.txt - character delete codes are hashed without a server secret, a leaked account database allows guessing them offline (Documents/db.md, section 4b)");
			return true;
		}

		if (s_stPepper.size() < dcode::kMinPepperLength)
		{
			sys_err("SECURITY WARNING: DELETE_CODE_PEPPER is shorter than %zu characters - use a random value, e.g. openssl rand -hex 32 (Documents/db.md, section 4b)", dcode::kMinPepperLength);
			sys_log(0, "SECURITY WARNING: DELETE_CODE_PEPPER is shorter than %zu characters - use a random value, e.g. openssl rand -hex 32 (Documents/db.md, section 4b)", dcode::kMinPepperLength);
		}

		// key id: same value must appear in the auth syslog and in pwhash --key-id (same pepper everywhere)
		sys_log(0, "[G-11] delete codes: HMAC-SHA-256 with DELETE_CODE_PEPPER (key id %s)", s_szKeyId);
		return true;
	}

	bool HasPepper()
	{
		return !s_stPepper.empty();
	}

	const char * KeyId()
	{
		return s_szKeyId;
	}

	dcode::EVerify Verify(DWORD dwAccountID, const char * c_pszStoredHash, const char * c_pszLegacy, const char * c_pszLogin,
			const char * c_pszInput, bool * pbUpgrade)
	{
		char szStoredId[dcode::kKeyIdBytes * 2 + 1] = {};
		const dcode::EVerify e = dcode::Verify(s_stPepper, s_szKeyId, c_pszStoredHash, c_pszLegacy, c_pszLogin, c_pszInput, pbUpgrade, szStoredId);

		if (e == dcode::EVerify::SERVER_ERROR)
		{
			if (szStoredId[0])
				sys_err("[G-11] account %u: delete code was hashed with another DELETE_CODE_PEPPER (key id %s, configured %s) - not checked",
						dwAccountID, szStoredId, s_szKeyId);
			else
				sys_err("[G-11] account %u: delete_code_hash has an unknown format (not checked)", dwAccountID);
		}

		return e;
	}

	std::string Hash(const char * c_pszLogin, const char * c_pszCode)
	{
		return dcode::Hash(s_stPepper, c_pszLogin, c_pszCode);
	}
}
