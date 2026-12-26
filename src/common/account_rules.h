#pragma once

// [F-05b] Regeln fuer neue Konten (Registrierung im Client; gleiche Regeln fuer die Website [W-01],
// Documents/db.md Abschnitt 4a). Ohne Zustand, ohne libthecore - auch vom Werkzeug pwhash genutzt.
// Der Client prueft dieselben Regeln vorab (root/uiregister.py), entscheidend ist der Server.
//
//   Login:    4-16 Zeichen a-z 0-9 (Eingabe wird klein gemacht, wie beim Login)
//   Passwort: 8-16 Zeichen (der Login sendet hoechstens 16 = PASSWD_MAX_LEN), druckbares ASCII
//             0x20-0x7E, mindestens ein Buchstabe und eine Ziffer, enthaelt nicht den Login-Namen
//   E-Mail:   trim + klein, 6-64 Zeichen, genau ein '@'; lokaler Teil 1-64 aus a-z 0-9 . _ % + -,
//             nicht mit '.' beginnend/endend, kein ".."; Domain >= 2 Teile, je 1-63 aus a-z 0-9 -,
//             nicht mit '-' beginnend/endend, letzter Teil >= 2 Buchstaben

#include <cstddef>
#include <cstring>

namespace accrules
{
	inline constexpr std::size_t kLoginMinLen = 4;
	inline constexpr std::size_t kLoginMaxLen = 16;
	inline constexpr std::size_t kPasswordMinLen = 8;
	inline constexpr std::size_t kPasswordMaxLen = 16;	// = PASSWD_MAX_LEN (static_assert in account_register.cpp)
	inline constexpr std::size_t kEmailMinLen = 6;
	inline constexpr std::size_t kEmailMaxLen = 64;		// = EMAIL_MAX_LEN = account.email varchar(64)

	inline char Lower(char c)
	{
		return (c >= 'A' && c <= 'Z') ? (char) (c - 'A' + 'a') : c;
	}

	inline bool IsLowerAlnum(char c)
	{
		return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9');
	}

	// Feld aus einem Paket: NUL muss innerhalb von uFieldSize liegen. Liefert die Laenge oder
	// uFieldSize, wenn kein NUL im Feld steht (= ungueltig).
	inline std::size_t FieldLen(const char* c_pField, std::size_t uFieldSize)
	{
		const void* p = memchr(c_pField, 0, uFieldSize);
		return p ? (std::size_t) ((const char*) p - c_pField) : uFieldSize;
	}

	// Login klein nach szOut (Groesse >= kLoginMaxLen + 1); false = ungueltig
	inline bool NormalizeLogin(const char* c_pszIn, std::size_t uLen, char* szOut, std::size_t uOutSize)
	{
		if (uLen < kLoginMinLen || uLen > kLoginMaxLen || uOutSize <= uLen)
			return false;
		for (std::size_t i = 0; i < uLen; ++i)
		{
			const char c = Lower(c_pszIn[i]);
			if (!IsLowerAlnum(c))
				return false;
			szOut[i] = c;
		}
		szOut[uLen] = '\0';
		return true;
	}

	// c_pszLogin bereits klein
	inline bool IsValidPassword(const char* c_pPassword, std::size_t uLen, const char* c_pszLogin)
	{
		if (uLen < kPasswordMinLen || uLen > kPasswordMaxLen)
			return false;

		bool bLetter = false, bDigit = false;
		for (std::size_t i = 0; i < uLen; ++i)
		{
			const char c = c_pPassword[i];
			if (c < 0x20 || c > 0x7E)
				return false;
			if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'))
				bLetter = true;
			else if (c >= '0' && c <= '9')
				bDigit = true;
		}
		if (!bLetter || !bDigit)
			return false;

		// Login-Name (ohne Gross-/Kleinschreibung) nicht im Passwort
		const std::size_t uLoginLen = c_pszLogin ? strlen(c_pszLogin) : 0;
		if (uLoginLen > 0 && uLoginLen <= uLen)
		{
			for (std::size_t i = 0; i + uLoginLen <= uLen; ++i)
			{
				std::size_t k = 0;
				while (k < uLoginLen && Lower(c_pPassword[i + k]) == c_pszLogin[k])
					++k;
				if (k == uLoginLen)
					return false;
			}
		}
		return true;
	}

	// E-Mail: Rand-Leerzeichen weg, klein nach szOut (Groesse >= kEmailMaxLen + 1); false = ungueltig
	inline bool NormalizeEmail(const char* c_pszIn, std::size_t uLen, char* szOut, std::size_t uOutSize)
	{
		std::size_t b = 0, e = uLen;
		while (b < e && (c_pszIn[b] == ' ' || c_pszIn[b] == '\t'))
			++b;
		while (e > b && (c_pszIn[e - 1] == ' ' || c_pszIn[e - 1] == '\t'))
			--e;
		const std::size_t n = e - b;
		if (n < kEmailMinLen || n > kEmailMaxLen || uOutSize <= n)
			return false;

		std::size_t uAt = n;
		for (std::size_t i = 0; i < n; ++i)
		{
			const char c = Lower(c_pszIn[b + i]);
			szOut[i] = c;
			if (c == '@')
			{
				if (uAt != n)
					return false;	// zweites '@'
				uAt = i;
			}
		}
		szOut[n] = '\0';

		if (uAt == n || uAt == 0 || uAt > 64 || uAt + 1 >= n)
			return false;

		// lokaler Teil
		for (std::size_t i = 0; i < uAt; ++i)
		{
			const char c = szOut[i];
			if (!(IsLowerAlnum(c) || c == '.' || c == '_' || c == '%' || c == '+' || c == '-'))
				return false;
			if (c == '.' && (i == 0 || i + 1 == uAt || szOut[i + 1] == '.'))
				return false;
		}

		// Domain: Teile durch '.'
		std::size_t uLabels = 0, uLabelStart = uAt + 1;
		for (std::size_t i = uAt + 1; i <= n; ++i)
		{
			if (i < n && szOut[i] != '.')
			{
				const char c = szOut[i];
				if (!(IsLowerAlnum(c) || c == '-'))
					return false;
				continue;
			}

			const std::size_t uLabelLen = i - uLabelStart;
			if (uLabelLen < 1 || uLabelLen > 63)
				return false;
			if (szOut[uLabelStart] == '-' || szOut[i - 1] == '-')
				return false;
			++uLabels;

			if (i == n)
			{
				// letzter Teil (TLD): mindestens 2 Buchstaben
				if (uLabelLen < 2)
					return false;
				for (std::size_t k = uLabelStart; k < i; ++k)
					if (szOut[k] < 'a' || szOut[k] > 'z')
						return false;
			}
			uLabelStart = i + 1;
		}
		return uLabels >= 2;
	}
}
