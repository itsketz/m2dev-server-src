#pragma once

// [F-04a] Mehrsprachigkeit je Spieler (Server-Texte aus locale_string*.txt)
//
// - LOCALE_LANGUAGES (game.txt/CONFIG): Liste der geladenen Sprachen, z. B. "en de".
//   "en" ist die Datei der Locale-Service-Einstellung (locale/english/locale_string.txt),
//   jede andere Sprache <xx> liegt daneben als locale_string_<xx>.txt.
// - LOCALE_DEFAULT_LANGUAGE: Sprache fuer Clients ohne Sprachangabe (alte Clients) und
//   fuer Texte ohne Empfaenger-Bezug (Standard "en").
// - Ohne LOCALE_LANGUAGES wird nur die Standardsprache geladen (wie vor [F-04a]).
//
// LC_TEXT(key) liefert den Text in der "aktuellen" Sprache: innerhalb einer ScopedLanguage
// (gesetzt beim Verarbeiten eines Client-Pakets = Sprache des Absenders, bzw. in BuildAll),
// sonst in der Standardsprache. Zurueckgegebene Zeiger sind bis zum Prozessende gueltig und
// werden wiedererkannt: CHARACTER::ChatPacket uebersetzt ein LC_TEXT-Format (und ein
// einzelnes "%s"-Argument) in die Sprache des Empfaengers. Rueckfall: Spielersprache ->
// Englisch -> Schluessel ("@0949" + Schluessel, wie bisher).
//
// Texte an viele Empfaenger (Notice, P2P): BuildAll()/AllLanguages() erzeugen einen
// Mehrsprachen-Text (Kennung ESC "ML", je Sprache 0x1F <code> 0x1D <text>); ChatPacket
// waehlt beim Senden die Fassung des Empfaengers (Select). Bei nur einer geladenen Sprache
// entsteht der normale Text (keine Kennung).
//
// Alle Funktionen nur aus dem Hauptthread (wie LC_TEXT bisher).

#include <cstdint>
#include <cstdio>
#include <functional>
#include <string>
#include <string_view>

#include "libthecore/log.h"	// M2_FORMAT_ARG

namespace locale_text
{
	enum
	{
		LANGUAGE_CODE_MAX_LEN = 7,	// auch Feldlaenge im Login-Paket (TPacketCGLogin2Language)
		LANGUAGE_MAX = 32,
	};

	typedef uint8_t LangId;

	// game.txt/CONFIG: locale_languages, locale_default_language
	bool ParseConfigToken(const char* c_pszToken, const char* c_pszValue);

	// Laedt alle Sprachen; c_rstBaseFile = Datei der Locale-Service-Einstellung (Sprache "en")
	void Load(const std::string& c_rstBaseFile);

	size_t GetLanguageCount();
	LangId GetDefaultLanguage();
	const char* GetLanguageCode(LangId lang);
	// Code vom Client (nicht unbedingt NUL-terminiert, hoechstens uiMaxLen Zeichen);
	// unbekannt/leer -> false und Standardsprache
	bool FindLanguage(const char* c_pszCode, size_t uiMaxLen, LangId& rLang);

	// aktuelle Sprache fuer LC_TEXT
	LangId GetCurrentLanguage();

	class ScopedLanguage
	{
		public:
			explicit ScopedLanguage(LangId lang);
			~ScopedLanguage();
			ScopedLanguage(const ScopedLanguage&) = delete;
			ScopedLanguage& operator=(const ScopedLanguage&) = delete;
		private:
			int m_iPrev;
	};

	// Ein von LC_TEXT gelieferter Zeiger -> derselbe Text in der Sprache lang
	// (gleiche Platzhalter, beim Laden geprueft); alle anderen Zeiger unveraendert.
	const char* Translate(const char* c_pszText, LangId lang) M2_FORMAT_ARG(1);
	bool IsKnownText(const char* c_pszText);

	// Mehrsprachen-Text
	bool IsMulti(const char* c_pszText);
	std::string BuildAll(const std::function<std::string()>& fnBuild);	// fnBuild je Sprache in ScopedLanguage
	std::string AllLanguages(const char* c_pszText);	// LC_TEXT-Zeiger -> alle Sprachen, sonst Text
	std::string_view Select(const char* c_pszText, LangId lang);	// Fassung fuer lang, sonst Text selbst

	// FormatAll(LC_TEXT(fmt), args...): fmt je Sprache formatieren (Mehrsprachen-Text). Argumente,
	// die selbst LC_TEXT-Zeiger sind (z. B. EMPIRE_NAME), werden je Sprache mit uebersetzt.
	// Aufruf ueber LC_TEXT_ALL (prueft die Platzhalter beim Kompilieren wie LC_TEXT).
	template <typename T> inline T FormatArg(T v, LangId) { return v; }
	inline const char* FormatArg(const char* p, LangId lang) { return Translate(p, lang); }
	inline const char* FormatArg(char* p, LangId lang) { return Translate(p, lang); }

	template <typename... TArgs>
	std::string FormatAll(const char* c_pszFormat, TArgs... args)
	{
		return BuildAll([&]()
		{
			const LangId lang = GetCurrentLanguage();
			char szBuf[1024];
			snprintf(szBuf, sizeof(szBuf), Translate(c_pszFormat, lang), FormatArg(args, lang)...);
			return std::string(szBuf);
		});
	}

	// Platzhalter-Signatur wie check_placeholders.py (Umwandlung samt Laengenangabe, '*' = int);
	// false bei einzelnem '%' (nicht in der Signatur), %n oder Positionsangaben (%1$d)
	bool PlaceholderSignature(const char* c_pszText, std::string& rstSig);
}

// [F-04a] Mehrsprachen-Text aus einem LC_TEXT-Format mit mindestens einem Argument; die
// nicht ausgewertete snprintf-Zeile laesst den Compiler die Platzhalter pruefen.
#define LC_TEXT_ALL(fmt, ...) ((void) sizeof(snprintf(nullptr, 0, fmt, __VA_ARGS__)), locale_text::FormatAll(LC_TEXT(fmt), __VA_ARGS__))
