#!/bin/sh
# [2b-10]/[R2-15] Client-Paketrahmen-Testgeruest (DispatchPacket, Laengenpruefung, Restbytes) gegen die ECHTEN
# Client-Header bauen und ausfuehren (g++ und clang++, ASan/UBSan).
# Aufruf: run_dispatch.sh [client-src-checkout]   (Standard: $M2T_CLIENT_SRC bzw. ../m2dev-client-src neben diesem Repo)
set -eu
HERE=$(cd "$(dirname "$0")" && pwd)
CL=${1:-${M2T_CLIENT_SRC:-$(dirname "$(dirname "$(dirname "$HERE")")")/m2dev-client-src}}
R=$CL/src
[ -f "$R/EterLib/RingBuffer.h" ] || { echo "Client-Quellen nicht gefunden: $R" >&2; exit 2; }
OUT=${M2T_GEN:-${TMPDIR:-/tmp}}/packets; mkdir -p "$OUT"
F="-std=c++17 -g -O1 -Wall -Wextra -fno-omit-frame-pointer -fsanitize=address,undefined -fno-sanitize-recover=undefined -I$R/EterLib -I$R/UserInterface"
rc=0
for cxx in g++ clang++; do
	command -v $cxx >/dev/null || { echo "== $cxx fehlt, uebersprungen"; continue; }
	echo "== $cxx"
	$cxx $F "$HERE/dispatch_harness.cpp" -o "$OUT/dispatch_$cxx"
	"$OUT/dispatch_$cxx" "$@" > "$OUT/dispatch_$cxx.txt" 2>&1 || rc=1
	tail -1 "$OUT/dispatch_$cxx.txt"
	grep -q 'ERGEBNIS: [0-9]* bestanden, 0 Fehler' "$OUT/dispatch_$cxx.txt" || rc=1
done
exit $rc
