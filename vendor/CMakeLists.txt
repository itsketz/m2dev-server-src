## MariaDB-Connector-C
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
set(DEFAULT_SSL_VERIFY_SERVER_CERT OFF CACHE STRING "")

# MariaDB Connector/C 3.4.5 ist nicht C23-tauglich: die eingebettete zlib
# (external/zlib) nutzt K&R-Funktionsdefinitionen und ma_global.h deklariert
# `typedef char bool` (in C23 ein Schluesselwort). Deshalb nur fuer dieses
# Unterverzeichnis C17; alle anderen C-Quellen werden als C23 uebersetzt.
# Neubewertung beim Connector-Update (Schritt 3b, TODO [3a-06]).
set(M2_SAVED_C_STANDARD ${CMAKE_C_STANDARD})
set(CMAKE_C_STANDARD 17)
add_subdirectory(mariadb-connector-c-3.4.5 EXCLUDE_FROM_ALL)
set(CMAKE_C_STANDARD ${M2_SAVED_C_STANDARD})
unset(M2_SAVED_C_STANDARD)
add_subdirectory(spdlog-1.15.3)
add_subdirectory(libsodium)

if (WIN32)
	set_target_properties(ed25519_ref10 PROPERTIES FOLDER vendor)
	set_target_properties(mariadb_obj PROPERTIES FOLDER vendor)
	set_target_properties(mariadbclient PROPERTIES FOLDER vendor)
	set_target_properties(spdlog PROPERTIES FOLDER vendor)
	set_target_properties(sodium PROPERTIES FOLDER vendor)
endif()