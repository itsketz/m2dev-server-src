#pragma once

// [R2-07]/[G-12] Pflicht-Migrationen (srv:sql/migration/<name>.sql), die der aktuelle Code voraussetzt.
// Jede Migration traegt ihren Namen in die Tabelle schema_migration ihrer eigenen Datenbank ein
// (neue Installationen: sql/player.sql bzw. sql/account.sql enthalten die Eintraege, Bestand:
// sql/migration/register_existing.sql). Uebersicht: srv:sql/migration/README.md.
// Neue Pflicht-Migration = Skript mit INSERT IGNORE, Eintrag hier, in register_existing.sql,
// im Schema (player.sql/account.sql) und in der README.

#include <cstddef>
#include <string>

namespace schema
{
	// Datenbank `player`, geprueft von db beim Start (CClientManager::CheckSchemaMigrations)
	inline constexpr const char * kPlayerMigrations[] =
	{
		"2b16_highscore",
		"b5_safebox_password_hash",	// [G-11]/[R2-02] safebox.password varchar(128), secret_lock
		"f07b_player_exp_unsigned",
		"f12a_proto_namen_64",
		"f15_won",
		"f16_inventory_4pages",
		"g16_player_deleted",
	};

	// Datenbank `account`, geprueft von der Auth beim Start (DBManager::CheckSchemaMigrations)
	inline constexpr const char * kAccountMigrations[] =
	{
		"f05a_account_password_argon2id",
		"f05b_account_registration",
		"g11c_delete_code_hash",	// [G-11] Teil 3: account.delete_code_hash (Loeschcode gehasht)
	};

	inline constexpr const char * kSelectApplied = "SELECT name FROM schema_migration";

	// Die Namen aus list, die has(name) nicht kennt, als "a.sql, b.sql" (leer = alles eingespielt)
	template <std::size_t N, typename THas>
	std::string Missing(const char * const (&list)[N], THas has)
	{
		std::string st;

		for (const char * c_szName : list)
		{
			if (has(c_szName))
				continue;

			if (!st.empty())
				st += ", ";

			st += c_szName;
			st += ".sql";
		}

		return st;
	}
}
