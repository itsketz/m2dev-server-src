#pragma once

// [F-05b] Registrierung im Client (nur Auth-Server).
//
// Ablauf (alles im Hauptthread ausser dem Hashen):
//   1. CG::ACCOUNT_REGISTER (nur in PHASE_AUTH = nach dem Schluesseltausch, verschluesselt) ->
//      accreg::HandleRequest: Schalter, Rate-Limits, Pruefung (common/account_rules.h), Reservierung
//      von Login und E-Mail gegen gleichzeitige Anfragen, Anfrage "Login/E-Mail vergeben?"
//      (QID_REGISTER_CHECK, nur Login und E-Mail im SQL).
//   2. OnCheckResult: vergeben -> Antwort; sonst Argon2id-Hash im Worker (authpw::Submit, wie [F-05a]).
//   3. OnHashDone (aus DBManager::ProcessAuthPasswordResults): INSERT INTO account
//      (status UNCONF bzw. OK, zufaelliger 7-stelliger Loeschcode) - QID_REGISTER_INSERT.
//      [G-11] Teil 3: gespeichert wird nur delete_code_hash (HMAC mit DELETE_CODE_PEPPER, common/delete_code.h),
//      social_id bleibt leer; der Code geht einmal im Ergebnis-Paket an den Client.
//   4. OnInsertResult: Erfolg -> bei REGISTER_EMAIL_CONFIRM eine Zeile in account_mail_queue
//      (type 'verify', Vertrag Documents/db.md Abschnitt 4a) und Antwort OK; Fehler 1062 (Name/E-Mail
//      inzwischen z. B. ueber die Website vergeben) -> erneute Pruefung fuer die genaue Antwort.
// Antwort: GC::ACCOUNT_REGISTER_RESULT (Ergebniscode, kein Freitext). Je Verbindung eine Registrierung.
// Kein Passwort in SQL/Logs; Passwort-Kopien werden mit sodium_memzero geloescht.

#include <cstdint>

#include "db.h"

class CReturnQueryInfo;
struct SAuthPasswordJob;

namespace accreg
{
	struct SConfig
	{
		bool	bEnable = true;			// REGISTER_ENABLE
		bool	bEmailConfirm = true;	// REGISTER_EMAIL_CONFIRM
		int		iIPAttempts = 10;		// REGISTER_IP_ATTEMPTS (Anfragen je Adresse im Fenster, 0 = aus)
		int		iIPWindow = 600;		// REGISTER_IP_WINDOW (Sekunden)
		int		iIPAccounts = 3;		// REGISTER_IP_ACCOUNTS (neue Konten je Adresse in 24 h, 0 = aus)
		int		iGlobalPerMinute = 30;	// REGISTER_GLOBAL_PER_MINUTE (gepruefte Anfragen gesamt je Minute, 0 = aus)
	};

	// also DELETE_CODE_PEPPER ([G-11] Teil 3, same value as db.txt; only the auth uses it)
	bool ParseConfigToken(const char* c_pszToken, const char* c_pszValue);
	void LogConfig();	// Auth-Start: Grenzen pruefen, Werte in syslog

	// Login mit status 'UNCONF' erlaubt? (nur wenn REGISTER_EMAIL_CONFIRM: 0)
	bool AllowsUnconfirmedLogin();

	void HandleRequest(LPDESC d, const char* c_pData);
	void OnCheckResult(SQLMsg* pMsg, CReturnQueryInfo* qi);
	void OnInsertResult(SQLMsg* pMsg, CReturnQueryInfo* qi);
	void OnHashDone(SAuthPasswordJob& job);
}
