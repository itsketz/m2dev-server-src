#ifndef __INC_METIN2_GAME_LOCALE_H__
#define __INC_METIN2_GAME_LOCALE_H__

#include "libthecore/log.h"	// M2_FORMAT_ARG ([2a-16])

extern "C"
{
	void locale_init(const char *filename); 
	const char *locale_find(const char *string) M2_FORMAT_ARG(1);

	extern int g_iUseLocale;

#define LC_TEXT(str) locale_find(str)
};

#endif
