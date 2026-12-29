#!/usr/bin/env bash
# [R2-15] Ausgangszustand der Test-Datenbank: fixture.sh init | restore   (Server muessen gestoppt sein)
#   init:    Startwerte setzen (Stufe 30, 10 Mio. Yang, Positionen nebeneinander auf Karte 1 fuer Handel/Laden) und den Stand
#            als $M2T_WORK/fixture.sql sichern (0600, enthaelt die Argon2id-Hashes der Testkonten)
#   restore: Stand aus fixture.sql wiederherstellen - jede Suitengruppe beginnt damit
set -euo pipefail
source "$(dirname "$0")/env.sh"
DUMP=$M2T_WORK/fixture.sql
DBS="account common log player hotbackup"

case "${1:-}" in
init)
	m2t_admin_mysql player -e "
		UPDATE player SET level=30, gold=10000000, map_index=1, x=469416, y=964200 WHERE name='KiTest';
		UPDATE player SET gold=10000000, map_index=1, x=469700, y=964200 WHERE name='KiEmp2';"
	umask 077
	mariadb-dump --defaults-extra-file="$M2T_SECRETS/admin.cnf" --default-character-set=latin1 \
		--single-transaction --routines --databases $DBS > "$DUMP"
	echo "Ausgangszustand gesichert ($(wc -c < "$DUMP") Byte)"
	;;
restore)
	[ -f "$DUMP" ] || m2t_die "kein Ausgangszustand - zuerst tests/run.sh --setup"
	m2t_admin_mysql < "$DUMP"
	echo "Ausgangszustand wiederhergestellt"
	;;
*)
	echo "Aufruf: $0 init | restore" >&2; exit 2 ;;
esac
