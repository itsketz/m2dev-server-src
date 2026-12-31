#pragma once

// [G-11] Teil 3 - Charakter-Loeschcode in db pruefen (account.delete_code_hash, Altbestand social_id).
// Format und Begruendung: common/delete_code.h, Documents/db.md Abschnitt 4b.
// Pepper: db.txt DELETE_CODE_PEPPER (gleicher Wert in game.txt der Auth, in der Website-Konfiguration
// und fuer pwhash). Laeuft nur im Hauptthread von db. Nichts hier schreibt Codes, Hashes oder den
// Pepper in ein Log.

#include <string>

#include "common/delete_code.h"

namespace dcpw
{
	// Liest DELETE_CODE_PEPPER aus db.txt, Warnung wenn leer/kurz. false = libsodium fehlt.
	bool Init();

	bool HasPepper();
	const char * KeyId();	// "00000000" = ohne Pepper

	// c_pszStoredHash = delete_code_hash, c_pszLegacy = social_id (beide NULL erlaubt)
	dcode::EVerify Verify(DWORD dwAccountID, const char * c_pszStoredHash, const char * c_pszLegacy, const char * c_pszLogin,
			const char * c_pszInput, bool * pbUpgrade);

	// neuer gespeicherter Wert mit aktuellem Pepper; leer bei ungueltigem Code
	std::string Hash(const char * c_pszLogin, const char * c_pszCode);
}
