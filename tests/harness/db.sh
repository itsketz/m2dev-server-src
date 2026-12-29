#!/usr/bin/env bash
# [R2-15] Test-Datenbank: db.sh start | stop | status
#   local    (Standard) eigener mariadbd, Datenordner $M2T_WORK/mariadb/data (Wegwerf, bei "start --fresh" neu)
#   external vorhandener Server (CI-Service-Container); start schreibt nur den Admin-Zugang und wartet
# Der Admin-Zugang steht in $M2T_SECRETS/admin.cnf (0600) und wird nie ausgegeben.
set -euo pipefail
source "$(dirname "$0")/env.sh"

DBW=$M2T_WORK/mariadb
SOCK=$DBW/run/mysqld.sock

write_admin_cnf() {
	mkdir -p "$M2T_SECRETS"; chmod 700 "$M2T_SECRETS"
	umask 077
	if [ "$M2T_DB_MODE" = local ]; then
		printf '[client]\nsocket=%s\nuser=root\n' "$SOCK" > "$M2T_SECRETS/admin.cnf"
	else
		printf '[client]\nhost=%s\nport=%s\nuser=%s\nprotocol=tcp\n' "$M2T_DB_HOST" "$M2T_DB_PORT" "$M2T_DB_ROOT_USER" > "$M2T_SECRETS/admin.cnf"
		if [ -n "${M2T_DB_ROOT_PASSWORD:-}" ]; then printf 'password=%s\n' "$M2T_DB_ROOT_PASSWORD" >> "$M2T_SECRETS/admin.cnf"; fi
	fi
}

wait_ready() {
	for _ in $(seq 1 60); do
		m2t_admin_mysql -N -e 'SELECT 1' >/dev/null 2>&1 && return 0
		sleep 1
	done
	return 1
}

case "${1:-}" in
start)
	# admin.cnf nur neu schreiben bei --fresh oder wenn sie fehlt (setup_db.py kann im CI das Root-Passwort
	# des Containers durch ein erzeugtes ersetzen und traegt es dort ein)
	if [ "${2:-}" = --fresh ] || [ ! -f "$M2T_SECRETS/admin.cnf" ]; then write_admin_cnf; fi
	if [ "$M2T_DB_MODE" = local ]; then
		if [ "${2:-}" = --fresh ] && [ -d "$DBW" ]; then
			"$0" stop >/dev/null 2>&1 || true
			rm -rf "$DBW"
		fi
		mkdir -p "$DBW/run"
		if [ ! -d "$DBW/data/mysql" ]; then
			mariadb-install-db --no-defaults --user="$(id -un)" --datadir="$DBW/data" \
				--auth-root-authentication-method=socket --auth-root-socket-user="$(id -un)" \
				--skip-test-db > "$DBW/install.log" 2>&1 || { tail -20 "$DBW/install.log"; m2t_die "mariadb-install-db"; }
		fi
		if ! m2t_admin_mysql -N -e 'SELECT 1' >/dev/null 2>&1; then
			# sql_mode wie die Server-Doku empfiehlt (m2dev-server sql/Readme.txt, NO_ENGINE_SUBSTITUTION)
			(setsid "$M2T_MARIADBD" --no-defaults --user="$(id -un)" --datadir="$DBW/data" --socket="$SOCK" \
				--port="$M2T_DB_PORT" --bind-address=127.0.0.1 --pid-file="$DBW/run/mysqld.pid" \
				--innodb-use-native-aio=0 --sql-mode=NO_ENGINE_SUBSTITUTION --log-error="$DBW/server.log" \
				> /dev/null 2>&1 &)
		fi
	fi
	wait_ready || m2t_die "MariaDB nicht erreichbar (Modus $M2T_DB_MODE, Port $M2T_DB_PORT)"
	echo "MariaDB bereit (Modus $M2T_DB_MODE, $(m2t_admin_mysql -N -e 'SELECT VERSION()'))"
	;;
stop)
	if [ "$M2T_DB_MODE" = local ] && [ -f "$DBW/run/mysqld.pid" ]; then
		pid=$(cat "$DBW/run/mysqld.pid")
		kill -TERM "$pid" 2>/dev/null || true
		for _ in $(seq 1 60); do kill -0 "$pid" 2>/dev/null || break; sleep 1; done
		echo "MariaDB beendet"
	fi
	;;
status)
	m2t_admin_mysql -N -e 'SELECT VERSION()' ;;
*)
	echo "Aufruf: $0 start [--fresh] | stop | status" >&2; exit 2 ;;
esac
