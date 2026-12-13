// savings.hpp - estimated savings from cheaper model routing and from prompt caching.
//
// Why it exists: after "who spends what", the next question is "where can we save?". Two levers
// are common: (a) route an app to the cheapest model that still meets its quality requirement,
// and (b) raise the share of input tokens served from the prompt cache. Both are ESTIMATES that
// re-price the same token mix; real traffic, output length and quality can differ, so every
// output says so.
// How it fits: the recommend_savings tool calls recommend_savings(); cheapest_eligible_model()
// and price_usage() are pure helpers that the tests use directly. The quality rule is a hard
// constraint: a model below the app's min_quality_tier is never considered.
#pragma once

#include <cstdint>
#include <map>
#include <string>
#include <string_view>
#include <vector>

#include "tokenomics/data.hpp"
#include "tokenomics/models.hpp"

namespace tokenomics {

/// Wording used by every savings output.
inline constexpr std::string_view kSavingsDisclaimer =
    "Savings are estimates from re-pricing month-to-date token usage; they are not guaranteed.";

/// Cost of `usage` (one entry per usage row) if every row ran on `model`, rounded per row like
/// the real bill. O(rows).
[[nodiscard]] std::int64_t price_usage(const Model& model, const std::vector<TokenCounts>& usage);

/// The model with quality_tier >= min_tier that would have cost the least for `usage`
/// (ties: smaller model id). @returns nullptr when no model meets the tier.
/// The pointer refers into `models` and is valid as long as that map is unchanged.
[[nodiscard]] const Model* cheapest_eligible_model(
    const std::map<std::string, Model, std::less<>>& models, int min_tier,
    const std::vector<TokenCounts>& usage);

/// Move an app to a cheaper model that still meets its quality tier.
struct RoutingSaving {
    std::string app_id;
    std::string team_id;
    std::string current_model;
    std::string suggested_model;
    int min_quality_tier = 0;
    int suggested_tier = 0;
    std::int64_t current_cost_micro = 0;    ///< month to date, current model
    std::int64_t suggested_cost_micro = 0;  ///< same token mix on the suggested model
    std::int64_t savings_micro = 0;         ///< month to date
    std::int64_t monthly_savings_micro = 0; ///< scaled to days_in_month
};

/// Raise the cached-input share of a cache-eligible app to the target ratio.
struct CachingSaving {
    std::string app_id;
    std::string team_id;
    std::string model_id;
    std::int64_t cached_share_bp = 0;  ///< month-to-date cached / input tokens
    std::int64_t target_bp = 0;
    std::int64_t current_cost_micro = 0;
    std::int64_t cost_at_target_micro = 0;
    std::int64_t savings_micro = 0;
    std::int64_t monthly_savings_micro = 0;
};

/// Both kinds of estimate, each sorted by savings (largest first).
/// The two lists are separate estimates and should not be added up for the same app.
struct SavingsReport {
    std::vector<RoutingSaving> routing;
    std::vector<CachingSaving> caching;
    /// Apps that already run on the cheapest model meeting their quality tier.
    std::vector<std::string> already_cheapest;
};

/// Savings for one team or (with an empty id) all teams.
/// @throws agentcore::ToolError for an unknown team.
[[nodiscard]] SavingsReport recommend_savings(const Store& store, std::string_view team_id = {});

}  // namespace tokenomics
