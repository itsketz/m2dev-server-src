#pragma once

#include <algorithm>
#include <string>
#include <vector>

// [B7-01] Entfernt aus material alle Eintraege, die auch in listed stehen (Vergleich mit operator==).
// Eigene Datei ohne Server-Abhaengigkeiten, damit tests/unit genau diesen Code prueft.
template <typename TValue>
void Cube_RemoveListedMaterials(std::vector<TValue>& material, const std::vector<TValue>& listed)
{
	std::erase_if(material, [&listed](const TValue& value)
	{
		return std::find(listed.begin(), listed.end(), value) != listed.end();
	});
}

// [B7-03] Materialtext fuer den Client: "a,1|b,1&c,5" (erst die Alternativen mit '|', dann die festen Materialien mit
// '&'). Jeder Trenner steht nur zwischen zwei Eintraegen; auch eine leere Liste kuerzt keine Ziffer.
template <typename TValue>
std::string Cube_MaterialText(const std::vector<TValue>& alternatives, const std::vector<TValue>& material)
{
	std::string text;

	auto append = [&text](const std::vector<TValue>& values, char separator)
	{
		for (size_t i = 0; i < values.size(); ++i)
		{
			if (i > 0)
				text += separator;

			text += std::to_string(values[i].vnum) + ',' + std::to_string(values[i].count);
		}
	};

	append(alternatives, '|');

	if (!alternatives.empty() && !material.empty())
		text += '&';

	append(material, '&');
	return text;
}

// [B7-03] Erstes Material, das isKnown(vnum) nicht kennt; nullptr = alle bekannt.
template <typename TValue, typename TIsKnown>
const TValue* Cube_FindUnknownMaterial(const std::vector<TValue>& material, TIsKnown isKnown)
{
	for (const TValue& value : material)
	{
		if (!isKnown(value.vnum))
			return &value;
	}

	return nullptr;
}
