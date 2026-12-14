#include "configuration/config.hpp"
#include "database/database.hpp"
#include "logging/log.hpp"
#include <gtest/gtest.h>
#include <fstream>
#include <thread>

namespace fs = std::filesystem;
using namespace pb;

struct Foundation : testing::Test {
    fs::path dir;
    void SetUp() override {
        dir = fs::temp_directory_path() / (std::string("pb_") + testing::UnitTest::GetInstance()->current_test_info()->name());
        fs::remove_all(dir);
        fs::create_directories(dir);
    }
    void TearDown() override { fs::remove_all(dir); }
    void write(const char* name, const std::string& text) { std::ofstream(dir / name) << text; }
    static std::int64_t count(Database& db) { return std::get<std::int64_t>(db.query("SELECT count(*) FROM settings")[0][0]); }
};

TEST_F(Foundation, ConfigDefaultsAndRoundTrip) {
    EXPECT_EQ(load_config(dir / "none.json"), Config{});
    Config c;
    c.offline_mode = true;
    c.ai_threshold = 0.9;
    save_config(c, dir / "c.json");
    save_config(c, dir / "c.json");  // replacing an existing file must work
    EXPECT_EQ(load_config(dir / "c.json"), c);
}
TEST_F(Foundation, ConfigRejectsBadInput) {
    for (const char* bad : {"{", "[]", R"({"typo":1})", R"({"use_gpu":"yes"})", R"({"ai_threshold":2})",
                            R"({"cache_entries":4294977296})", R"({"cache_entries":1.5})", R"({"unknown_domain_action":"x"})"}) {
        write("bad.json", bad);
        EXPECT_THROW(load_config(dir / "bad.json"), ConfigError) << bad;
    }
}
TEST_F(Foundation, DatabasePersistsAndBindsSafely) {
    const std::string hostile = "x'); DROP TABLE settings;--";
    { Database db(dir / "a.db"); db.query("INSERT INTO settings VALUES(?,?)", {std::string("k"), hostile}); }
    Database db(dir / "a.db");
    EXPECT_EQ(std::get<std::string>(db.query("SELECT value FROM settings")[0][0]), hostile);
    EXPECT_THROW(db.query("SELECT 1; SELECT 2"), DatabaseError);
    EXPECT_THROW(db.query("SELECT ?"), DatabaseError);
}
TEST_F(Foundation, DatabaseRollsBack) {
    Database db(dir / "a.db");
    EXPECT_THROW(db.transaction([&] { db.query("INSERT INTO settings VALUES('k','v')"); throw std::runtime_error("boom"); }), std::runtime_error);
    EXPECT_EQ(count(db), 0);
}
TEST_F(Foundation, DatabaseIsThreadSafe) {
    Database db(dir / "a.db");
    {
        std::vector<std::jthread> threads;
        for (int t = 0; t < 4; ++t)
            threads.emplace_back([&, t] {
                for (int i = 0; i < 25; ++i)
                    db.transaction([&] { db.query("INSERT INTO settings VALUES(?,'v')", {std::to_string(t * 100 + i)}); });
            });
    }
    EXPECT_EQ(count(db), 100);
}
TEST_F(Foundation, DatabaseRefusesCorruptAndNewerFiles) {
    write("junk.db", std::string(4096, 'j'));
    EXPECT_THROW(Database(dir / "junk.db"), DatabaseError);
    { Database db(dir / "new.db"); db.query("PRAGMA user_version=99"); }
    EXPECT_THROW(Database(dir / "new.db"), DatabaseError);
}
TEST_F(Foundation, DuplicateOpenReportRejected) {
    Database db(dir / "a.db");
    const std::string add = "INSERT INTO website_reports(domain,category) VALUES('example.com','other')";
    db.query(add);
    EXPECT_THROW(db.query(add), DatabaseError);
    db.query("UPDATE website_reports SET status='REJECTED'");
    EXPECT_NO_THROW(db.query(add));
}
TEST_F(Foundation, LoggerWritesFile) {
    {
        auto log = make_logger(dir / "logs" / "pb.log", spdlog::level::info);
        log->info("hello {}", 42);
        log->flush();
    }
    std::ifstream in(dir / "logs" / "pb.log");
    const std::string text{std::istreambuf_iterator<char>(in), {}};
    EXPECT_NE(text.find("hello 42"), std::string::npos);
}
