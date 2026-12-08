#pragma once
#include "fim/core.hpp"
#include <sqlite3.h>
#include <stop_token>
namespace fim::sqlite_detail {
inline void check(int code, sqlite3 *db) {
    if (code != SQLITE_OK && code != SQLITE_ROW && code != SQLITE_DONE)
        throw Error(code == SQLITE_INTERRUPT ? "Cancelled" : sqlite3_errmsg(db));
}
inline void execute(sqlite3 *db, const char *sql) {
    check(sqlite3_exec(db, sql, nullptr, nullptr, nullptr), db);
}
class Statement {
  public:
    Statement(sqlite3 *db, const char *sql) : db_(db) {
        check(sqlite3_prepare_v2(db, sql, -1, &stmt_, nullptr), db);
    }
    ~Statement() {
        sqlite3_finalize(stmt_);
    }
    void bind(int i, std::int64_t value) {
        check(sqlite3_bind_int64(stmt_, i, value), db_);
    }
    void bind(int i, std::string_view value) {
        check(sqlite3_bind_text(stmt_, i, value.empty() ? "" : value.data(),
                                static_cast<int>(value.size()), SQLITE_TRANSIENT),
              db_);
    }
    bool step() {
        auto code = sqlite3_step(stmt_);
        check(code, db_);
        return code == SQLITE_ROW;
    }
    void reset() {
        check(sqlite3_reset(stmt_), db_);
        check(sqlite3_clear_bindings(stmt_), db_);
    }
    std::int64_t integer(int i) const {
        return sqlite3_column_int64(stmt_, i);
    }
    double real(int i) const {
        return sqlite3_column_double(stmt_, i);
    }
    std::string text(int i) const {
        const auto *bytes = reinterpret_cast<const char *>(sqlite3_column_text(stmt_, i));
        return bytes ? std::string(bytes, static_cast<std::size_t>(sqlite3_column_bytes(stmt_, i)))
                     : std::string{};
    }
    sqlite3_stmt *get() {
        return stmt_;
    }

  private:
    sqlite3 *db_;
    sqlite3_stmt *stmt_{};
};
class Transaction {
  public:
    explicit Transaction(sqlite3 *db) : db_(db) {
        execute(db_, "BEGIN IMMEDIATE");
    }
    ~Transaction() {
        if (!committed_)
            sqlite3_exec(db_, "ROLLBACK", nullptr, nullptr, nullptr);
    }
    void commit() {
        execute(db_, "COMMIT");
        committed_ = true;
    }

  private:
    sqlite3 *db_;
    bool committed_{};
};
class Cancellation {
  public:
    Cancellation(sqlite3 *db, std::stop_token stop) : db_(db), stop_(stop) {
        sqlite3_progress_handler(
            db_, 1000,
            [](void *self) {
                return static_cast<Cancellation *>(self)->stop_.stop_requested() ? 1 : 0;
            },
            this);
    }
    ~Cancellation() {
        sqlite3_progress_handler(db_, 0, nullptr, nullptr);
    }

  private:
    sqlite3 *db_;
    std::stop_token stop_;
};

} // namespace fim::sqlite_detail
