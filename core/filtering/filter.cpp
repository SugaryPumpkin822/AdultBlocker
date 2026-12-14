#include "filtering/filter.hpp"
#include "filtering/domain.hpp"
#include <chrono>
#include <fstream>
#include <sstream>

namespace pb {
namespace {
std::string list_name(RuleList l) { return l == RuleList::Allow ? "allow" : "block"; }
std::string text(const Value& v) { return std::holds_alternative<std::string>(v) ? std::get<std::string>(v) : std::string(); }
}

FilterEngine::FilterEngine(Database& db, Config config) : db_(db), config_(std::move(config)) { validate(config_); }

Verdict FilterEngine::evaluate(std::string_view host) {
    std::lock_guard lock(mutex_);
    if (!config_.protection_enabled) return {Decision::Allow, Reason::Disabled, {}};
    ++lookups_;
    const auto domain = normalize_domain(host);
    if (!domain) return {Decision::Unknown, Reason::InvalidDomain, {}};
    // data_version changes when another process commits, e.g. a rule added from the command line.
    const auto version = std::get<std::int64_t>(db_.query("PRAGMA data_version")[0][0]);
    if (version != data_version_) { clear(); data_version_ = version; }
    if (const auto found = index_.find(*domain); found != index_.end()) {
        ++hits_;
        lru_.splice(lru_.begin(), lru_, found->second);
        if (found->second->second.decision == Decision::Block) ++blocked_;
        return found->second->second;
    }
    const auto verdict = compute(*domain);
    if (verdict.decision == Decision::Block) ++blocked_;
    lru_.emplace_front(*domain, verdict);
    index_[*domain] = lru_.begin();
    if (lru_.size() > static_cast<std::size_t>(config_.cache_entries)) {
        index_.erase(lru_.back().first);
        lru_.pop_back();
    }
    return verdict;
}

std::optional<std::pair<std::string, std::string>> FilterEngine::match(RuleList list, const std::string& domain) {
    for (std::size_t start = 0;;) {
        const auto suffix = domain.substr(start);
        const auto rows = db_.query("SELECT category FROM domain_rules WHERE domain=? AND list=?", {suffix, list_name(list)});
        if (!rows.empty()) return std::pair{suffix, text(rows[0][0])};
        const auto dot = domain.find('.', start);
        if (dot == std::string::npos) return std::nullopt;
        start = dot + 1;
    }
}

Verdict FilterEngine::compute(const std::string& domain) {
    if (const auto allow = match(RuleList::Allow, domain)) return {Decision::Allow, Reason::AllowRule, allow->first};
    if (const auto block = match(RuleList::Block, domain)) {
        const auto rows = db_.query("SELECT action FROM policies WHERE category=?", {block->second});
        const auto action = rows.empty() ? std::string("BLOCK") : text(rows[0][0]);
        const auto decision = action == "ALLOW" ? Decision::Allow : action == "REVIEW" ? Decision::Review : Decision::Block;
        return {decision, Reason::BlockRule, block->first};
    }
    if (config_.ai_enabled && score_) {
        const auto start = std::chrono::steady_clock::now();
        const auto score = static_cast<double>(score_(domain));
        ++classified_;
        classify_us_ += std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - start).count();
        if (score >= config_.ai_threshold)
            return {config_.ai_action == "block" ? Decision::Block : Decision::Review, Reason::Classifier, {}};
    }
    const auto& unknown = config_.unknown_domain_action;
    const auto decision = unknown == "block" ? Decision::Block : unknown == "review" ? Decision::Review : Decision::Allow;
    return {decision, Reason::NoRule, {}};
}

bool FilterEngine::add_rule(RuleList list, std::string_view input, const std::string& category) {
    const auto domain = normalize_domain(input);
    if (!domain || (list == RuleList::Allow && domain->find('.') == std::string::npos)) return false;
    std::lock_guard lock(mutex_);
    db_.query("INSERT INTO domain_rules(domain,list,category,source) VALUES(?,?,?,'user') "
              "ON CONFLICT(domain,list) DO UPDATE SET category=excluded.category, source='user'",
              {*domain, list_name(list), category});
    clear();
    return true;
}

bool FilterEngine::remove_rule(RuleList list, std::string_view input) {
    const auto domain = normalize_domain(input);
    if (!domain) return false;
    std::lock_guard lock(mutex_);
    const auto removed = db_.query("DELETE FROM domain_rules WHERE domain=? AND list=? RETURNING domain", {*domain, list_name(list)});
    clear();
    return !removed.empty();
}

std::vector<Rule> FilterEngine::rules(RuleList list) {
    std::vector<Rule> out;
    for (const auto& row : db_.query("SELECT domain,category,source FROM domain_rules WHERE list=? ORDER BY domain", {list_name(list)}))
        out.push_back({text(row[0]), text(row[1]), text(row[2])});
    return out;
}

void FilterEngine::set_category_action(const std::string& category, Decision action) {
    if (action == Decision::Unknown) throw std::invalid_argument("a category action cannot be Unknown");
    const std::string name = action == Decision::Allow ? "ALLOW" : action == Decision::Review ? "REVIEW" : "BLOCK";
    std::lock_guard lock(mutex_);
    db_.query("INSERT INTO policies VALUES(?,?) ON CONFLICT(category) DO UPDATE SET action=excluded.action", {category, name});
    clear();
}

ImportResult FilterEngine::import_blocklist(const std::filesystem::path& file, const std::string& category) {
    std::ifstream in(file);
    if (!in) throw std::runtime_error("cannot open blocklist file");
    std::lock_guard lock(mutex_);
    ImportResult result;
    db_.transaction([&] {
        std::string line;
        while (std::getline(in, line)) {
            if (line.starts_with("\xEF\xBB\xBF")) line.erase(0, 3);
            std::istringstream fields(line.substr(0, line.find('#')));
            std::string token, second;
            if (!(fields >> token)) continue;  // blank or comment
            if (fields >> second) {
                // hosts format: only sinkhole addresses mean "block this name"
                if (token != "0.0.0.0" && token != "127.0.0.1" && token != "::" && token != "::1") { ++result.skipped; continue; }
                token = second;
            }
            const auto domain = normalize_domain(token);
            if (!domain || *domain == "localhost" || domain->find('.') == std::string::npos) { ++result.skipped; continue; }
            const auto rows = db_.query("INSERT OR IGNORE INTO domain_rules(domain,list,category,source) VALUES(?,'block',?,'import') RETURNING domain",
                                        {*domain, category});
            rows.empty() ? ++result.skipped : ++result.added;
        }
        if (in.bad()) throw std::runtime_error("error while reading blocklist file");
    });
    clear();
    return result;
}

void FilterEngine::set_config(Config config) {
    validate(config);
    std::lock_guard lock(mutex_);
    config_ = std::move(config);
    clear();
}
void FilterEngine::set_classifier(std::function<float(const std::string&)> score) {
    std::lock_guard lock(mutex_);
    score_ = std::move(score);
    clear();
}
void FilterEngine::invalidate() { std::lock_guard lock(mutex_); clear(); }
std::size_t FilterEngine::cache_hits() { std::lock_guard lock(mutex_); return hits_; }
std::size_t FilterEngine::blocked_count() { std::lock_guard lock(mutex_); return blocked_; }
Stats FilterEngine::stats() {
    std::lock_guard lock(mutex_);
    return {lookups_, blocked_, hits_, classified_, classified_ ? classify_us_ / static_cast<double>(classified_) : 0.0};
}
Config FilterEngine::config() { std::lock_guard lock(mutex_); return config_; }
void FilterEngine::clear() { index_.clear(); lru_.clear(); }
}
