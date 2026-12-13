// anomalies.hpp - spend-spike detection with a robust z-score.
//
// Why it exists: a normal z-score uses the mean and standard deviation, and one huge spike in the
// baseline inflates both, hiding the next spike. The median and the MAD (median absolute
// deviation) barely move when a few values are extreme, so the robust z-score
//     z = 0.6745 x (x - median) / MAD
// keeps flagging a spike even right after another one. (0.6745 scales the MAD so that z is
// comparable with an ordinary z-score for normally distributed data.)
// How it fits: detect_anomalies() scores every team-day against the previous
// anomaly_window_days days and explains which app and token type drove a flagged day; the
// detect_spend_anomalies tool returns the result. median() and robust_score() are pure
// functions tested on small inputs.
#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "tokenomics/data.hpp"

namespace tokenomics {

/// Median of `values` (by value: the copy is partially reordered by std::nth_element, which
/// finds the k-th smallest element in O(n) on average instead of sorting in O(n log n)).
/// Even counts give the mean of the two middle values.
/// @throws std::invalid_argument for an empty vector.
[[nodiscard]] double median(std::vector<double> values);

/// Median absolute deviation: median(|v - median(values)|). @throws for an empty vector.
[[nodiscard]] double median_absolute_deviation(const std::vector<double>& values);

/// How unusual `x` is compared with `baseline`.
struct RobustScore {
    double median = 0;
    double mad = 0;
    std::optional<double> z;  ///< none when the MAD is 0 (z would divide by zero)
    bool flagged = false;     ///< z > threshold, or (MAD == 0) x > 2 x median
};

/// Score `x` against `baseline`. When the MAD is 0 (for example a perfectly flat baseline) the
/// fallback rule flags x > 2 x median instead. @throws std::invalid_argument if baseline is empty.
[[nodiscard]] RobustScore robust_score(const std::vector<double>& baseline, double x,
                                       double threshold);

/// One flagged team-day and what caused it.
struct Anomaly {
    std::string team_id;
    Date date;
    std::int64_t spend_micro = 0;
    std::int64_t baseline_median_micro = 0;
    RobustScore score;
    std::string driver_app_id;      ///< app whose spend rose the most above its own median
    std::string driver_token_type;  ///< "input", "cached_input" or "output"
    std::int64_t driver_increase_micro = 0;
};

/// Flag team-days whose spend is unusually high versus the previous anomaly_window_days days.
/// Only days with a full window are scored. @param team_id empty = all teams.
/// @throws agentcore::ToolError for an unknown team.
[[nodiscard]] std::vector<Anomaly> detect_anomalies(const Store& store,
                                                    std::string_view team_id = {});

}  // namespace tokenomics
