// spend.cpp - spend aggregation and the budget forecast (see spend.hpp).
#include "tokenomics/spend.hpp"

#include <algorithm>
#include <map>
#include <numeric>
#include <stdexcept>

#include "tokenomics/money.hpp"

namespace tokenomics {
namespace {

/// Days in the trailing average of the forecast.
constexpr int kTrailingDays = 7;

}  // namespace

std::vector<CostedRow> costed_usage(const Store& store) {
    std::vector<CostedRow> rows;
    rows.reserve(store.usage.size());
    for (const UsageRow& usage : store.usage) {
        const App& app = store.app(usage.app_id);
        const Model& model = store.model(app.model_id);
        rows.push_back(CostedRow{agentcore::days_between(store.config.month_start, usage.date),
                                 app.app_id, app.team_id, model.model_id, usage.tokens,
                                 row_cost_micro(model, usage.tokens)});
    }
    return rows;
}

std::vector<SpendGroup> spend_by(const Store& store, GroupBy group_by) {
    // Start with every known id at 0, so a team without usage still appears.
    std::map<std::string, SpendGroup, std::less<>> groups;
    switch (group_by) {
        case GroupBy::team:
            for (const auto& [id, team] : store.teams) {
                groups[id] = SpendGroup{id, team.name, 0, 0};
            }
            break;
        case GroupBy::app:
            for (const auto& [id, app] : store.apps) {
                groups[id] = SpendGroup{id, app.name, 0, 0};
            }
            break;
        case GroupBy::model:
            for (const auto& [id, model] : store.models) {
                groups[id] = SpendGroup{id, model.provider, 0, 0};
            }
            break;
    }
    std::int64_t total = 0;
    for (const CostedRow& row : costed_usage(store)) {
        const std::string& key = group_by == GroupBy::team  ? row.team_id
                                 : group_by == GroupBy::app ? row.app_id
                                                            : row.model_id;
        groups[key].spend_micro += row.cost_micro;
        total += row.cost_micro;
    }
    std::vector<SpendGroup> result;
    result.reserve(groups.size());
    for (auto& [id, group] : groups) {
        group.share_bp = share_bp(group.spend_micro, total);
        result.push_back(std::move(group));
    }
    return result;
}

std::vector<SpendGroup> top_consumers(std::vector<SpendGroup> groups, std::size_t n) {
    n = std::min(n, groups.size());
    const auto bigger_first = [](const SpendGroup& a, const SpendGroup& b) {
        return a.spend_micro != b.spend_micro ? a.spend_micro > b.spend_micro : a.id < b.id;
    };
    // partial_sort puts the n smallest (by the comparator: the n biggest spenders) in order at
    // the front; the rest stay unordered and are dropped.
    std::partial_sort(groups.begin(), groups.begin() + static_cast<std::ptrdiff_t>(n),
                      groups.end(), bigger_first);
    groups.resize(n);
    return groups;
}

BudgetStatus classify_budget(std::int64_t mtd_micro, std::int64_t projected_micro,
                             std::int64_t budget_micro, int warning_bp) {
    if (mtd_micro > budget_micro) {
        return BudgetStatus::over_budget;
    }
    if (projected_micro > budget_micro) {
        return BudgetStatus::projected_over;
    }
    // projected / budget >= warning_bp / 10000, cross-multiplied to stay in integers.
    if (projected_micro * 10'000 >= budget_micro * warning_bp) {
        return BudgetStatus::warning;
    }
    return BudgetStatus::ok;
}

BudgetForecast forecast_budget(std::int64_t budget_micro,
                               const std::vector<std::int64_t>& daily_micro, int days_in_month,
                               int warning_bp) {
    const int elapsed = static_cast<int>(daily_micro.size());
    if (elapsed > days_in_month) {
        throw std::invalid_argument("more daily values than days in the month");
    }
    BudgetForecast forecast;
    forecast.budget_micro = budget_micro;
    forecast.days_elapsed = elapsed;
    forecast.days_remaining = days_in_month - elapsed;
    forecast.mtd_micro = std::accumulate(daily_micro.begin(), daily_micro.end(), std::int64_t{0});

    const int window = std::min(kTrailingDays, elapsed);
    if (window > 0) {
        const std::int64_t recent =
            std::accumulate(daily_micro.end() - window, daily_micro.end(), std::int64_t{0});
        forecast.trailing_avg_micro = divide_round_half_up(recent, window);
    }
    forecast.projected_micro =
        forecast.mtd_micro + forecast.trailing_avg_micro * forecast.days_remaining;
    forecast.projected_bp = share_bp(forecast.projected_micro, budget_micro);
    forecast.status =
        classify_budget(forecast.mtd_micro, forecast.projected_micro, budget_micro, warning_bp);

    if (forecast.mtd_micro >= budget_micro) {
        forecast.days_until_exhausted = 0;
    } else if (forecast.trailing_avg_micro > 0) {
        const std::int64_t left = budget_micro - forecast.mtd_micro;
        // Ceiling division: a partly used day still counts as the day the money runs out.
        forecast.days_until_exhausted = static_cast<int>(
            (left + forecast.trailing_avg_micro - 1) / forecast.trailing_avg_micro);
    }
    return forecast;
}

std::vector<std::int64_t> daily_spend(const std::vector<CostedRow>& rows, int days_elapsed,
                                      std::string_view team_id, std::string_view app_id) {
    std::vector<std::int64_t> daily(static_cast<std::size_t>(std::max(days_elapsed, 0)), 0);
    for (const CostedRow& row : rows) {
        const bool selected = app_id.empty() ? row.team_id == team_id : row.app_id == app_id;
        if (selected && row.day >= 0 && row.day < days_elapsed) {
            daily[static_cast<std::size_t>(row.day)] += row.cost_micro;
        }
    }
    return daily;
}

BudgetForecast forecast_team(const Store& store, std::string_view team_id) {
    const Team& team = store.team(team_id);  // throws ToolError for an unknown id
    const std::vector<std::int64_t> daily =
        daily_spend(costed_usage(store), store.days_elapsed(), team.team_id);
    return forecast_budget(team.budget_micro(), daily, store.config.days_in_month,
                           store.config.budget_warning_bp);
}

}  // namespace tokenomics
