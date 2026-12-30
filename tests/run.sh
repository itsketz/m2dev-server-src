#!/usr/bin/env bash
# [R2-15] Laufzeittests starten (Server-Prozesse + Wegwerf-MariaDB). Beschreibung: tests/README.md
#   tests/run.sh --setup ci        alles neu einrichten und die CI-Auswahl laufen lassen (vorher tests/unit)
#   tests/run.sh trade dupe        einzelne Gruppen (Einrichtung bleibt bestehen)
#   tests/run.sh --list            Gruppen/Suiten anzeigen
#   tests/run.sh --stop            Testserver und Test-MariaDB beenden
set -euo pipefail
source "$(dirname "$0")/harness/env.sh"
if [ "${1:-}" = --stop ]; then "$M2T_HARNESS/srv.sh" stop; "$M2T_HARNESS/db.sh" stop; exit 0; fi
for b in game db qc pwhash; do [ -x "$M2T_BIN/$b" ] || m2t_die "$M2T_BIN/$b fehlt (M2T_BIN auf den Build-Ordner bin/ setzen)"; done
[ -d "$M2T_DATA/share" ] || m2t_die "m2dev-server nicht gefunden: $M2T_DATA (M2T_DATA setzen)"
mkdir -p "$M2T_WORK" "$M2T_LOGS" "$M2T_SAN"
# [B7-01] Unit-Tests ohne Server (tests/unit) gehoeren zu den Sammlungen ci und all
case " $* " in *" ci "*|*" all "*) "$M2T_TESTS/unit/run.sh" ;; esac
exec python3 -B "$M2T_TESTS/run.py" "$@"
