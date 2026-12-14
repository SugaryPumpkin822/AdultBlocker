#include "admin/admin.hpp"
#include <gtest/gtest.h>

using namespace pb;

struct AdminTest : testing::Test {
    std::filesystem::path dir = std::filesystem::temp_directory_path() /
        (std::string("pba_") + testing::UnitTest::GetInstance()->current_test_info()->name());
    void SetUp() override { std::filesystem::remove_all(dir); std::filesystem::create_directories(dir); }
    void TearDown() override { std::filesystem::remove_all(dir); }
};

TEST_F(AdminTest, ReportsAreValidatedDeduplicatedAndReviewed) {
    Database db(dir / "pornblock.db");
    FilterEngine engine(db, {});
    const std::string report = R"({"id":"1","type":"report","domain":"Bad.Test","category":"adult_content"})";
    EXPECT_NE(handle_request(report, db, engine).find("received"), std::string::npos);
    EXPECT_NE(handle_request(report, db, engine).find("duplicate"), std::string::npos);
    EXPECT_EQ(engine.evaluate("bad.test").decision, Decision::Allow);  // a report alone never blocks
    for (const char* bad : {"{", "[]", R"({"type":"approve"})", R"({"type":"report","domain":"x","category":"other"})"})
        EXPECT_NE(handle_request(bad, db, engine).find("\"ok\":false"), std::string::npos) << bad;
    engine.add_rule(RuleList::Allow, "bad.test");
    EXPECT_THROW(review_report(db, 1, "approve"), std::invalid_argument);
    engine.remove_rule(RuleList::Allow, "bad.test");
    review_report(db, 1, "approve");
    engine.invalidate();  // same connection, so data_version does not change
    EXPECT_EQ(engine.evaluate("bad.test").decision, Decision::Block);
    EXPECT_THROW(review_report(db, 1, "reject"), std::invalid_argument);
}

TEST_F(AdminTest, SettingsDiagnosticsAndGameCheck) {
    Admin admin(dir);
    admin.run({"set", "diagnostics", "on"});
    admin.run({"set", "offline", "on"});
    admin.run({"set", "cache", "500"});
    const auto config = load_config(dir / "config.json");
    EXPECT_TRUE(config.log_allowed && config.offline_mode && config.cache_entries == 500);
    EXPECT_THROW(admin.run({"set", "timeout", "0"}), ConfigError);
    admin.run({"blocklist", "add", "discord.com"});
    EXPECT_NE(admin.run({"gamecheck"}).find("BLOCKED  discord.com"), std::string::npos);
    EXPECT_NE(admin.run({"diagnose"}).find("Nothing"), std::string::npos);
}

TEST_F(AdminTest, CommandsChangeRulesAndSettings) {
    Admin admin(dir);
    admin.run({"blocklist", "add", "bad.test"});
    EXPECT_EQ(admin.run({"check", "www.bad.test"}).substr(0, 5), "BLOCK");
    admin.run({"disable"});
    EXPECT_EQ(admin.run({"check", "www.bad.test"}).substr(0, 5), "ALLOW");
    admin.run({"enable"});
    EXPECT_NE(admin.run({"blocklist", "list"}).find("bad.test"), std::string::npos);
    EXPECT_NE(admin.run({"status"}).find("block rules: 1"), std::string::npos);
    EXPECT_THROW(admin.run({"ai", "threshold", "7"}), ConfigError);
    EXPECT_THROW(admin.run({"nonsense"}), std::invalid_argument);
    EXPECT_THROW(admin.run({"blocklist", "add"}), std::invalid_argument);
}
