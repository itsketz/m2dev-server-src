add_subdirectory(common)
add_subdirectory(libgame)
add_subdirectory(libpoly)
add_subdirectory(libsql)
add_subdirectory(libthecore)
add_subdirectory(liblua)
add_subdirectory(game)
add_subdirectory(db)
add_subdirectory(qc)
add_subdirectory(pwhash)

# Warnstufe fuer den eigenen C++-Code ([3a-05]). Nicht fuer Fremdcode:
# liblua (Lua 5.5, unveraendert), minilzo.c (C, in game) und vendor/ bleiben ohne Zusatzwarnungen.
# -Wno-unused-parameter: rund 670 Meldungen, fast nur Schnittstellen-/Override-
# Parameter (z. B. Paket-Handler) - ohne Aussagekraft, wuerde den Rest verdecken.
# -Winvalid-utf8 (clang): Quelltexte sind UTF-8 ([3a-03]); meldet neue CP949-Bytes.
# MSVC /W4: /wd4100 entspricht -Wno-unused-parameter, /wd4996 (CRT-Funktionen
# "unsafe"/POSIX-Namen, z. B. _snprintf) ist wie im Client abgeschaltet.
set(M2_OWN_TARGETS libgame libpoly libsql libthecore game db qc pwhash)
foreach(m2_target IN LISTS M2_OWN_TARGETS)
	target_compile_options(${m2_target} PRIVATE
		"$<$<COMPILE_LANG_AND_ID:CXX,GNU,Clang,AppleClang>:-Wall;-Wextra;-Wno-unused-parameter>"
		"$<$<COMPILE_LANG_AND_ID:CXX,Clang,AppleClang>:-Winvalid-utf8>"
		"$<$<COMPILE_LANG_AND_ID:CXX,MSVC>:/W4;/wd4100;/wd4996>"
	)
endforeach()

if (WIN32)
	set_target_properties(common PROPERTIES FOLDER lib)
	set_target_properties(libgame PROPERTIES FOLDER lib)
	set_target_properties(libpoly PROPERTIES FOLDER lib)
	set_target_properties(libsql PROPERTIES FOLDER lib)
	set_target_properties(libthecore PROPERTIES FOLDER lib)
	set_target_properties(liblua PROPERTIES FOLDER lib)
endif()