file(GLOB_RECURSE DB_SOURCES "*.h" "*.cpp")

add_executable(db ${DB_SOURCES})

target_compile_definitions(db PRIVATE GIT_DESCRIBE="${GIT_DESCRIBE_VERSION}")

target_link_libraries(db 
	common
	libgame 
	libpoly 
	libsql 
	libthecore

	# external
	mariadbclient
	sodium	# [2d-05] SHA-256 fuer die Zugangsdaten-Warnung (common/credential_check.h)
)

if (WIN32)
    target_link_libraries(db ws2_32)
else()
    # Schritt 3d: Threads::Threads statt fest "pthread"; libmd (FreeBSD) entfernt -
    # weder eigener Code noch vendor/ rufen MD5/SHA-Funktionen aus libmd auf.
    target_link_libraries(db Threads::Threads)
endif()
