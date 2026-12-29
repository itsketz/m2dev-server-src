#pragma once

// [R2-02] Fehlversuchssperre fuer Zweitgeheimnisse (Lager-/Mall-Passwort, Loeschcode) ueber ALLE Kerne.
//
// Bisher zaehlte jeder Kern selbst (game net_guard.cpp, [G-01]/[G-05]); mit 13 Kernen gab es 13-mal
// so viele Versuche. Jetzt zaehlt db - der eine Prozess, der jede Pruefung ohnehin selbst macht -
// je Konto und Geheimnis. Grenzen (Fehlversuche, Sperrzeit) kommen mit jeder Anfrage vom Kern
// (Schluessel in game.txt/CONFIG unveraendert). Uhr: std::chrono::steady_clock (unabhaengig von
// Zeitumstellung/NTP-Spruengen).
//
// Neustart von db: laufende SPERREN bleiben erhalten (Tabelle player.secret_lock, Ende als
// DATETIME der Datenbank-Uhr; beim Start gelesen). Zaehler unterhalb der Grenze gehen verloren -
// db startet nicht auf Zuruf eines Spielers neu, ein Angreifer gewinnt dadurch hoechstens eine
// Runde von FAIL_LIMIT - 1 Versuchen je Neustart.
//
// Laeuft nur im Hauptthread von db.

namespace secretguard
{
	// beim Start (nach der Schema-Pruefung): aktive Sperren aus secret_lock lesen, abgelaufene loeschen
	void Boot();

	// Sekunden bis zum naechsten erlaubten Versuch (0 = nicht gesperrt)
	int LockRemaining(BYTE bSecret, DWORD dwAccountID);

	// Fehlversuch zaehlen. true = dieser Fehler beginnt die Sperre (*piRemainSec, *piCount gesetzt).
	bool RecordFailure(BYTE bSecret, DWORD dwAccountID, const TSecretGuardLimits & c_rLimits, int * piRemainSec, int * piCount);

	// richtige Eingabe: Zaehler vergessen
	void Clear(BYTE bSecret, DWORD dwAccountID);

	// regelmaessig (1/s) aus CClientManager::Process: alte Eintraege vergessen, abgelaufene Zeilen loeschen
	void Update();
}
