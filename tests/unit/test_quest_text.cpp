// [B4-18] game/quest_packet_text.h: Textfelder fester Laenge in GC::QUEST_INFO.
// Quelle und Ziel liegen exakt passend auf dem Heap, damit ASan jeden Zugriff daneben meldet.
#include "quest_packet_text.h"

#include <cstdio>
#include <cstdlib>
#include <memory>
#include <string>

static int s_fail = 0;

template <std::size_t N>
static void Check(const char * name, const std::string & src, const std::string & want)
{
	std::unique_ptr<char[]> exact(new char[src.size()]);	// ohne Nullbyte
	std::memcpy(exact.get(), src.data(), src.size());

	struct Field { char text[N]; };
	auto f = std::make_unique<Field>();
	std::memset(f->text, 0x5a, N);
	CopyQuestPacketText(f->text, std::string_view(exact.get(), src.size()));

	std::string whole(f->text, N), expect = want;
	expect.resize(N, '\0');

	if (whole != expect)
	{
		std::printf("FAIL %s\n", name);
		++s_fail;
	}
}

int main()
{
	Check<17>("leer", "", "");
	Check<17>("kurz", "Remaining ", "Remaining ");
	Check<17>("genau 16", std::string(16, 'a'), std::string(16, 'a'));
	Check<17>("17", std::string(17, 'a'), std::string(16, 'a'));
	Check<31>("lang", std::string(200, 'x'), std::string(30, 'x'));
	Check<17>("2 Byte auf der Grenze", std::string(15, 'a') + "\xc3\xbc" + "b", std::string(15, 'a'));
	Check<17>("2 Byte passt genau", std::string(14, 'a') + "\xc3\xbc" + "b", std::string(14, 'a') + "\xc3\xbc");
	Check<17>("3 Byte auf der Grenze", std::string(14, 'a') + "\xe2\x82\xac", std::string(14, 'a'));
	Check<17>("4 Byte auf der Grenze", std::string(13, 'a') + "\xf0\x9f\x98\x80", std::string(13, 'a'));
	Check<25>("kein UTF-8 (nur Folgebytes)", std::string(40, '\x80'), std::string(21, '\x80'));

	if (s_fail)
		return EXIT_FAILURE;

	std::puts("PASS unit: quest_text");
	return EXIT_SUCCESS;
}
