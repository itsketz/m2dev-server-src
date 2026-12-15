file(GLOB_RECURSE GAME_SOURCES "*.h" "*.c" "*.cpp")

add_executable(game ${GAME_SOURCES})

target_compile_definitions(game PRIVATE GIT_DESCRIBE="${GIT_DESCRIBE_VERSION}")

target_link_libraries(game
	common
	libgame
	libpoly
	libsql
	libthecore
	liblua

	# external
	mariadbclient
	sodium
)

if (WIN32)
    target_link_libraries(game ws2_32)
    # Suppress C4244 from STL <utility> template instantiations with Lua number types
    target_compile_options(game PRIVATE /wd4244)
else()
    # Schritt 3d: Threads::Threads statt fest "pthread"; libmd (FreeBSD) entfernt -
    # weder eigener Code noch vendor/ rufen MD5/SHA-Funktionen aus libmd auf.
    target_link_libraries(game Threads::Threads)
endif()
