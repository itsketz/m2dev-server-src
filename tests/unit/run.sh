#!/usr/bin/env bash
# Unit-Tests ohne Serverprozesse: mit ASan+UBSan uebersetzen und ausfuehren. Aufruf: tests/unit/run.sh
# tests/run.sh ruft das Skript bei den Sammlungen ci und all auf.
set -euo pipefail
UNIT=$(cd "$(dirname "$0")" && pwd)
OUT=$(mktemp -d)
trap 'rm -rf "$OUT"' EXIT
export ASAN_OPTIONS=halt_on_error=1 UBSAN_OPTIONS=halt_on_error=1

# [B7-01] game/cube_material.h
"${CXX_UNIT:-clang++}" -std=c++23 -g -O0 -Wall -Wextra -Werror -fsanitize=address,undefined -fno-sanitize-recover=all \
	-I "$UNIT/../../src/game" "$UNIT/test_cube_material.cpp" -o "$OUT/cube_material"
"$OUT/cube_material"
# Gegenprobe: der Test muss den alten Fehler sehen
"$OUT/cube_material" --old-skip
"$OUT/cube_material" --old-cut	# [B7-03]
if "$OUT/cube_material" --old-overrun >"$OUT/old.txt" 2>&1; then
	echo "FAIL: ASan hat die alte Schleife nicht gemeldet"; exit 1
fi
grep -q 'ERROR: AddressSanitizer: heap-buffer-overflow' "$OUT/old.txt" || { cat "$OUT/old.txt"; echo "FAIL: unerwarteter Abbruch"; exit 1; }
grep -m3 -E 'ERROR: AddressSanitizer|READ of size|OldRemove' "$OUT/old.txt"
echo "PASS unit: cube_material"

# [B4-08] Muster top()-Referenz + pop() (db/GuildManager.cpp)
"${CXX_UNIT:-clang++}" -std=c++23 -g -O0 -Wall -Wextra -Werror -fsanitize=address,undefined -fno-sanitize-recover=all \
	-D_GLIBCXX_SANITIZE_VECTOR "$UNIT/test_pq_pop.cpp" -o "$OUT/pq_pop"
"$OUT/pq_pop"
"$OUT/pq_pop" --old-wrong
if "$OUT/pq_pop" --old-dangling >"$OUT/old.txt" 2>&1; then
	echo "FAIL: ASan hat die alte Referenz nicht gemeldet"; exit 1
fi
grep -q 'ERROR: AddressSanitizer: container-overflow' "$OUT/old.txt" || { cat "$OUT/old.txt"; echo "FAIL: unerwarteter Abbruch"; exit 1; }
grep -m3 -E 'ERROR: AddressSanitizer|READ of size|in Drain' "$OUT/old.txt"
echo "PASS unit: pq_pop"

# [B4-18] game/quest_packet_text.h
"${CXX_UNIT:-clang++}" -std=c++23 -g -O0 -Wall -Wextra -Werror -fsanitize=address,undefined -fno-sanitize-recover=all \
	-I "$UNIT/../../src/game" "$UNIT/test_quest_text.cpp" -o "$OUT/quest_text"
"$OUT/quest_text"
