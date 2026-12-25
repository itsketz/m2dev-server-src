# [F-05a] pwhash: Argon2id-Hash fuer account.password (neue Konten, Passwort setzen),
# gleiche Hash-Funktionen wie die Auth (common/password_hash.h). Braucht nur libsodium.
add_executable(pwhash main.cpp)

target_link_libraries(pwhash
	common
	sodium
)
