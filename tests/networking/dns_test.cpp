#include "dns/server.hpp"
#include <gtest/gtest.h>
#include <spdlog/sinks/null_sink.h>

using namespace pb;
using dns::Packet;

static Packet query(const std::string& name) {
    Packet p{0x12, 0x34, 1, 0, 0, 1, 0, 0, 0, 0, 0, 0};
    std::size_t start = 0;
    while (start < name.size()) {
        auto end = name.find('.', start);
        if (end == std::string::npos) end = name.size();
        p.push_back(static_cast<std::uint8_t>(end - start));
        p.insert(p.end(), name.begin() + static_cast<long>(start), name.begin() + static_cast<long>(end));
        start = end + 1;
    }
    p.insert(p.end(), {0, 0, 1, 0, 1});
    return p;
}

TEST(Dns, ParsesAndRejectsMalformed) {
    const auto p = query("a.Example.test");
    ASSERT_TRUE(dns::parse_query(p));
    EXPECT_EQ(dns::parse_query(p)->name, "a.Example.test");
    for (std::size_t n = 0; n < p.size(); ++n) EXPECT_FALSE(dns::parse_query(std::span(p).first(n))) << n;
    auto pointer = p;
    pointer[12] = 0xC0;
    EXPECT_FALSE(dns::parse_query(pointer));
}

TEST(Dns, BlocksAndForwardsOverRealSockets) {
    const auto dir = std::filesystem::temp_directory_path() / "pb_dns";
    std::filesystem::remove_all(dir);
    std::filesystem::create_directories(dir);
    {
        Database db(dir / "d.db");
        FilterEngine engine(db, {});
        engine.add_rule(RuleList::Block, "bad.test");
        auto log = std::make_shared<spdlog::logger>("t", std::make_shared<spdlog::sinks::null_sink_mt>());
        // Stand-in upstream: a second server whose forwarder marks its answer.
        dns::Server upstream("127.0.0.1", 0, engine, [](const Packet& q, bool) {
            auto r = q; r[2] |= 0x80; r[3] = 0; return std::optional(r);
        }, log);
        dns::Server proxy("127.0.0.1", 0, engine, dns::make_forwarder("127.0.0.1", upstream.port()), log);
        const auto client = dns::make_forwarder("127.0.0.1", proxy.port());
        for (const bool tcp : {false, true}) {
            const auto blocked = client(query("x.bad.test"), tcp);
            ASSERT_TRUE(blocked);
            EXPECT_EQ((*blocked)[3] & 0x0F, 3);
            const auto allowed = client(query("good.test"), tcp);
            ASSERT_TRUE(allowed);
            EXPECT_EQ((*allowed)[3] & 0x0F, 0);
        }
        Config offline;
        offline.offline_mode = true;
        engine.set_config(offline);
        const auto held = client(query("good.test"), false);
        ASSERT_TRUE(held);
        EXPECT_EQ((*held)[3] & 0x0F, 2);
        engine.set_config({});
        const auto failed = dns::handle(query("good.test"), false, engine, [](const Packet&, bool) { return std::optional<Packet>{}; }, *log);
        ASSERT_TRUE(failed);
        EXPECT_EQ((*failed)[3] & 0x0F, 2);
    }
    std::filesystem::remove_all(dir);
}
