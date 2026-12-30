#pragma once

#include <algorithm>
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
