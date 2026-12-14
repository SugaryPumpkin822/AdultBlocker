#pragma once
#include "configuration/config.hpp"
#include "database/database.hpp"
#include <filesystem>
#include <functional>
#include <list>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace pb {
enum class Decision { Allow, Block, Unknown, Review };
enum class Reason { Disabled, InvalidDomain, AllowRule, BlockRule, NoRule, Classifier };
enum class RuleList { Allow, Block };
struct Verdict {
    Decision decision;
    Reason reason;
    std::string matched;  ///< rule domain that applied, if any
    bool operator==(const Verdict&) const = default;
};
struct Rule { std::string domain; std::string category; std::string source; };
struct Stats { std::size_t lookups = 0, blocked = 0, cache_hits = 0, classified = 0; double classify_us = 0; };
struct ImportResult { std::size_t added = 0; std::size_t skipped = 0; };

/// Thread-safe policy engine. The database must outlive it.
/// Order: protection disabled, invalid name, allow rule, block rule, classifier, unknown-domain setting.
/// Rules cover subdomains; the most specific matching rule of a list is reported.
class FilterEngine {
public:
    FilterEngine(Database& db, Config config);
    Verdict evaluate(std::string_view host);
    /// Scores unlisted domains (0..1). Used when ai_enabled and the score reaches ai_threshold.
    void set_classifier(std::function<float(const std::string&)> score);
    /// False if the domain is invalid. Allow rules need at least two labels; block rules may name a TLD.
    bool add_rule(RuleList list, std::string_view domain, const std::string& category = {});
    bool remove_rule(RuleList list, std::string_view domain);
    std::vector<Rule> rules(RuleList list);
    /// Action for block rules of a category: Allow, Block (default) or Review.
    void set_category_action(const std::string& category, Decision action);
    /// Imports a plain domain list or hosts file as block rules, in one transaction.
    ImportResult import_blocklist(const std::filesystem::path& file, const std::string& category);
    void set_config(Config config);
    /// Call after another process changes the rules.
    void invalidate();
    std::size_t cache_hits();
    /// Lookups answered with Block since construction.
    std::size_t blocked_count();
    Config config();
    Stats stats();

private:
    std::optional<std::pair<std::string, std::string>> match(RuleList list, const std::string& domain);
    Verdict compute(const std::string& domain);
    void clear();
    using Entry = std::pair<std::string, Verdict>;
    Database& db_;
    Config config_;
    std::function<float(const std::string&)> score_;
    std::mutex mutex_;
    std::list<Entry> lru_;
    std::unordered_map<std::string, std::list<Entry>::iterator> index_;
    std::size_t hits_ = 0;
    std::size_t blocked_ = 0;
    std::size_t lookups_ = 0;
    std::size_t classified_ = 0;
    double classify_us_ = 0;
    std::int64_t data_version_ = 0;
};
}
