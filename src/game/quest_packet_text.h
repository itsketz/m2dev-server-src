#pragma once

#include <cstddef>
#include <cstring>
#include <string_view>

// [B4-18] Textfelder fester Laenge in GC::QUEST_INFO: nie hinter der Quelle lesen, Rest des Felds 0,
// immer mindestens ein Nullbyte. Zu lange Texte werden gekuerzt, ohne ein UTF-8-Zeichen zu zerteilen.
template <std::size_t N>
inline void CopyQuestPacketText(char (&dst)[N], std::string_view src)
{
	static_assert(N > 0);

	std::size_t len = src.size();

	if (len > N - 1)
	{
		len = N - 1;

		// src[len] ist das erste weggelassene Byte: ist es ein Folgebyte (10xxxxxx), faellt das ganze Zeichen weg
		for (int i = 0; i < 3 && len > 0 && (static_cast<unsigned char>(src[len]) & 0xC0) == 0x80; ++i)
			--len;
	}

	std::memset(dst, 0, N);
	std::memcpy(dst, src.data(), len);
}
