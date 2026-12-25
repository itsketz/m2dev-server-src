#pragma once

// [F-04b] Quest-Texte je Spielersprache
//
// Quests lesen ihre Texte zur Laufzeit aus den globalen Tabellen "gameforge" (translate*.lua)
// und "locale" (quest/locale.lua, aus gameforge zusammengesetzt). Mit mehr als einer Sprache in
// LOCALE_LANGUAGES ([F-04a]) laedt InitializeLua je Sprache eine eigene Tabelle:
//   - "en" = translate.lua (Basis, Rueckfall fuer alle Sprachen), jede andere Sprache <xx>
//     translate_<xx>.lua daneben (fehlt die Datei: Englisch). Fehlende Eintraege einer Sprache
//     fallen ueber Metatabellen (__index) auf Englisch zurueck, fehlende englische Eintraege
//     bleiben nil wie bisher.
//   - quest/locale.lua wird je Sprache mit deren gameforge-Tabelle ausgefuehrt.
// Die Globalen "gameforge" und "locale" werden danach durch leere Stellvertreter-Tabellen
// ersetzt, deren __index die Tabelle der aktuellen Textsprache liefert (GetTextLanguage):
// erzwungene Sprache (ScopedTextLanguage) > Sprache des aktuellen Quest-Charakters
// (CQuestManager::GetCurrentCharacterPtr, also auch nach pc.select/begin_other_pc_block) >
// locale_text::GetCurrentLanguage() (ScopedLanguage, sonst Standardsprache).
// Ein Lua-Zustand fuer alle Sprachen (kein Zustand je Sprache): Quests, Timer und
// Quest-Zustaende bleiben gemeinsam, zusaetzlicher Speicher nur fuer die Texttabellen.
//
// Texte an viele Spieler (notice_all, notice_in_map, say_in_map, d.notice,
// d.say_diff_by_item_group, party.chat/syschat, notice_multiline, Monster-Sprueche) werden mit
// ToMulti als Mehrsprachen-Text ([F-04a], locale_text::BuildAll) weitergegeben, wenn der Text
//   (a) genau ein Text aus gameforge/locale (irgendeiner Sprache) ist, oder
//   (b) das Ergebnis eines der letzten string.format-Aufrufe mit einem solchen Format ist
//       (string.format merkt sich Format und Argumente; Argumente, die selbst solche Texte
//       sind, werden mit uebersetzt).
// Andere Texte (z. B. mit ".." zusammengesetzte) bleiben unveraendert (Sprache des Ausloesers).
//
// Mit nur einer Sprache (oder ohne LC_IsEurope) bleibt alles wie vor [F-04b]: keine
// Stellvertreter, kein Ersatz von string.format, ToMulti liefert den Text unveraendert.
// Alle Funktionen nur aus dem Hauptthread.

#include <string>
#include <vector>

#include "locale_text.h"

struct lua_State;

namespace quest
{
	namespace lang
	{
		// InitializeLua: c_rstTranslateFile = translate.lua (leer: ohne translate, z. B. nicht
		// LC_IsEurope), c_rstQuestLocaleFile = quest/locale[_xx].lua. false = Startfehler wie bisher.
		bool Load(lua_State* L, const std::string& c_rstTranslateFile, const std::string& c_rstQuestLocaleFile);
		void EndLoad(lua_State* L);	// nach den Quest-Zustaenden: Zugriffe beim Laden melden

		bool IsActive();	// mehr als eine Sprache mit eigenen Texttabellen
		size_t GetTableCount();	// Sprachen mit eigener translate-Datei (inkl. en)

		locale_text::LangId GetTextLanguage();

		class ScopedTextLanguage
		{
			public:
				explicit ScopedTextLanguage(locale_text::LangId lang);
				~ScopedTextLanguage();
				ScopedTextLanguage(const ScopedTextLanguage&) = delete;
				ScopedTextLanguage& operator=(const ScopedTextLanguage&) = delete;
			private:
				int m_iPrev;
		};

		// Mehrsprachen-Text, wenn der Text erkannt wird (s. o.), sonst der Text selbst
		std::string ToMulti(lua_State* L, const char* c_pszText);

		// notice_multiline: Zeilen ([ENTER]) je Sprache, Zeile i als Mehrsprachen-Text
		// (Sprache mit weniger Zeilen: leer -> beim Empfaenger nicht gesendet). false = nicht erkannt.
		bool MultiLines(lua_State* L, const char* c_pszText, std::vector<std::string>& rvecLines);
	}
}
