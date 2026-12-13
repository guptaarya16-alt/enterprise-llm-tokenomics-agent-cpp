// models.hpp - the plain data types of the tokenomics domain.
//
// Why it exists: every other module (data loading, cost maths, forecasts, tools) talks about the
// same few things - models, teams, apps, usage rows and the settings in tokenomics.json. Keeping
// them as small value types in one header makes the data model easy to read in one place.
// How it fits: data.cpp fills these structs from data/*.csv and data/tokenomics.json; the logic
// modules only read them. Money is always std::int64_t micro-USD (1 USD = 1,000,000 micro-USD).
#pragma once

#include <cstdint>
#include <string>
#include <string_view>

#include "agent/dates.hpp"

namespace tokenomics {

using agentcore::Date;

/// Settings from data/tokenomics.json. Ratios are stored as integer basis points
/// (1 bp = 0.01 %, so 0.90 -> 9000) so that every comparison with money stays integer maths.
struct Config {
    std::string organization;
    Date as_of;                  ///< the fixed "today" of the data set (the real clock is never read)
    Date month_start;            ///< first day of the budget month
    int days_in_month = 0;       ///< length of the budget month
    int anomaly_window_days = 0; ///< how many previous days form the anomaly baseline
    double anomaly_robust_z = 0; ///< flag a day when its robust z-score is above this value
    int budget_warning_bp = 0;   ///< forecast >= this share of the budget -> "warning"
    int max_increase_bp = 0;     ///< largest budget increase allowed without finance committee
    int target_cache_bp = 0;     ///< cached-input share the caching estimate assumes
};

/// A (fictional) LLM and its price list. Prices are micro-USD per 1,000,000 tokens, so
/// "0.15 USD per 1M tokens" is stored as 150000.
struct Model {
    std::string model_id;
    std::string provider;
    std::int64_t input_micro_per_1m = 0;         ///< normal (uncached) input tokens
    std::int64_t cached_input_micro_per_1m = 0;  ///< input tokens served from the prompt cache
    std::int64_t output_micro_per_1m = 0;        ///< generated tokens
    int quality_tier = 0;                        ///< 1 basic, 2 standard, 3 premium
    std::int64_t context_window = 0;             ///< maximum tokens per request
};

/// A team with a monthly LLM budget and a requests-per-minute rate limit.
struct Team {
    std::string team_id;  ///< TEAM-01 .. TEAM-06
    std::string name;
    std::string cost_center;
    std::int64_t monthly_budget_usd = 0;  ///< whole dollars, as finance sets it
    int rate_limit_rpm = 0;

    /// The budget in micro-USD, the unit of all money maths.
    [[nodiscard]] std::int64_t budget_micro() const { return monthly_budget_usd * 1'000'000; }
};

/// An application owned by a team. It calls one model and needs at least min_quality_tier.
struct App {
    std::string app_id;
    std::string team_id;
    std::string name;
    std::string model_id;
    int min_quality_tier = 1;
    bool cache_eligible = false;  ///< its prompts share a stable prefix that a cache could reuse
};

/// Token counts of one usage record. cached_input is a PART of input, not an extra amount.
struct TokenCounts {
    std::int64_t input = 0;
    std::int64_t cached_input = 0;
    std::int64_t output = 0;
};

/// One line of usage.csv: what one app consumed on one day.
struct UsageRow {
    Date date;
    std::string app_id;
    std::int64_t requests = 0;
    TokenCounts tokens;
};

/// Budget status, from most to least serious.
enum class BudgetStatus { over_budget, projected_over, warning, ok };

/// "over_budget", "projected_over", "warning" or "ok".
[[nodiscard]] constexpr std::string_view to_string(BudgetStatus status) {
    switch (status) {
        case BudgetStatus::over_budget:
            return "over_budget";
        case BudgetStatus::projected_over:
            return "projected_over";
        case BudgetStatus::warning:
            return "warning";
        case BudgetStatus::ok:
            return "ok";
    }
    return "unknown";  // unreachable for valid enum values; keeps every compiler happy
}

}  // namespace tokenomics
