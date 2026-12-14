#include "filtering/domain.hpp"
#include "filtering/filter.hpp"
#include <gtest/gtest.h>
#include <fstream>

using namespace pb;

TEST(Domain, Normalizes) {
    EXPECT_EQ(normalize_domain("  WWW.Example.COM. "), "www.example.com");
    EXPECT_EQ(normalize_domain("xn--bcher-kva.example"), "xn--bcher-kva.example");
    for (const std::string& bad : {std::string(""), std::string("."), std::string("a..b"), std::string("-a.com"),
             std::string("a-.com"), std::string("a b.com"), std::string("http://a.com"), std::string("a.com/x"),
             std::string("10.0.0.1"), std::string("::1"), std::string(64, 'a') + ".com", std::string("a\0b.com", 7)})
        EXPECT_FALSE(normalize_domain(bad)) << bad;
}
TEST(Domain, InternationalNames) {
#ifdef _WIN32
    EXPECT_EQ(normalize_domain("B\xC3\xBC" "cher.example"), "xn--bcher-kva.example");
    EXPECT_FALSE(normalize_domain("\xFF\xFE.com"));
#else
    GTEST_SKIP() << "IDN conversion uses the Windows API";
#endif
}

struct Engine : testing::Test {
    std::filesystem::path dir = std::filesystem::temp_directory_path() /
        (std::string("pbf_") + testing::UnitTest::GetInstance()->current_test_info()->name());
    std::optional<Database> db;
    void SetUp() override { std::filesystem::remove_all(dir); std::filesystem::create_directories(dir); db.emplace(dir / "f.db"); }
    void TearDown() override { db.reset(); std::filesystem::remove_all(dir); }
};

TEST_F(Engine, AllowBeatsBlockAndCoversSubdomains) {
    FilterEngine f(*db, {});
    ASSERT_TRUE(f.add_rule(RuleList::Block, "bad.test"));
    EXPECT_EQ(f.evaluate("cdn.bad.test"), (Verdict{Decision::Block, Reason::BlockRule, "bad.test"}));
    EXPECT_EQ(f.evaluate("notbad.test").decision, Decision::Allow);
    ASSERT_TRUE(f.add_rule(RuleList::Allow, "cdn.bad.test"));  // must also drop the cached Block
    EXPECT_EQ(f.evaluate("cdn.bad.test").decision, Decision::Allow);
    EXPECT_TRUE(f.remove_rule(RuleList::Allow, "cdn.bad.test"));
    EXPECT_FALSE(f.remove_rule(RuleList::Allow, "cdn.bad.test"));
    EXPECT_EQ(f.evaluate("cdn.bad.test").decision, Decision::Block);
    EXPECT_FALSE(f.add_rule(RuleList::Allow, "test"));
    ASSERT_TRUE(f.add_rule(RuleList::Block, "xxx"));
    EXPECT_EQ(f.evaluate("a.xxx").decision, Decision::Block);
}
TEST_F(Engine, UnknownDisabledInvalidAndCategory) {
    FilterEngine f(*db, {});
    EXPECT_EQ(f.evaluate("new.test").decision, Decision::Allow);
    EXPECT_EQ(f.evaluate("1.2.3.4").decision, Decision::Unknown);
    Config c;
    c.unknown_domain_action = "review";
    f.set_config(c);
    EXPECT_EQ(f.evaluate("new.test").decision, Decision::Review);
    f.add_rule(RuleList::Block, "bad.test", "adult");
    f.set_category_action("adult", Decision::Review);
    EXPECT_EQ(f.evaluate("bad.test").decision, Decision::Review);
    c.protection_enabled = false;
    f.set_config(c);
    EXPECT_EQ(f.evaluate("bad.test").reason, Reason::Disabled);
}
TEST_F(Engine, SeesRulesFromAnotherConnection) {
    FilterEngine service(*db, {});
    EXPECT_EQ(service.evaluate("late.test").decision, Decision::Allow);
    Database other(dir / "f.db");
    FilterEngine admin(other, {});
    admin.add_rule(RuleList::Block, "late.test");
    EXPECT_EQ(service.evaluate("late.test").decision, Decision::Block);
}
TEST_F(Engine, CacheHitsAndEvicts) {
    Config c;
    c.cache_entries = 100;
    FilterEngine f(*db, c);
    f.evaluate("a.test");
    f.evaluate("A.TEST.");
    EXPECT_EQ(f.cache_hits(), 1u);
    for (int i = 0; i < 100; ++i) f.evaluate("h" + std::to_string(i) + ".test");
    f.evaluate("a.test");
    EXPECT_EQ(f.cache_hits(), 1u);
}
TEST_F(Engine, ImportsAndPersists) {
    std::ofstream(dir / "l.txt") << "# list\n0.0.0.0 one.test # note\ntwo.test\ntwo.test\n127.0.0.1 localhost\n8.8.8.8 dns.test\nbad/name\ncom\n\n";
    {
        FilterEngine f(*db, {});
        const auto r = f.import_blocklist(dir / "l.txt", "adult");
        EXPECT_EQ(r.added, 2u);
        EXPECT_EQ(r.skipped, 5u);
        EXPECT_THROW(f.import_blocklist(dir / "missing", "adult"), std::runtime_error);
    }
    db.reset();
    db.emplace(dir / "f.db");
    FilterEngine f(*db, {});
    EXPECT_EQ(f.rules(RuleList::Block).size(), 2u);
    EXPECT_EQ(f.evaluate("www.one.test").decision, Decision::Block);
}
