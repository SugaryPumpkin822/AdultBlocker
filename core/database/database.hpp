#pragma once
#include <cstdint>
#include <filesystem>
#include <functional>
#include <mutex>
#include <stdexcept>
#include <string>
#include <variant>
#include <vector>

struct sqlite3;

namespace pb {
using Value = std::variant<std::monostate, std::int64_t, double, std::string>;
using Row = std::vector<Value>;
struct DatabaseError : std::runtime_error { using std::runtime_error::runtime_error; };

/// Thread-safe SQLite wrapper. Opening checks integrity and applies migrations.
class Database {
public:
    explicit Database(const std::filesystem::path& file);
    ~Database();
    Database(const Database&) = delete;
    Database& operator=(const Database&) = delete;

    /// Runs exactly one prepared statement with bound parameters.
    std::vector<Row> query(const std::string& sql, const std::vector<Value>& params = {});
    /// Commits if work returns, rolls back if it throws. Nesting is not supported.
    void transaction(const std::function<void()>& work);

private:
    void script(const char* sql);
    void open_and_migrate();
    sqlite3* db_ = nullptr;
    std::recursive_mutex mutex_;
};
}
