#pragma once

// Eigener Lexer des Quest-Compilers (Schritt 3c).
//
// Bis Schritt 3b benutzte qc den Lexer der eingebetteten, von Ymir veraenderten
// Lua 5.0.3 (liblua/src/llex.c mit den Schluesselwoertern quest/state/when/with/
// begin, "!=" und "!" sowie der Zwei-Byte-Regel fuer Zeichen >= 0x80 in Strings).
// Seit 3c ist liblua das unveraenderte Lua 5.5; dessen Lexer kennt die Quest-Sprache
// nicht. Dieser Lexer bildet den alten Lexer daher Zeichen fuer Zeichen nach
// (Portierung von llex.c 1.119 + Ymir-Aenderungen, Lua-Lizenz: MIT, siehe lua.h),
// damit qc dieselbe Tokenfolge sieht wie vorher.
//
// Ausgabe (operator<< in qc.cpp): Standard-Lua fuer Lua 5.5 ("do" statt "begin",
// "~=" statt "!=", "not" statt "!", Strings sauber escaped).

#include <string>

namespace qclex
{
	constexpr int FIRST_RESERVED = 257;

	// Reihenfolge wie im alten llex.h (ORDER RESERVED)
	enum RESERVED
	{
		TK_AND = FIRST_RESERVED, TK_BREAK,
		TK_DO, TK_ELSE, TK_ELSEIF, TK_END, TK_FALSE, TK_FOR, TK_FUNCTION,
		TK_IF, TK_IN, TK_LOCAL, TK_NIL, TK_NOT, TK_OR, TK_REPEAT,
		TK_RETURN, TK_THEN, TK_TRUE, TK_UNTIL, TK_WHILE,
		TK_QUEST, TK_STATE, TK_WITH, TK_WHEN,
		TK_BEGIN,	// wird nie geliefert: "begin" und "do" ergeben beide TK_DO
		LAST_RESERVED = TK_BEGIN,
		TK_NAME, TK_CONCAT, TK_DOTS, TK_EQ, TK_GE, TK_LE, TK_NE, TK_NUMBER,
		TK_STRING, TK_EOS
	};

	struct SemInfo
	{
		double r = 0.0;		// TK_NUMBER
		std::string ts;		// TK_NAME / TK_STRING (dekodierter Inhalt)
	};

	struct Token
	{
		int token = TK_EOS;
		SemInfo seminfo;
	};

	struct LexState
	{
		int current = 0;	// aktuelles Zeichen (0..255) oder EOZ
		int linenumber = 1;
		int lastline = 1;
		Token t;
		Token lookahead;

		const std::string* input = nullptr;
		size_t pos = 0;
		std::string source;	// Dateiname fuer Fehlermeldungen
		std::string buff;	// Rohtext des zuletzt gelesenen Tokens (Fehlermeldungen)
	};

	constexpr int EOZ = -1;

	void SetInput(LexState& ls, const std::string& input, const std::string& source);
	int Lex(LexState& ls, SemInfo& seminfo);

	// Text eines Tokens fuer die Ausgabe (Schluesselwoerter, Operatoren, Einzelzeichen).
	// TK_DO wird als "do" ausgegeben (der alte Lexer lieferte hier "begin").
	std::string TokenToString(int token);

	// Lua-5.5-Stringliteral, das zur Laufzeit denselben Wert ergibt wie die alte
	// Kette (qc gab den dekodierten Inhalt roh zwischen Anfuehrungszeichen aus, die
	// Lua-5.0-Laufzeit dekodierte ihn ein zweites Mal). Bricht qc mit Fehlermeldung ab,
	// wenn der alte Ablauf kein eindeutiges Ergebnis hatte (Anfuehrungszeichen oder
	// Zeilenumbruch im Inhalt).
	std::string StringLiteral(const std::string& decoded, const LexState* ls);

	[[noreturn]] void Error(const LexState& ls, const std::string& msg, const std::string& near);
}
