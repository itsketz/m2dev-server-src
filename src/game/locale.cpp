
#include "stdafx.h"
#include "locale_service.h"
#include "locale_text.h"

#include <cctype>

// [F-04a] Eine Tabelle je geladener Sprache (frueher eine einzige std::map localeString).
// Beschreibung in locale_text.h.

int g_iUseLocale = 0;

namespace
{
	struct SLanguage
	{
		std::string stCode;
		std::unordered_map<std::string, std::string> mapText;	// Schluessel -> Text (Knoten bleiben an ihrem Platz)
	};

	std::vector<SLanguage> s_vecLanguage;	// Platz fuer LANGUAGE_MAX reserviert, waechst nach Load() nicht mehr
	int s_iDefaultLanguage = 0;
	int s_iEnglish = -1;					// Rueckfallsprache "en", -1 = nicht geladen

	// jeder von LC_TEXT gelieferte Zeiger -> Schluessel (zeigt auf den Map-Schluessel)
	std::unordered_map<const char*, const std::string*> s_mapKnownText;

	// Schluessel ohne Eintrag in allen Rueckfallsprachen: "@0949" + Schluessel (wie bisher),
	// je Schluessel ein fester Puffer (frueher ein gemeinsamer static-Puffer)
	std::unordered_map<std::string, std::string> s_mapMissing;
	enum { MISSING_CACHE_MAX = 8192 };
	char s_szMissingOverflow[1024] = "@0949";

	std::set<std::string> s_setMissingLogged;	// "<sprache>\x1f<schluessel>": Fehlmeldung nur einmal

	std::string s_stConfigLanguages;
	std::string s_stConfigDefault = "en";

	thread_local int s_iCurrentLanguage = -1;	// -1 = keine ScopedLanguage aktiv

	const char ML_MARK[] = "\x1b" "ML";	// Mehrsprachen-Text
	const char ML_SEP_LANG = '\x1f';
	const char ML_SEP_TEXT = '\x1d';

	bool IsLocaleActive()
	{
		return !(0 == g_iUseLocale || LC_IsKorea() || LC_IsWE_Korea());
	}

	bool IsValidCode(const std::string& c_rstCode)
	{
		if (c_rstCode.empty() || c_rstCode.size() > locale_text::LANGUAGE_CODE_MAX_LEN)
			return false;

		for (char c : c_rstCode)
			if (c < 'a' || c > 'z')
				return false;

		return true;
	}

	std::string ToLowerCopy(const std::string& c_rst)
	{
		std::string st(c_rst);
		for (char& c : st)
			c = (char) tolower((unsigned char) c);
		return st;
	}

	int FindCode(const std::string& c_rstCode)
	{
		for (size_t i = 0; i < s_vecLanguage.size(); ++i)
			if (s_vecLanguage[i].stCode == c_rstCode)
				return (int) i;
		return -1;
	}

	const char* MissingText(const char* c_pszKey)
	{
		auto it = s_mapMissing.find(c_pszKey);
		if (it != s_mapMissing.end())
			return it->second.c_str();

		if (s_setMissingLogged.insert(std::string("\x1f") + c_pszKey).second)
			sys_err("LOCALE_ERROR: \"%s\";", c_pszKey);

		if (s_mapMissing.size() >= MISSING_CACHE_MAX)
		{
			// Notbremse (nur bei sehr vielen verschiedenen unbekannten Texten): alter Puffer
			strlcpy(s_szMissingOverflow + 5, c_pszKey, sizeof(s_szMissingOverflow) - 5);
			return s_szMissingOverflow;
		}

		it = s_mapMissing.emplace(c_pszKey, std::string("@0949") + c_pszKey).first;
		s_mapKnownText[it->second.c_str()] = &it->first;
		return it->second.c_str();
	}

	// Schluessel -> Text in lang, Rueckfall Englisch -> Schluessel
	const char* Resolve(const char* c_pszKey, int lang)
	{
		if (lang < 0 || lang >= (int) s_vecLanguage.size())
			lang = s_iDefaultLanguage;

		if (lang < (int) s_vecLanguage.size())
		{
			const SLanguage& c_rkLang = s_vecLanguage[lang];
			auto it = c_rkLang.mapText.find(c_pszKey);
			if (it != c_rkLang.mapText.end())
				return it->second.c_str();

			if (lang != s_iEnglish && s_iEnglish >= 0)
			{
				if (s_setMissingLogged.insert(c_rkLang.stCode + "\x1f" + c_pszKey).second)
					sys_log(0, "LOCALE_MISSING: %s \"%s\" (English used)", c_rkLang.stCode.c_str(), c_pszKey);

				const SLanguage& c_rkEn = s_vecLanguage[s_iEnglish];
				auto itEn = c_rkEn.mapText.find(c_pszKey);
				if (itEn != c_rkEn.mapText.end())
					return itEn->second.c_str();
			}
		}

		return MissingText(c_pszKey);
	}

	// ---------------------------------------------------------------- Datei lesen (Format wie bisher)
	const char *quote_find_end(const char *string)
	{
		const char  *tmp = string;
		int         quote = 0;

		while (*tmp)
		{
			if (quote && *tmp == '\\' && *(tmp + 1))
			{
				// \ 다음 문자가 " 면 스킵한다.
				switch (*(tmp + 1))
				{
					case '"':
						tmp += 2;
						continue;
				}
			}
			else if (*tmp == '"')
			{
				quote = !quote;
			}
			else if (!quote && *tmp == ';')
				return (tmp);

			tmp++;
		}

		return (NULL);
	}

	char *locale_convert(const char *src, int len)
	{
		const char	*tmp;
		int		i, j;
		char	*buf, *dest;
		int		start = 0;
		char	last_char = 0;

		if (!len)
			return NULL;

		buf = M2_NEW char[len + 1];

		for (j = i = 0, tmp = src, dest = buf; i < len; i++, tmp++)
		{
			if (*tmp == '"')
			{
				if (last_char != '\\')
					start = !start;
				else
					goto ENCODE;
			}
			else if (*tmp == ';')
			{
				if (last_char != '\\' && !start)
					break;
				else
					goto ENCODE;
			}
			else if (start)
			{
ENCODE:
				if (*tmp == '\\' && *(tmp + 1) == 'n')
				{
					*(dest++) = '\n';
					tmp++;
					last_char = '\n';
				}
				else
				{
					*(dest++) = *tmp;
					last_char = *tmp;
				}

				j++;
			}
		}

		if (!j)
		{
			M2_DELETE_ARRAY(buf);
			return NULL;
		}

		*dest = '\0';
		return (buf);
	}

	#define NUM_LOCALES 2

	// liest Paare "Schluessel"; "Text"; in die Tabelle (erster Eintrag gewinnt, wie bisher);
	// false = Datei nicht vorhanden
	bool LoadFile(const char *filename, SLanguage& rkLang)
	{
		FILE        *fp = fopen(filename, "rb");
		char        *buf;

		if (!fp)
			return false;

		fseek(fp, 0L, SEEK_END);
		int i = ftell(fp);
		fseek(fp, 0L, SEEK_SET);

		if (i < 0)
		{
			fclose(fp);
			return false;
		}

		i++;

		buf = M2_NEW char[i];

		memset(buf, 0, i);

		if (fread(buf, i - 1, sizeof(char), fp) != sizeof(char) && i > 1)
			sys_err("locale_read: short read %s", filename);

		fclose(fp);

		const char * tmp;
		const char * end;

		char *	strings[NUM_LOCALES];

		tmp = buf;

		// UTF-8-BOM am Dateianfang ueberspringen
		if ((unsigned char) tmp[0] == 0xEF && (unsigned char) tmp[1] == 0xBB && (unsigned char) tmp[2] == 0xBF)
			tmp += 3;

		int iDropped = 0;

		do
		{
			for (i = 0; i < NUM_LOCALES; i++)
				strings[i] = NULL;

			if (*tmp == '"')
			{
				for (i = 0; i < NUM_LOCALES; i++)
				{
					if (!(end = quote_find_end(tmp)))
						break;

					strings[i] = locale_convert(tmp, end - tmp);
					tmp = ++end;

					while (*tmp == '\n' || *tmp == '\r' || *tmp == ' ') tmp++;

					if (i + 1 == NUM_LOCALES)
						break;

					if (*tmp != '"')
					{
						sys_err("locale_init: invalid format filename %s", filename);
						break;
					}
				}

				if (strings[0] == NULL || strings[1] == NULL)
				{
					for (i = 0; i < NUM_LOCALES; i++)
						if (strings[i])
							M2_DELETE_ARRAY(strings[i]);
					break;
				}

				// [F-04a] Text muss dieselben Platzhalter haben wie der Schluessel, sonst liest
				// ChatPacket/snprintf die Argumente falsch -> Eintrag nicht uebernehmen
				// (ein einzelnes '%' im Schluessel ist erlaubt, massgeblich ist der Text - wie
				// check_placeholders.py --locale-string)
				std::string stKeySig, stTextSig;
				locale_text::PlaceholderSignature(strings[0], stKeySig);
				const bool bTextOk = locale_text::PlaceholderSignature(strings[1], stTextSig);

				if (!bTextOk || stKeySig != stTextSig)
				{
					sys_err("LOCALE_PLACEHOLDER: %s: \"%s\" -> \"%s\": placeholders differ (%s / %s), entry ignored",
							filename, strings[0], strings[1], stKeySig.c_str(), stTextSig.c_str());
					++iDropped;
				}
				else if (rkLang.mapText.find(strings[0]) == rkLang.mapText.end())
					rkLang.mapText.emplace(strings[0], strings[1]);

				for (i = 0; i < NUM_LOCALES; i++)
					if (strings[i])
						M2_DELETE_ARRAY(strings[i]);
			}
			else
			{
				tmp = strchr(tmp, '\n');

				if (tmp)
					tmp++;
			}
		}
		while (tmp && *tmp);

		M2_DELETE_ARRAY(buf);

		fprintf(stderr, "LocaleService %s (%s: %zu texts%s)\n", filename, rkLang.stCode.c_str(), rkLang.mapText.size(),
				iDropped ? ", entries ignored - see syserr" : "");
		return true;
	}

	std::string DirName(const std::string& c_rstPath)
	{
		const size_t pos = c_rstPath.find_last_of("/\\");
		return pos == std::string::npos ? std::string(".") : c_rstPath.substr(0, pos);
	}

	void AppendSanitized(std::string& rstOut, const std::string& c_rstText)
	{
		for (char c : c_rstText)
			if (c != ML_SEP_LANG && c != ML_SEP_TEXT && c != '\x1b')
				rstOut += c;
	}
}

// ==================================================================== LC_TEXT
const char * locale_find(const char *string)
{
	if (!IsLocaleActive() || !string)
		return (string);

	return Resolve(string, locale_text::GetCurrentLanguage());
}

namespace locale_text
{
	bool ParseConfigToken(const char* c_pszToken, const char* c_pszValue)
	{
		if (!strcasecmp(c_pszToken, "locale_languages"))
		{
			s_stConfigLanguages = c_pszValue;
			return true;
		}

		if (!strcasecmp(c_pszToken, "locale_default_language"))
		{
			s_stConfigDefault = ToLowerCopy(c_pszValue);
			return true;
		}

		return false;
	}

	void Load(const std::string& c_rstBaseFile)
	{
		s_vecLanguage.clear();
		s_vecLanguage.reserve(LANGUAGE_MAX);
		s_mapKnownText.clear();
		s_iDefaultLanguage = 0;
		s_iEnglish = -1;

		std::string stDefault = s_stConfigDefault;
		if (!IsValidCode(stDefault))
		{
			sys_err("LOCALE_DEFAULT_LANGUAGE: invalid code \"%s\", using en", stDefault.c_str());
			stDefault = "en";
		}

		// Liste: Standardsprache zuerst, dann LOCALE_LANGUAGES in Reihenfolge, ohne Doppelte
		std::vector<std::string> vecCodes;
		vecCodes.push_back(stDefault);
		{
			std::string stList = ToLowerCopy(s_stConfigLanguages);
			for (char& c : stList)
				if (c == ',' || c == ';' || c == '\t')
					c = ' ';

			size_t pos = 0;
			while (pos < stList.size())
			{
				const size_t posEnd = stList.find(' ', pos);
				const std::string stCode = stList.substr(pos, posEnd == std::string::npos ? std::string::npos : posEnd - pos);
				pos = posEnd == std::string::npos ? stList.size() : posEnd + 1;

				if (stCode.empty())
					continue;

				if (!IsValidCode(stCode))
				{
					sys_err("LOCALE_LANGUAGES: invalid code \"%s\" ignored (1-%d letters a-z)", stCode.c_str(), (int) LANGUAGE_CODE_MAX_LEN);
					continue;
				}

				if (std::find(vecCodes.begin(), vecCodes.end(), stCode) != vecCodes.end())
					continue;

				if (vecCodes.size() >= LANGUAGE_MAX)
				{
					sys_err("LOCALE_LANGUAGES: more than %d languages, \"%s\" ignored", (int) LANGUAGE_MAX, stCode.c_str());
					continue;
				}

				vecCodes.push_back(stCode);
			}
		}

		const std::string stDir = DirName(c_rstBaseFile);

		for (const std::string& c_rstCode : vecCodes)
		{
			const std::string stFile = (c_rstCode == "en") ? c_rstBaseFile : stDir + "/locale_string_" + c_rstCode + ".txt";

			s_vecLanguage.emplace_back();
			SLanguage& rkLang = s_vecLanguage.back();
			rkLang.stCode = c_rstCode;

			if (!LoadFile(stFile.c_str(), rkLang))
			{
				if (&rkLang == &s_vecLanguage.front())
				{
					// Standardsprache bleibt (leer) erhalten: Rueckfall auf Englisch/Schluessel
					sys_err("LOCALE: default language %s: file %s not found", c_rstCode.c_str(), stFile.c_str());
				}
				else
				{
					sys_err("LOCALE: language %s: file %s not found, language not available", c_rstCode.c_str(), stFile.c_str());
					s_vecLanguage.pop_back();
					continue;
				}
			}
		}

		s_iEnglish = FindCode("en");

		for (SLanguage& rkLang : s_vecLanguage)
			for (const auto& c_rkPair : rkLang.mapText)
				s_mapKnownText[c_rkPair.second.c_str()] = &c_rkPair.first;

		std::string stCodes;
		for (const SLanguage& c_rkLang : s_vecLanguage)
			stCodes += (stCodes.empty() ? "" : " ") + c_rkLang.stCode;

		sys_log(0, "LOCALE: %zu language(s): %s, default %s, fallback %s", s_vecLanguage.size(), stCodes.c_str(),
				s_vecLanguage.front().stCode.c_str(), s_iEnglish >= 0 ? "en" : "key");
		fprintf(stderr, "LocaleService languages: %s (default %s)\n", stCodes.c_str(), s_vecLanguage.front().stCode.c_str());
	}

	size_t GetLanguageCount()
	{
		return s_vecLanguage.size();
	}

	LangId GetDefaultLanguage()
	{
		return (LangId) s_iDefaultLanguage;
	}

	const char* GetLanguageCode(LangId lang)
	{
		if (lang < s_vecLanguage.size())
			return s_vecLanguage[lang].stCode.c_str();

		return s_vecLanguage.empty() ? "en" : s_vecLanguage[s_iDefaultLanguage].stCode.c_str();
	}

	bool FindLanguage(const char* c_pszCode, size_t uiMaxLen, LangId& rLang)
	{
		rLang = GetDefaultLanguage();

		if (!c_pszCode)
			return false;

		std::string stCode;
		for (size_t i = 0; i < uiMaxLen && c_pszCode[i]; ++i)
			stCode += (char) tolower((unsigned char) c_pszCode[i]);

		if (!IsValidCode(stCode))
			return false;

		const int iLang = FindCode(stCode);
		if (iLang < 0)
			return false;

		rLang = (LangId) iLang;
		return true;
	}

	LangId GetCurrentLanguage()
	{
		if (s_iCurrentLanguage >= 0 && s_iCurrentLanguage < (int) s_vecLanguage.size())
			return (LangId) s_iCurrentLanguage;

		return GetDefaultLanguage();
	}

	ScopedLanguage::ScopedLanguage(LangId lang) : m_iPrev(s_iCurrentLanguage)
	{
		s_iCurrentLanguage = lang;
	}

	ScopedLanguage::~ScopedLanguage()
	{
		s_iCurrentLanguage = m_iPrev;
	}

	bool IsKnownText(const char* c_pszText)
	{
		return c_pszText && s_mapKnownText.find(c_pszText) != s_mapKnownText.end();
	}

	const char* Translate(const char* c_pszText, LangId lang)
	{
		if (!c_pszText || !IsLocaleActive() || s_vecLanguage.size() <= 1)
			return c_pszText;

		auto it = s_mapKnownText.find(c_pszText);
		if (it == s_mapKnownText.end())
			return c_pszText;

		return Resolve(it->second->c_str(), lang);
	}

	bool IsMulti(const char* c_pszText)
	{
		return c_pszText && c_pszText[0] == ML_MARK[0] && c_pszText[1] == ML_MARK[1] && c_pszText[2] == ML_MARK[2]
			&& c_pszText[3] == ML_SEP_LANG;
	}

	std::string BuildAll(const std::function<std::string()>& fnBuild)
	{
		if (s_vecLanguage.size() <= 1 || !IsLocaleActive())
			return fnBuild();

		std::string stOut(ML_MARK);
		for (size_t i = 0; i < s_vecLanguage.size(); ++i)
		{
			ScopedLanguage kScope((LangId) i);
			stOut += ML_SEP_LANG;
			stOut += s_vecLanguage[i].stCode;
			stOut += ML_SEP_TEXT;
			AppendSanitized(stOut, fnBuild());
		}

		return stOut;
	}

	std::string AllLanguages(const char* c_pszText)
	{
		if (!c_pszText)
			return std::string();

		if (s_vecLanguage.size() <= 1 || !IsKnownText(c_pszText))
			return c_pszText;

		return BuildAll([c_pszText]() { return std::string(Translate(c_pszText, GetCurrentLanguage())); });
	}

	std::string_view Select(const char* c_pszText, LangId lang)
	{
		if (!c_pszText)
			return std::string_view();

		if (!IsMulti(c_pszText))
			return std::string_view(c_pszText);

		const std::string_view svWanted(GetLanguageCode(lang));
		const std::string_view svDefault(GetLanguageCode(GetDefaultLanguage()));
		std::string_view svFirst, svDefaultText;
		bool bFirst = false, bDefault = false;

		const char* p = c_pszText + 3;
		while (*p == ML_SEP_LANG)
		{
			const char* pCode = p + 1;
			const char* pCodeEnd = strchr(pCode, ML_SEP_TEXT);
			if (!pCodeEnd)
				break;

			const char* pText = pCodeEnd + 1;
			const char* pTextEnd = strchr(pText, ML_SEP_LANG);
			if (!pTextEnd)
				pTextEnd = pText + strlen(pText);

			const std::string_view svCode(pCode, pCodeEnd - pCode);
			const std::string_view svText(pText, pTextEnd - pText);

			if (svCode == svWanted)
				return svText;

			if (!bDefault && svCode == svDefault)
			{
				svDefaultText = svText;
				bDefault = true;
			}

			if (!bFirst)
			{
				svFirst = svText;
				bFirst = true;
			}

			p = pTextEnd;
		}

		if (bDefault)
			return svDefaultText;

		if (bFirst)
			return svFirst;

		return std::string_view(c_pszText);
	}

	bool PlaceholderSignature(const char* c_pszText, std::string& rstSig)
	{
		rstSig.clear();
		if (!c_pszText)
			return true;

		bool bOk = true;
		const char* p = c_pszText;

		while ((p = strchr(p, '%')) != NULL)
		{
			const char* q = p + 1;

			if (*q == '%')
			{
				p = q + 1;
				continue;
			}

			std::string stSpec;

			while (*q && strchr("-+ #0", *q))
				++q;

			if (*q == '*')
			{
				stSpec += "*,";
				++q;
			}
			else
				while (isdigit((unsigned char) *q))
					++q;

			if (*q == '$')	// Positionsangabe (%1$d): nicht erlaubt
				bOk = false;

			if (*q == '.')
			{
				++q;
				if (*q == '*')
				{
					stSpec += "*,";
					++q;
				}
				else
					while (isdigit((unsigned char) *q))
						++q;
			}

			std::string stLen;
			if ((q[0] == 'h' && q[1] == 'h') || (q[0] == 'l' && q[1] == 'l'))
			{
				stLen.assign(q, 2);
				q += 2;
			}
			else if (*q && strchr("hlzjtL", *q))
			{
				stLen.assign(q, 1);
				++q;
			}

			if (*q && strchr("diouxXeEfgGcsp", *q))
			{
				stSpec += stLen;
				stSpec += *q;
				rstSig += stSpec;
				rstSig += ' ';
				p = q + 1;
			}
			else
			{
				// einzelnes '%' ohne gueltige Umwandlung (oder %n, schreibt in den Speicher):
				// als Format gelesen nicht erlaubt
				bOk = false;
				p = p + 1;
			}
		}

		return bOk;
	}
}
