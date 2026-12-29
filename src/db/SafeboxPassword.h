#pragma once

// [G-11] Lager-/Item-Mall-Passwort (player.safebox.password) gehasht statt im Klartext.
//
// Verfahren: HMAC-SHA-256 (libsodium crypto_auth_hmacsha256) mit einem Server-Geheimnis ("Pepper",
// db.txt SAFEBOX_PASSWORD_PEPPER, nie in der Datenbank) als Schluessel ueber
//     "m2sb1" | account_id (4 Byte, little endian) | Salz (16 Byte, zufaellig je Speichern) | Passwort.
// Gespeichert: "sb1$<Schluessel-ID 8 hex>$<Salz 32 hex>$<MAC 64 hex>" (110 Zeichen, Spalte varchar(128)).
// Die Schluessel-ID sind die ersten 4 Byte von HMAC(Pepper, "m2sb key id"); "00000000" = ohne Pepper
// gespeichert (Pepper war beim Speichern nicht gesetzt). So erkennt db einen geaenderten Pepper
// (Pruefung unmoeglich -> Serverfehler, kein Fehlversuch) und stellt Eintraege ohne Pepper beim
// naechsten richtigen Eingeben auf den gesetzten Pepper um.
//
// Warum kein Argon2id: das Passwort hat hoechstens 6 Zeichen (oft nur Ziffern). Wer Datenbank UND
// Pepper hat, probiert alle 10^6 Ziffernfolgen auch mit Argon2id (INTERACTIVE ~65 ms) in Stunden durch;
// die Pruefung liefe ausserdem im einzigen Hauptthread von db (jede Pruefung haelt alle Kerne an).
// Schutz kommt deshalb aus dem Pepper (Datenbank-Leck allein reicht nicht) und aus der Fehlversuchs-
// sperre ([G-01]/[R2-02], SecretGuard). Begruendung und Bedrohungsmodell: Documents/db.md Abschnitt 4.
//
// Altbestand: Werte mit hoechstens SAFEBOX_PASSWORD_MAX_LEN Zeichen sind Klartext (alte Programme);
// sie werden exakt verglichen und nach dem ersten richtigen Eingeben (Oeffnen, Mall, Aendern) durch
// den Hash ersetzt. Leer/NULL bzw. keine Zeile = Standardpasswort "000000" (unveraendert).
// Gross-/Kleinschreibung: ueberall exakt (bisher beim Aendern ohne Beachtung, [G-01]).
//
// Nichts hier schreibt Passwoerter, Hashes oder den Pepper in ein Log.

#include <string>

namespace sbpw
{
	inline constexpr const char * kDefaultPassword = "000000";	// leer/NULL/keine Zeile (Altverhalten)
	inline constexpr size_t kStoredLength = 110;				// "sb1$" + 8 + "$" + 32 + "$" + 64
	inline constexpr size_t kMinColumnWidth = kStoredLength;	// Migration b5: varchar(128)
	inline constexpr size_t kMinPepperLength = 32;				// Empfehlung: openssl rand -hex 32 (64 Zeichen)

	enum class EVerify
	{
		MATCH,			// richtig
		MISMATCH,		// falsch (zaehlt als Fehlversuch)
		SERVER_ERROR,	// nicht pruefbar (anderer Pepper, unbekanntes Format) - zaehlt nicht
	};

	// Liest SAFEBOX_PASSWORD_PEPPER aus der db-Konfiguration (CConfig), Warnung wenn leer/kurz.
	// Muss vor der ersten Pruefung laufen (CClientManager::Initialize). false = libsodium fehlt.
	bool Init();

	// true, wenn ein Pepper gesetzt ist (Start-Log, Tests)
	bool HasPepper();

	// Prueft c_pszInput gegen den gespeicherten Wert (row[] der Spalte password, NULL erlaubt).
	// *pbUpgrade = true: richtig, aber Klartext oder ohne Pepper gespeichert -> neu hashen.
	EVerify Verify(const char * c_pszStored, DWORD dwAccountID, const char * c_pszInput, bool * pbUpgrade);

	// neuer gespeicherter Wert (immer mit aktuellem Pepper/Salz); leer bei Fehler von libsodium
	std::string Hash(DWORD dwAccountID, const char * c_pszPassword);
}
