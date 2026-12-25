#ifndef FIM_SRC_ADAPTERS_SQLITE_SRC_DB_SUPPORT_HPP
#define FIM_SRC_ADAPTERS_SQLITE_SRC_DB_SUPPORT_HPP
#include "fim/shelves.hpp"
#include <filesystem>
#include <new>
#include <sqlite3.h>
#include <stop_token>
namespace fim::sqlite_detail {
	inline void check(int aCode, sqlite3* aDb)
	{
		if (aCode != SQLITE_OK && aCode != SQLITE_ROW && aCode != SQLITE_DONE) {
			throw error(aCode == SQLITE_INTERRUPT ? "Cancelled" : sqlite3_errmsg(aDb));
		}
	}
	inline void execute(sqlite3* aDb, const char* aSql)
	{
		check(sqlite3_exec(aDb, aSql, nullptr, nullptr, nullptr), aDb);
	}
	class statement
	{
	public:
		statement(sqlite3* aDb, const char* aSql)
			: Db(aDb)
		{
			check(sqlite3_prepare_v2(aDb, aSql, -1, &Stmt, nullptr), aDb);
		}
		~statement()
		{
			sqlite3_finalize(Stmt);
		}
		void bind(int aI, std::int64_t aValue)
		{
			check(sqlite3_bind_int64(Stmt, aI, aValue), Db);
		}
		void bind(int aI, std::string_view aValue)
		{
			check(sqlite3_bind_text(Stmt, aI, aValue.empty() ? "" : aValue.data(),
									static_cast<int>(aValue.size()), SQLITE_TRANSIENT), // NOLINT(performance-no-int-to-ptr): SQLite's documented copy sentinel
				  Db);
		}
		bool step()
		{
			auto code = sqlite3_step(Stmt);
			check(code, Db);
			return code == SQLITE_ROW;
		}
		void reset()
		{
			check(sqlite3_reset(Stmt), Db);
			check(sqlite3_clear_bindings(Stmt), Db);
		}
		std::int64_t integer(int aI) const
		{
			return sqlite3_column_int64(Stmt, aI);
		}
		double real(int aI) const
		{
			return sqlite3_column_double(Stmt, aI);
		}
		std::string text(int aI) const
		{
			const auto* bytes = reinterpret_cast<const char*>(sqlite3_column_text(Stmt, aI));
			return bytes ? std::string(bytes, static_cast<std::size_t>(sqlite3_column_bytes(Stmt, aI)))
						 : std::string{ };
		}
		std::string bytes(int aI) const
		{
			const auto* data = static_cast<const char*>(sqlite3_column_blob(Stmt, aI));
			return data ? std::string(data, static_cast<std::size_t>(sqlite3_column_bytes(Stmt, aI))) : std::string{ };
		}
		sqlite3_stmt* get()
		{
			return Stmt;
		}

	private:
		sqlite3*      Db;
		sqlite3_stmt* Stmt{ };
	};
	class transaction
	{
	public:
		explicit transaction(sqlite3* aDb)
			: Db(aDb)
		{
			execute(Db, "BEGIN IMMEDIATE");
		}
		~transaction()
		{
			if (!Committed) {
				sqlite3_exec(Db, "ROLLBACK", nullptr, nullptr, nullptr);
			}
		}
		void commit()
		{
			execute(Db, "COMMIT");
			Committed = true;
		}

	private:
		sqlite3* Db;
		bool     Committed{ };
	};
	class cancellation
	{
	public:
		cancellation(sqlite3* aDb, std::stop_token aStop)
			: Db(aDb)
			, Stop(aStop)
		{
			sqlite3_progress_handler(
				Db, 1000,
				[](void* aSelf) {
					return static_cast<cancellation*>(aSelf)->Stop.stop_requested() ? 1 : 0;
				},
				this);
		}
		~cancellation()
		{
			sqlite3_progress_handler(Db, 0, nullptr, nullptr);
		}

	private:
		sqlite3*        Db;
		std::stop_token Stop;
	};
	inline void attach(sqlite3* aDb, const std::filesystem::path& aFile, const char* aSql)
	{
		const auto name = aFile.u8string();
		statement  attach(aDb, aSql);
		attach.bind(1, std::string_view(reinterpret_cast<const char*>(name.data()), name.size()));
		attach.step();
	}
	/// Lets a connection filter by shelf: the shelves file as schema "shelving", and fim_recording(source key).
	inline void attach_shelves(sqlite3* aDb, const std::filesystem::path& aShelves)
	{
		statement attached(aDb, "SELECT 1 FROM pragma_database_list WHERE name='shelving'");
		if (attached.step()) {
			return;
		}
		check(sqlite3_create_function_v2(
				  aDb, "fim_recording", 1, SQLITE_UTF8 | SQLITE_DETERMINISTIC, nullptr,
				  [](sqlite3_context* aContext, int, sqlite3_value** aValues) {
					  try {
						  const auto* key       = reinterpret_cast<const char*>(sqlite3_value_text(aValues[0]));
						  const auto  recording = recording_of(key ? key : "");
						  sqlite3_result_text(aContext, recording.data(), static_cast<int>(recording.size()),
											  SQLITE_TRANSIENT); // NOLINT(performance-no-int-to-ptr): SQLite's documented copy sentinel
					  } catch (const std::bad_alloc&) {
						  sqlite3_result_error_nomem(aContext);
					  }
				  },
				  nullptr, nullptr, nullptr),
			  aDb);
		attach(aDb, aShelves, "ATTACH DATABASE ?1 AS shelving");
	}

} // namespace fim::sqlite_detail

#endif // FIM_SRC_ADAPTERS_SQLITE_SRC_DB_SUPPORT_HPP
