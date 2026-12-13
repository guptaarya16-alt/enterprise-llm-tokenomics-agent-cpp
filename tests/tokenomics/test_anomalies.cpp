// test_anomalies.cpp - median, MAD, robust z-score and the anomaly detector.
#include <gtest/gtest.h>

#include <stdexcept>
#include <vector>

#include "fixtures.hpp"
#include "tokenomics/anomalies.hpp"

namespace {

using namespace tokenomics;
using namespace tokenomics::fixtures;

TEST(Anomalies, MedianOfOddAndEvenCounts) {
    EXPECT_DOUBLE_EQ(median({5, 1, 3}), 3.0);
    EXPECT_DOUBLE_EQ(median({4, 1, 3, 2}), 2.5);  // mean of the two middle values
    EXPECT_DOUBLE_EQ(median({7}), 7.0);
    EXPECT_THROW(static_cast<void>(median({})), std::invalid_argument);
}

TEST(Anomalies, MedianAbsoluteDeviationIgnoresOneOutlier) {
    // median 3, deviations {2, 1, 0, 1, 97} -> MAD 1 (the 100 barely matters).
    EXPECT_DOUBLE_EQ(median_absolute_deviation({1, 2, 3, 4, 100}), 1.0);
    EXPECT_DOUBLE_EQ(median_absolute_deviation({1, 2, 3, 4}), 1.0);
}

TEST(Anomalies, RobustZScoreFlagsOnlyAboveTheThreshold) {
    const std::vector<double> baseline = {10, 11, 9, 10, 12, 10, 8};  // median 10, MAD 1
    const RobustScore high = robust_score(baseline, 20, 3.5);
    ASSERT_TRUE(high.z.has_value());
    EXPECT_NEAR(*high.z, 6.745, 1e-9);
    EXPECT_TRUE(high.flagged);
    const RobustScore normal = robust_score(baseline, 14, 3.5);  // z = 2.698
    EXPECT_FALSE(normal.flagged);
    EXPECT_FALSE(robust_score(baseline, 0, 3.5).flagged);  // drops are not spend spikes
}

TEST(Anomalies, MadZeroFallsBackToTwiceTheMedian) {
    const std::vector<double> flat(7, 10.0);
    const RobustScore above = robust_score(flat, 21, 3.5);
    EXPECT_FALSE(above.z.has_value());  // z would divide by zero
    EXPECT_DOUBLE_EQ(above.mad, 0.0);
    EXPECT_TRUE(above.flagged);
    EXPECT_FALSE(robust_score(flat, 20, 3.5).flagged);  // needs MORE than 2 x median
}

TEST(Anomalies, FlatUsageHasNoAnomalies) {
    Store store = tiny_store();
    // Extend APP-A to 10 identical days, then double day 10: MAD 0 fallback is not triggered
    // (2 x median is needed), so still no anomaly.
    for (int d = 5; d <= 10; ++d) {
        store.usage.push_back(UsageRow{day(d), "APP-A", 100, {1'000'000, 0, 0}});
    }
    store.usage.back().tokens.input = 2'000'000;
    EXPECT_TRUE(detect_anomalies(store, "TEAM-01").empty());
    store.usage.back().tokens.input = 2'500'000;  // 25 USD > 2 x 10 USD
    const auto found = detect_anomalies(store, "TEAM-01");
    ASSERT_EQ(found.size(), 1U);
    EXPECT_EQ(found[0].date, day(10));
    EXPECT_FALSE(found[0].score.z.has_value());
    EXPECT_EQ(found[0].driver_app_id, "APP-A");
    EXPECT_EQ(found[0].driver_token_type, "input");
}

TEST(Anomalies, Team01SpikesOnTheNinthAndTenthDrivenByOutputTokens) {
    const auto found = detect_anomalies(real_store(), "TEAM-01");
    ASSERT_EQ(found.size(), 2U);
    EXPECT_EQ(found[0].date, day(9));
    EXPECT_EQ(found[1].date, day(10));
    for (const Anomaly& anomaly : found) {
        EXPECT_EQ(anomaly.driver_app_id, "APP-11");
        EXPECT_EQ(anomaly.driver_token_type, "output");
        ASSERT_TRUE(anomaly.score.z.has_value());
        EXPECT_GT(*anomaly.score.z, 3.5);
        EXPECT_GT(anomaly.spend_micro, 3 * anomaly.baseline_median_micro);
    }
}

}  // namespace
