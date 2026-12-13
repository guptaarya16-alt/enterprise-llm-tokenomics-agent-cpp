// savings.cpp - routing and caching estimates (see savings.hpp).
#include "tokenomics/savings.hpp"

#include <algorithm>
#include <numeric>

#include "tokenomics/money.hpp"

namespace tokenomics {
namespace {

/// Scale a month-to-date amount to a full month: amount x days_in_month / days_elapsed.
std::int64_t to_month(std::int64_t mtd_micro, const Store& store) {
    const int elapsed = store.days_elapsed();
    if (elapsed <= 0) {
        return 0;
    }
    return divide_round_half_up(mtd_micro * store.config.days_in_month, elapsed);
}

/// The token counts of every usage row of one app.
std::vector<TokenCounts> usage_of(const Store& store, std::string_view app_id) {
    std::vector<TokenCounts> usage;
    for (const UsageRow& row : store.usage) {
        if (row.app_id == app_id) {
            usage.push_back(row.tokens);
        }
    }
    return usage;
}

/// The same usage with cached_input raised to target_bp of input wherever it is lower.
std::vector<TokenCounts> with_cache_target(std::vector<TokenCounts> usage, std::int64_t target_bp) {
    for (TokenCounts& tokens : usage) {
        tokens.cached_input = std::max(tokens.cached_input, tokens.input * target_bp / 10'000);
    }
    return usage;
}

}  // namespace

std::int64_t price_usage(const Model& model, const std::vector<TokenCounts>& usage) {
    return std::accumulate(usage.begin(), usage.end(), std::int64_t{0},
                           [&model](std::int64_t sum, const TokenCounts& tokens) {
                               return sum + row_cost_micro(model, tokens);
                           });
}

const Model* cheapest_eligible_model(const std::map<std::string, Model, std::less<>>& models,
                                     int min_tier, const std::vector<TokenCounts>& usage) {
    const Model* best = nullptr;
    std::int64_t best_cost = 0;
    // The map iterates in id order, and only a strictly cheaper model replaces `best`, so ties
    // keep the smaller id.
    for (const auto& [id, model] : models) {
        if (model.quality_tier < min_tier) {
            continue;  // hard constraint: never below the app's required quality
        }
        const std::int64_t cost = price_usage(model, usage);
        if (best == nullptr || cost < best_cost) {
            best = &model;
            best_cost = cost;
        }
    }
    return best;
}

SavingsReport recommend_savings(const Store& store, std::string_view team_id) {
    if (!team_id.empty()) {
        static_cast<void>(store.team(team_id));  // throws ToolError for an unknown id
    }
    SavingsReport report;
    for (const auto& [app_id, app] : store.apps) {
        if (!team_id.empty() && app.team_id != team_id) {
            continue;
        }
        const std::vector<TokenCounts> usage = usage_of(store, app_id);
        const Model& current = store.model(app.model_id);
        const std::int64_t current_cost = price_usage(current, usage);

        const Model* cheapest = cheapest_eligible_model(store.models, app.min_quality_tier, usage);
        const std::int64_t cheaper_cost =
            cheapest == nullptr ? current_cost : price_usage(*cheapest, usage);
        if (cheapest != nullptr && cheaper_cost < current_cost) {
            const std::int64_t saved = current_cost - cheaper_cost;
            report.routing.push_back(RoutingSaving{
                app_id, app.team_id, current.model_id, cheapest->model_id, app.min_quality_tier,
                cheapest->quality_tier, current_cost, cheaper_cost, saved, to_month(saved, store)});
        } else {
            report.already_cheapest.push_back(app_id);
        }

        if (app.cache_eligible) {
            TokenCounts total;
            for (const TokenCounts& tokens : usage) {
                total.input += tokens.input;
                total.cached_input += tokens.cached_input;
            }
            const std::int64_t share = share_bp(total.cached_input, total.input);
            const std::int64_t target = store.config.target_cache_bp;
            if (total.input > 0 && share < target) {
                const std::int64_t at_target =
                    price_usage(current, with_cache_target(usage, target));
                const std::int64_t saved = current_cost - at_target;
                if (saved > 0) {
                    report.caching.push_back(CachingSaving{app_id, app.team_id, current.model_id,
                                                           share, target, current_cost, at_target,
                                                           saved, to_month(saved, store)});
                }
            }
        }
    }
    // Largest savings first; the app id breaks ties so the order is always the same.
    std::sort(report.routing.begin(), report.routing.end(), [](const auto& a, const auto& b) {
        return a.savings_micro != b.savings_micro ? a.savings_micro > b.savings_micro
                                                  : a.app_id < b.app_id;
    });
    std::sort(report.caching.begin(), report.caching.end(), [](const auto& a, const auto& b) {
        return a.savings_micro != b.savings_micro ? a.savings_micro > b.savings_micro
                                                  : a.app_id < b.app_id;
    });
    return report;
}

}  // namespace tokenomics
