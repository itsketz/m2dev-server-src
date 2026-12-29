# shellcheck shell=bash
# [R2-15] Gemeinsame Einstellungen der Test-Laufzeit (wird von den anderen Skripten mit "source" geladen).
#
# Alle Pfade lassen sich per Umgebungsvariable setzen; ohne Angabe gilt das Layout
#   <eltern>/m2dev-server-src   (dieses Repo, M2T_SRC)
#   <eltern>/m2dev-server       (Daten/SQL, M2T_DATA)
#   <eltern>/m2dev-client-src   (nur fuer tests/packets, M2T_CLIENT_SRC)
#   $M2T_SRC/build/bin          (gebaute Programme game, db, qc, pwhash; M2T_BIN)
#   $M2T_SRC/tests/.work        (Arbeitsordner, wird nie eingecheckt; M2T_WORK)
#
# Datenbank:
#   M2T_DB_MODE=local     eigener mariadbd mit Wegwerf-Datenordner unter $M2T_WORK/mariadb (Standard)
#   M2T_DB_MODE=external  vorhandener Server (z. B. CI-Service-Container): M2T_DB_HOST, M2T_DB_PORT,
#                         M2T_DB_ROOT_USER, M2T_DB_ROOT_PASSWORD (Admin-Zugang nur fuer die Einrichtung)
#   M2T_DB_PORT           TCP-Port (local: Standard 3399 + M2T_PORT_OFFSET)
# Spielserver-Ports: Auth 11000, Kerne 11011..11013, P2P 12xxx, Admin 13xxx - jeweils + M2T_PORT_OFFSET
# (Standard 0; ein anderer Wert erlaubt einen zweiten Testlauf neben einem laufenden Server).

M2T_HARNESS=$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)
M2T_TESTS=$(dirname "$M2T_HARNESS")
: "${M2T_SRC:=$(dirname "$M2T_TESTS")}"
: "${M2T_DATA:=$(dirname "$M2T_SRC")/m2dev-server}"
: "${M2T_CLIENT_SRC:=$(dirname "$M2T_SRC")/m2dev-client-src}"
: "${M2T_BIN:=$M2T_SRC/build/bin}"
: "${M2T_WORK:=$M2T_TESTS/.work}"
: "${M2T_PORT_OFFSET:=0}"
: "${M2T_DB_MODE:=local}"
: "${M2T_DB_HOST:=127.0.0.1}"
: "${M2T_DB_PORT:=$((3399 + M2T_PORT_OFFSET))}"
: "${M2T_DB_ROOT_USER:=root}"
: "${M2T_MARIADBD:=$(command -v mariadbd || echo /usr/sbin/mariadbd)}"
: "${M2T_CORES:=3}"
export M2T_SRC M2T_DATA M2T_CLIENT_SRC M2T_BIN M2T_WORK M2T_PORT_OFFSET M2T_DB_MODE M2T_DB_HOST M2T_DB_PORT \
	M2T_DB_ROOT_USER M2T_MARIADBD M2T_CORES M2T_HARNESS M2T_TESTS

M2T_SECRETS=$M2T_WORK/secrets          # 0700, generierte Passwoerter (secrets.json, admin.cnf)
M2T_RT=$M2T_WORK/rt                    # Laufzeit wie install.py (share/, channels/)
M2T_RUN=$M2T_WORK/run                  # PID-Dateien
M2T_LOGS=$M2T_WORK/logs                # Ausgaben der Suiten, Sanitizer-Berichte, syserr-Kopien
M2T_SAN=$M2T_WORK/logs/sanitizer       # ASan/UBSan/LSan log_path
M2T_GEN=$M2T_WORK/gen                  # aus den Quell-Headern erzeugte Paket-Layouts
export M2T_SECRETS M2T_RT M2T_RUN M2T_LOGS M2T_SAN M2T_GEN

# Sanitizer: Fund = Prozessende (halt_on_error), Berichte in Dateien; bekannte Exit-Reste unterdrueckt
# (tests/harness/lsan.supp, [R2-06]). Eigene Werte in ASAN_OPTIONS/UBSAN_OPTIONS/LSAN_OPTIONS gehen vor.
export ASAN_OPTIONS="${ASAN_OPTIONS:-log_path=$M2T_SAN/asan:detect_leaks=1:halt_on_error=1:abort_on_error=0:detect_stack_use_after_return=0:quarantine_size_mb=${M2T_ASAN_QUARANTINE_MB:-64}}"
export UBSAN_OPTIONS="${UBSAN_OPTIONS:-print_stacktrace=1:log_path=$M2T_SAN/ubsan}"
export LSAN_OPTIONS="${LSAN_OPTIONS:-suppressions=$M2T_HARNESS/lsan.supp:print_suppressions=1}"

m2t_admin_mysql() {	# Admin-Client (nur Einrichtung/Pruefung), Zugang aus $M2T_SECRETS/admin.cnf
	mariadb --defaults-extra-file="$M2T_SECRETS/admin.cnf" "$@"
}

m2t_die() { echo "FEHLER: $*" >&2; exit 1; }
