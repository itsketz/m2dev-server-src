#pragma once

// [F-05a] Passwortpruefung der Auth in Worker-Threads.
//
// Ablauf (nur Auth-Server):
//   1. CInputAuth::Login fragt account nur nach dem Login-Namen ab (kein Passwort im SQL).
//   2. DBManager::AnalyzeReturnQuery (QID_AUTH_LOGIN) legt einen SAuthPasswordJob mit dem gespeicherten
//      Hash, dem Passwort aus dem Login-Paket und den Kontodaten an und uebergibt ihn mit Submit().
//   3. Ein Worker-Thread prueft (Argon2id / Altformat PASSWORD(), common/password_hash.h) und
//      berechnet bei Bedarf den neuen Argon2id-Hash. Das Ergebnis geht in die Ausgabe-Warteschlange,
//      der Hauptthread wird ueber den Weck-Socket (thecore_wakeup_signal, [5c-13]) geweckt.
//   4. DBManager::Process (Hauptthread) holt die Ergebnisse (PopResults) und beendet den Login
//      (FinishAuthLogin). Die Verbindung wird ueber den Login-Schluessel gesucht - hat der Client
//      inzwischen getrennt, findet sie sich nicht mehr; Fehlversuch und Hash-Umstellung zaehlen trotzdem.
//
// Begrenzung: hoechstens AUTH_PASSWORD_QUEUE Auftraege gleichzeitig (wartend + in Arbeit), je
// IP-Adresse hoechstens AUTH_PASSWORD_PER_IP (ausser CONNECT_LIMIT_EXEMPT_IP/PROXY_IP); darueber
// bekommt der Client "FULL" (wie "zu viele Spieler"). Fehlversuche zaehlen wie bisher fuer
// LOGIN_FAIL_LIMIT/LOGIN_BLOCK_TIME ([2d-10]).

#include <cstdint>
#include <memory>
#include <vector>

#include <sodium.h>

#include "common/length.h"
#include "common/password_hash.h"

struct SAuthPasswordJob
{
	// Eingabe (Hauptthread)
	uint32_t	dwLoginKey = 0;
	uint32_t	dwAddr = 0;								// Client-Adresse (netguard)
	char		szHost[MAX_HOST_LENGTH + 1] = {};		// fuer RecordLoginFailure, auch nach Trennung
	char		szLogin[LOGIN_MAX_LEN + 1] = {};
	char		szPassword[PASSWD_MAX_LEN + 1] = {};	// Klartext, wird nach der Pruefung geloescht
	char		szStored[256] = {};						// account.password (Hash), wird am Ende geloescht

	// [F-05b] Registrierung: Worker berechnet nur den Argon2id-Hash des neuen Passworts (szNewHash),
	// Ergebnis an DBManager::FinishRegister statt FinishAuthLogin (Verbindung ueber dwHandle)
	bool		bRegister = false;
	uint32_t	dwHandle = 0;
	char		szEmail[EMAIL_MAX_LEN + 1] = {};
	char		szLanguage[8] = {};

	// Kontodaten aus der Abfrage (unveraendert an FinishAuthLogin)
	uint32_t	dwID = 0;
	char		szSocialID[SOCIAL_ID_MAX_LEN + 1] = {};
	char		szStatus[ACCOUNT_STATUS_MAX_LEN + 1] = {};
	uint8_t		bNotAvail = 0;
	int			aiPremiumTimes[PREMIUM_MAX_NUM] = {};
	char		szCreateDate[9] = "00000000";

	// Ergebnis (Worker)
	pwhash::EFormat	eFormat = pwhash::EFormat::UNKNOWN;
	pwhash::EVerify	eVerify = pwhash::EVerify::UNSUPPORTED;
	bool		bNewHash = false;						// szNewHash gueltig
	bool		bHashError = false;						// libsodium konnte nicht rechnen (Speicher)
	char		szNewHash[crypto_pwhash_STRBYTES] = {};

	// Zeiten (perf, Mikrosekunden)
	uint64_t	qwSubmitUs = 0, qwStartUs = 0, qwDoneUs = 0;

	SAuthPasswordJob() = default;
	SAuthPasswordJob(const SAuthPasswordJob&) = delete;
	SAuthPasswordJob& operator=(const SAuthPasswordJob&) = delete;
	~SAuthPasswordJob()
	{
		sodium_memzero(szPassword, sizeof(szPassword));
		sodium_memzero(szStored, sizeof(szStored));
		sodium_memzero(szNewHash, sizeof(szNewHash));
	}
};

namespace authpw
{
	struct SConfig
	{
		unsigned long long	ullOpsLimit = pwhash::kDefaultOpsLimit;		// AUTH_PASSWORD_OPSLIMIT
		std::size_t			uMemLimitMB = pwhash::kDefaultMemLimitMB;	// AUTH_PASSWORD_MEMLIMIT_MB
		int					iThreads = 2;								// AUTH_PASSWORD_THREADS (1-16)
		int					iQueueMax = 256;							// AUTH_PASSWORD_QUEUE (1-4096)
		int					iPerIP = 4;									// AUTH_PASSWORD_PER_IP (0 = aus, bis 64)
	};

	const SConfig& Config();

	// game.txt / CONFIG: true, wenn der Schluessel hierher gehoert (Grenzen werden in Start() geprueft)
	bool ParseConfigToken(const char* c_pszToken, const char* c_pszValue);

	// Hauptthread: Threads starten (nur Auth). pfnNotify weckt den Hauptthread (darf nullptr sein:
	// dann holt der Puls die Ergebnisse ab). Meldet die aktiven Werte in syslog.
	bool Start(void (*pfnNotify)());
	// Hauptthread: wartende Auftraege verwerfen, laufende abwarten, Threads beenden.
	void Stop();
	bool IsRunning();

	// Hauptthread. false = Warteschlange voll oder zu viele Auftraege dieser Adresse (Job bleibt beim Aufrufer).
	enum class ESubmit { OK, QUEUE_FULL, PER_IP_LIMIT, NOT_RUNNING };
	ESubmit Submit(std::unique_ptr<SAuthPasswordJob>& rJob);

	// Hauptthread: fertige Auftraege abholen (Zaehler je Adresse werden hier freigegeben).
	void PopResults(std::vector<std::unique_ptr<SAuthPasswordJob>>& rvecOut);

	// Hauptthread: Anzahl Auftraege (wartend + in Arbeit + fertig, noch nicht abgeholt)
	std::size_t InFlight();

	// Spalte account.password breit genug fuer Argon2id? (Startpruefung der Auth, db.cpp)
	void SetUpgradeAllowed(bool b);
	bool IsUpgradeAllowed();
}
