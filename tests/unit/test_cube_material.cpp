// [B7-01] Unit-Test zu game/cube_material.h (Doppelte Materialien im Cube-Informationstext).
//   ohne Argument : prueft die neue Funktion, Exit 0 = alles richtig
//   --old-skip    : alte Schleife, Fall "Element uebersprungen" (Exit 0, wenn der Fehler auftritt)
//   --old-cut     : [B7-03] alte Textbildung ohne festes Material (Exit 0, wenn die letzte Ziffer fehlt)
//   --old-overrun : alte Schleife, letztes Element geloescht -> liest hinter das Ende (ASan bricht ab)
#include <cstdio>
#include <cstring>
#include <tuple>

#include "cube_material.h"

struct Value	// wie CUBE_VALUE (game/cube.h)
{
	unsigned int	vnum;
	int				count;
	bool operator == (const Value& b) const { return std::tie(vnum, count) == std::tie(b.vnum, b.count); }
};
typedef std::vector<Value> Values;

// Stand vor [B7-01] (src@49de5ac, game/cube.cpp Cube_MakeCubeInformationText)
static void OldRemove(Values& material, const Values& listed)
{
	for (Values::const_iterator matIter = listed.begin(); listed.end() != matIter; ++matIter)
	{
		for (Values::iterator targetIter = material.begin(); material.end() != targetIter; ++targetIter)
		{
			if (*targetIter == *matIter)
			{
				targetIter = material.erase(targetIter);
			}
		}
	}
}

// Stand vor [B7-03] (src@c19f347, game/cube.cpp Cube_MakeCubeInformationText)
static std::string OldText(const Values& alternatives, const Values& material)
{
	std::string text;

	if (0 < alternatives.size())
	{
		for (const Value& v : alternatives)
			text += std::to_string(v.vnum) + ',' + std::to_string(v.count) + '|';

		text.erase(text.size() - 1);

		if (0 < material.size())
			text.push_back('&');
	}

	for (const Value& v : material)
		text += std::to_string(v.vnum) + ',' + std::to_string(v.count) + '&';

	text.erase(text.size() - 1);
	return text;
}

static int s_failed = 0;

static void CheckText(const char* name, const Values& alternatives, const Values& material, const std::string& expected)
{
	const std::string text = Cube_MaterialText(alternatives, material);
	const bool ok = text == expected;
	std::printf("%s Text %s: \"%s\"\n", ok ? "PASS" : "FAIL", name, text.c_str());
	if (!ok)
		++s_failed;
}

static void Check(const char* name, Values material, const Values& listed, const Values& expected)
{
	Cube_RemoveListedMaterials(material, listed);
	const bool ok = material == expected;
	std::printf("%s %s\n", ok ? "PASS" : "FAIL", name);
	if (!ok)
		++s_failed;
}

int main(int argc, char** argv)
{
	if (argc > 1 && 0 == std::strcmp(argv[1], "--old-skip"))
	{
		Values material = { {1, 1}, {1, 1}, {2, 1} };
		OldRemove(material, { {1, 1} });
		const bool skipped = material == Values{ {1, 1}, {2, 1} };
		std::printf("alte Schleife: %zu Eintraege uebrig (richtig: 1)\n", material.size());
		return skipped ? 0 : 1;
	}

	if (argc > 1 && 0 == std::strcmp(argv[1], "--old-cut"))
	{
		const std::string text = OldText({ {145, 1}, {146, 10} }, {});
		std::printf("alte Textbildung: \"%s\" (richtig: \"145,1|146,10\")\n", text.c_str());
		return text == "145,1|146,1" ? 0 : 1;
	}

	if (argc > 1 && 0 == std::strcmp(argv[1], "--old-overrun"))
	{
		Values material = { {2, 1}, {3, 1} };	// capacity == size
		OldRemove(material, { {3, 1} });
		std::printf("alte Schleife ohne Fehlerbericht beendet\n");
		return 0;
	}

	Check("letztes Element", { {2, 1}, {3, 1} }, { {3, 1} }, { {2, 1} });
	Check("aufeinanderfolgende Doppelte", { {1, 1}, {1, 1}, {2, 1} }, { {1, 1} }, { {2, 1} });
	Check("zwei Treffer nebeneinander", { {1, 1}, {2, 1}, {3, 1} }, { {1, 1}, {2, 1} }, { {3, 1} });
	Check("alles entfernt", { {1, 1}, {2, 1} }, { {1, 1}, {2, 1} }, {});
	Check("andere Anzahl bleibt", { {1, 2}, {5, 1} }, { {1, 1} }, { {1, 2}, {5, 1} });
	Check("leere Liste", { {1, 1} }, {}, { {1, 1} });
	Check("leeres Material", {}, { {1, 1} }, {});
	Check("Waffenrezept", { {145, 1}, {30500, 10}, {30505, 10} }, { {145, 1}, {146, 1}, {149, 1} }, { {30500, 10}, {30505, 10} });

	CheckText("nur Alternativen", { {145, 1}, {146, 10} }, {}, "145,1|146,10");
	CheckText("Alternativen und Material", { {145, 1}, {146, 1} }, { {30500, 10}, {30505, 5} }, "145,1|146,1&30500,10&30505,5");
	CheckText("nur Material", {}, { {30500, 10}, {30505, 5} }, "30500,10&30505,5");
	CheckText("eine Alternative", { {145, 25} }, {}, "145,25");
	CheckText("leer", {}, {}, "");

	auto known = [](unsigned int vnum) { return vnum != 99999; };
	const Values unknown = { {145, 1}, {99999, 2} };
	const Value* p = Cube_FindUnknownMaterial(unknown, known);
	const bool found = p && p->vnum == 99999;
	const bool none = !Cube_FindUnknownMaterial(Values{ {145, 1} }, known) && !Cube_FindUnknownMaterial(Values{}, known);
	std::printf("%s unbekannte Material-Vnum gefunden\n", found ? "PASS" : "FAIL");
	std::printf("%s bekannte/leere Liste ohne Fund\n", none ? "PASS" : "FAIL");
	s_failed += !found + !none;

	std::printf("ERGEBNIS: %d Fehler\n", s_failed);
	return s_failed ? 1 : 0;
}
