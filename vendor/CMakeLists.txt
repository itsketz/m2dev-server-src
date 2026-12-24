## MariaDB-Connector-C
# TLS-Bibliothek (Schritt 3d): Der Connector nutzt unter Windows Schannel (im
# System), sonst OpenSSL. Ohne OpenSSL-Header/-Bibliotheken bricht Connector/C
# 3.4.12 erst beim Kompilieren mit unklaren Fehlern ab (ed25519/ma_crypt.h), und
# WITH_SSL=OFF lehnt er ab ("Invalid TLS/SSL option") - OpenSSL ist also Pflicht.
# Hier frueh pruefen und klar melden. FreeBSD: im Basissystem enthalten.
if(NOT WIN32)
	find_package(OpenSSL)
	if(NOT OPENSSL_FOUND)
		message(FATAL_ERROR "OpenSSL (Header und Bibliotheken) nicht gefunden - wird vom MariaDB Connector/C "
			"fuer TLS und die Anmelde-Plugins gebraucht. FreeBSD: Teil des Basissystems; "
			"Debian/Ubuntu: Paket libssl-dev; Fedora/RHEL: openssl-devel. "
			"Eigene Installation: -DOPENSSL_ROOT_DIR=<pfad>.")
	endif()
	message(STATUS "OpenSSL ${OPENSSL_VERSION} fuer MariaDB Connector/C (TLS, Anmelde-Plugins)")
endif()

set(INSTALL_PLUGINDIR "${CMAKE_BINARY_DIR}/mariadb_plugins")
set(WITH_CURL OFF CACHE BOOL "")
set(WITH_UNIT_TESTS OFF CACHE BOOL "")
set(CLIENT_PLUGIN_DIALOG STATIC CACHE STRING "")
set(CLIENT_PLUGIN_CLIENT_ED25519 STATIC CACHE STRING "")
set(CLIENT_PLUGIN_CACHING_SHA2_PASSWORD STATIC CACHE STRING "")
set(CLIENT_PLUGIN_SHA256_PASSWORD STATIC CACHE STRING "")
set(CLIENT_PLUGIN_PARSE_CLIENT STATIC CACHE STRING "")
set(CLIENT_PLUGIN_AUTH_GSSAPI_CLIENT OFF CACHE STRING "")
set(CLIENT_PLUGIN_MYSQL_CLEAR_PASSWORD OFF CACHE STRING "")
set(CLIENT_PLUGIN_PVIO_SHMEM STATIC CACHE STRING "")
# PARSEC (MariaDB >= 11.6, in den LTS 11.8 und 12.3) fest einbauen (Schritt 3d):
# Upstream-Standard ist DYNAMIC, das Plugin wuerde zur Laufzeit als Datei in
# INSTALL_PLUGINDIR gesucht, die hier nie gebaut/installiert wird. Ohne diese
# Zeile koennte sich der Server nicht mit einem DB-Benutzer verbinden, der mit
# "IDENTIFIED VIA parsec" angelegt ist. Nur verfuegbar, wenn eine TLS-Bibliothek
# gefunden wird (OpenSSL auf FreeBSD/Linux, Schannel unter Windows).
set(CLIENT_PLUGIN_PARSEC STATIC CACHE STRING "")
set(DEFAULT_SSL_VERIFY_SERVER_CERT OFF CACHE STRING "")

# MariaDB Connector/C 3.4.12 wird als C23 uebersetzt wie der Rest des Projekts
# (3.4.5 brauchte noch C17: K&R-Definitionen der eingebetteten zlib 1.2.13,
# `typedef char bool` in ma_global.h; beides ist in 3.4.12 behoben, [3a-06]/[3b-05]).
add_subdirectory(mariadb-connector-c-3.4.12 EXCLUDE_FROM_ALL)
# [4b-12] Log-Dateien (syserr.log, alle spdlog-Dateisenken) mit O_CLOEXEC bzw. unter Windows
# ohne HANDLE_FLAG_INHERIT oeffnen, damit Kindprozesse sie nicht erben.
set(SPDLOG_PREVENT_CHILD_FD ON CACHE BOOL "" FORCE)
add_subdirectory(spdlog-1.17.0)
add_subdirectory(libsodium)

if (WIN32)
	set_target_properties(ed25519_ref10 PROPERTIES FOLDER vendor)
	set_target_properties(mariadb_obj PROPERTIES FOLDER vendor)
	set_target_properties(mariadbclient PROPERTIES FOLDER vendor)
	set_target_properties(spdlog PROPERTIES FOLDER vendor)
	set_target_properties(sodium PROPERTIES FOLDER vendor)
endif()