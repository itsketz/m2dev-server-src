#include "stdafx.h"
#include "Config.h"
#include "common/sql_config_line.h"	// [F-03] kMaxLineLength

CConfig::CConfig()
{
}

CConfig::~CConfig()
{
	Destroy();
}

void CConfig::Destroy()
{
	m_valueMap.clear();
}

void CConfig::NextLine(FILE *fp)
{
	int c;

	while ((c = fgetc(fp)) != EOF)
	{
		if (c == '\n')
			return;
	}
}

// [F-03] Wort hoechstens destSize-1 Zeichen; laengere Woerter werden zu Ende gelesen (damit die
// Datei synchron bleibt), *pbTooLong gesetzt und der Eintrag von LoadFile verworfen. Vorher ohne Grenze
// in den 256-Byte-Puffer von LoadFile (Stapelueberlauf bei langen Werten in db.txt).
bool CConfig::GetWord(FILE *fp, char *tar, size_t destSize, bool* pbTooLong)
{
	size_t i = 0;
	int c;
	*pbTooLong = false;

	// Zeichen nur schreiben, solange Platz fuer '\0' bleibt
	auto Put = [&](int ch)
	{
		if (i + 1 < destSize)
			tar[i] = static_cast<char>(ch);
		else
			*pbTooLong = true;
		++i;
	};
	auto Terminate = [&]() { tar[i < destSize ? i : destSize - 1] = '\0'; };

	int semicolon_mode = 0;

	while ((c = fgetc(fp)) != EOF)
	{
		if (c == 13) 
			continue;

		if (semicolon_mode)
		{
			if (c == '"')
			{
				Terminate();
				return true;
			}

			Put(c);
			continue;
		}
		else
		{
			if (i == 0)
			{
				if (c == '"')
				{
					semicolon_mode = 1;
					continue;
				}

				if (c == ' ' || c == '\t' || c == '\n')
				{
					continue;
				}
			}

			if ((c == ' ' || c == '\t' || c == '\n'))
			{
				// ÅÜ.
				Terminate();
				return true;
			}

			Put(c);
		}
	}

	Terminate();
	return (i != 0);
}

// [F-03] Rest der Zeile, hoechstens destSize-1 Zeichen, immer mit '\0' (vorher ohne Grenze und ohne Abschluss).
bool CConfig::GetLine(FILE* fp, char*dest, size_t destSize, bool* pbTooLong)
{
	int c;
	size_t i = 0;
	*pbTooLong = false;
	while ((c = fgetc(fp)) != EOF)
	{
		if (c == '\n')
			break;
		if (c == 13)
			continue;
		if (i + 1 < destSize)
			dest[i++] = static_cast<char>(c);
		else
			*pbTooLong = true;
	}
	dest[i] = '\0';
	return true;
}

bool CConfig::LoadFile(const char* filename)
{
	char 	szTmp[sqlcfg::kMaxLineLength + 1];	// [F-03] Platz fuer SQL_*-Zeilen (common/sql_config_line.h)
	char 	comment[256];
	bool	bTooLong = false;

	FILE *	fp = fopen(filename, "rb");

	if (fp == NULL)
		return false;

	int mode = 0;

	while (GetWord(fp, szTmp, sizeof(szTmp), &bTooLong))
	{
		if (bTooLong)	// [F-03] Eintrag verwerfen; Wert nie ausgeben
		{
			sys_err("%s: %s zu lang (hoechstens %u Zeichen), Eintrag wird ignoriert", filename,
					mode == 2 ? comment : "Schluessel/Wort", static_cast<unsigned>(sizeof(szTmp) - 1));
			fprintf(stderr, "%s: %s zu lang, Eintrag wird ignoriert\n", filename, mode == 2 ? comment : "Schluessel/Wort");
			mode = 0;
			continue;
		}

		if (strcmp(szTmp, "//") == 0)
		{
			NextLine(fp);
			continue;
		}

		switch (mode)
		{
			case 0:
				strlcpy(comment, szTmp, sizeof(comment));
				++mode;
				break;

			case 1:
				if (*szTmp == '=')
					++mode;				
				break;

			case 2:
				mode = 0;
				m_valueMap.insert(std::make_pair(comment, szTmp));
				break;
		}

		// ITEM_ID_RANGE
		if (mode == 2 && strcmp(comment, "ITEM_ID_RANGE") == 0)
		{
			GetLine(fp, szTmp, sizeof(szTmp), &bTooLong);
			if (bTooLong)
				sys_err("%s: %s zu lang, Eintrag wird ignoriert", filename, comment);
			else
				m_valueMap.insert(TValueMap::value_type(comment, szTmp));
			mode = 0;	

		}
		// ITEM_ID_RANGE_END
	}


	// ÆÄÀÏ ´Ý´Â ºÎºÐ.
	fclose(fp);
	return true;
}

std::string * CConfig::Search(const char* key)
{
	itertype(m_valueMap) i = m_valueMap.find(key); 

	if (i == m_valueMap.end())
		return NULL;
	else
		return (&i->second);
}

bool CConfig::GetParam(const char*key, int index, DWORD *Param)
{
	std::string * pstStr = Search(key);
	if (!pstStr)
		return false;

	char szParam[5][32] = {};	// [F-03] Feldbreite 31 (vorher "%s" ohne Grenze), fehlende Felder leer statt uninitialisiert

	if (index < 0 || index >= 5)
		return false;

	sscanf(pstStr->c_str(), "%31s %31s %31s %31s %31s", szParam[0],szParam[1],szParam[2],szParam[3],szParam[4]);

	str_to_number(*Param, szParam[index]);

	sys_log(0, "GetParam %d", *Param);
	return true;
}
const char * CConfig::Get(const char* key)
{
	std::string * pstStr = Search(key);

	if (!pstStr)
	{
		static std::string stTemp = "";
		return stTemp.c_str();
	}

	return pstStr->c_str();
}


bool CConfig::GetValue(const char * key, int* dest)
{
	if (!Search(key))
		return false;

	str_to_number(*dest, Get(key));
	return true;
}

bool CConfig::GetValue(const char * key, float *dest)
{ 
	if (!Search(key))
		return false;

	str_to_number(*dest, Get(key));
	return true;
}

bool CConfig::GetValue(const char * key, DWORD *dest)
{ 
	if (!Search(key))
		return false;

	str_to_number(*dest, Get(key));
	return true;
}

bool CConfig::GetValue(const char * key, BYTE *dest)
{ 
	if (!Search(key))
		return false;

	*dest = *(BYTE *) Get(key);
	return true;
}

bool CConfig::GetValue(const char * key, char *dest, size_t destSize)
{ 
	if (!Search(key))
		return false;

	strlcpy(dest, Get(key), destSize);

	if (!*dest)
		return false;

	return true;
}

bool CConfig::GetTwoValue(const char* key, DWORD * dest1, DWORD *dest2)
{
	if (!GetParam(key, 0, dest1))
		return false;

	if (!GetParam(key, 1, dest2))
		return false;

	return true;
}

