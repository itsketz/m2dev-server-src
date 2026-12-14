// Eigener Lexer des Quest-Compilers (Schritt 3c) - Beschreibung in qc_lexer.h.
//
// Portiert aus der bis 3b eingebetteten Lua 5.0.3 (llex.c,v 1.119, Lua.org,
// PUC-Rio, MIT-Lizenz) einschliesslich der Ymir-Erweiterungen. Verhalten bewusst
// unveraendert, auch Eigenheiten (Zwei-Byte-Regel in Strings, Bezeichner mit
// Bytes >= 0xA0), damit qc genau die Tokens erkennt wie vorher.

#include "qc_lexer.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iostream>

namespace qclex
{
	namespace
	{
		// C-Locale-Klassen wie isalnum & Co. ohne setlocale (qc rief nie setlocale auf)
		bool IsDigit(int c) { return c >= '0' && c <= '9'; }
		bool IsAlpha(int c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'); }
		bool IsAlnum(int c) { return IsAlpha(c) || IsDigit(c); }
		bool IsSpace(int c) { return c == ' ' || (c >= '\t' && c <= '\r'); }
		bool IsCntrl(int c) { return (c >= 0 && c < 32) || c == 127; }

		struct Reserved
		{
			const char* name;
			int token;
		};

		// Alte Tabelle token2string: "begin" stand an der Stelle von TK_DO, "do" war als
		// zusaetzliches Wort ("preserved") ebenfalls TK_DO; TK_BEGIN wurde nie geliefert.
		const Reserved kReserved[] =
		{
			{ "and", TK_AND }, { "break", TK_BREAK }, { "begin", TK_DO }, { "else", TK_ELSE },
			{ "elseif", TK_ELSEIF }, { "end", TK_END }, { "false", TK_FALSE }, { "for", TK_FOR },
			{ "function", TK_FUNCTION }, { "if", TK_IF }, { "in", TK_IN }, { "local", TK_LOCAL },
			{ "nil", TK_NIL }, { "not", TK_NOT }, { "or", TK_OR }, { "repeat", TK_REPEAT },
			{ "return", TK_RETURN }, { "then", TK_THEN }, { "true", TK_TRUE }, { "until", TK_UNTIL },
			{ "while", TK_WHILE }, { "quest", TK_QUEST }, { "state", TK_STATE }, { "with", TK_WITH },
			{ "when", TK_WHEN }, { "do", TK_DO },
		};

		void Next(LexState& ls)
		{
			if (ls.pos < ls.input->size())
				ls.current = static_cast<unsigned char>((*ls.input)[ls.pos++]);
			else
				ls.current = EOZ;
		}

		void Save(LexState& ls, int c)
		{
			ls.buff.push_back(static_cast<char>(c));
		}

		void SaveAndNext(LexState& ls)
		{
			Save(ls, ls.current);
			Next(ls);
		}

		void IncLineNumber(LexState& ls)
		{
			Next(ls);	// '\n' ueberspringen
			++ls.linenumber;
		}

		[[noreturn]] void LexError(const LexState& ls, const char* msg, int token)
		{
			Error(ls, msg, token == TK_EOS ? TokenToString(TK_EOS) : ls.buff);
		}

		void ReadNumeral(LexState& ls, bool comma, SemInfo& seminfo)
		{
			ls.buff.clear();
			if (comma)
				Save(ls, '.');
			while (IsDigit(ls.current))
				SaveAndNext(ls);
			if (ls.current == '.')
			{
				SaveAndNext(ls);
				if (ls.current == '.')
				{
					SaveAndNext(ls);
					LexError(ls, "ambiguous syntax (decimal point x string concatenation)", TK_NUMBER);
				}
			}
			while (IsDigit(ls.current))
				SaveAndNext(ls);
			if (ls.current == 'e' || ls.current == 'E')
			{
				SaveAndNext(ls);
				if (ls.current == '+' || ls.current == '-')
					SaveAndNext(ls);
				while (IsDigit(ls.current))
					SaveAndNext(ls);
			}

			// luaO_str2d von Lua 5.0: strtod, danach nur noch Leerraum erlaubt
			const char* s = ls.buff.c_str();
			char* endptr = nullptr;
			double res = std::strtod(s, &endptr);
			bool ok = endptr != s;
			if (ok)
			{
				while (IsSpace(static_cast<unsigned char>(*endptr)))
					++endptr;
				ok = *endptr == '\0';
			}
			if (!ok)
				LexError(ls, "malformed number", TK_NUMBER);
			seminfo.r = res;
		}

		// Lange Strings/Kommentare [[ ... ]] (Lua 5.0: verschachtelbar, kein [==[)
		void ReadLongString(LexState& ls, SemInfo* seminfo)
		{
			int cont = 0;
			ls.buff.clear();
			Save(ls, '[');
			SaveAndNext(ls);	// zweites '['
			if (ls.current == '\n')
				IncLineNumber(ls);
			for (;;)
			{
				switch (ls.current)
				{
					case EOZ:
						LexError(ls, seminfo ? "unfinished long string" : "unfinished long comment", TK_EOS);
					case '[':
						SaveAndNext(ls);
						if (ls.current == '[')
						{
							cont++;
							SaveAndNext(ls);
						}
						continue;
					case ']':
						SaveAndNext(ls);
						if (ls.current == ']')
						{
							if (cont == 0)
								goto endloop;
							cont--;
							SaveAndNext(ls);
						}
						continue;
					case '\n':
						Save(ls, '\n');
						IncLineNumber(ls);
						if (!seminfo)
							ls.buff.clear();
						continue;
					default:
						SaveAndNext(ls);
				}
			}
		endloop:
			SaveAndNext(ls);	// zweites ']'
			if (seminfo)
				seminfo->ts = ls.buff.substr(2, ls.buff.size() - 4);
		}

		void ReadString(LexState& ls, int del, SemInfo& seminfo)
		{
			ls.buff.clear();
			SaveAndNext(ls);
			while (ls.current != del)
			{
				if (ls.current != EOZ && (ls.current & 0x80))
				{
					// Ymir: Byte >= 0x80 und das folgende Byte ungeprueft uebernehmen
					// (CP949-Doppelbyte, damit ein Folgebyte 0x5C nicht als Escape gilt)
					SaveAndNext(ls);
					SaveAndNext(ls);
					continue;
				}

				switch (ls.current)
				{
					case EOZ:
						LexError(ls, "unfinished string", TK_EOS);
					case '\n':
						LexError(ls, "unfinished string", TK_STRING);
					case '\\':
						Next(ls);	// '\' nicht speichern
						switch (ls.current)
						{
							case 'a': Save(ls, '\a'); Next(ls); break;
							case 'b': Save(ls, '\b'); Next(ls); break;
							case 'f': Save(ls, '\f'); Next(ls); break;
							case 'n': Save(ls, '\n'); Next(ls); break;
							case 'r': Save(ls, '\r'); Next(ls); break;
							case 't': Save(ls, '\t'); Next(ls); break;
							case 'v': Save(ls, '\v'); Next(ls); break;
							case '\n': Save(ls, '\n'); IncLineNumber(ls); break;
							case EOZ: break;	// Fehler im naechsten Durchlauf
							default:
								if (!IsDigit(ls.current))
									SaveAndNext(ls);	// \\, \", \', \? und jedes andere Zeichen
								else
								{
									int c = 0;
									int i = 0;
									do
									{
										c = 10 * c + (ls.current - '0');
										Next(ls);
									} while (++i < 3 && IsDigit(ls.current));
									if (c > 255)
										LexError(ls, "escape sequence too large", TK_STRING);
									Save(ls, c);
								}
						}
						break;
					default:
						SaveAndNext(ls);
				}
			}
			SaveAndNext(ls);	// Begrenzer
			seminfo.ts = ls.buff.substr(1, ls.buff.size() - 2);
		}
	}

	namespace
	{
		[[noreturn]] void LiteralError(const LexState* ls, const std::string& decoded, const char* why)
		{
			const std::string msg = std::string("string literal cannot be converted (") + why + ")";
			if (ls)
				Error(*ls, msg, decoded);
			std::cerr << msg << ": " << decoded << std::endl;
			std::exit(EXIT_FAILURE);
		}
	}

	void Error(const LexState& ls, const std::string& msg, const std::string& near)
	{
		std::cout.flush();
		std::cerr << ls.source << ":" << ls.linenumber << ": " << msg << " near '" << near << "'" << std::endl;
		std::exit(EXIT_FAILURE);
	}

	void SetInput(LexState& ls, const std::string& input, const std::string& source)
	{
		ls.input = &input;
		ls.pos = 0;
		ls.source = source;
		ls.lookahead.token = TK_EOS;
		ls.linenumber = 1;
		ls.lastline = 1;
		Next(ls);
		if (ls.current == '#')
		{
			do
			{
				Next(ls);
			} while (ls.current != '\n' && ls.current != EOZ);
		}
	}

	int Lex(LexState& ls, SemInfo& seminfo)
	{
		for (;;)
		{
			switch (ls.current)
			{
				case '\n':
					IncLineNumber(ls);
					continue;
				case '-':
					Next(ls);
					if (ls.current != '-')
						return '-';
					Next(ls);
					if (ls.current == '[' && (Next(ls), ls.current == '['))
						ReadLongString(ls, nullptr);
					else
						while (ls.current != '\n' && ls.current != EOZ)
							Next(ls);
					continue;
				case '[':
					Next(ls);
					if (ls.current != '[')
						return '[';
					ReadLongString(ls, &seminfo);
					return TK_STRING;
				case '=':
					Next(ls);
					if (ls.current != '=')
						return '=';
					Next(ls);
					return TK_EQ;
				case '<':
					Next(ls);
					if (ls.current != '=')
						return '<';
					Next(ls);
					return TK_LE;
				case '>':
					Next(ls);
					if (ls.current != '=')
						return '>';
					Next(ls);
					return TK_GE;
				case '~':
					Next(ls);
					if (ls.current != '=')
						return '~';
					Next(ls);
					return TK_NE;
				case '!':	// Ymir: "!=" wie "~=", "!" wie "not"
					Next(ls);
					if (ls.current != '=')
						return TK_NOT;
					Next(ls);
					return TK_NE;
				case '"':
				case '\'':
					ReadString(ls, ls.current, seminfo);
					return TK_STRING;
				case '.':
					Next(ls);
					if (ls.current == '.')
					{
						Next(ls);
						if (ls.current == '.')
						{
							Next(ls);
							return TK_DOTS;
						}
						return TK_CONCAT;
					}
					if (!IsDigit(ls.current))
						return '.';
					ReadNumeral(ls, true, seminfo);
					return TK_NUMBER;
				case EOZ:
					return TK_EOS;
				default:
					if (IsSpace(ls.current))
					{
						Next(ls);
						continue;
					}
					if (IsDigit(ls.current))
					{
						ReadNumeral(ls, false, seminfo);
						return TK_NUMBER;
					}
					if (IsAlpha(ls.current) || ls.current == '_' || ls.current >= 0xa0)
					{
						ls.buff.clear();
						do
						{
							SaveAndNext(ls);
						} while (IsAlnum(ls.current) || ls.current == '_' || ls.current >= 0xa0);

						for (const Reserved& r : kReserved)
						{
							if (ls.buff == r.name)
								return r.token;
						}
						seminfo.ts = ls.buff;
						return TK_NAME;
					}
					{
						int c = ls.current;
						if (IsCntrl(c))
							Error(ls, "invalid control char", "char(" + std::to_string(c) + ")");
						Next(ls);
						return c;	// Einzelzeichen (+ - / ...)
					}
			}
		}
	}

	std::string TokenToString(int token)
	{
		if (token < FIRST_RESERVED)
			return std::string(1, static_cast<char>(token));

		switch (token)
		{
			case TK_DO:
			case TK_BEGIN:
				return "do";
			case TK_NAME: return "*name";
			case TK_CONCAT: return "..";
			case TK_DOTS: return "...";
			case TK_EQ: return "==";
			case TK_GE: return ">=";
			case TK_LE: return "<=";
			case TK_NE: return "~=";
			case TK_NUMBER: return "*number";
			case TK_STRING: return "*string";
			case TK_EOS: return "<eof>";
			default:
				break;
		}

		for (const Reserved& r : kReserved)
		{
			if (r.token == token)
				return r.name;
		}
		return "?";
	}

	std::string StringLiteral(const std::string& decoded, const LexState* ls)
	{
		// 1. Zweite Dekodierung wie die alte Laufzeit (read_string auf "<decoded>")
		std::string value;
		const size_t n = decoded.size();
		size_t i = 0;

		while (i < n)
		{
			const unsigned char c = static_cast<unsigned char>(decoded[i]);
			if (c & 0x80)
			{
				value.push_back(decoded[i++]);
				if (i >= n)
					LiteralError(ls, decoded, "byte >= 0x80 directly before the closing quote");
				value.push_back(decoded[i++]);
				continue;
			}
			if (c == '"')
				LiteralError(ls, decoded, "quote inside string");
			if (c == '\n')
				LiteralError(ls, decoded, "newline inside string");
			if (c != '\\')
			{
				value.push_back(decoded[i++]);
				continue;
			}

			++i;	// '\'
			if (i >= n)
				LiteralError(ls, decoded, "backslash before the closing quote");
			const char e = decoded[i];
			switch (e)
			{
				case 'a': value.push_back('\a'); ++i; break;
				case 'b': value.push_back('\b'); ++i; break;
				case 'f': value.push_back('\f'); ++i; break;
				case 'n': value.push_back('\n'); ++i; break;
				case 'r': value.push_back('\r'); ++i; break;
				case 't': value.push_back('\t'); ++i; break;
				case 'v': value.push_back('\v'); ++i; break;
				case '\n': LiteralError(ls, decoded, "escaped newline inside string");
				default:
					if (!IsDigit(static_cast<unsigned char>(e)))
					{
						value.push_back(e);
						++i;
					}
					else
					{
						int v = 0;
						int k = 0;
						do
						{
							v = 10 * v + (decoded[i] - '0');
							++i;
						} while (++k < 3 && i < n && IsDigit(static_cast<unsigned char>(decoded[i])));
						if (v > 255)
							LiteralError(ls, decoded, "escape sequence too large");
						value.push_back(static_cast<char>(v));
					}
			}
		}

		// 2. Als Lua-5.5-Literal ausgeben. Nur was Lua 5.5 anders lesen wuerde, wird
		//    escaped; alles andere (auch Bytes >= 0x80 und Tabulatoren) bleibt roh, damit
		//    die Ausgabe fuer gewoehnliche Strings byteweise gleich bleibt.
		std::string out;
		out.reserve(value.size() + 2);
		out.push_back('"');
		for (const char ch : value)
		{
			switch (ch)
			{
				case '\\': out += "\\\\"; break;
				case '"': out += "\\\""; break;
				case '\n': out += "\\n"; break;
				case '\r': out += "\\r"; break;
				case '\0': out += "\\000"; break;
				default: out.push_back(ch); break;
			}
		}
		out.push_back('"');
		return out;
	}
}
