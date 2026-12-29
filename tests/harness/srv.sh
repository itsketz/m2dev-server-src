#!/usr/bin/env bash
# [R2-15] Testserver starten/stoppen: srv.sh start [kerne] | stop | status
#   start: db, Auth, channel1 core1..N (Standard M2T_CORES), wartet jeweils bis der Port offen ist
#   stop:  Kerne + Auth mit SIGTERM (sauberes Ende -> LeakSanitizer-Bericht), danach db
# PID-Dateien in $M2T_RUN, Ausgaben in den Kanalordnern (stdout) und syslog/syserr wie im Betrieb.
set -uo pipefail
source "$(dirname "$0")/env.sh"
CH=$M2T_RT/channels
OFF=$M2T_PORT_OFFSET

port_open() { (exec 3<>"/dev/tcp/127.0.0.1/$1") 2>/dev/null; }

start_one() {	# name ordner programm port timeout
	local name=$1 dir=$2 prog=$3 port=$4 limit=$5
	if port_open "$port"; then echo "  $name: Port $port ist schon belegt (anderer Server? M2T_PORT_OFFSET setzen)"; return 1; fi
	: > "$dir/syslog.log"; : > "$dir/syserr.log"; rm -f "$M2T_RUN/$name.pid"
	# eigene Sitzung (setsid); die Shell schreibt ihre PID und wird per exec zum Serverprozess
	(cd "$dir" && setsid sh -c 'echo $$ > "$1"; exec "./$2" > stdout 2>&1' sh "$M2T_RUN/$name.pid" "$prog" &)
	for _ in 1 2 3 4 5 6 7 8 9 10; do [ -s "$M2T_RUN/$name.pid" ] && break; sleep 0.2; done
	for _ in $(seq 1 "$limit"); do
		if port_open "$port"; then echo "  $name laeuft (pid $(cat "$M2T_RUN/$name.pid"), Port $port)"; return 0; fi
		kill -0 "$(cat "$M2T_RUN/$name.pid")" 2>/dev/null || { echo "  $name beendet sich beim Start:"; tail -5 "$dir/syserr.log" "$dir/stdout"; return 1; }
		sleep 1
	done
	echo "  $name: Port $port nach ${limit}s nicht offen"; return 1
}

stop_one() {
	local name=$1 f=$M2T_RUN/$1.pid pid
	[ -f "$f" ] || return 0
	pid=$(cat "$f")
	if kill -0 "$pid" 2>/dev/null; then
		kill -TERM "$pid"
		for _ in $(seq 1 90); do kill -0 "$pid" 2>/dev/null || break; sleep 1; done
		if kill -0 "$pid" 2>/dev/null; then echo "  $name reagiert nicht auf SIGTERM - SIGKILL"; kill -KILL "$pid"; fi
	fi
	rm -f "$f"
}

case "${1:-}" in
start)
	n=${2:-$M2T_CORES}
	mkdir -p "$M2T_RUN" "$M2T_SAN"
	start_one db "$CH/db" db $((15000 + OFF)) 60 || exit 1
	start_one auth "$CH/auth" game_auth $((11000 + OFF)) 90 || exit 1
	for c in $(seq 1 "$n"); do
		start_one "core$c" "$CH/channel1/core$c" "channel1_core$c" $((11010 + c + OFF)) 180 || exit 1
	done
	# Junge Kerne: CHARACTER::IsHack() sperrt /phase_select, /logout usw. in den ersten 10 s nach dem Start
	# (thecore_pulse() - SafeboxLoadTime 0 < 10 s) und P2P/Gildendaten kommen kurz nach dem offenen Port.
	# Wie die alte Testumgebung (25 s je Kern) eine Pause, damit die Suiten einen "eingeschwungenen" Server sehen.
	sleep "${M2T_SETTLE_SEC:-12}"
	;;
stop)
	for c in 9 8 7 6 5 4 3 2 1; do stop_one "core$c"; done
	stop_one auth
	stop_one db
	echo "  Server beendet"
	;;
status)
	for f in "$M2T_RUN"/*.pid; do [ -f "$f" ] && { n=$(basename "$f" .pid); kill -0 "$(cat "$f")" 2>/dev/null && echo "$n laeuft" || echo "$n beendet"; }; done ;;
*)
	echo "Aufruf: $0 start [kerne] | stop | status" >&2; exit 2 ;;
esac
