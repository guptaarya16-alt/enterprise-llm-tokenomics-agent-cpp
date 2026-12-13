// spend.hpp - month-to-date spend, top consumers and the budget forecast.
//
// Why it exists: "who spends what" and "who will run out of budget" are the first questions a
// FinOps lead asks. Everything here is deterministic integer maths on the usage rows, so a number
// in an answer can always be recomputed by hand.
// How it fits: tools.cpp calls spend_by() / top_consumers() for spend_summary and
// forecast_team() for budget_status and request_budget_increase. forecast_budget() and
// classify_budget() are pure functions so the tests can check exact numbers on tiny inputs.
#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "tokenomics/data.hpp"
#include "tokenomics/models.hpp"

namespace tokenomics {

/// A usage row with its cost and the ids it belongs to, so callers never re-join tables.
struct CostedRow {
    int day = 0;  ///< 0-based day of the budget month (0 = month_start)
    std::string app_id;
    std::string team_id;
    std::string model_id;
    TokenCounts tokens;
    std::int64_t cost_micro = 0;
};

/// Price every usage row with the model its app uses. O(rows x log(apps)).
[[nodiscard]] std::vector<CostedRow> costed_usage(const Store& store);

/// What to group spend by.
enum class GroupBy { team, app, model };

/// Month-to-date spend of one team, app or model.
struct SpendGroup {
    std::string id;
    std::string name;  ///< team or app name; the provider for a model
    std::int64_t spend_micro = 0;
    std::int64_t share_bp = 0;  ///< share of total spend in basis points (10000 = 100 %)
};

/// Month-to-date spend per group, in id order, with shares of the total.
/// Groups without usage are included with 0 spend.
[[nodiscard]] std::vector<SpendGroup> spend_by(const Store& store, GroupBy group_by);

/// The `n` largest groups, biggest first (ties by id). Uses std::partial_sort, which only
/// orders the first n elements: O(g log n) instead of O(g log g) for a full sort.
[[nodiscard]] std::vector<SpendGroup> top_consumers(std::vector<SpendGroup> groups,
                                                    std::size_t n);

/// Forecast of one budget for the rest of the month.
struct BudgetForecast {
    std::int64_t budget_micro = 0;
    std::int64_t mtd_micro = 0;            ///< spend from month start through the last usage day
    std::int64_t trailing_avg_micro = 0;   ///< mean daily spend of the last (up to) 7 days
    std::int64_t projected_micro = 0;      ///< mtd + trailing average x remaining days
    int days_elapsed = 0;
    int days_remaining = 0;
    BudgetStatus status = BudgetStatus::ok;
    std::int64_t projected_bp = 0;         ///< projected / budget in basis points
    std::optional<int> days_until_exhausted;  ///< none when the trailing average is 0
};

/// Status with precedence over_budget > projected_over > warning > ok:
///   over_budget    mtd > budget
///   projected_over projected > budget
///   warning        projected >= warning_bp / 10000 x budget
[[nodiscard]] BudgetStatus classify_budget(std::int64_t mtd_micro, std::int64_t projected_micro,
                                           std::int64_t budget_micro, int warning_bp);

/// Forecast from a dense daily series (index 0 = month_start, one entry per elapsed day).
/// trailing average = round_half_up(sum of the last min(7, n) days / that count);
/// days_until_exhausted = 0 if already spent, else ceil((budget - mtd) / average).
/// @throws std::invalid_argument if daily is longer than days_in_month.
[[nodiscard]] BudgetForecast forecast_budget(std::int64_t budget_micro,
                                             const std::vector<std::int64_t>& daily_micro,
                                             int days_in_month, int warning_bp);

/// Daily spend of one team (or of one app when `app_id` is given) for every elapsed day.
[[nodiscard]] std::vector<std::int64_t> daily_spend(const std::vector<CostedRow>& rows,
                                                    int days_elapsed, std::string_view team_id,
                                                    std::string_view app_id = {});

/// forecast_budget() for a team of the store. @throws agentcore::ToolError for an unknown team.
[[nodiscard]] BudgetForecast forecast_team(const Store& store, std::string_view team_id);

}  // namespace tokenomics
