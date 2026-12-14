#include "database/database.hpp"
#include "migrations.hpp"
#include <sqlite3.h>
#include <memory>

namespace pb {
namespace {
constexpr std::int64_t kSchemaVersion = 1;
[[noreturn]] void fail(sqlite3* db, const std::string& what) {
    throw DatabaseError(what + ": " + (db ? sqlite3_errmsg(db) : "out of memory"));
}
}

Database::Database(const std::filesystem::path& file) {
    const auto utf8 = file.u8string();
    const std::string name(utf8.begin(), utf8.end());
    try {
        if (sqlite3_open_v2(name.c_str(), &db_, SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE | SQLITE_OPEN_FULLMUTEX, nullptr) != SQLITE_OK)
            fail(db_, "open");
        open_and_migrate();
    } catch (...) {
        sqlite3_close_v2(db_);
        throw;
    }
}

Database::~Database() { sqlite3_close_v2(db_); }

void Database::open_and_migrate() {
    sqlite3_busy_timeout(db_, 5000);
    const auto check = query("PRAGMA quick_check");
    if (check.size() != 1 || std::get<std::string>(check[0][0]) != "ok") throw DatabaseError("integrity check failed");
    script("PRAGMA journal_mode=WAL; PRAGMA synchronous=FULL; PRAGMA foreign_keys=ON;");
    transaction([this] {
        const auto version = std::get<std::int64_t>(query("PRAGMA user_version")[0][0]);
        if (version > kSchemaVersion) throw DatabaseError("database was created by a newer PornBlock version");
        if (version < 1) script((std::string(kMigration001) + "\nPRAGMA user_version=1;").c_str());
    });
}

void Database::script(const char* sql) {
    if (sqlite3_exec(db_, sql, nullptr, nullptr, nullptr) != SQLITE_OK) fail(db_, "exec");
}

std::vector<Row> Database::query(const std::string& sql, const std::vector<Value>& params) {
    std::lock_guard lock(mutex_);
    sqlite3_stmt* raw = nullptr;
    const char* tail = nullptr;
    if (sqlite3_prepare_v2(db_, sql.c_str(), -1, &raw, &tail) != SQLITE_OK) fail(db_, "prepare");
    const std::unique_ptr<sqlite3_stmt, decltype(&sqlite3_finalize)> stmt(raw, &sqlite3_finalize);
    if (!raw || std::string(tail).find_first_not_of(" \t\r\n;") != std::string::npos)
        throw DatabaseError("query() requires exactly one statement");
    if (sqlite3_bind_parameter_count(raw) != static_cast<int>(params.size())) throw DatabaseError("parameter count mismatch");

    for (int i = 0; i < static_cast<int>(params.size()); ++i) {
        const auto& p = params[static_cast<std::size_t>(i)];
        int rc = SQLITE_OK;
        if (const auto* n = std::get_if<std::int64_t>(&p)) rc = sqlite3_bind_int64(raw, i + 1, *n);
        else if (const auto* d = std::get_if<double>(&p)) rc = sqlite3_bind_double(raw, i + 1, *d);
        else if (const auto* s = std::get_if<std::string>(&p))
            rc = sqlite3_bind_text64(raw, i + 1, s->data(), s->size(), SQLITE_TRANSIENT, SQLITE_UTF8);
        else rc = sqlite3_bind_null(raw, i + 1);
        if (rc != SQLITE_OK) fail(db_, "bind");
    }

    std::vector<Row> rows;
    int rc;
    while ((rc = sqlite3_step(raw)) == SQLITE_ROW) {
        Row row;
        for (int c = 0; c < sqlite3_column_count(raw); ++c) {
            switch (sqlite3_column_type(raw, c)) {
                case SQLITE_INTEGER: row.emplace_back(static_cast<std::int64_t>(sqlite3_column_int64(raw, c))); break;
                case SQLITE_FLOAT: row.emplace_back(sqlite3_column_double(raw, c)); break;
                case SQLITE_NULL: row.emplace_back(std::monostate{}); break;
                default: {
                    const auto* text = static_cast<const char*>(sqlite3_column_blob(raw, c));
                    const auto size = static_cast<std::size_t>(sqlite3_column_bytes(raw, c));
                    row.emplace_back(text ? std::string(text, size) : std::string());
                }
            }
        }
        rows.push_back(std::move(row));
    }
    if (rc != SQLITE_DONE) fail(db_, "step");
    return rows;
}

void Database::transaction(const std::function<void()>& work) {
    std::lock_guard lock(mutex_);
    script("BEGIN IMMEDIATE");
    try {
        work();
        script("COMMIT");
    } catch (...) {
        // SQLite may already have rolled back on its own.
        if (!sqlite3_get_autocommit(db_)) script("ROLLBACK");
        throw;
    }
}
}
