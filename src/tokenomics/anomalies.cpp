// anomalies.cpp - median, MAD, robust z-score and spike attribution (see anomalies.hpp).
#include "tokenomics/anomalies.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <iterator>
#include <stdexcept>

#include "tokenomics/money.hpp"
#include "tokenomics/spend.hpp"

namespace tokenomics {
namespace {

/// Scale factor that makes the MAD comparable to a standard deviation for normal data.
constexpr double kMadScale = 0.6745;

constexpr std::array<const char*, 3> kTokenTypes = {"input", "cached_input", "output"};

/// Cost of each token type of one row: uncached input, cached input, output (micro-USD).
/// Reuses row_cost_micro() on single-type token counts, so the pricing rule exists only once.
std::array<std::int64_t, 3> cost_by_token_type(const Model& model, const TokenCounts& tokens) {
    return {row_cost_micro(model, {tokens.input - tokens.cached_input, 0, 0}),
            row_cost_micro(model, {tokens.cached_input, tokens.cached_input, 0}),
            row_cost_micro(model, {0, 0, tokens.output})};
}

/// The values of series[first, last) as doubles (micro-USD values stay exact below 2^53).
std::vector<double> window_of(const std::vector<std::int64_t>& series, int first, int last) {
    return {series.begin() + first, series.begin() + last};
}

/// series[day] minus the median of the `window` days before it.
double rise_over_median(const std::vector<std::int64_t>& series, int day, int window) {
    return static_cast<double>(series[static_cast<std::size_t>(day)]) -
           median(window_of(series, day - window, day));
}

/// Which app, and which token type of that app, rose most above its own baseline on `day`.
void attribute(const Store& store, const std::vector<CostedRow>& rows, int elapsed, int window,
               Anomaly& anomaly, int day) {
    double best_rise = 0;
    for (const App* app : store.apps_of(anomaly.team_id)) {
        const std::vector<std::int64_t> series =
            daily_spend(rows, elapsed, anomaly.team_id, app->app_id);
        const double rise = rise_over_median(series, day, window);
        if (anomaly.driver_app_id.empty() || rise > best_rise) {
            best_rise = rise;
            anomaly.driver_app_id = app->app_id;
        }
    }
    if (anomaly.driver_app_id.empty()) {
        return;
    }
    anomaly.driver_increase_micro = std::llround(best_rise);

    // Same idea one level down: daily cost per token type of the driver app.
    const Model& model = store.model(store.app(anomaly.driver_app_id).model_id);
    std::array<std::vector<std::int64_t>, 3> by_type;
    for (auto& series : by_type) {
        series.assign(static_cast<std::size_t>(elapsed), 0);
    }
    for (const CostedRow& row : rows) {
        if (row.app_id == anomaly.driver_app_id && row.day < elapsed) {
            const auto parts = cost_by_token_type(model, row.tokens);
            for (std::size_t t = 0; t < parts.size(); ++t) {
                by_type[t][static_cast<std::size_t>(row.day)] += parts[t];
            }
        }
    }
    double best_type_rise = 0;
    for (std::size_t t = 0; t < by_type.size(); ++t) {
        const double rise = rise_over_median(by_type[t], day, window);
        if (t == 0 || rise > best_type_rise) {
            best_type_rise = rise;
            anomaly.driver_token_type = kTokenTypes[t];
        }
    }
}

}  // namespace

double median(std::vector<double> values) {
    if (values.empty()) {
        throw std::invalid_argument("median of an empty list");
    }
    const auto middle = values.begin() + static_cast<std::ptrdiff_t>(values.size() / 2);
    // After nth_element, *middle is the value a full sort would put there, everything before
    // it is <= *middle and everything after it is >= *middle.
    std::nth_element(values.begin(), middle, values.end());
    if (values.size() % 2 == 1) {
        return *middle;
    }
    // Even count: the other middle value is the largest element of the lower half.
    const double lower = *std::max_element(values.begin(), middle);
    return (lower + *middle) / 2.0;
}

double median_absolute_deviation(const std::vector<double>& values) {
    const double center = median(values);
    std::vector<double> deviations;
    deviations.reserve(values.size());
    std::transform(values.begin(), values.end(), std::back_inserter(deviations),
                   [center](double v) { return std::abs(v - center); });
    return median(std::move(deviations));
}

RobustScore robust_score(const std::vector<double>& baseline, double x, double threshold) {
    RobustScore score;
    score.median = median(baseline);
    score.mad = median_absolute_deviation(baseline);
    if (score.mad == 0.0) {
        // A flat baseline gives MAD 0, so any change would be "infinitely" unusual. Fall back
        // to a simple, explainable rule instead of dividing by zero.
        score.flagged = x > 2.0 * score.median;
    } else {
        score.z = kMadScale * (x - score.median) / score.mad;
        score.flagged = *score.z > threshold;
    }
    return score;
}

std::vector<Anomaly> detect_anomalies(const Store& store, std::string_view team_id) {
    std::vector<const Team*> teams;
    if (team_id.empty()) {
        for (const auto& [id, team] : store.teams) {
            teams.push_back(&team);
        }
    } else {
        teams.push_back(&store.team(team_id));  // throws ToolError for an unknown id
    }
    const std::vector<CostedRow> rows = costed_usage(store);
    const int elapsed = store.days_elapsed();
    const int window = store.config.anomaly_window_days;

    std::vector<Anomaly> anomalies;
    for (const Team* team : teams) {
        const std::vector<std::int64_t> daily = daily_spend(rows, elapsed, team->team_id);
        for (int day = window; day < elapsed; ++day) {
            const double spend = static_cast<double>(daily[static_cast<std::size_t>(day)]);
            const RobustScore score = robust_score(window_of(daily, day - window, day), spend,
                                                   store.config.anomaly_robust_z);
            if (!score.flagged) {
                continue;
            }
            Anomaly anomaly;
            anomaly.team_id = team->team_id;
            anomaly.date = std::chrono::sys_days(store.config.month_start) + std::chrono::days(day);
            anomaly.spend_micro = daily[static_cast<std::size_t>(day)];
            anomaly.baseline_median_micro = std::llround(score.median);
            anomaly.score = score;
            attribute(store, rows, elapsed, window, anomaly, day);
            anomalies.push_back(std::move(anomaly));
        }
    }
    return anomalies;
}

}  // namespace tokenomics
