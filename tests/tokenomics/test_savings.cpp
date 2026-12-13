// test_savings.cpp - model routing under the quality constraint, and the caching estimate.
#include <gtest/gtest.h>

#include <algorithm>
#include <vector>

#include "fixtures.hpp"
#include "tokenomics/money.hpp"
#include "tokenomics/savings.hpp"

namespace {

using namespace tokenomics;
using namespace tokenomics::fixtures;

TEST(Savings, CheapestModelNeverGoesBelowTheRequiredTier) {
    const Store store = tiny_store();
    const std::vector<TokenCounts> usage = {{1'000'000, 0, 500'000}};
    EXPECT_EQ(cheapest_eligible_model(store.models, 1, usage)->model_id, "m-small");
    EXPECT_EQ(cheapest_eligible_model(store.models, 2, usage)->model_id, "m-mid");
    EXPECT_EQ(cheapest_eligible_model(store.models, 3, usage)->model_id, "m-big");
    EXPECT_EQ(cheapest_eligible_model(store.models, 4, usage), nullptr);
}

TEST(Savings, RoutingEstimateOnTheTinyFixture) {
    const Store store = tiny_store();
    const SavingsReport report = recommend_savings(store);
    ASSERT_EQ(report.routing.size(), 1U);
    const RoutingSaving& r = report.routing[0];
    EXPECT_EQ(r.app_id, "APP-A");
    EXPECT_EQ(r.suggested_model, "m-small");
    EXPECT_EQ(r.current_cost_micro, 40 * kMicroPerUsd);
    EXPECT_EQ(r.suggested_cost_micro, 4 * kMicroPerUsd);
    EXPECT_EQ(r.savings_micro, 36 * kMicroPerUsd);
    EXPECT_EQ(r.monthly_savings_micro, 279 * kMicroPerUsd);  // 36 x 31 / 4 days
    // APP-B needs tier 2 and already runs the cheapest tier-2 model.
    EXPECT_EQ(report.already_cheapest, std::vector<std::string>{"APP-B"});
}

TEST(Savings, CachingEstimateRaisesTheCachedShareToTheTarget) {
    const Store store = tiny_store();
    const SavingsReport report = recommend_savings(store, "TEAM-01");
    ASSERT_EQ(report.caching.size(), 1U);
    const CachingSaving& c = report.caching[0];
    EXPECT_EQ(c.app_id, "APP-A");
    EXPECT_EQ(c.cached_share_bp, 0);
    EXPECT_EQ(c.target_bp, 5'000);
    // Per day: 500k uncached x 10 + 500k cached x 1 = 5.50 USD instead of 10.00 USD.
    EXPECT_EQ(c.cost_at_target_micro, 22 * kMicroPerUsd);
    EXPECT_EQ(c.savings_micro, 18 * kMicroPerUsd);
    // APP-B is not cache-eligible, so TEAM-02 gets no caching estimate.
    EXPECT_TRUE(recommend_savings(store, "TEAM-02").caching.empty());
}

TEST(Savings, RealDataRespectsQualityTiersAndPricesPerRow) {
    const Store& store = real_store();
    const SavingsReport report = recommend_savings(store);
    ASSERT_FALSE(report.routing.empty());
    for (const RoutingSaving& r : report.routing) {
        EXPECT_GE(r.suggested_tier, store.app(r.app_id).min_quality_tier) << r.app_id;
        EXPECT_GE(store.model(r.suggested_model).quality_tier, r.min_quality_tier);
        EXPECT_GT(r.savings_micro, 0);
        EXPECT_EQ(r.savings_micro, r.current_cost_micro - r.suggested_cost_micro);
    }
    // price_usage adds per-row rounded costs.
    const Model& lite = store.model("nova-lite");
    EXPECT_EQ(price_usage(lite, {{10, 0, 0}, {10, 0, 0}}), 4);  // 2 + 2, not round(3.0) = 3
}

}  // namespace
